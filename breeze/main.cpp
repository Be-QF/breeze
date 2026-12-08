#include "breeze.h"
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <windows.h>
#include <unordered_map>
#include <vector>

static std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open file: " + path);
    std::ostringstream ss; ss << f.rdbuf(); return ss.str();
}

static void cmd_run(const std::string& path) {
    auto r = assemble(read_file(path));
    std::cout << "Assemble: " << path << " -> code " << r.code.size()
              << " bytes, data " << r.data.size() << " bytes, "
              << r.symbols.size() << " labels\n";
    VM vm; vm.load(r.code, r.data); vm.run();
    std::cout << "\nExecution finished: PC=0x" << std::hex << std::setw(4) << std::setfill('0')
              << vm.pc << std::dec << ", steps=" << vm.steps << "\n";
    for (int i = 0; i < 8; i++)
        std::cout << "  R" << i << " = " << vm.regs[i] << " (0x"
                  << std::hex << std::setw(4) << std::setfill('0')
                  << vm.regs[i] << std::dec << ")\n";
}

static void cmd_asm(const std::string& path) {
    auto r = assemble(read_file(path));
    std::string out = path.substr(0, path.rfind('.')) + ".bin";
    std::ofstream f(out, std::ios::binary);
    f.write((const char*)r.code.data(), r.code.size());
    f.write((const char*)r.data.data(), r.data.size());
    std::cout << "Generated: " << out << " (code " << r.code.size()
              << " + data " << r.data.size() << " = "
              << r.code.size() + r.data.size() << " bytes)\n";
}

static void cmd_dis(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open file: " + path);
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(f)),
                              std::istreambuf_iterator<char>());
    std::cout << disassemble(code);
}

static void cmd_compile(const std::string& path) {
    auto r = assemble(read_file(path));
    std::string out_path = path.substr(0, path.rfind('.')) + "_native.cpp";
    std::ofstream out(out_path);

    out << "#include <iostream>\n#include <fstream>\n#include <string>\n#include <cstdint>\n\n";
    out << "uint16_t R[8] = {0};\n";
    out << "uint8_t mem[65536] = {0};\n";
    out << "uint16_t sp = 0xFFFF;\n";
    out << "bool zf = false, cf = false;\n";
    out << "void push16(uint16_t v) { sp -= 2; mem[sp] = v & 0xFF; mem[sp + 1] = (v >> 8) & 0xFF; }\n";
    out << "uint16_t pop16() { uint16_t v = mem[sp] | (mem[sp + 1] << 8); sp += 2; return v; }\n\n";
    out << "int main() {\n";
    out << "    uint32_t steps = 0;\n";

    for (size_t i = 0; i < r.data.size(); i++) {
        out << "    mem[" << (r.code.size() + i) << "] = " << (int)r.data[i] << ";\n";
    }

    out << "    uint16_t pc = 0;\n";
    out << "    while (true) {\n";
    out << "        if (++steps > 100000) { std::cout << \"Max steps reached\\n\"; break; }\n";
    out << "        switch (pc) {\n";

    size_t i = 0;
    while (i < r.code.size()) {
        out << "            case " << i << ": // ";
        uint8_t op = r.code[i];

        if (op == 0x00) { out << "HALT\n                return 0;\n"; i += 1; }
        else if (op == 0x01) { out << "RET\n                pc = pop16(); break;\n"; i += 1; }
        else if (op == 0x02) { out << "NOP\n                pc += 1; break;\n"; i += 1; }
        else if (op == 0x10 || op == 0x11 || op == 0x12 || op == 0x13 ||
                 op == 0x14 || op == 0x15 || op == 0x16 || op == 0x17) {
            uint16_t addr = r.code[i+1] | (r.code[i+2] << 8);
            std::string name = (op==0x10)?"JMP":(op==0x11)?"JZ":(op==0x12)?"JNZ":(op==0x13)?"CALL":
                               (op==0x14)?"JLT":(op==0x15)?"JGT":(op==0x16)?"JLE":"JGE";
            out << name << " 0x" << std::hex << addr << std::dec << "\n";
            if (op == 0x10) out << "                pc = " << addr << "; break;\n";
            else if (op == 0x11) out << "                if (zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x12) out << "                if (!zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x13) out << "                push16(pc + 3); pc = " << addr << "; break;\n";
            else if (op == 0x14) out << "                if (cf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x15) out << "                if (!cf && !zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x16) out << "                if (cf || zf) pc = " << addr << "; else pc += 3; break;\n";
            else if (op == 0x17) out << "                if (!cf) pc = " << addr << "; else pc += 3; break;\n";
            i += 3;
        }
        else if (op == 0x21) {
            uint8_t rd = r.code[i+1] & 7;
            uint16_t imm = r.code[i+2] | (r.code[i+3] << 8);
            out << "MOVI R" << (int)rd << ", " << imm << "\n                R[" << (int)rd << "] = " << imm << "; pc += 4; break;\n";
            i += 4;
        }
        else if (op == 0x20 || op == 0x22 || op == 0x23 || op == 0x24 || op == 0x25 ||
                 op == 0x30 || op == 0x31 || op == 0x32 || op == 0x33 || op == 0x34 ||
                 op == 0x40 || op == 0x41 || op == 0x42 || op == 0x43 || op == 0x44) {
            uint8_t rd = (r.code[i+1] >> 3) & 7, rs = r.code[i+1] & 7;
            std::string name = "UNKNOWN";
            if(op==0x20)name="MOV"; else if(op==0x22)name="LOAD"; else if(op==0x23)name="LOADW";
            else if(op==0x24)name="STORE"; else if(op==0x25)name="STOREW";
            else if(op==0x30)name="ADD"; else if(op==0x31)name="SUB"; else if(op==0x32)name="MUL";
            else if(op==0x33)name="DIV"; else if(op==0x34)name="CMP";
            else if(op==0x40)name="AND"; else if(op==0x41)name="OR"; else if(op==0x42)name="XOR";
            else if(op==0x43)name="SHL"; else if(op==0x44)name="SHR";

            out << name << " R" << (int)rd << ", R" << (int)rs << "\n";
            if (op == 0x20) out << "                R[" << (int)rd << "] = R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x22) out << "                R[" << (int)rd << "] = mem[R[" << (int)rs << "]]; zf = (R[" << (int)rd << "] == 0); pc += 2; break;\n";
            else if (op == 0x23) out << "                R[" << (int)rd << "] = mem[R[" << (int)rs << "]] | (mem[R[" << (int)rs << "] + 1] << 8); pc += 2; break;\n";
            else if (op == 0x24) out << "                mem[R[" << (int)rs << "]] = R[" << (int)rd << "] & 0xFF; pc += 2; break;\n";
            else if (op == 0x25) out << "                mem[R[" << (int)rs << "]] = R[" << (int)rd << "] & 0xFF; mem[R[" << (int)rs << "] + 1] = (R[" << (int)rd << "] >> 8) & 0xFF; pc += 2; break;\n";
            else if (op == 0x30) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] + R[" << (int)rs << "]) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x31) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] - R[" << (int)rs << "]) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x32) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] * R[" << (int)rs << "]) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x33) out << "                if (R[" << (int)rs << "] != 0) R[" << (int)rd << "] /= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x34) out << "                zf = (R[" << (int)rd << "] == R[" << (int)rs << "]); cf = (R[" << (int)rd << "] < R[" << (int)rs << "]); pc += 2; break;\n";
            else if (op == 0x40) out << "                R[" << (int)rd << "] &= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x41) out << "                R[" << (int)rd << "] |= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x42) out << "                R[" << (int)rd << "] ^= R[" << (int)rs << "]; pc += 2; break;\n";
            else if (op == 0x43) out << "                R[" << (int)rd << "] <<= (R[" << (int)rs << "] & 0x0F); pc += 2; break;\n";
            else if (op == 0x44) out << "                R[" << (int)rd << "] >>= (R[" << (int)rs << "] & 0x0F); pc += 2; break;\n";
            i += 2;
        }
        else if (op == 0x28 || op == 0x29 || op == 0x35 || op == 0x36 ||
                 op == 0x50 || op == 0x51 || op == 0x52) {
            uint8_t rd = r.code[i+1] & 7;
            std::string name = "UNKNOWN";
            if(op==0x28)name="PUSH"; else if(op==0x29)name="POP"; else if(op==0x35)name="INC";
            else if(op==0x36)name="DEC"; else if(op==0x50)name="PRINT"; else if(op==0x51)name="PRINTCH";
            else if(op==0x52)name="READCH";

            out << name << " R" << (int)rd << "\n";
            if (op == 0x28) out << "                push16(R[" << (int)rd << "]); pc += 2; break;\n";
            else if (op == 0x29) out << "                R[" << (int)rd << "] = pop16(); pc += 2; break;\n";
            else if (op == 0x35) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] + 1) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x36) out << "                R[" << (int)rd << "] = (R[" << (int)rd << "] - 1) & 0xFFFF; pc += 2; break;\n";
            else if (op == 0x50) out << "                std::cout << \"PRINT: R" << (int)rd << " = \" << R[" << (int)rd << "] << \"\\n\"; pc += 2; break;\n";
            else if (op == 0x51) out << "                std::cout << (char)R[" << (int)rd << "] << std::flush; pc += 2; break;\n";
            else if (op == 0x52) out << "                R[" << (int)rd << "] = std::cin.get(); zf = (R[" << (int)rd << "] == 0); pc += 2; break;\n";
            i += 2;
        }
        else if (op == 0x60) {
            out << "SYSCALL\n";
            out << "                if (R[0] == 1) { std::string fn; for(int j=0; mem[R[1]+j]; j++) fn += (char)mem[R[1]+j]; std::ifstream f(fn, std::ios::binary); if(f){ f.seekg(0,std::ios::end); int sz = f.tellg(); f.seekg(0,std::ios::beg); f.read((char*)&mem[R[2]], sz); R[4]=sz; } else R[4]=0xFFFF; }\n";
            out << "                else if (R[0] == 2) { std::string fn; for(int j=0; mem[R[1]+j]; j++) fn += (char)mem[R[1]+j]; std::ofstream f(fn, std::ios::binary); if(f){ f.write((char*)&mem[R[2]], R[3]); R[4]=R[3]; } else R[4]=0xFFFF; }\n";
            out << "                else R[4] = 0xFFFF;\n";
            out << "                pc += 1; break;\n"; i += 1;
        }
        else { out << "UNKNOWN\n                pc += 1; break;\n"; i += 1; }
    }

    out << "            default: return 0;\n";
    out << "        }\n";
    out << "    }\n";
    out << "    return 0;\n";
    out << "}\n";
    out.close();
    std::cout << "Generated native C++: " << out_path << "\n";
    std::cout << "To compile native EXE, run:\n";
    std::cout << "g++ -O3 " << out_path << " -o " << path.substr(0, path.rfind('.')) << "_native.exe\n";
}

// ==========================================
// Flame  v4
//    R4-R7
//     R0AX  R1CX  R2DX  R3BX  R4SI  R5DI  R68D  R79D
//   ?1un
//     - ?66 ?16  & 0xFFFF  VM ?//     -  8 M ?regs ?086
//     - EBX/ESI/EDI ?Win64 HALT BI
//   PRINT printf / iostream
//      itoaiv 10 + add '0'?//      "PRINT: Rx = " ?3 ?dword ?//     mov rax, &WriteFile + call rax ?//      run "PRINT: R<rd> = <?\n"
//   v4   CALL/RET +
//     - CALL 0x13 ?E8 rel32ET 0x01 ?C3?8 ?//       ?VM ??pc "?//     - JZ/JNZ/JLT/JGT/JLE/JGE ?je/jne/jb/ja/jbe/jae rel32?//       VM ?cf "rd < rs" x86 CF ?//     - ?R12 mov r12, rsp?HALT  mov rsp, r12
//       ??HALT"?//     -  rsp ?0 (mod 16)?call ?8  ?8?//       ?PRINT "mov r13,rsp / and rsp,-16"
//       ?WriteFile  16 ?// ==========================================
static void cmd_flame(const std::string& path) {
    auto r = assemble(read_file(path));

    // ---- Breeze 64KB OAD/STORE ?run ?VM::mem?---
    //  0..code_size VM::load ?
    std::vector<uint8_t> bmem(65536, 0);
    if (!r.code.empty()) memcpy(bmem.data(), r.code.data(), r.code.size());
    if (!r.data.empty()) memcpy(bmem.data() + r.code.size(), r.data.data(), r.data.size());
    const uint64_t bmem_addr = (uint64_t)(uintptr_t)bmem.data();

    // ----  WinAPI ----
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    FARPROC pWF = k32 ? GetProcAddress(k32, "WriteFile") : NULL;
    HANDLE  hStd = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!pWF || !hStd || hStd == INVALID_HANDLE_VALUE) {
        std::cerr << "\n[Flame JIT Error] Cannot resolve WriteFile / stdout handle\n";
        return;
    }
    uint64_t pWriteFile = (uint64_t)(uintptr_t)pWF;
    uint64_t hStdout    = (uint64_t)(uintptr_t)hStd;

    constexpr size_t kJitSize   = 65536;
    constexpr size_t kPrintSlot = 160;   //  PRINT 4 ?150 ?mov r13/and rsp ?
    constexpr size_t kChSlot    = 128;   //  PRINTCH
    uint8_t* jit_mem = (uint8_t*)VirtualAlloc(NULL, kJitSize, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!jit_mem) { std::cerr << "Failed to allocate executable memory\n"; return; }

    std::unordered_map<uint16_t, size_t> addr_map;

    // Breeze ?/2/3/4?i
    //  2 ?3 ?
    auto breeze_len = [](uint8_t op) -> int {
        if (op == 0x21) return 4;                               // MOVI
        if (op >= 0x10 && op <= 0x17) return 3;                 // JMP/JZ/JNZ/CALL/JLT/JGT/JLE/JGE
        if (op == 0x00 || op == 0x01 || op == 0x02 || op == 0x60) return 1;
        return 2;                                               // ?
    };

    // Breeze R0-R7 ?x86-643/R4/R5 = EBX/ESI/EDIriteFile
    struct X86Reg { uint8_t enc; bool ext; };
    static const X86Reg REGMAP[8] = {
        {0,false},{1,false},{2,false},{3,false},   // EAX ECX EDX EBX
        {6,false},{7,false},                       // ESI EDI
        {0,true}, {1,true}                         // R8D R9D
    };
    auto b2x = [&](uint8_t b) -> const X86Reg& { return REGMAP[b & 7]; };

    size_t pos = 0;
    std::vector<std::pair<size_t, uint16_t>> patch_list;

    auto emit   = [&](uint8_t b)  { jit_mem[pos++] = b; };
    auto emit32 = [&](uint32_t v) { for (int k = 0; k < 4; k++) emit((uint8_t)((v >> (8*k)) & 0xFF)); };
    auto emit64 = [&](uint64_t v) { for (int k = 0; k < 8; k++) emit((uint8_t)((v >> (8*k)) & 0xFF)); };
    auto modrm  = [](uint8_t dst, uint8_t src) -> uint8_t { return (uint8_t)(0xC0 | (src << 3) | dst); };
    // reg-reg ?REXeg =rm =?-1
    auto rex_rr = [&](const X86Reg& dst, const X86Reg& src) -> int {
        int rex = 0x40 | (src.ext ? 4 : 0) | (dst.ext ? 1 : 0);
        return rex == 0x40 ? -1 : rex;
    };
    //  R12  CALL ?
    auto emit_epilogue = [&]() {
        emit(0x4C); emit(0x89); emit(0xE4);   // mov rsp, r12?
        emit(0x41); emit(0x5C);               // pop r12
        emit(0x41); emit(0x5D);               // pop r13
        emit(0x5F);                           // pop rdi
        emit(0x5E);                           // pop rsi
        emit(0x5B);                           // pop rbx
        emit(0xC3);                           // ret
    };

    // ----  +  VM ----
    emit(0x53);                              // push rbx R3
    emit(0x56);                              // push rsi4?
    emit(0x57);                              // push rdi5?
    emit(0x41); emit(0x55);                  // push r13RINT ?
    emit(0x41); emit(0x54);                  // push r12
    emit(0x49); emit(0x89); emit(0xE4);      // mov r12, rsp ??"?R12
    emit(0x31); emit(0xC0);                  // xor eax, eax  ?R0 = 0
    emit(0x31); emit(0xC9);                  // xor ecx, ecx  ?R1 = 0
    emit(0x31); emit(0xD2);                  // xor edx, edx  ?R2 = 0
    emit(0x31); emit(0xDB);                  // xor ebx, ebx  ?R3 = 0
    emit(0x31); emit(0xF6);                  // xor esi, esi  ?R4 = 0
    emit(0x31); emit(0xFF);                  // xor edi, edi  ?R5 = 0
    emit(0x45); emit(0x31); emit(0xC0);      // xor r8d, r8d  ?R6 = 0
    emit(0x45); emit(0x31); emit(0xC9);      // xor r9d, r9d  ?R7 = 0
    const size_t stub_base = pos;            //  =

    // ---- Breeze  ?JIT ?= stub_base?----
    auto jit_len = [&](size_t i) -> size_t {
        uint8_t op = r.code[i];
        if (op == 0x21) return b2x(r.code[i+1]).ext ? 6 : 5;       // MOVI: [41] B8+r imm32
        if (op == 0x10 || op == 0x13) return 5;                    // jmp/call rel32
        if (op == 0x11 || op == 0x12 ||
            (op >= 0x14 && op <= 0x17)) return 6;                  // jcc rel32?F 8x?
        if (op == 0x00) return 11;                                 // HALT ? +  + ret
        if (op == 0x01) return 1;                                  // RET ?ret
        if (op == 0x02) return 1;                                  // nop
        if (op == 0x50) return kPrintSlot;                         // PRINT
        if (op == 0x51) return kChSlot;                            // PRINTCH
        if (op == 0x32) {                                          // MUL: 66 [REX] 0F AF modrm
            bool rex = b2x((r.code[i+1] >> 3) & 7).ext || b2x(r.code[i+1] & 7).ext;
            return rex ? 5 : 4;
        }
        if (op == 0x35 || op == 0x36)                              // INC/DEC: 66 [41] FF Cx
            return b2x(r.code[i+1]).ext ? 4 : 3;
        if (op == 0x28 || op == 0x29)                              // PUSH/POP: 66 [41] 5x 2/3 ?
            return b2x(r.code[i+1]).ext ? 3 : 2;
        if (op == 0x22 || op == 0x23) return 18;                   // LOAD/LOADW: mov r11 + movzx + test + NOP
        if (op == 0x43 || op == 0x44) return 20;                   // SHL/SHR: CL 作计数 + R10W 中转                   // LOAD/LOADWov r11 + movzx + test + NOP
        if (op == 0x24) return 16;                                 // STOREov r11 + add + mov [r11], r8
        if (op == 0x25) return 17;                                 // STOREWov r11 + add + 16 ?mov
        if (op == 0x20 || op == 0x30 || op == 0x31 || op == 0x34 ||
            op == 0x40 || op == 0x41 || op == 0x42) {  // MOV/ADD/SUB/CMP/AND/OR/XOR: 66 [REX] op modrm
            bool rex = b2x((r.code[i+1] >> 3) & 7).ext || b2x(r.code[i+1] & 7).ext;
            return rex ? 4 : 3;
        }
        return 2;                                                  //
    };
    for (size_t i = 0, rel = 0; i < r.code.size(); ) {
        addr_map[(uint16_t)i] = stub_base + rel;
        rel += jit_len(i);
        i += breeze_len(r.code[i]);
    }

    // ---- ?----
    for (size_t i = 0; i < r.code.size(); ) {
        uint8_t op = r.code[i];

        if (op == 0x21) { // MOVI Rd, imm16 ?mov r32, imm32?16
            const X86Reg& rd = b2x(r.code[i+1]);
            if (rd.ext) emit(0x41);
            emit((uint8_t)(0xB8 + rd.enc));
            emit32((uint32_t)(r.code[i+2] | (r.code[i+3] << 8)));
            i += 4;
        }
        else if (op == 0x20 || op == 0x30 || op == 0x31 || op == 0x34 ||
                 op == 0x40 || op == 0x41 || op == 0x42) { // MOV/ADD/SUB/CMP/AND/OR/XOR Rd, Rs
            const X86Reg& rd = b2x((r.code[i+1] >> 3) & 7);
            const X86Reg& rs = b2x(r.code[i+1] & 7);
            uint8_t opc = (op == 0x20) ? 0x89 :   // mov r/m16, r16
                          (op == 0x30) ? 0x01 :   // add r/m16, r16
                          (op == 0x31) ? 0x29 :   // sub r/m16, r16
                          (op == 0x40) ? 0x21 :   // and r/m16, r16
                          (op == 0x41) ? 0x09 :   // or  r/m16, r16
                          (op == 0x42) ? 0x31 :   // xor r/m16, r16
                                         0x39;    // cmp r/m16, r16
            emit(0x66);                           // 16 ?& 0xFFFF VM ?
            int rex = rex_rr(rd, rs);
            if (rex >= 0) emit((uint8_t)rex);
            emit(opc);
            emit(modrm(rd.enc, rs.enc));
            i += 2;
        }
        // ---- OAD / LOADW / STORE / STOREW?4KB Breeze ?---
        // R11 reeze  R11RINT  R10/R13?
        else if (op == 0x22 || op == 0x23 || op == 0x24 || op == 0x25) {
            const X86Reg& rd = b2x((r.code[i+1] >> 3) & 7);
            const X86Reg& rs = b2x(r.code[i+1] & 7);
            size_t base = pos;
            emit(0x49); emit(0xBB); emit64(bmem_addr);        // mov r11, &bmem
            if (op == 0x22 || op == 0x23) {                   // LOAD / LOADWd = mem[rs]
                uint8_t rex = (uint8_t)(0x41 | (rd.ext ? 0x04 : 0) | (rs.ext ? 0x02 : 0));
                emit(rex);
                emit(0x0F); emit(op == 0x22 ? 0xB6 : 0xB7);   // movzx rd32, byte/word [r11+rs64]
                emit((uint8_t)((rd.enc << 3) | 0x04));        // modrm: mod=00 reg=rd rm=SIB
                emit((uint8_t)((rs.enc << 3) | 0x03));        // SIB: index=rs base=r11
                // VM OAD/LOADW  zf = (?== 0)
                if (rd.ext) emit(0x45); else emit(0x85);      // test rd32, rd32
                emit((uint8_t)(0xC0 | (rd.enc << 3) | rd.enc));
                while (pos < base + 18) emit(0x90);
            }
            else if (op == 0x24) {                            // STOREem[rs] = rd & 0xFF
                emit((uint8_t)(0x48 | (rs.ext ? 0x04 : 0) | 0x01));
                emit(0x01);                                   // add r11, rs64
                emit((uint8_t)(0xC0 | (rs.enc << 3) | 0x03));
                emit((uint8_t)(0x41 | (rd.ext ? 0x04 : 0)));
                emit(0x88);                                   // mov [r11], rd8
                emit((uint8_t)((rd.enc << 3) | 0x03));
                while (pos < base + 16) emit(0x90);
            }
            else {                                            // STOREWem[rs..rs+1] = rd
                emit(0x66);
                emit((uint8_t)(0x41 | (rd.ext ? 0x04 : 0)));
                emit(0x89);                                   // mov word [r11], rd16
                emit((uint8_t)((rd.enc << 3) | 0x03));
                while (pos < base + 17) emit(0x90);
            }
            i += 2;
        }
        // ----  ----
        else if (op == 0x28 || op == 0x29) { // PUSH/POP Rd ?16 ?push/pop VM ?2
            const X86Reg& rd = b2x(r.code[i+1]);
            emit(0x66);                           // ?= 16 ?
            if (rd.ext) emit(0x41);
            emit((uint8_t)((op == 0x28 ? 0x50 : 0x58) + rd.enc));
            i += 2;
        }
        else if (op == 0x32) { // MUL Rd, Rs ?16 ?imulM ?16
            const X86Reg& rd = b2x((r.code[i+1] >> 3) & 7);
            const X86Reg& rs = b2x(r.code[i+1] & 7);
            emit(0x66);
            int rex = 0x40 | (rd.ext ? 4 : 0) | (rs.ext ? 1 : 0);
            if (rex != 0x40) emit((uint8_t)rex);
            emit(0x0F); emit(0xAF);                     // imul r16, r/m16
            emit((uint8_t)(0xC0 | (rd.enc << 3) | rs.enc));
            i += 2;
        }
        else if (op == 0x43 || op == 0x44) { // SHL/SHR Rd, Rs (count = Rs & 0x0F, result via R10W)
            const X86Reg& rd = b2x((r.code[i+1] >> 3) & 7);
            const X86Reg& rs = b2x(r.code[i+1] & 7);
            size_t base = pos;
            emit(0x51);                                               // push rcx  (save R1)
            emit((uint8_t)(0x41 | (rd.ext ? 0x04 : 0)));
            emit(0x89); emit((uint8_t)(0xC0 | (rd.enc << 3) | 0x02));  // mov r10d, rd
            if (rs.ext) emit(0x44);
            emit(0x89); emit((uint8_t)(0xC0 | (rs.enc << 3) | 0x01));  // mov ecx, rs
            emit(0x83); emit(0xE1); emit(0x0F);                       // and ecx, 0x0F
            emit(0x66); emit(0x41); emit(0xD3);
            emit((uint8_t)(op == 0x43 ? 0xE2 : 0xEA));                // shl/shr r10w, cl
            emit(0x66); emit((uint8_t)(0x44 | (rd.ext ? 0x01 : 0)));
            emit(0x89); emit((uint8_t)(0xC0 | (0x02 << 3) | rd.enc));  // mov rd16, r10w
            emit(0x59);                                               // pop rcx
            while (pos < base + 20) emit(0x90);
            i += 2;
        }
        else if (op == 0x35 || op == 0x36) { // INC/DEC Rd
            const X86Reg& rd = b2x(r.code[i+1]);
            emit(0x66);
            if (rd.ext) emit(0x41);
            emit(0xFF);
            emit((uint8_t)((op == 0x35 ? 0xC0 : 0xC8) | rd.enc));
            i += 2;
        }
        else if (op == 0x11 || op == 0x12 || (op >= 0x14 && op <= 0x17)) {
            //  ?jcc rel32?            // VM f = rd < rs  x86 CF
            //   JZ(0x11, zf)            ?je  (0F 84)
            //   JNZ(0x12, !zf)          ?jne (0F 85)
            //   JLT(0x14, cf)           ?jb  (0F 82)
            //   JGT(0x15, !cf && !zf)   ?ja  (0F 87)
            //   JLE(0x16, cf || zf)     ?jbe (0F 86)
            //   JGE(0x17, !cf)          ?jae (0F 83)
            static const uint8_t CC[8] = {0, 0x84, 0x85, 0, 0x82, 0x87, 0x86, 0x83};
            uint8_t cc = CC[op - 0x10];
            uint16_t target = (uint16_t)(r.code[i+1] | (r.code[i+2] << 8));
            emit(0x0F); emit(cc);
            patch_list.push_back({pos, target});
            pos += 4; i += 3;
        }
        else if (op == 0x13) { // CALL addr ?call rel32?8 ?
            uint16_t target = (uint16_t)(r.code[i+1] | (r.code[i+2] << 8));
            emit(0xE8);
            patch_list.push_back({pos, target});
            pos += 4; i += 3;
        }
        else if (op == 0x01) { // RET ?ret?CALL ?
            emit(0xC3);
            i += 1;
        }
        else if (op == 0x10) { // JMP addr ?jmp rel32
            uint16_t target = (uint16_t)(r.code[i+1] | (r.code[i+2] << 8));
            emit(0xE9);
            patch_list.push_back({pos, target});
            pos += 4; i += 3;
        }
        else if (op == 0x00) { // HALT ? + ret
            emit_epilogue();
            i += 1;
        }
        else if (op == 0x02) { // NOP ?nop
            emit(0x90);
            i += 1;
        }
        else if (op == 0x50) { // PRINT Rd ??itoa + WriteFile
            // ub rsp,80 ?            //   [rsp+ 0..31]  WriteFile
            //   [rsp+32..39]  arg5 lpOverlapped = NULL?            //   [rsp+40..47]  WriteFile ?            //   [rsp+48..59]   "PRINT: Rx = "? ?dword ?            //   [rsp+60..65]  ?5 + '\n'
            const X86Reg& src = b2x(r.code[i+1]);
            size_t base = pos;

            // ?Breeze R0,R1,R2,R5,R6,R7 ?RAX,RCX,RDX,RDI,R8,R9
            emit(0x9C);              // pushfqM ?PRINT  zf/cf?flags
            emit(0x50);              // push rax
            emit(0x51);              // push rcx
            emit(0x52);              // push rdx
            emit(0x57);              // push rdi
            emit(0x41); emit(0x50);  // push r8
            emit(0x41); emit(0x51);  // push r9
            emit(0x49); emit(0x89); emit(0xE5);              // mov r13, rsp?
            emit(0x48); emit(0x83); emit(0xE4); emit(0xF0);  // and rsp, -16?CALL ?16 ?
            emit(0x48); emit(0x83); emit(0xEC); emit(0x50);  // sub rsp, 80?+ arg5 + written + ?
            emit(0xC7); emit(0x44); emit(0x24); emit(0x30); emit32(0x4E495250u);           // mov dword [rsp+48],"PRIN"
            emit(0xC7); emit(0x44); emit(0x24); emit(0x34); emit32(0x52203A54u);           // mov dword [rsp+52],"T: R"
            emit(0xC7); emit(0x44); emit(0x24); emit(0x38); emit32(0x203D2030u + r.code[i+1]); // mov dword [rsp+56],"<rd> = "

            if (src.ext) emit(0x44);
            emit(0x89); emit((uint8_t)(0xC0 | (src.enc << 3)));  // mov eax, <src>?16  0?
            emit(0x48); emit(0x89); emit(0xE7);                  // mov rdi, rsp rsp
            emit(0x48); emit(0x83); emit(0xC7); emit(0x3C);      // add rdi, 60?rdi?
            emit(0x41); emit(0xBA); emit32(10);                  // mov r10d, 10R10 ?Breeze
            emit(0x31); emit(0xC9);                              // xor ecx, ecx

            // itoa LIFO ?
            size_t loop_start = pos;
            emit(0x31); emit(0xD2);                              // itoa:  xor edx, edx
            emit(0x41); emit(0xF7); emit(0xF2);                  //        div r10dodrm F2eg=/6 rm=01010DAX EDX?
            emit(0x83); emit(0xC2); emit(0x30);                  //        add edx, '0'
            emit(0x52);                                          //        push rdx
            emit(0xFF); emit(0xC1);                              //        inc ecx
            emit(0x85); emit(0xC0);                              //        test eax, eax
            emit(0x75);                                          //        jnz itoael8?
            {
                int32_t rel = (int32_t)loop_start - (int32_t)(pos + 1);
                emit((uint8_t)rel);                              // ?
            }

            // itoa ??di
            size_t pop_start = pos;
            emit(0x5A);                                          // pop:   pop rdx
            emit(0x88); emit(0x17);                              //        mov [rdi], dl
            emit(0x48); emit(0xFF); emit(0xC7);                  //        inc rdi?64 inc edi  32 ?
            emit(0xFF); emit(0xC9);                              //        dec ecx
            emit(0x75);                                          //        jnz popel8?
            {
                int32_t rel = (int32_t)pop_start - (int32_t)(pos + 1);
                emit((uint8_t)rel);                              // ?
            }

            emit(0xC6); emit(0x07); emit(0x0D);                  // mov byte [rdi], CR  (run uses CRLF on Windows)
            emit(0xC6); emit(0x47); emit(0x01); emit(0x0A);      // mov byte [rdi+1], LF
            emit(0x48); emit(0x83); emit(0xC7); emit(0x02);      // add rdi, 2
            emit(0x48); emit(0x89); emit(0xE2);                  // mov rdx, rsp
            emit(0x48); emit(0x83); emit(0xC2); emit(0x30);      // add rdx, 48 ?rdx = rg2?
            emit(0x49); emit(0x89); emit(0xF8);                  // mov r8, rdi
            emit(0x49); emit(0x29); emit(0xD0);                  // sub r8, rdx ?r8 = arg3?
            emit(0x48); emit(0xB9); emit64(hStdout);             // mov rcx, hStdoutrg1?
            emit(0x4C); emit(0x8D); emit(0x4C); emit(0x24); emit(0x28); // lea r9, [rsp+40]?written, arg4?
            emit(0x48); emit(0xC7); emit(0x44); emit(0x24); emit(0x20); emit32(0); // mov qword [rsp+32],0rg5 = NULL?
            emit(0x48); emit(0xB8); emit64(pWriteFile);          // mov rax, &WriteFile
            emit(0xFF); emit(0xD0);                              // call rax

            emit(0x4C); emit(0x89); emit(0xEC);                  // mov rsp, r13?
            emit(0x41); emit(0x59);                              // pop r9
            emit(0x41); emit(0x58);                              // pop r8
            emit(0x5F);                                          // pop rdi
            emit(0x5A);                                          // pop rdx
            emit(0x59);                                          // pop rcx
            emit(0x58);                                          // pop rax
            emit(0x9D);                                          // popfq

            if (pos - base > kPrintSlot) {
                std::cerr << "\n[Flame JIT Error] PRINT encoding overflows its "
                          << kPrintSlot << "-byte slot at PC=0x" << std::hex << i << std::dec << "\n";
                VirtualFree(jit_mem, 0, MEM_RELEASE);
                return;
            }
            // ? 5.5  1?+
            //   ?while (pos % 150 != 0) 150 ddr_map ?
            while (pos < base + kPrintSlot) emit(0x90);
            i += 2;
        }
        else if (op == 0x51) { // PRINTCH Rd ?WriteFile VMharset ?127  '?'?            // ub rsp,64 ?            //   [rsp+ 0..31]  / [rsp+32..39] arg5 / [rsp+40..47] written / [rsp+48]
            const X86Reg& src = b2x(r.code[i+1]);
            size_t base = pos;
            emit(0x9C);                                          // pushfq
            emit(0x50); emit(0x51); emit(0x52); emit(0x57);      // push rax rcx rdx rdi
            emit(0x41); emit(0x50); emit(0x41); emit(0x51);      // push r8 r9
            emit(0x49); emit(0x89); emit(0xE5);                  // mov r13, rsp
            emit(0x48); emit(0x83); emit(0xE4); emit(0xF0);      // and rsp, -16
            emit(0x48); emit(0x83); emit(0xEC); emit(0x40);      // sub rsp, 64

            if (src.ext) emit(0x44);
            emit(0x89); emit((uint8_t)(0xC0 | (src.enc << 3)));  // mov eax, <src>
            emit(0x3D); emit32(127);                             // cmp eax, 127
            emit(0x76); emit(0x05);                              // jbe +5SCII ?ASCII ?'?'?
            emit(0xB8); emit32(0x3F);                            // mov eax, '?'
            emit(0x88); emit(0x44); emit(0x24); emit(0x30);      // mov [rsp+48], al
            emit(0x48); emit(0x8D); emit(0x54); emit(0x24); emit(0x30); // lea rdx, [rsp+48]
            emit(0x41); emit(0xB8); emit32(1);                   // mov r8d, 1
            emit(0x48); emit(0xB9); emit64(hStdout);             // mov rcx, hStdout
            emit(0x4C); emit(0x8D); emit(0x4C); emit(0x24); emit(0x28); // lea r9, [rsp+40]
            emit(0x48); emit(0xC7); emit(0x44); emit(0x24); emit(0x20); emit32(0); // mov qword [rsp+32],0
            emit(0x48); emit(0xB8); emit64(pWriteFile);          // mov rax, &WriteFile
            emit(0xFF); emit(0xD0);                              // call rax

            emit(0x4C); emit(0x89); emit(0xEC);                  // mov rsp, r13
            emit(0x41); emit(0x59); emit(0x41); emit(0x58);      // pop r9 r8
            emit(0x5F); emit(0x5A); emit(0x59); emit(0x58);      // pop rdi rdx rcx rax
            emit(0x9D);                                          // popfq

            if (pos - base > kChSlot) {
                std::cerr << "\n[Flame JIT Error] PRINTCH encoding overflows its "
                          << kChSlot << "-byte slot at PC=0x" << std::hex << i << std::dec << "\n";
                VirtualFree(jit_mem, 0, MEM_RELEASE);
                return;
            }
            while (pos < base + kChSlot) emit(0x90);
            i += 2;
        }
        else {
            //
            std::cerr << "\n[Flame JIT Error] Unsupported Breeze opcode 0x"
                      << std::hex << (int)op << " at PC=0x" << i << std::dec << "\n";
            std::cerr << "Try using 'breeze run " << path << "' instead (Interpreter Mode).\n";
            VirtualFree(jit_mem, 0, MEM_RELEASE);
            return;
        }
    }

    // ?HALT  VM  = HALT?    emit_epilogue();
    memset(jit_mem + pos, 0xC3, kJitSize - pos);

    // ----  32 ?----
    for (auto& p : patch_list) {
        size_t patch_pos = p.first;
        uint16_t target = p.second;
        auto it = addr_map.find(target);
        if (it == addr_map.end()) {
            std::cerr << "\n[Flame JIT Error] Jump target 0x" << std::hex << (int)target
                      << " does not fall on an instruction boundary\n" << std::dec;
            VirtualFree(jit_mem, 0, MEM_RELEASE);
            return;
        }
        int32_t offset = (int32_t)it->second - (int32_t)(patch_pos + 4);
        jit_mem[patch_pos]     = (uint8_t)(offset & 0xFF);
        jit_mem[patch_pos + 1] = (uint8_t)((offset >> 8) & 0xFF);
        jit_mem[patch_pos + 2] = (uint8_t)((offset >> 16) & 0xFF);
        jit_mem[patch_pos + 3] = (uint8_t)((offset >> 24) & 0xFF);
    }

    //  FLAME_DUMP=1  JIT ?objdump ?    //   objdump -D -b binary -m i386:x86-64 -M intel xxx.bz.jit.bin
    if (GetEnvironmentVariableA("FLAME_DUMP", NULL, 0) != 0) {
        std::ofstream df(path + ".jit.bin", std::ios::binary);
        df.write((const char*)jit_mem, (std::streamsize)pos);
    }

    //  +?jit_mem?
    DWORD old_protect;
    VirtualProtect(jit_mem, kJitSize, PAGE_EXECUTE_READ, &old_protect);

    typedef uint32_t (*JitFunc)();
    JitFunc func = (JitFunc)jit_mem;

    std::cout << "Igniting Flame JIT engine...\n";
    std::cout.flush();   // cout ?WriteFile
    uint32_t result = func();

    std::cout << "Flame execution result (EAX): " << result << "\n";
    VirtualFree(jit_mem, 0, MEM_RELEASE);
}

static void run_repl() {
    std::cout << "Breeze REPL v0.3\n";
    std::cout << "Enter assembly code, leave an empty line to execute. Type 'exit' to quit.\n\n";
    std::string line, source;
    while (true) {
        std::cout << (source.empty() ? "bz> " : "... ");
        std::getline(std::cin, line);

        if (line == "exit" || line == "quit") break;

        if (line.empty()) {
            if (source.empty()) continue;
            try {
                auto r = assemble(source);
                VM vm; vm.load(r.code, r.data); vm.run();
                std::cout << "\n[Finished: steps=" << vm.steps << "]\n\n";
            } catch (const std::exception& e) {
                std::cerr << "Error: " << e.what() << "\n\n";
            }
            source.clear();
        } else {
            source += line + "\n";
        }
    }
}

int main(int argc, char** argv) {
    if (argc < 3) {
        if (argc == 1) {
            run_repl();
            return 0;
        }
        std::cout << "Usage: breeze run|asm|dis|compile|flame <file>\n";
        return 1;
    }
    std::string cmd = argv[1], path = argv[2];
    try {
        if (cmd == "run") cmd_run(path);
        else if (cmd == "asm") cmd_asm(path);
        else if (cmd == "dis") cmd_dis(path);
        else if (cmd == "compile") cmd_compile(path);
        else if (cmd == "flame") cmd_flame(path); //  Flame
        else { std::cout << "Unknown command: " << cmd << "\n"; return 1; }
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n"; return 1;
    }
    return 0;
}
