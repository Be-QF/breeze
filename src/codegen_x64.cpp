// Breeze toolchain - source-level x86-64 code generator (v0.6, slice 2)
// Part of Breeze 0.6. See LICENSE / README.md.
//
// AST in, machine code out, executed through VirtualAlloc. No bytecode layer.
//
// Slice 2 adds functions: stack frames, parameters, calls, recursion, return.
//
// Calling convention (Win64-flavoured, our own since we control both sides):
//   - arguments 1..4 in RCX, RDX, R8, R9; return value in RAX
//   - frame:  push rbp / mov rbp,rsp / sub rsp, FRAME
//   - frame layout: slots 0..15 = parameters + locals, 16..23 = expression temps,
//     32 bytes of shadow space at the bottom. FRAME = 224, a multiple of 16, so
//     rsp stays 16-byte aligned inside the function body (required before `call`).
//   - temporaries live in the frame, never on the stack, so rsp never moves
//     between prologue and epilogue and alignment can't drift.
//
// Still not in this slice: strings, arrays, closures. `breeze eval` stays the
// semantic truth; `tests/test_jit.ps1` enforces byte-identical output.
#include "breeze/ast.h"
#include "breeze/commands.h"
#include "breeze/pe_image.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include <windows.h>

namespace {

using namespace breeze;

struct Unsupported : std::runtime_error {
    Unsupported(const std::string& what) : std::runtime_error(what) {}
};

// Machine code plus the data-area bytes that must land right after it
// (globals + string pool). JIT copies both into the executable block; the PE
// writer drops `data` into .rdata at offset 0x10.
struct CodeBlob {
    std::vector<uint8_t> code;
    std::vector<uint8_t> data;
};

class Emitter {
public:
    std::vector<uint8_t> code;

    size_t pos() const { return code.size(); }
    void b(uint8_t v) { code.push_back(v); }
    void b32(uint32_t v) {
        for (int i = 0; i < 4; ++i) code.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
    }
    void b64(uint64_t v) {
        for (int i = 0; i < 8; ++i) code.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
    }

    void mov_imm64(uint8_t reg, uint64_t v) {
        b(static_cast<uint8_t>(0x48 | (reg >= 8 ? 0x01 : 0x00)));
        b(static_cast<uint8_t>(0xB8 + (reg & 7)));
        b64(v);
    }

    int jmp() {
        b(0xE9);
        int at = static_cast<int>(code.size());
        b32(0);
        return at;
    }
    int jcc(uint8_t cc) {
        b(0x0F);
        b(cc);
        int at = static_cast<int>(code.size());
        b32(0);
        return at;
    }
    int call() {
        b(0xE8);
        int at = static_cast<int>(code.size());
        b32(0);
        return at;
    }

    void patch(int at, size_t target) {
        int32_t rel = static_cast<int32_t>(target) - static_cast<int32_t>(at + 4);
        for (int i = 0; i < 4; ++i) code[at + i] = static_cast<uint8_t>((rel >> (8 * i)) & 0xFF);
    }
};

constexpr int kFrameSize = 224;      // 16-aligned; see header comment
constexpr int kVarSlots = 16;        // parameters + locals
constexpr int kTempBase = 16;        // expression temporaries start here
constexpr int kTempSlots = 7;        // 16..22 usable, 23 kept as scratch

class CodeGen {
public:
    // stdout_slot / writefile_slot are absolute addresses of two 8-byte cells that
    // hold the console handle and the WriteFile entry point. JIT mode fills them
    // from the host; EXE mode points them at the loader-filled IAT and a startup
    // stub that calls GetStdHandle.
    CodeGen(uint64_t data_base, uint64_t stdout_slot, uint64_t writefile_slot,
            bool exe_mode = false, uint64_t getstd_slot = 0, uint64_t exit_slot = 0,
            std::unordered_map<std::string, uint64_t> extern_iat = {})
        : data_base_(data_base + 24), data_cursor_(data_base + 24),
          stdout_slot_(stdout_slot), writefile_slot_(writefile_slot),
          exe_mode_(exe_mode), getstd_slot_(getstd_slot), exit_slot_(exit_slot),
          extern_iat_(std::move(extern_iat)) {}

    CodeBlob compile(const Program& program) {
        newline_addr_ = alloc_string("\r\n");   // stable CRLF literal for print(str)

        // A bump heap for string concatenation lives at data_base + 0x1000.
        heap_cursor_addr_ = alloc_global();
        heap_start_ = data_base_ + 0x200;   // inside .rdata, below the import tables
        {
            e_.b(0x48); e_.b(0xB8); e_.b64(heap_cursor_addr_);  // mov rax, &cursor
            e_.b(0x48); e_.b(0xBA); e_.b64(heap_start_);        // mov rdx, heap_start
            e_.b(0x48); e_.b(0x89); e_.b(0x10);                 // mov [rax], rdx
        }

        const FnDecl* main_fn = nullptr;
        for (const auto& fn : program.functions) {
            if (fn->name == "main") main_fn = fn.get();
            fn_labels_[fn->name] = new_label();
        }
        if (!main_fn) throw Unsupported("no fn main()");

        // ---- standalone EXE: resolve the console handle before anything prints ----
        if (exe_mode_) {
            e_.b(0x48); e_.b(0x83); e_.b(0xEC); e_.b(0x28);  // sub rsp, 0x28
            e_.b(0x48); e_.b(0xB9); e_.b64(0xFFFFFFFFFFFFFFF5ull);  // mov rcx, -11 (STD_OUTPUT_HANDLE)
            e_.b(0x48); e_.b(0xA1); e_.b64(getstd_slot_);    // mov rax, [getstd_iat]
            e_.b(0xFF); e_.b(0xD0);                          // call rax
            e_.b(0x48); e_.b(0xA3); e_.b64(stdout_slot_);    // mov [stdout_slot], rax
            e_.b(0x48); e_.b(0x83); e_.b(0xC4); e_.b(0x28);  // add rsp, 0x28
        }

        // ---- entry stub: save every non-volatile register we may clobber ----
        // (rbx/rsi/rdi are Win64 non-volatile; string concat uses rsi/rdi for rep movsb,
        //  print uses r13/r14, and r12 is our stack anchor)
        e_.b(0x53);                          // push rbx
        e_.b(0x56);                          // push rsi
        e_.b(0x57);                          // push rdi
        e_.b(0x41); e_.b(0x54);              // push r12
        e_.b(0x41); e_.b(0x55);              // push r13
        e_.b(0x41); e_.b(0x56);              // push r14
        e_.b(0x49); e_.b(0x89); e_.b(0xE4);  // mov r12, rsp
        e_.b(0x48); e_.b(0x83); e_.b(0xEC); e_.b(0x28);  // sub rsp, 40 (shadow + align 16)
        int call_main = e_.call();
        jump_to(call_main, fn_labels_["main"]);
        e_.b(0x4C); e_.b(0x89); e_.b(0xE4);  // mov rsp, r12
        e_.b(0x41); e_.b(0x5E);              // pop r14
        e_.b(0x41); e_.b(0x5D);              // pop r13
        e_.b(0x41); e_.b(0x5C);              // pop r12
        e_.b(0x5F);                          // pop rdi
        e_.b(0x5E);                          // pop rsi
        e_.b(0x5B);                          // pop rbx
        e_.b(0xC3);                          // ret

        // ---- compile every function ----
        for (const auto& fn : program.functions) {
            place(fn_labels_[fn->name]);
            gen_function(fn.get(), fn.get() == main_fn ? &program.globals : nullptr);
        }

        for (const auto& p : patches_) e_.patch(p.first, label_pos_[p.second]);

        CodeBlob blob;
        blob.code = std::move(e_.code);
        blob.data = std::move(data_image_);
        if (blob.data.size() < data_cursor_ - data_base_) {
            blob.data.resize(static_cast<size_t>(data_cursor_ - data_base_), 0);
        }
        return blob;
    }

    uint64_t data_used() const { return data_cursor_ - data_base_; }

private:
    struct FnState {
        std::unordered_map<std::string, int> locals;
        int next_slot = 0;
        int epilogue = 0;
        bool global_context = false;
        std::vector<std::pair<int, int>> loops;   // {continue target, break target}
        std::unordered_map<std::string, bool> str_vars;   // local name -> is string
        std::unordered_map<std::string, bool> arr_vars;   // local name -> is array
    };

    Emitter e_;
    uint64_t data_base_;
    uint64_t data_cursor_;
    uint64_t stdout_slot_;
    uint64_t writefile_slot_;
    bool exe_mode_ = false;
    uint64_t getstd_slot_ = 0;
    uint64_t exit_slot_ = 0;
    std::unordered_map<std::string, uint64_t> extern_iat_;   // foreign name -> IAT cell
    std::unordered_map<std::string, int> fn_labels_;
    std::unordered_map<std::string, uint64_t> globals_;
    std::unordered_map<int, size_t> label_pos_;
    std::vector<uint8_t> data_image_;   // bytes for [data_base_+16, data_cursor_)
    uint64_t newline_addr_ = 0;
    std::unordered_map<std::string, bool> global_is_str_;
    std::unordered_map<std::string, bool> global_is_arr_;
    uint64_t heap_cursor_addr_ = 0;
    uint64_t heap_start_ = 0;
    std::vector<std::pair<int, int>> patches_;
    int next_label_ = 1;
    FnState* cur_ = nullptr;

    int new_label() { return next_label_++; }
    void place(int label) { label_pos_[label] = e_.pos(); }
    void jump_to(int site, int label) { patches_.push_back({site, label}); }

    int slot_offset(int slot) const { return -8 * (slot + 1); }

    // Frame slots can go below -128, so every [rbp+off] uses disp32.
    void store_rax_at(int off) {
        e_.b(0x48); e_.b(0x89); e_.b(0x85); e_.b32(static_cast<uint32_t>(off));
    }
    void load_rax_at(int off) {
        e_.b(0x48); e_.b(0x8B); e_.b(0x85); e_.b32(static_cast<uint32_t>(off));
    }
    void store_reg_at(uint8_t reg, int off) {   // rcx=1, rdx=2, r8=8, r9=9
        e_.b(static_cast<uint8_t>(reg >= 8 ? 0x4C : 0x48));
        e_.b(0x89);
        e_.b(static_cast<uint8_t>(0x85 | ((reg & 7) << 3)));
        e_.b32(static_cast<uint32_t>(off));
    }
    void load_reg_at(uint8_t reg, int off) {
        e_.b(static_cast<uint8_t>(reg >= 8 ? 0x4C : 0x48));
        e_.b(0x8B);
        e_.b(static_cast<uint8_t>(0x85 | ((reg & 7) << 3)));
        e_.b32(static_cast<uint32_t>(off));
    }

    void grow_data() {
        const uint64_t used = data_cursor_ - data_base_;
        if (used > 0x200) throw Unsupported("data area overflow (globals + string pool)");
        if (data_image_.size() < used) data_image_.resize(static_cast<size_t>(used), 0);
    }

    uint64_t alloc_global() {
        uint64_t addr = data_cursor_;
        data_cursor_ += 8;
        grow_data();
        return addr;
    }

    uint64_t alloc_string(const std::string& s) {
        uint64_t addr = data_cursor_;
        const uint64_t padded = (static_cast<uint64_t>(s.size()) + 8) & ~static_cast<uint64_t>(7);
        data_cursor_ += padded;
        grow_data();
        std::copy(s.begin(), s.end(),
                  data_image_.begin() + static_cast<std::ptrdiff_t>(addr - data_base_));
        return addr;
    }

    int declare_local(const std::string& name) {
        if (cur_->next_slot >= kVarSlots) {
            throw Unsupported("too many locals in '" + std::string("function") +
                              "' (limit " + std::to_string(kVarSlots) + ", params included)");
        }
        int slot = cur_->next_slot++;
        cur_->locals[name] = slot;
        return slot;
    }

    // ---- variables ----
    void store_var(const std::string& name) {
        auto it = cur_->locals.find(name);
        if (it != cur_->locals.end()) {
            store_rax_at(slot_offset(it->second));
            return;
        }
        auto g = globals_.find(name);
        if (g == globals_.end()) throw Unsupported("assignment to undefined variable '" + name + "'");
        e_.mov_imm64(11, g->second);
        e_.b(0x49); e_.b(0x89); e_.b(0x03);   // mov [r11], rax
    }

    void load_var(const std::string& name) {
        auto it = cur_->locals.find(name);
        if (it != cur_->locals.end()) {
            load_rax_at(slot_offset(it->second));
            return;
        }
        auto g = globals_.find(name);
        if (g == globals_.end()) throw Unsupported("undefined variable '" + name + "'");
        e_.mov_imm64(11, g->second);
        e_.b(0x49); e_.b(0x8B); e_.b(0x03);   // mov rax, [r11]
    }

    // ---- functions ----
    void gen_function(const FnDecl* fn, const std::vector<StmtPtr>* globals) {
        if (fn->params.size() > 4) {
            throw Unsupported("function '" + fn->name + "' has " + std::to_string(fn->params.size()) +
                              " parameters; the native backend supports at most 4");
        }
        FnState st;
        st.epilogue = new_label();
        cur_ = &st;

        e_.b(0x55);                                         // push rbp
        e_.b(0x48); e_.b(0x89); e_.b(0xE5);                 // mov rbp, rsp
        e_.b(0x48); e_.b(0x81); e_.b(0xEC); e_.b32(kFrameSize);  // sub rsp, FRAME

        // spill parameters into their slots
        for (size_t i = 0; i < fn->params.size(); ++i) {
            int slot = declare_local(fn->params[i]);
            const int off = slot_offset(slot);
            switch (i) {
                case 0: store_reg_at(1, off); break;   // rcx
                case 1: store_reg_at(2, off); break;   // rdx
                case 2: store_reg_at(8, off); break;   // r8
                default: store_reg_at(9, off); break;  // r9
            }
        }

        // Global initialisers run at the top of main (main is always called first).
        if (globals) {
            cur_->global_context = true;
            for (const auto& g : *globals) gen_stmt(g.get());
            cur_->global_context = false;
        }

        for (const auto& s : fn->body) gen_stmt(s.get());

        e_.b(0x31); e_.b(0xC0);                             // xor eax, eax  (implicit return 0)
        place(st.epilogue);
        e_.b(0x48); e_.b(0x89); e_.b(0xEC);                 // mov rsp, rbp
        e_.b(0x5D);                                         // pop rbp
        e_.b(0xC3);                                         // ret
        cur_ = nullptr;
    }

    // ---- expressions: result in RAX ----
    void gen_expr(const Expr* expr, int temp) {
        if (temp > kTempBase + kTempSlots) throw Unsupported("expression nesting too deep for the JIT");

        if (auto* i = dynamic_cast<const IntLit*>(expr)) {
            e_.b(0x48); e_.b(0xC7); e_.b(0xC0); e_.b32(static_cast<uint32_t>(i->value));
            return;
        }
        if (auto* b = dynamic_cast<const BoolLit*>(expr)) {
            e_.mov_imm64(0, b->value ? 1 : 0);
            return;
        }
        if (auto* v = dynamic_cast<const VarRef*>(expr)) {
            load_var(v->name);
            return;
        }
        if (auto* a = dynamic_cast<const Assign*>(expr)) {
            gen_expr(a->value.get(), temp);
            store_var(a->name);
            return;
        }
        if (auto* u = dynamic_cast<const Unary*>(expr)) {
            gen_expr(u->operand.get(), temp);
            if (u->op == UnOp::Neg) {
                e_.b(0x48); e_.b(0xF7); e_.b(0xD8);         // neg rax
            } else {
                e_.b(0x48); e_.b(0x85); e_.b(0xC0);         // test rax, rax
                e_.b(0x0F); e_.b(0x94); e_.b(0xC0);         // sete al
                e_.b(0x0F); e_.b(0xB6); e_.b(0xC0);         // movzx eax, al
            }
            return;
        }
        if (auto* c = dynamic_cast<const Call*>(expr)) {
            gen_call(c, temp);
            return;
        }
        if (auto* al = dynamic_cast<const ArrayLit*>(expr)) {
            gen_array_lit(al, temp);
            return;
        }
        if (auto* ix = dynamic_cast<const Index*>(expr)) {
            gen_index_read(ix, temp);
            return;
        }
        if (auto* ia = dynamic_cast<const IndexAssign*>(expr)) {
            gen_index_assign(ia, temp);
            return;
        }
        if (auto* c = dynamic_cast<const Call*>(expr)) {
            // len(array) reads the length word at [ptr]
        }
        if (auto* b = dynamic_cast<const Binary*>(expr)) {
            gen_binary(b, temp);
            return;
        }
        if (dynamic_cast<const StrLit*>(expr)) {
            throw Unsupported(
                "string values are print-only in the native backend; concatenation and string "
                "variables arrive in v0.7 (run 'breeze eval' meanwhile)");
        }
        if (dynamic_cast<const ArrayLit*>(expr) || dynamic_cast<const Index*>(expr) ||
            dynamic_cast<const IndexAssign*>(expr)) {
            throw Unsupported(
                "arrays are not supported by the native backend yet (v0.7); run 'breeze eval' "
                "meanwhile");
        }
        throw Unsupported("unsupported expression in the native backend; run 'breeze eval' "
                          "meanwhile");
    }

    void gen_binary(const Binary* b, int temp) {
        if (b->op == BinOp::And) {
            const int l_false = new_label();
            const int l_end = new_label();
            gen_expr(b->lhs.get(), temp);
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);              // test rax, rax
            jump_to(e_.jcc(0x84), l_false);                   // je false
            gen_expr(b->rhs.get(), temp);
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);
            e_.b(0x0F); e_.b(0x95); e_.b(0xC0);              // setne al
            e_.b(0x0F); e_.b(0xB6); e_.b(0xC0);              // movzx eax, al
            jump_to(e_.jmp(), l_end);
            place(l_false);
            e_.b(0x31); e_.b(0xC0);                          // xor eax, eax
            place(l_end);
            return;
        }
        if (b->op == BinOp::Or) {
            const int l_true = new_label();
            const int l_end = new_label();
            gen_expr(b->lhs.get(), temp);
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);
            jump_to(e_.jcc(0x85), l_true);                    // jne true
            gen_expr(b->rhs.get(), temp);
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);
            e_.b(0x0F); e_.b(0x95); e_.b(0xC0);
            e_.b(0x0F); e_.b(0xB6); e_.b(0xC0);
            jump_to(e_.jmp(), l_end);
            place(l_true);
            e_.mov_imm64(0, 1);
            place(l_end);
            return;
        }

        gen_expr(b->lhs.get(), temp);
        const int off = slot_offset(temp);
        store_rax_at(off);
        gen_expr(b->rhs.get(), temp + 1);
        e_.b(0x48); e_.b(0x89); e_.b(0xC1);   // mov rcx, rax
        load_rax_at(off);

        switch (b->op) {
            case BinOp::Add: e_.b(0x48); e_.b(0x01); e_.b(0xC8); break;              // add rax, rcx
            case BinOp::Sub: e_.b(0x48); e_.b(0x29); e_.b(0xC8); break;              // sub rax, rcx
            case BinOp::Mul: e_.b(0x48); e_.b(0x0F); e_.b(0xAF); e_.b(0xC1); break;  // imul rax, rcx
            case BinOp::Div:
                e_.b(0x48); e_.b(0x99);                                             // cqo
                e_.b(0x48); e_.b(0xF7); e_.b(0xF9); break;                          // idiv rcx
            case BinOp::Mod:
                e_.b(0x48); e_.b(0x99);                                             // cqo
                e_.b(0x48); e_.b(0xF7); e_.b(0xF9);                                 // idiv rcx
                e_.b(0x48); e_.b(0x89); e_.b(0xD0); break;                          // mov rax, rdx
            case BinOp::Lt: setcc(0x9C); break;
            case BinOp::Le: setcc(0x9E); break;
            case BinOp::Gt: setcc(0x9F); break;
            case BinOp::Ge: setcc(0x9D); break;
            case BinOp::Eq: setcc(0x94); break;
            case BinOp::Ne: setcc(0x95); break;
            default: throw Unsupported("unsupported binary operator in the native backend");
        }
    }

    void setcc(uint8_t cc) {
        e_.b(0x48); e_.b(0x39); e_.b(0xC8);  // cmp rax, rcx
        e_.b(0x0F); e_.b(cc); e_.b(0xC0);    // setcc al
        e_.b(0x0F); e_.b(0xB6); e_.b(0xC0);  // movzx eax, al
    }

    void gen_call(const Call* c, int temp) {
        // len(array) / len(string variable)
        if (c->callee == "len" && c->args.size() == 1) {
            const Expr* arg = c->args[0].get();
            if (expr_is_arr(arg)) {
                gen_expr(arg, temp);
                e_.b(0x48); e_.b(0x8B); e_.b(0x00);        // mov rax, [rax]
                return;
            }
            if (auto* v = dynamic_cast<const VarRef*>(arg)) {
                // string variables keep {ptr, len} in two adjacent slots
                if (cur_) {
                    auto it = cur_->str_vars.find(v->name);
                    if (it != cur_->str_vars.end() && it->second) {
                        auto loc = cur_->locals.find(v->name);
                        if (loc != cur_->locals.end()) {
                            load_rax_at(slot_offset(loc->second + 1));
                            return;
                        }
                    }
                }
                auto gs = global_is_str_.find(v->name);
                if (gs != global_is_str_.end() && gs->second) {
                    auto g = globals_.find(v->name);
                    if (g != globals_.end()) {
                        e_.mov_imm64(11, g->second);
                        e_.b(0x49); e_.b(0x8B); e_.b(0x43); e_.b(0x08);  // mov rax,[r11+8]
                        return;
                    }
                }
                // unknown local: treat as an array parameter (len() has no meaning for ints)
                if (cur_ && cur_->locals.count(v->name)) {
                    gen_expr(arg, temp);
                    e_.b(0x48); e_.b(0x8B); e_.b(0x00);
                    return;
                }
            }
        }
        // push(array, value) -> append if capacity allows, return new length
        if (c->callee == "push" && c->args.size() == 2 && expr_is_arr(c->args[0].get())) {
            gen_expr(c->args[0].get(), temp);
            store_rax_at(slot_offset(temp));
            gen_expr(c->args[1].get(), temp + 1);
            store_rax_at(slot_offset(temp + 1));
            load_reg_at(11, slot_offset(temp));
            e_.b(0x49); e_.b(0x8B); e_.b(0x0B);                    // mov rcx, [r11]  len
            e_.b(0x49); e_.b(0x8B); e_.b(0x53); e_.b(0x08);        // mov rdx, [r11+8] cap
            const int l_full = new_label();
            const int l_done = new_label();
            e_.b(0x48); e_.b(0x39); e_.b(0xD1);                    // cmp rcx, rdx
            jump_to(e_.jcc(0x8D), l_full);                          // jge full
            load_rax_at(slot_offset(temp + 1));                     // value
            e_.b(0x49); e_.b(0x89); e_.b(0x44); e_.b(0xCB); e_.b(0x10); // mov [r11+rcx*8+16], rax
            e_.b(0x48); e_.b(0xFF); e_.b(0xC1);                    // inc rcx
            e_.b(0x49); e_.b(0x89); e_.b(0x0B);                    // mov [r11], rcx
            e_.b(0x48); e_.b(0x89); e_.b(0xC8);                    // mov rax, rcx
            jump_to(e_.jmp(), l_done);
            place(l_full);
            emit_out_of_range();
            place(l_done);
            return;
        }
        // to_int(s): digits (with an optional leading '-') -> integer
        if (c->callee == "to_int" && c->args.size() == 1) {
            gen_str_expr(c->args[0].get(), temp);            // rax = ptr, rdx = len
            e_.b(0x49); e_.b(0x89); e_.b(0xC0);              // mov r8, rax    (p)
            e_.b(0x49); e_.b(0x89); e_.b(0xD1);              // mov r9, rdx    (n)
            e_.b(0x48); e_.b(0x31); e_.b(0xC0);              // xor rax, rax   (acc)
            e_.b(0x45); e_.b(0x31); e_.b(0xD2);              // xor r10d, r10d (sign)

            const int l_chk = new_label();
            const int l_loop = new_label();
            const int l_finish = new_label();
            const int l_done = new_label();

            e_.b(0x4D); e_.b(0x85); e_.b(0xC9);              // test r9, r9
            jump_to(e_.jcc(0x84), l_done);                    // je done (empty)
            e_.b(0x41); e_.b(0x0F); e_.b(0xB6); e_.b(0x08);  // movzx ecx, byte [r8]
            e_.b(0x80); e_.b(0xF9); e_.b(0x2D);              // cmp cl, '-'
            jump_to(e_.jcc(0x85), l_chk);                     // jne check_loop
            e_.b(0x41); e_.b(0xBA); e_.b32(1);               // mov r10d, 1
            e_.b(0x49); e_.b(0xFF); e_.b(0xC0);              // inc r8
            e_.b(0x49); e_.b(0xFF); e_.b(0xC9);              // dec r9

            place(l_chk);
            place(l_loop);
            e_.b(0x4D); e_.b(0x85); e_.b(0xC9);              // test r9, r9
            jump_to(e_.jcc(0x84), l_finish);                  // je finish
            e_.b(0x41); e_.b(0x0F); e_.b(0xB6); e_.b(0x08);  // movzx ecx, byte [r8]
            e_.b(0x83); e_.b(0xE9); e_.b(0x30);              // sub ecx, '0'
            e_.b(0x83); e_.b(0xF9); e_.b(0x09);              // cmp ecx, 9
            jump_to(e_.jcc(0x87), l_finish);                  // ja finish (non-digit)
            e_.b(0x48); e_.b(0x6B); e_.b(0xC0); e_.b(0x0A);  // imul rax, rax, 10
            e_.b(0x48); e_.b(0x01); e_.b(0xC8);              // add rax, rcx
            e_.b(0x49); e_.b(0xFF); e_.b(0xC0);              // inc r8
            e_.b(0x49); e_.b(0xFF); e_.b(0xC9);              // dec r9
            jump_to(e_.jmp(), l_loop);

            place(l_finish);
            e_.b(0x45); e_.b(0x85); e_.b(0xD2);              // test r10d, r10d
            jump_to(e_.jcc(0x84), l_done);                    // je done
            e_.b(0x48); e_.b(0xF7); e_.b(0xD8);              // neg rax
            place(l_done);
            return;
        }

        // ord(s): first byte code, exits with 2 on an empty string (same as eval)
        if (c->callee == "ord" && c->args.size() == 1) {
            gen_str_expr(c->args[0].get(), temp);            // rax = ptr, rdx = len
            const int l_bad = new_label();
            const int l_ok = new_label();
            e_.b(0x48); e_.b(0x85); e_.b(0xD2);              // test rdx, rdx
            jump_to(e_.jcc(0x84), l_bad);                     // je empty
            e_.b(0x0F); e_.b(0xB6); e_.b(0x00);              // movzx eax, byte [rax]
            jump_to(e_.jmp(), l_ok);
            place(l_bad);
            emit_out_of_range();
            place(l_ok);
            return;
        }

        // chr(n): one byte on the heap, returns (ptr, 1)
        if (c->callee == "chr" && c->args.size() == 1) {
            gen_expr(c->args[0].get(), temp);                // rax = n
            e_.mov_imm64(11, heap_cursor_addr_);
            e_.b(0x49); e_.b(0x8B); e_.b(0x13);              // mov rdx, [r11]  (buf)
            e_.b(0x49); e_.b(0x83); e_.b(0x03); e_.b(0x08);  // add qword [r11], 8
            e_.b(0x88); e_.b(0x02);                          // mov [rdx], al
            e_.b(0x48); e_.b(0x89); e_.b(0xD0);              // mov rax, rdx    (ptr)
            e_.b(0x48); e_.b(0xC7); e_.b(0xC2); e_.b32(1);   // mov rdx, 1      (len)
            return;
        }

        // find(s, sub): naive O(n*m) scan, returns index or -1
        if (c->callee == "find" && c->args.size() == 2) {
            gen_str_expr(c->args[0].get(), temp);
            e_.b(0x49); e_.b(0x89); e_.b(0xC0);              // mov r8, rax   (s ptr)
            e_.b(0x49); e_.b(0x89); e_.b(0xD1);              // mov r9, rdx   (s len)
            gen_str_expr(c->args[1].get(), temp);
            e_.b(0x49); e_.b(0x89); e_.b(0xC2);              // mov r10, rax  (sub ptr)
            e_.b(0x49); e_.b(0x89); e_.b(0xD3);              // mov r11, rdx  (sub len)

            e_.b(0x31); e_.b(0xC9);                          // xor ecx, ecx   (i)

            const int l_outer = new_label();
            const int l_inner = new_label();
            const int l_next = new_label();
            const int l_found = new_label();
            const int l_none = new_label();
            const int l_done = new_label();

            place(l_outer);
            e_.b(0x4C); e_.b(0x89); e_.b(0xC8);              // mov rax, r9
            e_.b(0x4C); e_.b(0x29); e_.b(0xD8);              // sub rax, r11   (len - sublen)
            e_.b(0x48); e_.b(0x39); e_.b(0xC1);              // cmp rcx, rax
            jump_to(e_.jcc(0x8F), l_none);                    // jg none

            e_.b(0x31); e_.b(0xD2);                          // xor edx, edx   (j)
            place(l_inner);
            e_.b(0x4C); e_.b(0x39); e_.b(0xDA);              // cmp rdx, r11
            jump_to(e_.jcc(0x8D), l_found);                   // jge found

            e_.b(0x49); e_.b(0x8D); e_.b(0x04); e_.b(0x08);  // lea rax, [r8+rcx]  (REX.R must stay 0)
            e_.b(0x0F); e_.b(0xB6); e_.b(0x04); e_.b(0x10);  // movzx eax, byte [rax+rdx]
            e_.b(0x41); e_.b(0x0F); e_.b(0xB6); e_.b(0x1C); e_.b(0x12);  // movzx ebx,[r10+rdx]
            e_.b(0x38); e_.b(0xD8);                          // cmp al, bl
            jump_to(e_.jcc(0x85), l_next);                    // jne next
            e_.b(0x48); e_.b(0xFF); e_.b(0xC2);              // inc rdx
            jump_to(e_.jmp(), l_inner);

            place(l_next);
            e_.b(0x48); e_.b(0xFF); e_.b(0xC1);              // inc rcx
            jump_to(e_.jmp(), l_outer);

            place(l_found);
            e_.b(0x48); e_.b(0x89); e_.b(0xC8);              // mov rax, rcx
            jump_to(e_.jmp(), l_done);

            place(l_none);
            e_.b(0x48); e_.b(0xC7); e_.b(0xC0); e_.b32(0xFFFFFFFFu);  // mov rax, -1

            place(l_done);
            return;
        }

        // substr(s, start, count): pure arithmetic, clamping both ends
        if (c->callee == "substr" && c->args.size() == 3) {
            gen_str_expr(c->args[0].get(), temp);            // rax = ptr, rdx = len
            store_rax_at(slot_offset(temp));                 // ptr
            store_reg_at(2, slot_offset(temp + 1));          // len

            gen_expr(c->args[1].get(), temp + 2);            // rax = start
            e_.b(0x48); e_.b(0x89); e_.b(0xC1);              // mov rcx, rax
            e_.b(0x48); e_.b(0x83); e_.b(0xF9); e_.b(0x00);  // cmp rcx, 0
            e_.b(0x48); e_.b(0xC7); e_.b(0xC0); e_.b32(0);   // mov rax, 0
            e_.b(0x48); e_.b(0x0F); e_.b(0x4C); e_.b(0xC8);  // cmovl rcx, rax   (start >= 0)
            load_rax_at(slot_offset(temp + 1));              // rax = len
            e_.b(0x48); e_.b(0x39); e_.b(0xC1);              // cmp rcx, rax
            e_.b(0x48); e_.b(0x0F); e_.b(0x4F); e_.b(0xC8);  // cmovg rcx, rax   (start <= len)
            store_reg_at(1, slot_offset(temp + 2));          // start

            gen_expr(c->args[2].get(), temp + 3);            // rax = count
            e_.b(0x48); e_.b(0x89); e_.b(0xC2);              // mov rdx, rax
            e_.b(0x48); e_.b(0x83); e_.b(0xFA); e_.b(0x00);  // cmp rdx, 0
            e_.b(0x48); e_.b(0xC7); e_.b(0xC0); e_.b32(0);   // mov rax, 0
            e_.b(0x48); e_.b(0x0F); e_.b(0x4C); e_.b(0xD0);  // cmovl rdx, rax   (count >= 0)
            load_reg_at(1, slot_offset(temp + 2));           // rcx = start
            load_rax_at(slot_offset(temp + 1));              // rax = len
            e_.b(0x48); e_.b(0x29); e_.b(0xC8);              // sub rax, rcx     (len - start)
            e_.b(0x48); e_.b(0x39); e_.b(0xC2);              // cmp rdx, rax
            e_.b(0x48); e_.b(0x0F); e_.b(0x4F); e_.b(0xD0);  // cmovg rdx, rax   (count <= len-start)

            load_rax_at(slot_offset(temp));                  // rax = ptr
            e_.b(0x48); e_.b(0x01); e_.b(0xC8);              // add rax, rcx     (ptr + start)
            return;
        }

        // upper(s) / lower(s): copy into the heap, shifting ASCII case in place
        if ((c->callee == "upper" || c->callee == "lower") && c->args.size() == 1) {
            gen_str_expr(c->args[0].get(), temp);            // rax = src ptr, rdx = len
            e_.b(0x49); e_.b(0x89); e_.b(0xC0);              // mov r8, rax    (src)
            e_.b(0x49); e_.b(0x89); e_.b(0xD1);              // mov r9, rdx    (len)

            e_.mov_imm64(11, heap_cursor_addr_);
            e_.b(0x4D); e_.b(0x8B); e_.b(0x13);              // mov r10, [r11]  (dst)
            e_.b(0x4D); e_.b(0x01); e_.b(0xCA);              // add r10, r9
            e_.b(0x4D); e_.b(0x89); e_.b(0x13);              // mov [r11], r10
            e_.b(0x4D); e_.b(0x29); e_.b(0xCA);              // sub r10, r9     (dst back)

            e_.b(0x31); e_.b(0xC9);                          // xor ecx, ecx   (i)

            const size_t loop = e_.pos();
            e_.b(0x4C); e_.b(0x39); e_.b(0xC9);              // cmp rcx, r9
            const int l_done = new_label();
            jump_to(e_.jcc(0x8D), l_done);                    // jge done

            e_.b(0x41); e_.b(0x0F); e_.b(0xB6); e_.b(0x04); e_.b(0x08);  // movzx eax,[r8+rcx]
            if (c->callee == "upper") {
                e_.b(0x3C); e_.b(0x61);                      // cmp al, 'a'
                const int l_skip = new_label();
                jump_to(e_.jcc(0x82), l_skip);                // jb skip
                e_.b(0x3C); e_.b(0x7A);                      // cmp al, 'z'
                jump_to(e_.jcc(0x87), l_skip);                // ja skip
                e_.b(0x2C); e_.b(0x20);                      // sub al, 32
                place(l_skip);
            } else {
                e_.b(0x3C); e_.b(0x41);                      // cmp al, 'A'
                const int l_skip = new_label();
                jump_to(e_.jcc(0x82), l_skip);                // jb skip
                e_.b(0x3C); e_.b(0x5A);                      // cmp al, 'Z'
                jump_to(e_.jcc(0x87), l_skip);                // ja skip
                e_.b(0x04); e_.b(0x20);                      // add al, 32
                place(l_skip);
            }
            e_.b(0x41); e_.b(0x88); e_.b(0x04); e_.b(0x0A);  // mov [r10+rcx], al
            e_.b(0x48); e_.b(0xFF); e_.b(0xC1);              // inc rcx
            {
                // E9 rel32 is 5 bytes: base is pos + 5, not pos + 2
                int rel = static_cast<int>(loop) - static_cast<int>(e_.pos() + 5);
                e_.b(0xE9); e_.b32(static_cast<uint32_t>(rel));
            }
            place(l_done);

            e_.b(0x4C); e_.b(0x89); e_.b(0xD0);              // mov rax, r10   (ptr)
            e_.b(0x4C); e_.b(0x89); e_.b(0xCA);              // mov rdx, r9    (len)
            return;
        }

        // str(n) -> itoa into the heap, returns (rax = ptr, rdx = len)
        if (c->callee == "str" && c->args.size() == 1) {
            gen_expr(c->args[0].get(), temp);                 // rax = value
            e_.mov_imm64(11, heap_cursor_addr_);
            e_.b(0x49); e_.b(0x8B); e_.b(0x13);              // mov rdx, [r11]   base
            e_.b(0x49); e_.b(0x83); e_.b(0x03); e_.b(0x20);  // add qword [r11], 32
            e_.b(0x48); e_.b(0x89); e_.b(0xD6);              // mov rsi, rdx     (rsi = base)
            e_.b(0x48); e_.b(0x83); e_.b(0xC6); e_.b(0x20);  // add rsi, 32      (rsi = end)

            const int l_pos = new_label();
            e_.b(0x45); e_.b(0x31); e_.b(0xC0);              // xor r8d, r8d   (sign flag)
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);              // test rax, rax
            jump_to(e_.jcc(0x89), l_pos);                     // jns positive
            e_.b(0x41); e_.b(0xB8); e_.b32(1);               // mov r8d, 1
            e_.b(0x48); e_.b(0xF7); e_.b(0xD8);              // neg rax
            place(l_pos);

            e_.b(0x49); e_.b(0x89); e_.b(0xF1);              // mov r9, rsi    (write cursor)
            e_.b(0x31); e_.b(0xC9);                          // xor ecx, ecx   (digits)
            e_.b(0xBF); e_.b32(10);                          // mov edi, 10

            const size_t itoa_loop = e_.pos();
            e_.b(0x31); e_.b(0xD2);                          // xor edx, edx
            e_.b(0x48); e_.b(0xF7); e_.b(0xF7);              // div rdi
            e_.b(0x83); e_.b(0xC2); e_.b(0x30);              // add edx, '0'
            e_.b(0x49); e_.b(0xFF); e_.b(0xC9);              // dec r9
            e_.b(0x41); e_.b(0x88); e_.b(0x11);              // mov [r9], dl
            e_.b(0xFF); e_.b(0xC1);                          // inc ecx
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);              // test rax, rax
            {
                int rel = static_cast<int>(itoa_loop) - static_cast<int>(e_.pos() + 2);
                e_.b(0x75); e_.b(static_cast<uint8_t>(rel)); // jnz itoa_loop
            }

            const int l_no_sign = new_label();
            e_.b(0x45); e_.b(0x85); e_.b(0xC0);              // test r8d, r8d
            jump_to(e_.jcc(0x84), l_no_sign);                 // je nosign
            e_.b(0x49); e_.b(0xFF); e_.b(0xC9);              // dec r9
            e_.b(0x41); e_.b(0xC6); e_.b(0x01); e_.b(0x2D);  // mov byte [r9], '-'
            e_.b(0xFF); e_.b(0xC1);                          // inc ecx
            place(l_no_sign);

            e_.b(0x4C); e_.b(0x89); e_.b(0xC8);              // mov rax, r9   (ptr)
            e_.b(0x48); e_.b(0x89); e_.b(0xCA);              // mov rdx, rcx  (len)
            return;
        }

        // abs(x) -> cmp/neg/cmovl, no branches
        if (c->callee == "abs" && c->args.size() == 1) {
            gen_expr(c->args[0].get(), temp);
            e_.b(0x48); e_.b(0x89); e_.b(0xC1);              // mov rcx, rax
            e_.b(0x48); e_.b(0xF7); e_.b(0xD9);              // neg rcx
            e_.b(0x48); e_.b(0x83); e_.b(0xF8); e_.b(0x00);  // cmp rax, 0
            e_.b(0x48); e_.b(0x0F); e_.b(0x4C); e_.b(0xC1); // cmovl rax, rcx
            return;
        }

        // min / max / clamp compile to cmp + cmov, no branches
        if ((c->callee == "min" || c->callee == "max") && c->args.size() == 2) {
            gen_expr(c->args[0].get(), temp);
            store_rax_at(slot_offset(temp));
            gen_expr(c->args[1].get(), temp + 1);
            e_.b(0x48); e_.b(0x89); e_.b(0xC1);              // mov rcx, rax
            load_rax_at(slot_offset(temp));                  // rax = a
            e_.b(0x48); e_.b(0x39); e_.b(0xC8);              // cmp rax, rcx
            // min: if (a > b) a = b   (cmovg)   max: if (a < b) a = b (cmovl)
            e_.b(0x48); e_.b(0x0F);
            e_.b(static_cast<uint8_t>(c->callee == "min" ? 0x4F : 0x4C));
            e_.b(0xC1);
            return;
        }
        if (c->callee == "clamp" && c->args.size() == 3) {
            gen_expr(c->args[0].get(), temp);
            store_rax_at(slot_offset(temp));
            gen_expr(c->args[1].get(), temp + 1);
            e_.b(0x48); e_.b(0x89); e_.b(0xC1);              // rcx = lo
            load_rax_at(slot_offset(temp));                  // rax = x
            e_.b(0x48); e_.b(0x39); e_.b(0xC8);              // cmp rax, rcx
            e_.b(0x48); e_.b(0x0F); e_.b(0x4C); e_.b(0xC1); // cmovl rax, rcx  -> max(x, lo)
            store_rax_at(slot_offset(temp));
            gen_expr(c->args[2].get(), temp + 1);
            e_.b(0x48); e_.b(0x89); e_.b(0xC1);              // rcx = hi
            load_rax_at(slot_offset(temp));
            e_.b(0x48); e_.b(0x39); e_.b(0xC8);              // cmp rax, rcx
            e_.b(0x48); e_.b(0x0F); e_.b(0x4F); e_.b(0xC1); // cmovg rax, rcx  -> min(., hi)
            return;
        }

        // foreign function: go through the IAT cell
        auto ex = extern_iat_.find(c->callee);
        if (ex != extern_iat_.end()) {
            if (c->args.size() > 4) {
                throw Unsupported("foreign call '" + c->callee +
                                  "' passes more than 4 arguments");
            }
            for (size_t i = 0; i < c->args.size(); ++i) {
                gen_expr(c->args[i].get(), temp + static_cast<int>(i));
                store_rax_at(slot_offset(temp + static_cast<int>(i)));
            }
            static const uint8_t kArgEnc2[4] = {1, 2, 8, 9};
            for (size_t i = 0; i < c->args.size(); ++i) {
                load_reg_at(kArgEnc2[i], slot_offset(temp + static_cast<int>(i)));
            }
            e_.mov_imm64(11, ex->second);
            e_.b(0x49); e_.b(0x8B); e_.b(0x03);   // mov rax, [r11]
            e_.b(0xFF); e_.b(0xD0);               // call rax
            return;
        }

        auto it = fn_labels_.find(c->callee);
        if (it == fn_labels_.end()) {
            throw Unsupported("call to unknown function '" + c->callee +
                              "' in the native backend (foreign calls need an extern "
                              "declaration; 'breeze eval' supports the interpreter path)");
        }
        if (c->args.size() > 4) {
            throw Unsupported("call to '" + c->callee + "' passes " + std::to_string(c->args.size()) +
                              " arguments; the native backend supports at most 4");
        }
        // Evaluate every argument into its own temp slot first: evaluation can
        // clobber RCX/RDX/R8/R9.
        for (size_t i = 0; i < c->args.size(); ++i) {
            gen_expr(c->args[i].get(), temp + static_cast<int>(i));
            store_rax_at(slot_offset(temp + static_cast<int>(i)));
        }
        // Load them into the argument registers.
        static const uint8_t kArgEnc[4] = {1, 2, 8, 9};  // rcx, rdx, r8, r9
        for (size_t i = 0; i < c->args.size(); ++i) {
            load_reg_at(kArgEnc[i], slot_offset(temp + static_cast<int>(i)));
        }
        jump_to(e_.call(), it->second);
    }

    // ---- print: hand-rolled itoa + WriteFile (signed, CRLF) ----
    void emit_print_rax() {
        e_.b(0x9C);                          // pushfq
        e_.b(0x50); e_.b(0x51); e_.b(0x52); e_.b(0x57);
        e_.b(0x41); e_.b(0x50); e_.b(0x41); e_.b(0x51);
        e_.b(0x49); e_.b(0x89); e_.b(0xE5);  // mov r13, rsp
        e_.b(0x48); e_.b(0x83); e_.b(0xE4); e_.b(0xF0);  // and rsp, -16
        e_.b(0x48); e_.b(0x83); e_.b(0xEC); e_.b(0x50);  // sub rsp, 80

        const int l_positive = new_label();
        e_.b(0x45); e_.b(0x31); e_.b(0xF6);  // xor r14d, r14d
        e_.b(0x48); e_.b(0x85); e_.b(0xC0);  // test rax, rax
        jump_to(e_.jcc(0x89), l_positive);    // jns
        e_.b(0x41); e_.b(0xBE); e_.b32(1);   // mov r14d, 1
        e_.b(0x48); e_.b(0xF7); e_.b(0xD8);  // neg rax
        place(l_positive);

        e_.b(0xBF); e_.b32(10);              // mov edi, 10
        e_.b(0x31); e_.b(0xC9);              // xor ecx, ecx
        e_.b(0x48); e_.b(0x89); e_.b(0xE6);  // mov rsi, rsp
        e_.b(0x48); e_.b(0x83); e_.b(0xC6); e_.b(0x3C);  // add rsi, 60

        int loop = static_cast<int>(e_.pos());
        e_.b(0x31); e_.b(0xD2);              // xor edx, edx
        e_.b(0x48); e_.b(0xF7); e_.b(0xF7);  // div rdi
        e_.b(0x83); e_.b(0xC2); e_.b(0x30);  // add edx, '0'
        e_.b(0x52);                          // push rdx
        e_.b(0xFF); e_.b(0xC1);              // inc ecx
        e_.b(0x48); e_.b(0x85); e_.b(0xC0);  // test rax, rax
        {
            int rel = loop - static_cast<int>(e_.pos() + 2);
            e_.b(0x75); e_.b(static_cast<uint8_t>(rel));
        }

        int pop_loop = static_cast<int>(e_.pos());
        e_.b(0x5A);                          // pop rdx
        e_.b(0x88); e_.b(0x16);              // mov [rsi], dl
        e_.b(0x48); e_.b(0xFF); e_.b(0xC6);  // inc rsi
        e_.b(0xFF); e_.b(0xC9);              // dec ecx
        {
            int rel = pop_loop - static_cast<int>(e_.pos() + 2);
            e_.b(0x75); e_.b(static_cast<uint8_t>(rel));
        }

        e_.b(0xC6); e_.b(0x06); e_.b(0x0D);              // mov byte [rsi], CR
        e_.b(0xC6); e_.b(0x46); e_.b(0x01); e_.b(0x0A);  // mov byte [rsi+1], LF
        e_.b(0x48); e_.b(0x83); e_.b(0xC6); e_.b(0x02);  // add rsi, 2

        e_.b(0x48); e_.b(0x89); e_.b(0xE2);              // mov rdx, rsp
        e_.b(0x48); e_.b(0x83); e_.b(0xC2); e_.b(0x3C);  // add rdx, 60
        const int l_no_sign = new_label();
        e_.b(0x45); e_.b(0x85); e_.b(0xF6);              // test r14d, r14d
        jump_to(e_.jcc(0x84), l_no_sign);                 // je
        e_.b(0x48); e_.b(0xFF); e_.b(0xCA);              // dec rdx
        e_.b(0xC6); e_.b(0x02); e_.b(0x2D);              // mov byte [rdx], '-'
        place(l_no_sign);

        e_.b(0x49); e_.b(0x89); e_.b(0xF0);              // mov r8, rsi
        e_.b(0x49); e_.b(0x29); e_.b(0xD0);              // sub r8, rdx
        e_.b(0x48); e_.b(0xA1); e_.b64(stdout_slot_);    // mov rax, [stdout_slot]
        e_.b(0x48); e_.b(0x89); e_.b(0xC1);              // mov rcx, rax
        e_.b(0x4C); e_.b(0x8D); e_.b(0x4C); e_.b(0x24); e_.b(0x28);  // lea r9, [rsp+40]
        e_.b(0x48); e_.b(0xC7); e_.b(0x44); e_.b(0x24); e_.b(0x20); e_.b32(0);
        e_.b(0x48); e_.b(0xA1); e_.b64(writefile_slot_); // mov rax, [writefile_slot]
        e_.b(0xFF); e_.b(0xD0);                          // call rax

        e_.b(0x4C); e_.b(0x89); e_.b(0xEC);              // mov rsp, r13
        e_.b(0x41); e_.b(0x59); e_.b(0x41); e_.b(0x58);  // pop r9, r8
        e_.b(0x5F); e_.b(0x5A); e_.b(0x59); e_.b(0x58);  // pop rdi, rdx, rcx, rax
        e_.b(0x9D);                                      // popfq
    }

    bool expr_is_arr(const Expr* e) {
        if (dynamic_cast<const ArrayLit*>(e)) return true;
        if (auto* v = dynamic_cast<const VarRef*>(e)) {
            if (cur_) {
                auto it = cur_->arr_vars.find(v->name);
                if (it != cur_->arr_vars.end()) return it->second;
            }
            auto g = global_is_arr_.find(v->name);
            if (g != global_is_arr_.end()) return g->second;
            return false;
        }
        return false;
    }

    bool expr_is_str(const Expr* e) {
        if (dynamic_cast<const StrLit*>(e)) return true;
        if (auto* v = dynamic_cast<const VarRef*>(e)) {
            if (cur_) {
                auto it = cur_->str_vars.find(v->name);
                if (it != cur_->str_vars.end()) return it->second;
            }
            auto g = global_is_str_.find(v->name);
            if (g != global_is_str_.end()) return g->second;
            return false;
        }
        if (auto* b = dynamic_cast<const Binary*>(e)) {
            if (b->op == BinOp::Add) return expr_is_str(b->lhs.get()) || expr_is_str(b->rhs.get());
            return false;
        }
        if (auto* c = dynamic_cast<const Call*>(e)) {
            if (c->callee == "substr") return c->args.size() == 3;
            if (c->args.size() != 1) return false;
            return c->callee == "str" || c->callee == "upper" || c->callee == "lower" ||
                   c->callee == "chr";
        }
        return false;
    }

    // result: rax = pointer, rdx = length
    void gen_str_expr(const Expr* e, int temp) {
        if (auto* s = dynamic_cast<const StrLit*>(e)) {
            e_.mov_imm64(0, alloc_string(s->value));
            e_.b(0x48); e_.b(0xBA); e_.b64(static_cast<uint64_t>(s->value.size()));
            return;
        }
        if (auto* v = dynamic_cast<const VarRef*>(e)) {
            auto it = cur_->locals.find(v->name);
            if (it != cur_->locals.end()) {
                load_rax_at(slot_offset(it->second));
                load_reg_at(2, slot_offset(it->second + 1));
                return;
            }
            auto g = globals_.find(v->name);
            if (g == globals_.end()) throw Unsupported("unknown string variable '" + v->name + "'");
            e_.mov_imm64(11, g->second);
            e_.b(0x49); e_.b(0x8B); e_.b(0x03);              // mov rax, [r11]
            e_.b(0x49); e_.b(0x8B); e_.b(0x53); e_.b(0x08);  // mov rdx, [r11+8]
            return;
        }
        if (auto* b = dynamic_cast<const Binary*>(e)) {
            if (b->op == BinOp::Add) { gen_concat(b, temp); return; }
        }
        if (auto* c = dynamic_cast<const Call*>(e)) {
            if (c->callee == "substr" && c->args.size() == 3) { gen_call(c, temp); return; }
            if (c->args.size() == 1 &&
                (c->callee == "str" || c->callee == "upper" || c->callee == "lower" ||
                 c->callee == "chr")) {
                gen_call(c, temp);
                return;
            }
        }
        throw Unsupported("unsupported string expression in the native backend");
    }

    // Array layout on the bump heap: [len:8][elem0:8][elem1:8]...
    // Array layout on the bump heap: [len:8][cap:8][elem0:8][elem1:8]...
    void gen_array_lit(const ArrayLit* al, int temp) {
        const uint64_t n = static_cast<uint64_t>(al->elements.size());
        const uint64_t cap = n < 8 ? 8 : n;
        const uint64_t bytes = 16 + cap * 8;
        e_.mov_imm64(11, heap_cursor_addr_);
        e_.b(0x49); e_.b(0x8B); e_.b(0x03);            // mov rax, [r11]  (ptr)
        store_rax_at(slot_offset(temp));               // keep ptr
        e_.mov_imm64(10, bytes);
        e_.b(0x4C); e_.b(0x01); e_.b(0xD0);            // add rax, r10
        e_.b(0x49); e_.b(0x89); e_.b(0x03);            // mov [r11], rax  (bump)
        load_rax_at(slot_offset(temp));
        e_.b(0x48); e_.b(0xC7); e_.b(0x00); e_.b32(static_cast<uint32_t>(n));      // [ptr] = len
        e_.b(0x48); e_.b(0xC7); e_.b(0x40); e_.b(0x08); e_.b32(static_cast<uint32_t>(cap));  // [ptr+8] = cap
        for (size_t i = 0; i < al->elements.size(); ++i) {
            gen_expr(al->elements[i].get(), temp + 1);
            load_reg_at(11, slot_offset(temp));
            e_.b(0x49); e_.b(0x89); e_.b(0x83);
            e_.b32(static_cast<uint32_t>(16 + i * 8));  // mov [r11+disp], rax
        }
        load_rax_at(slot_offset(temp));
    }

    void gen_index_read(const Index* ix, int temp) {
        gen_expr(ix->base.get(), temp);
        store_rax_at(slot_offset(temp));               // ptr
        gen_expr(ix->index.get(), temp + 1);
        e_.b(0x48); e_.b(0x89); e_.b(0xC1);            // mov rcx, rax  (index)
        load_reg_at(11, slot_offset(temp));            // r11 = ptr
        // bounds check: 0 <= rcx < [r11]
        const int l_bad = new_label();
        e_.b(0x48); e_.b(0x83); e_.b(0xF9); e_.b(0x00);          // cmp rcx, 0
        jump_to(e_.jcc(0x8C), l_bad);                             // jl bad
        e_.b(0x49); e_.b(0x3B); e_.b(0x0B);                      // cmp rcx, [r11]  (REX.B!)
        jump_to(e_.jcc(0x8D), l_bad);                             // jge bad
        e_.b(0x49); e_.b(0x8B); e_.b(0x44); e_.b(0xCB); e_.b(0x10); // mov rax,[r11+rcx*8+16]
        const int l_ok = new_label();
        jump_to(e_.jmp(), l_ok);
        place(l_bad);
        emit_out_of_range();
        place(l_ok);
    }

    void gen_index_assign(const IndexAssign* ia, int temp) {
        gen_expr(ia->base.get(), temp);
        store_rax_at(slot_offset(temp));               // ptr
        gen_expr(ia->index.get(), temp + 1);
        store_rax_at(slot_offset(temp + 1));           // index (reloaded after the RHS runs)
        load_reg_at(11, slot_offset(temp));
        load_reg_at(1, slot_offset(temp + 1));         // rcx = index
        const int l_bad = new_label();
        e_.b(0x48); e_.b(0x83); e_.b(0xF9); e_.b(0x00);          // cmp rcx, 0
        jump_to(e_.jcc(0x8C), l_bad);                             // jl bad
        e_.b(0x49); e_.b(0x3B); e_.b(0x0B);                      // cmp rcx, [r11]
        jump_to(e_.jcc(0x8D), l_bad);                             // jge bad
        gen_expr(ia->value.get(), temp + 2);           // rax = value (clobbers rcx/r11)
        store_rax_at(slot_offset(temp + 2));
        load_reg_at(11, slot_offset(temp));            // r11 = ptr again
        load_reg_at(1, slot_offset(temp + 1));         // rcx = index again
        load_rax_at(slot_offset(temp + 2));            // rax = value
        e_.b(0x49); e_.b(0x89); e_.b(0x44); e_.b(0xCB); e_.b(0x10);  // mov [r11+rcx*8+16], rax
        const int l_ok = new_label();
        jump_to(e_.jmp(), l_ok);
        place(l_bad);
        emit_out_of_range();
        place(l_ok);
    }

    // Array index out of range: exit with code 2, matching `breeze eval`.
    void emit_out_of_range() {
        if (!exit_slot_) {
            e_.b(0x31); e_.b(0xC0);                        // xor eax, eax
            return;
        }
        e_.b(0x48); e_.b(0xC7); e_.b(0xC1); e_.b32(2);     // mov rcx, 2
        e_.b(0x48); e_.b(0xA1); e_.b64(exit_slot_);        // mov rax, [exit_slot]
        e_.b(0xFF); e_.b(0xD0);                            // call rax
    }

    void gen_concat(const Binary* b, int temp) {
        gen_str_expr(b->lhs.get(), temp);
        store_rax_at(slot_offset(temp));        // ptrA
        store_reg_at(2, slot_offset(temp + 1)); // lenA
        gen_str_expr(b->rhs.get(), temp + 2);
        store_rax_at(slot_offset(temp + 2));    // ptrB
        store_reg_at(2, slot_offset(temp + 3)); // lenB

        load_rax_at(slot_offset(temp + 1));                       // rax = lenA
        e_.b(0x48); e_.b(0x03); e_.b(0x85); e_.b32(slot_offset(temp + 3));  // add rax, lenB
        store_rax_at(slot_offset(temp + 4));                      // total

        e_.mov_imm64(11, heap_cursor_addr_);
        e_.b(0x49); e_.b(0x8B); e_.b(0x03);        // mov rax, [r11]   dst
        e_.b(0x49); e_.b(0x89); e_.b(0xC2);        // mov r10, rax

        load_rax_at(slot_offset(temp));
        e_.b(0x48); e_.b(0x89); e_.b(0xC6);        // mov rsi, rax
        load_reg_at(1, slot_offset(temp + 1));     // rcx = lenA
        e_.b(0x4C); e_.b(0x89); e_.b(0xD7);        // mov rdi, r10
        e_.b(0xFC);                                 // cld
        e_.b(0xF3); e_.b(0xA4);                    // rep movsb

        load_rax_at(slot_offset(temp + 2));
        e_.b(0x48); e_.b(0x89); e_.b(0xC6);        // mov rsi, rax
        load_reg_at(1, slot_offset(temp + 3));     // rcx = lenB
        e_.b(0xF3); e_.b(0xA4);                    // rep movsb

        e_.mov_imm64(11, heap_cursor_addr_);
        e_.b(0x49); e_.b(0x89); e_.b(0x3B);        // mov [r11], rdi

        e_.b(0x4C); e_.b(0x89); e_.b(0xD0);        // mov rax, r10   (ptr)
        load_reg_at(2, slot_offset(temp + 4));     // rdx = total
    }

    // rdx = pointer, r8 = length, straight from frame slots; adds CRLF.
    void emit_print_slots(int temp) {
        e_.b(0x9C);
        e_.b(0x50); e_.b(0x51); e_.b(0x52); e_.b(0x57);
        e_.b(0x41); e_.b(0x50); e_.b(0x41); e_.b(0x51);
        e_.b(0x49); e_.b(0x89); e_.b(0xE5);              // mov r13, rsp
        e_.b(0x48); e_.b(0x83); e_.b(0xE4); e_.b(0xF0);  // and rsp, -16
        e_.b(0x48); e_.b(0x83); e_.b(0xEC); e_.b(0x50);  // sub rsp, 80

        auto write_slots = [&](int ptr_off, int len_off) {
            e_.b(0x48); e_.b(0x8B); e_.b(0x95); e_.b32(ptr_off);   // mov rdx, [rbp+ptr]
            e_.b(0x4C); e_.b(0x8B); e_.b(0x85); e_.b32(len_off);   // mov r8, [rbp+len]
            e_.b(0x48); e_.b(0xA1); e_.b64(stdout_slot_);          // mov rax, [stdout_slot]
            e_.b(0x48); e_.b(0x89); e_.b(0xC1);                    // mov rcx, rax
            e_.b(0x4C); e_.b(0x8D); e_.b(0x4C); e_.b(0x24); e_.b(0x28);
            e_.b(0x48); e_.b(0xC7); e_.b(0x44); e_.b(0x24); e_.b(0x20); e_.b32(0);
            e_.b(0x48); e_.b(0xA1); e_.b64(writefile_slot_);
            e_.b(0xFF); e_.b(0xD0);                                // call rax
        };

        write_slots(slot_offset(temp), slot_offset(temp + 1));
        // CRLF
        e_.b(0x48); e_.b(0xBA); e_.b64(newline_addr_);             // mov rdx, "\r\n"
        e_.b(0x49); e_.b(0xB8); e_.b64(2);                         // mov r8, 2
        e_.b(0x48); e_.b(0xA1); e_.b64(stdout_slot_);
        e_.b(0x48); e_.b(0x89); e_.b(0xC1);
        e_.b(0x4C); e_.b(0x8D); e_.b(0x4C); e_.b(0x24); e_.b(0x28);
        e_.b(0x48); e_.b(0xC7); e_.b(0x44); e_.b(0x24); e_.b(0x20); e_.b32(0);
        e_.b(0x48); e_.b(0xA1); e_.b64(writefile_slot_);
        e_.b(0xFF); e_.b(0xD0);

        e_.b(0x4C); e_.b(0x89); e_.b(0xEC);              // mov rsp, r13
        e_.b(0x41); e_.b(0x59); e_.b(0x41); e_.b(0x58);
        e_.b(0x5F); e_.b(0x5A); e_.b(0x59); e_.b(0x58);
        e_.b(0x9D);                                      // popfq
    }

    // Write a known-length string, then CRLF (matching `breeze eval`).
    void emit_print_str(uint64_t addr, uint64_t len) {
        auto write = [&](uint64_t ptr, uint64_t n) {
            e_.b(0x48); e_.b(0xA1); e_.b64(stdout_slot_);    // mov rax, [stdout_slot]
            e_.b(0x48); e_.b(0x89); e_.b(0xC1);              // mov rcx, rax
            e_.b(0x48); e_.b(0xBA); e_.b64(ptr);             // mov rdx, ptr
            e_.b(0x49); e_.b(0xB8); e_.b64(n);               // mov r8, len
            e_.b(0x4C); e_.b(0x8D); e_.b(0x4C); e_.b(0x24); e_.b(0x28);  // lea r9,[rsp+40]
            e_.b(0x48); e_.b(0xC7); e_.b(0x44); e_.b(0x24); e_.b(0x20); e_.b32(0);
            e_.b(0x48); e_.b(0xA1); e_.b64(writefile_slot_); // mov rax, [writefile_slot]
            e_.b(0xFF); e_.b(0xD0);                          // call rax
        };
        e_.b(0x9C);                                      // pushfq
        e_.b(0x50); e_.b(0x51); e_.b(0x52); e_.b(0x57);
        e_.b(0x41); e_.b(0x50); e_.b(0x41); e_.b(0x51);
        e_.b(0x49); e_.b(0x89); e_.b(0xE5);              // mov r13, rsp
        e_.b(0x48); e_.b(0x83); e_.b(0xE4); e_.b(0xF0);  // and rsp, -16
        e_.b(0x48); e_.b(0x83); e_.b(0xEC); e_.b(0x50);  // sub rsp, 80
        write(addr, len);
        write(newline_addr_, 2);
        e_.b(0x4C); e_.b(0x89); e_.b(0xEC);              // mov rsp, r13
        e_.b(0x41); e_.b(0x59); e_.b(0x41); e_.b(0x58);
        e_.b(0x5F); e_.b(0x5A); e_.b(0x59); e_.b(0x58);
        e_.b(0x9D);                                      // popfq
    }

    // ---- statements ----
    void gen_stmt(const Stmt* s) {
        if (auto* let = dynamic_cast<const LetStmt*>(s)) {
            if (expr_is_arr(let->init.get())) {
                gen_expr(let->init.get(), kTempBase);
                if (cur_->global_context) {
                    const uint64_t cell = alloc_global();
                    e_.mov_imm64(11, cell);
                    e_.b(0x49); e_.b(0x89); e_.b(0x03);
                    globals_[let->name] = cell;
                    global_is_arr_[let->name] = true;
                } else {
                    const int slot = declare_local(let->name);
                    cur_->arr_vars[let->name] = true;
                    store_rax_at(slot_offset(slot));
                }
                return;
            }
            if (expr_is_str(let->init.get())) {
                gen_str_expr(let->init.get(), kTempBase);
                if (cur_->global_context) {
                    const uint64_t ptr_cell = alloc_global();
                    const uint64_t len_cell = alloc_global();
                    e_.mov_imm64(11, ptr_cell);
                    e_.b(0x49); e_.b(0x89); e_.b(0x03);      // mov [r11], rax
                    e_.mov_imm64(11, len_cell);
                    e_.b(0x49); e_.b(0x89); e_.b(0x13);      // mov [r11], rdx
                    globals_[let->name] = ptr_cell;
                    global_is_str_[let->name] = true;
                } else {
                    const int slot = declare_local(let->name);
                    declare_local(let->name + "#len");
                    cur_->str_vars[let->name] = true;
                    store_rax_at(slot_offset(slot));
                    store_reg_at(2, slot_offset(slot + 1));
                }
                return;
            }
            gen_expr(let->init.get(), kTempBase);
            if (cur_->global_context) {
                uint64_t addr = alloc_global();
                globals_[let->name] = addr;
                e_.mov_imm64(11, addr);
                e_.b(0x49); e_.b(0x89); e_.b(0x03);      // mov [r11], rax
            } else {
                int slot = declare_local(let->name);
                store_rax_at(slot_offset(slot));
            }
            return;
        }
        if (auto* p = dynamic_cast<const PrintStmt*>(s)) {
            if (expr_is_str(p->value.get())) {
                gen_str_expr(p->value.get(), kTempBase);
                store_rax_at(slot_offset(kTempBase));        // ptr
                store_reg_at(2, slot_offset(kTempBase + 1)); // len
                emit_print_slots(kTempBase);
                return;
            }
            gen_expr(p->value.get(), kTempBase);
            emit_print_rax();
            return;
        }
        if (auto* es = dynamic_cast<const ExprStmt*>(s)) {
            gen_expr(es->expr.get(), kTempBase);
            return;
        }
        if (auto* i = dynamic_cast<const IfStmt*>(s)) {
            const int l_else = new_label();
            const int l_end = new_label();
            gen_expr(i->cond.get(), kTempBase);
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);          // test rax, rax
            jump_to(e_.jcc(0x84), l_else);                // je else
            for (const auto& st : i->then_body) gen_stmt(st.get());
            jump_to(e_.jmp(), l_end);
            place(l_else);
            for (const auto& st : i->else_body) gen_stmt(st.get());
            place(l_end);
            return;
        }
        if (auto* w = dynamic_cast<const WhileStmt*>(s)) {
            const int l_loop = new_label();
            const int l_end = new_label();
            place(l_loop);
            gen_expr(w->cond.get(), kTempBase);
            e_.b(0x48); e_.b(0x85); e_.b(0xC0);          // test rax, rax
            jump_to(e_.jcc(0x84), l_end);                 // je end
            cur_->loops.push_back({l_loop, l_end});
            for (const auto& st : w->body) gen_stmt(st.get());
            cur_->loops.pop_back();
            jump_to(e_.jmp(), l_loop);
            place(l_end);
            return;
        }
        if (dynamic_cast<const BreakStmt*>(s)) {
            if (cur_->loops.empty()) throw Unsupported("'break' outside of a loop");
            jump_to(e_.jmp(), cur_->loops.back().second);
            return;
        }
        if (dynamic_cast<const ContinueStmt*>(s)) {
            if (cur_->loops.empty()) throw Unsupported("'continue' outside of a loop");
            jump_to(e_.jmp(), cur_->loops.back().first);
            return;
        }
        if (auto* r = dynamic_cast<const ReturnStmt*>(s)) {
            if (r->value) gen_expr(r->value.get(), kTempBase);
            else { e_.b(0x31); e_.b(0xC0); }              // xor eax, eax
            jump_to(e_.jmp(), cur_->epilogue);
            return;
        }
        throw Unsupported("unsupported statement in the native backend (strings/arrays/break/"
                          "continue come next; 'breeze eval' supports them today)");
    }
};

}  // namespace

bool cmd_jit(const std::string& path) {
    Program program;
    if (!load_program_file(path, program)) return false;

    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    FARPROC p_writefile = k32 ? GetProcAddress(k32, "WriteFile") : nullptr;
    HANDLE h_stdout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!p_writefile || !h_stdout || h_stdout == INVALID_HANDLE_VALUE) {
        std::cerr << "breeze: cannot resolve WriteFile / stdout handle\n";
        return false;
    }

    constexpr size_t kBlock = 1 << 20;
    uint8_t* mem = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, kBlock, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!mem) {
        std::cerr << "breeze: VirtualAlloc failed\n";
        return false;
    }

    const uint64_t base = reinterpret_cast<uint64_t>(mem);
    const uint64_t data_base = base + (kBlock / 2);

    // Two 8-byte cells: console handle and WriteFile entry point.
    uint64_t* stdout_cell = reinterpret_cast<uint64_t*>(data_base);
    uint64_t* writefile_cell = reinterpret_cast<uint64_t*>(data_base + 8);
    uint64_t* exit_cell = reinterpret_cast<uint64_t*>(data_base + 16);
    *stdout_cell = reinterpret_cast<uint64_t>(h_stdout);
    *writefile_cell = reinterpret_cast<uint64_t>(p_writefile);
    *exit_cell = reinterpret_cast<uint64_t>(GetProcAddress(k32, "ExitProcess"));

    // Resolve every extern declared by the program and park its address in a
    // cell right after the runtime cells. The generated code reads the cell.
    std::unordered_map<std::string, uint64_t> extern_cells;
    uint64_t cell_cursor = data_base + 24;
    for (const auto& ex : program.externs) {
        HMODULE h = LoadLibraryA(ex->lib.c_str());
        FARPROC sym = h ? GetProcAddress(h, ex->name.c_str()) : nullptr;
        if (!sym) {
            std::cerr << "breeze: jit: cannot resolve '" << ex->name << "' in '" << ex->lib
                      << "'\n";
            VirtualFree(mem, 0, MEM_RELEASE);
            return false;
        }
        *reinterpret_cast<uint64_t*>(cell_cursor) = reinterpret_cast<uint64_t>(sym);
        extern_cells[ex->name] = cell_cursor;
        cell_cursor += 8;
    }
    const uint64_t data_start = cell_cursor - data_base;   // bytes reserved before program data

    CodeGen gen(data_base + (cell_cursor - (data_base + 24)), data_base, data_base + 8, false, 0,
                data_base + 16, extern_cells);
    CodeBlob blob;
    try {
        blob = gen.compile(program);
    } catch (const Unsupported& e) {
        std::cerr << "breeze: jit: " << e.what() << "\n";
        std::cerr << "        (semantics are defined by 'breeze eval'; this is the native backend's "
                     "current coverage)\n";
        VirtualFree(mem, 0, MEM_RELEASE);
        return false;
    } catch (const std::exception& e) {
        std::cerr << "breeze: jit: " << e.what() << "\n";
        VirtualFree(mem, 0, MEM_RELEASE);
        return false;
    }

    std::copy(blob.code.begin(), blob.code.end(), mem);
    if (!blob.data.empty()) {
        std::copy(blob.data.begin(), blob.data.end(), mem + (kBlock / 2) + data_start);
    }

    // JIT_DUMP=1 dumps the generated machine code for objdump inspection.
    if (GetEnvironmentVariableA("JIT_DUMP", NULL, 0) != 0) {
        std::ofstream df(path + ".x64.bin", std::ios::binary);
        df.write(reinterpret_cast<const char*>(blob.code.data()),
                 static_cast<std::streamsize>(blob.code.size()));
    }

    const size_t code_bytes = ((blob.code.size() + 0xFFF) & ~static_cast<size_t>(0xFFF));
    DWORD old = 0;
    VirtualProtect(mem, code_bytes, PAGE_EXECUTE_READ, &old);

    using Entry = uint64_t (*)();
    auto entry = reinterpret_cast<Entry>(mem);

    std::cout << "Igniting Breeze x64 backend...\n";
    std::cout.flush();
    uint64_t result = entry();
    std::cout << "Breeze native result (RAX): " << result << "\n";

    VirtualFree(mem, 0, MEM_RELEASE);
    return true;
}

bool cmd_build(const std::string& path) {
    Program program;
    if (!load_program_file(path, program)) return false;

    // Runtime imports first, then one group per user-declared library.
    std::vector<PeImportLib> libs;
    libs.push_back({"kernel32.dll", {"GetStdHandle", "WriteFile", "ExitProcess"}});
    {
        std::unordered_map<std::string, size_t> index_of;
        for (const auto& ex : program.externs) {
            auto it = index_of.find(ex->lib);
            if (it == index_of.end()) {
                index_of[ex->lib] = libs.size();
                libs.push_back({ex->lib, {}});
                it = index_of.find(ex->lib);
            }
            libs[it->second].functions.push_back(ex->name);
        }
    }
    const PeImportPlan plan = plan_pe_imports(libs);

    const uint64_t stdout_slot = kPeImageBase + kPeRdataRva;   // .rdata + 0x000
    const uint64_t getstd_slot = plan.iat_va.at("GetStdHandle");
    const uint64_t writefile_slot = plan.iat_va.at("WriteFile");
    const uint64_t exit_slot = plan.iat_va.at("ExitProcess");

    CodeGen gen(kPeImageBase + kPeRdataRva, stdout_slot, writefile_slot, true, getstd_slot,
                exit_slot, plan.iat_va);
    CodeBlob blob;
    try {
        blob = gen.compile(program);
    } catch (const Unsupported& e) {
        std::cerr << "breeze: build: " << e.what() << "\n";
        std::cerr << "        (try 'breeze eval' or 'breeze jit' for the current coverage)\n";
        return false;
    } catch (const std::exception& e) {
        std::cerr << "breeze: build: " << e.what() << "\n";
        return false;
    }

    PeImage img;
    if (!build_pe_image(blob.code, blob.data, plan, img)) {
        std::cerr << "breeze: build: code too large for a single .text page\n";
        return false;
    }

    const std::string out = path.substr(0, path.rfind('.')) + ".exe";
    std::ofstream f(out, std::ios::binary);
    if (!f) {
        std::cerr << "breeze: build: cannot write '" << out << "'\n";
        return false;
    }
    f.write(reinterpret_cast<const char*>(img.bytes.data()),
            static_cast<std::streamsize>(img.bytes.size()));
    f.close();

    std::cout << "Built native executable: " << out << "\n";
    std::cout << "  code " << blob.code.size() << " bytes, data " << blob.data.size()
              << " bytes, image " << img.bytes.size() << " bytes, "
              << "entry RVA 0x" << std::hex << img.text_rva << std::dec << "\n";
    return true;
}
