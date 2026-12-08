// Breeze toolchain - reference interpreter implementation
// Part of Breeze 0.5. See LICENSE / README.md.
//
// Environment model: a chain of heap-allocated Env nodes. Scopes are pushed on
// enter and popped on exit by restoring the stack size. Because a function value
// keeps a shared_ptr to the Env it was created in, nested functions capture
// their surroundings (closures) and recursive local functions can see themselves.
#include "breeze/interp.h"

#include <cctype>
#include <cstdint>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif
#include <fstream>
#include <iostream>
#include <memory>
#include <ostream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace breeze {

namespace {

struct Env;

// Value: signed 64-bit integer, immutable string, or function (with closure).
struct Value {
    enum class Kind { Int, Str, Fn, Arr };

    Kind kind = Kind::Int;
    long long num = 0;
    std::string str;
    const FnDecl* fn = nullptr;
    std::shared_ptr<Env> closure;
    std::shared_ptr<std::vector<Value>> arr;

    static Value integer(long long v) {
        Value x;
        x.kind = Kind::Int;
        x.num = v;
        return x;
    }
    static Value text(std::string s) {
        Value x;
        x.kind = Kind::Str;
        x.str = std::move(s);
        return x;
    }
    static Value function(const FnDecl* f) {
        Value x;
        x.kind = Kind::Fn;
        x.fn = f;
        return x;
    }
    static Value array(std::shared_ptr<std::vector<Value>> a) {
        Value x;
        x.kind = Kind::Arr;
        x.arr = std::move(a);
        return x;
    }

    bool is_str() const { return kind == Kind::Str; }
    bool is_fn() const { return kind == Kind::Fn; }
    bool is_arr() const { return kind == Kind::Arr; }

    bool truthy() const {
        switch (kind) {
            case Kind::Int: return num != 0;
            case Kind::Str: return !str.empty();
            case Kind::Fn: return true;
            case Kind::Arr: return arr && !arr->empty();
        }
        return false;
    }

    std::string to_display() const {
        switch (kind) {
            case Kind::Int: return std::to_string(num);
            case Kind::Str: return str;
            case Kind::Fn: return std::string("<fn ") + (fn ? fn->name : "?") + ">";
            case Kind::Arr: return std::string("<array ") + std::to_string(arr ? arr->size() : 0) + ">";
        }
        return "";
    }
};

struct Env {
    std::unordered_map<std::string, Value> vars;
    std::shared_ptr<Env> parent;
};

struct ReturnSignal {
    Value value;
};
struct BreakSignal {};
struct ContinueSignal {};

class Interpreter {
public:
    explicit Interpreter(const Program& program) : program_(program) {
        for (const auto& fn : program.functions) functions_[fn->name] = fn.get();
        for (const auto& ex : program.externs) externs_[ex->name] = ex.get();
    }

    bool run(RuntimeError& err) {
        auto it = functions_.find("main");
        if (it == functions_.end()) {
            err.message = "program has no 'fn main()'";
            return false;
        }
        try {
            open_scope();  // root scope: globals + top-level functions
            for (const auto& fn : program_.functions) {
                Value v = Value::function(fn.get());
                v.closure = envs_.back();
                envs_.back()->vars[fn->name] = v;
            }
            for (const auto& g : program_.globals) exec(g.get());
            call(it->second, {}, nullptr);
        } catch (const RuntimeError& e) {
            err = e;
            return false;
        }
        return true;
    }

private:
    const Program& program_;
    std::unordered_map<std::string, const FnDecl*> functions_;
    std::unordered_map<std::string, const ExternDecl*> externs_;
    std::unordered_map<std::string, void*> lib_handles_;
    std::vector<std::shared_ptr<Env>> envs_;
    int depth_ = 0;

    [[noreturn]] static void raise(const std::string& msg, int line, int col) {
        RuntimeError e;
        e.message = msg;
        e.line = line;
        e.col = col;
        throw e;
    }

    // ---- scopes ------------------------------------------------------------
    void open_scope() {
        auto e = std::make_shared<Env>();
        e->parent = envs_.empty() ? nullptr : envs_.back();
        envs_.push_back(std::move(e));
    }
    void close_scopes(size_t base) { envs_.resize(base); }

    bool lookup(const std::string& name, Value& out) const {
        for (auto env = envs_.empty() ? nullptr : envs_.back(); env; env = env->parent) {
            auto f = env->vars.find(name);
            if (f != env->vars.end()) {
                out = f->second;
                return true;
            }
        }
        return false;
    }

    bool assign(const std::string& name, const Value& v) {
        for (auto env = envs_.empty() ? nullptr : envs_.back(); env; env = env->parent) {
            auto f = env->vars.find(name);
            if (f != env->vars.end()) {
                f->second = v;
                return true;
            }
        }
        return false;
    }

    // ---- foreign calls (interpreter only; the native backend reports them) ----
    Value call_extern(const ExternDecl* ex, const std::vector<Value>& args, const Call* at) {
        if (args.size() != ex->params.size()) {
            raise("foreign function '" + ex->name + "' expects " +
                      std::to_string(ex->params.size()) + " argument(s), got " +
                      std::to_string(args.size()),
                  at->line, at->col);
        }
        if (args.size() > 4) {
            raise("foreign function '" + ex->name + "': at most 4 arguments are supported",
                  at->line, at->col);
        }
        for (const auto& a : args) {
            if (a.is_str() || a.is_fn() || a.is_arr()) {
                raise("foreign function '" + ex->name + "': only integer arguments are supported",
                      at->line, at->col);
            }
        }

        void* handle = nullptr;
        auto hit = lib_handles_.find(ex->lib);
        if (hit != lib_handles_.end()) {
            handle = hit->second;
        } else {
#ifdef _WIN32
            handle = static_cast<void*>(LoadLibraryA(ex->lib.c_str()));
#else
            handle = dlopen(ex->lib.c_str(), RTLD_NOW);
#endif
            if (!handle) {
                raise("cannot load library '" + ex->lib + "'", at->line, at->col);
            }
            lib_handles_[ex->lib] = handle;
        }

#ifdef _WIN32
        auto sym = reinterpret_cast<long long (*)()>(
            GetProcAddress(static_cast<HMODULE>(handle), ex->name.c_str()));
#else
        auto sym = reinterpret_cast<long long (*)()>(dlsym(handle, ex->name.c_str()));
#endif
        if (!sym) {
            raise("cannot find '" + ex->name + "' in '" + ex->lib + "'", at->line, at->col);
        }

        long long a0 = args.size() > 0 ? args[0].num : 0;
        long long a1 = args.size() > 1 ? args[1].num : 0;
        long long a2 = args.size() > 2 ? args[2].num : 0;
        long long a3 = args.size() > 3 ? args[3].num : 0;
        long long result = 0;
        // Win64 / SysV both pass integer args in registers, so one cast per arity works.
        switch (args.size()) {
            case 0: result = reinterpret_cast<long long (*)()>(sym)(); break;
            case 1: result = reinterpret_cast<long long (*)(long long)>(sym)(a0); break;
            case 2: result = reinterpret_cast<long long (*)(long long, long long)>(sym)(a0, a1); break;
            case 3: result = reinterpret_cast<long long (*)(long long, long long, long long)>(sym)(a0, a1, a2); break;
            default: result = reinterpret_cast<long long (*)(long long, long long, long long, long long)>(sym)(a0, a1, a2, a3); break;
        }
        return Value::integer(result);
    }

    // ---- builtins ----------------------------------------------------------
    bool try_builtin(const std::string& name, const std::vector<Value>& args, Value& out,
                     const Call* at) {
        auto need = [&](size_t n) {
            if (args.size() != n) {
                raise("builtin '" + name + "' expects " + std::to_string(n) + " argument(s), got " +
                          std::to_string(args.size()),
                      at->line, at->col);
            }
        };
        auto need_str = [&](size_t i) {
            if (!args[i].is_str()) {
                raise("builtin '" + name + "' expects a string argument", at->line, at->col);
            }
        };

        if (name == "len") {
            need(1);
            if (args[0].is_str()) {
                out = Value::integer(static_cast<long long>(args[0].str.size()));
            } else if (args[0].is_arr()) {
                out = Value::integer(static_cast<long long>(args[0].arr ? args[0].arr->size() : 0));
            } else {
                raise("len() expects a string or an array", at->line, at->col);
            }
            return true;
        }
        if (name == "push") {
            need(2);
            if (!args[0].is_arr() || !args[0].arr) raise("push() expects an array", at->line, at->col);
            args[0].arr->push_back(args[1]);
            out = Value::integer(static_cast<long long>(args[0].arr->size()) - 1);
            return true;
        }
        if (name == "ord") {
            need(1);
            need_str(0);
            if (args[0].str.empty()) raise("ord() of an empty string", at->line, at->col);
            out = Value::integer(static_cast<unsigned char>(args[0].str[0]));
            return true;
        }
        if (name == "chr") {
            need(1);
            out = Value::text(std::string(1, static_cast<char>(args[0].num & 0xFF)));
            return true;
        }
        if (name == "str") {
            need(1);
            out = Value::text(args[0].to_display());
            return true;
        }
        if (name == "upper" || name == "lower") {
            need(1);
            need_str(0);
            std::string s = args[0].str;
            for (auto& c : s) {
                c = static_cast<char>((name == "upper") ? std::toupper(static_cast<unsigned char>(c))
                                                        : std::tolower(static_cast<unsigned char>(c)));
            }
            out = Value::text(std::move(s));
            return true;
        }
        if (name == "substr") {
            need(3);
            need_str(0);
            long long start = args[1].num;
            long long len = args[2].num;
            const std::string& s = args[0].str;
            const long long n = static_cast<long long>(s.size());
            if (start < 0) start = 0;
            if (start > n) start = n;
            if (len < 0) len = 0;
            if (start + len > n) len = n - start;
            out = Value::text(s.substr(static_cast<size_t>(start), static_cast<size_t>(len)));
            return true;
        }
        if (name == "find") {
            need(2);
            need_str(0);
            need_str(1);
            const size_t pos = args[0].str.find(args[1].str);
            out = Value::integer(pos == std::string::npos ? -1 : static_cast<long long>(pos));
            return true;
        }
        if (name == "min" || name == "max") {
            need(2);
            if (args[0].is_str() || args[1].is_str() || args[0].is_fn() || args[1].is_fn()) {
                raise("'" + name + "' expects numbers", at->line, at->col);
            }
            const long long a = args[0].num;
            const long long b = args[1].num;
            out = Value::integer(name == "min" ? (a < b ? a : b) : (a > b ? a : b));
            return true;
        }
        if (name == "clamp") {
            need(3);
            long long x = args[0].num;
            const long long lo = args[1].num;
            const long long hi = args[2].num;
            if (x < lo) x = lo;
            if (x > hi) x = hi;
            out = Value::integer(x);
            return true;
        }
        if (name == "to_int") {
            need(1);
            need_str(0);
            const std::string& s = args[0].str;
            try {
                size_t pos = 0;
                const long long v = std::stoll(s, &pos);
                out = Value::integer(v);
            } catch (...) {
                raise("to_int: cannot parse '" + s + "'", at->line, at->col);
            }
            return true;
        }
        if (name == "abs") {
            need(1);
            const long long v = args[0].num;
            out = Value::integer(v < 0 ? -v : v);
            return true;
        }
        if (name == "write_file") {
            need(2);
            need_str(0);
            need_str(1);
            std::ofstream f(args[0].str, std::ios::binary);
            if (!f) raise("cannot write file '" + args[0].str + "'", at->line, at->col);
            f.write(args[1].str.data(), static_cast<std::streamsize>(args[1].str.size()));
            if (!f) raise("write failed for '" + args[0].str + "'", at->line, at->col);
            out = Value::integer(static_cast<long long>(args[1].str.size()));
            return true;
        }
        if (name == "read_file") {
            need(1);
            need_str(0);
            std::ifstream f(args[0].str, std::ios::binary);
            if (!f) raise("cannot open file '" + args[0].str + "'", at->line, at->col);
            std::ostringstream ss;
            ss << f.rdbuf();
            out = Value::text(ss.str());
            return true;
        }
        return false;
    }

    // ---- calls -------------------------------------------------------------
    Value call(const FnDecl* fn, std::vector<Value> args, std::shared_ptr<Env> closure) {
        if (args.size() > fn->params.size()) {
            raise("function '" + fn->name + "' expects " + std::to_string(fn->params.size()) +
                      " argument(s), got " + std::to_string(args.size()),
                  fn->line, fn->col);
        }
        // Fill missing trailing arguments from their default expressions.
        if (args.size() < fn->params.size()) {
            for (size_t i = args.size(); i < fn->params.size(); ++i) {
                if (i >= fn->defaults.size() || !fn->defaults[i]) {
                    raise("function '" + fn->name + "' expects " +
                              std::to_string(fn->params.size()) + " argument(s), got " +
                              std::to_string(args.size()),
                          fn->line, fn->col);
                }
                args.push_back(eval(fn->defaults[i].get()));
            }
        }
        if (++depth_ > 10000) raise("stack overflow (call depth > 10000)", fn->line, fn->col);

        const size_t base = envs_.size();
        open_scope();
        if (closure) envs_.back()->parent = closure;  // captured surroundings
        for (size_t i = 0; i < args.size(); ++i) envs_.back()->vars[fn->params[i]] = args[i];

        Value result = Value::integer(0);
        try {
            for (const auto& stmt : fn->body) exec(stmt.get());
        } catch (ReturnSignal& r) {
            result = r.value;
        }
        close_scopes(base);
        --depth_;
        return result;
    }

    // ---- statements --------------------------------------------------------
    void exec(const Stmt* s) {
        if (auto* let = dynamic_cast<const LetStmt*>(s)) {
            Value v = eval(let->init.get());
            envs_.back()->vars[let->name] = v;
            return;
        }
        if (auto* fs = dynamic_cast<const FnStmt*>(s)) {
            auto env = envs_.back();
            Value v = Value::function(fs->fn.get());
            v.closure = env;
            env->vars[fs->fn->name] = v;  // self-binding enables recursion
            return;
        }
        if (auto* e = dynamic_cast<const ExprStmt*>(s)) {
            eval(e->expr.get());
            return;
        }
        if (auto* p = dynamic_cast<const PrintStmt*>(s)) {
            std::cout << eval(p->value.get()).to_display() << "\n";
            return;
        }
        if (auto* i = dynamic_cast<const IfStmt*>(s)) {
            const bool taken = eval(i->cond.get()).truthy();
            const size_t base = envs_.size();
            open_scope();
            for (const auto& st : (taken ? i->then_body : i->else_body)) exec(st.get());
            close_scopes(base);
            return;
        }
        if (auto* w = dynamic_cast<const WhileStmt*>(s)) {
            for (;;) {
                if (!eval(w->cond.get()).truthy()) break;
                const size_t base = envs_.size();
                open_scope();
                try {
                    for (const auto& st : w->body) exec(st.get());
                } catch (const ContinueSignal&) {
                    // fall through: close scope and re-test the condition
                } catch (const BreakSignal&) {
                    close_scopes(base);
                    break;
                }
                close_scopes(base);
            }
            return;
        }
        if (dynamic_cast<const BreakStmt*>(s)) throw BreakSignal{};
        if (dynamic_cast<const ContinueStmt*>(s)) throw ContinueSignal{};
        if (auto* r = dynamic_cast<const ReturnStmt*>(s)) {
            throw ReturnSignal{r->value ? eval(r->value.get()) : Value::integer(0)};
        }
        if (auto* b = dynamic_cast<const BlockStmt*>(s)) {
            const size_t base = envs_.size();
            open_scope();
            for (const auto& st : b->body) exec(st.get());
            close_scopes(base);
            return;
        }
        raise("internal: unknown statement node", s->line, s->col);
    }

    // ---- expressions -------------------------------------------------------
    Value eval(const Expr* e) {
        if (auto* i = dynamic_cast<const IntLit*>(e)) return Value::integer(i->value);
        if (auto* s = dynamic_cast<const StrLit*>(e)) return Value::text(s->value);
        if (auto* b = dynamic_cast<const BoolLit*>(e)) return Value::integer(b->value ? 1 : 0);

        if (auto* v = dynamic_cast<const VarRef*>(e)) {
            Value out;
            if (!lookup(v->name, out)) {
                raise("undefined variable '" + v->name + "'", v->line, v->col);
            }
            return out;
        }

        if (auto* a = dynamic_cast<const Assign*>(e)) {
            Value val = eval(a->value.get());
            if (!assign(a->name, val)) {
                raise("assignment to undefined variable '" + a->name + "'", a->line, a->col);
            }
            return val;
        }

        if (auto* u = dynamic_cast<const Unary*>(e)) {
            Value v = eval(u->operand.get());
            if (u->op == UnOp::Neg) {
                if (v.is_str() || v.is_fn()) raise("cannot negate a non-number", u->line, u->col);
                return Value::integer(-v.num);
            }
            return Value::integer(v.truthy() ? 0 : 1);
        }

        if (auto* al = dynamic_cast<const ArrayLit*>(e)) {
            auto vec = std::make_shared<std::vector<Value>>();
            vec->reserve(al->elements.size());
            for (const auto& el : al->elements) vec->push_back(eval(el.get()));
            return Value::array(std::move(vec));
        }

        if (auto* ia = dynamic_cast<const IndexAssign*>(e)) {
            const Value base = eval(ia->base.get());
            const Value idx = eval(ia->index.get());
            const Value val = eval(ia->value.get());
            if (!base.is_arr()) raise("can only assign into an array", ia->line, ia->col);
            if (idx.is_str() || idx.is_fn() || idx.is_arr()) {
                raise("index must be a number", ia->line, ia->col);
            }
            if (!base.arr) raise("invalid array", ia->line, ia->col);
            if (idx.num < 0 || idx.num >= static_cast<long long>(base.arr->size())) {
                raise("array index " + std::to_string(idx.num) + " out of range (length " +
                          std::to_string(base.arr->size()) + ")",
                      ia->line, ia->col);
            }
            (*base.arr)[static_cast<size_t>(idx.num)] = val;
            return val;
        }

        if (auto* ix = dynamic_cast<const Index*>(e)) {
            const Value base = eval(ix->base.get());
            const Value idx = eval(ix->index.get());
            if (idx.is_str() || idx.is_fn() || idx.is_arr()) {
                raise("index must be a number", ix->line, ix->col);
            }
            if (base.is_arr()) {
                if (!base.arr) raise("invalid array", ix->line, ix->col);
                if (idx.num < 0 || idx.num >= static_cast<long long>(base.arr->size())) {
                    raise("array index " + std::to_string(idx.num) + " out of range (length " +
                              std::to_string(base.arr->size()) + ")",
                          ix->line, ix->col);
                }
                return (*base.arr)[static_cast<size_t>(idx.num)];
            }
            if (!base.is_str()) raise("cannot index a non-string", ix->line, ix->col);
            if (idx.num < 0 || idx.num >= static_cast<long long>(base.str.size())) {
                raise("string index " + std::to_string(idx.num) + " out of range (length " +
                          std::to_string(base.str.size()) + ")",
                      ix->line, ix->col);
            }
            return Value::integer(static_cast<unsigned char>(base.str[static_cast<size_t>(idx.num)]));
        }

        if (auto* c = dynamic_cast<const Call*>(e)) {
            std::vector<Value> args;
            args.reserve(c->args.size());
            for (const auto& a : c->args) args.push_back(eval(a.get()));

            Value target;
            if (lookup(c->callee, target)) {
                if (!target.is_fn()) {
                    raise("'" + c->callee + "' is not callable", c->line, c->col);
                }
                return call(target.fn, std::move(args), target.closure);
            }

            auto fe = externs_.find(c->callee);
            if (fe != externs_.end()) return call_extern(fe->second, args, c);

            Value builtin;
            if (try_builtin(c->callee, args, builtin, c)) return builtin;

            raise("undefined function '" + c->callee + "'", c->line, c->col);
        }

        if (auto* bin = dynamic_cast<const Binary*>(e)) {
            if (bin->op == BinOp::And) {
                if (!eval(bin->lhs.get()).truthy()) return Value::integer(0);
                return Value::integer(eval(bin->rhs.get()).truthy() ? 1 : 0);
            }
            if (bin->op == BinOp::Or) {
                if (eval(bin->lhs.get()).truthy()) return Value::integer(1);
                return Value::integer(eval(bin->rhs.get()).truthy() ? 1 : 0);
            }

            const Value l = eval(bin->lhs.get());
            const Value r = eval(bin->rhs.get());

            if (bin->op == BinOp::Add && (l.is_str() || r.is_str())) {
                return Value::text(l.to_display() + r.to_display());
            }
            if (l.is_str() || r.is_str() || l.is_fn() || r.is_fn()) {
                if (bin->op == BinOp::Eq) return Value::integer(l.to_display() == r.to_display() ? 1 : 0);
                if (bin->op == BinOp::Ne) return Value::integer(l.to_display() != r.to_display() ? 1 : 0);
                raise("unsupported operator on non-numbers", bin->line, bin->col);
            }

            switch (bin->op) {
                case BinOp::Add: return Value::integer(l.num + r.num);
                case BinOp::Sub: return Value::integer(l.num - r.num);
                case BinOp::Mul: return Value::integer(l.num * r.num);
                case BinOp::Div:
                    if (r.num == 0) raise("division by zero", bin->line, bin->col);
                    return Value::integer(l.num / r.num);
                case BinOp::Mod:
                    if (r.num == 0) raise("modulo by zero", bin->line, bin->col);
                    return Value::integer(l.num % r.num);
                case BinOp::Lt: return Value::integer(l.num < r.num ? 1 : 0);
                case BinOp::Gt: return Value::integer(l.num > r.num ? 1 : 0);
                case BinOp::Le: return Value::integer(l.num <= r.num ? 1 : 0);
                case BinOp::Ge: return Value::integer(l.num >= r.num ? 1 : 0);
                case BinOp::Eq: return Value::integer(l.num == r.num ? 1 : 0);
                case BinOp::Ne: return Value::integer(l.num != r.num ? 1 : 0);
                default: break;
            }
        }

        raise("internal: unknown expression node", e->line, e->col);
    }
};

const char* binop_text(BinOp op) {
    switch (op) {
        case BinOp::Add: return "+";
        case BinOp::Sub: return "-";
        case BinOp::Mul: return "*";
        case BinOp::Div: return "/";
        case BinOp::Mod: return "%";
        case BinOp::Lt: return "<";
        case BinOp::Gt: return ">";
        case BinOp::Le: return "<=";
        case BinOp::Ge: return ">=";
        case BinOp::Eq: return "==";
        case BinOp::Ne: return "!=";
        case BinOp::And: return "&&";
        case BinOp::Or: return "||";
    }
    return "?";
}

}  // namespace

bool run_program(const Program& program, RuntimeError& err) {
    Interpreter interp(program);
    return interp.run(err);
}

void dump_program(const Program& program, std::ostream& os) {
    struct Printer {
        std::ostream& os;
        void indent(int n) { os << std::string(static_cast<size_t>(n) * 2, ' '); }

        void expr(const Expr* e, int d) {
            if (auto* i = dynamic_cast<const IntLit*>(e)) { os << i->value; return; }
            if (auto* s = dynamic_cast<const StrLit*>(e)) { os << '"' << s->value << '"'; return; }
            if (auto* b = dynamic_cast<const BoolLit*>(e)) { os << (b->value ? "true" : "false"); return; }
            if (auto* v = dynamic_cast<const VarRef*>(e)) { os << v->name; return; }
            if (auto* a = dynamic_cast<const Assign*>(e)) { os << a->name << " = "; expr(a->value.get(), d); return; }
            if (auto* u = dynamic_cast<const Unary*>(e)) {
                os << (u->op == UnOp::Neg ? "-" : "!");
                expr(u->operand.get(), d);
                return;
            }
            if (auto* bin = dynamic_cast<const Binary*>(e)) {
                os << "(";
                expr(bin->lhs.get(), d);
                os << " " << binop_text(bin->op) << " ";
                expr(bin->rhs.get(), d);
                os << ")";
                return;
            }
            if (auto* ix = dynamic_cast<const Index*>(e)) {
                expr(ix->base.get(), d);
                os << "[";
                expr(ix->index.get(), d);
                os << "]";
                return;
            }
            if (auto* c = dynamic_cast<const Call*>(e)) {
                os << c->callee << "(";
                for (size_t k = 0; k < c->args.size(); ++k) {
                    if (k) os << ", ";
                    expr(c->args[k].get(), d);
                }
                os << ")";
                return;
            }
            os << "<expr>";
        }

        void fn(const FnDecl* f, int d) {
            indent(d);
            os << "fn " << f->name << "(";
            for (size_t i = 0; i < f->params.size(); ++i) {
                if (i) os << ", ";
                os << f->params[i];
                if (i < f->defaults.size() && f->defaults[i]) {
                    os << " = ";
                    expr(f->defaults[i].get(), d);
                }
            }
            os << ") {\n";
            for (const auto& st : f->body) stmt(st.get(), d + 1);
            indent(d);
            os << "}\n";
        }

        void stmt(const Stmt* s, int d) {
            indent(d);
            if (auto* l = dynamic_cast<const LetStmt*>(s)) {
                os << "let " << l->name << " = ";
                expr(l->init.get(), d);
                os << ";\n";
                return;
            }
            if (auto* fs = dynamic_cast<const FnStmt*>(s)) {
                os << "\b";
                fn(fs->fn.get(), d);
                return;
            }
            if (auto* e = dynamic_cast<const ExprStmt*>(s)) {
                expr(e->expr.get(), d);
                os << ";\n";
                return;
            }
            if (auto* p = dynamic_cast<const PrintStmt*>(s)) {
                os << "print ";
                expr(p->value.get(), d);
                os << ";\n";
                return;
            }
            if (auto* r = dynamic_cast<const ReturnStmt*>(s)) {
                os << "return";
                if (r->value) { os << " "; expr(r->value.get(), d); }
                os << ";\n";
                return;
            }
            if (dynamic_cast<const BreakStmt*>(s)) { os << "break;\n"; return; }
            if (dynamic_cast<const ContinueStmt*>(s)) { os << "continue;\n"; return; }
            if (auto* i = dynamic_cast<const IfStmt*>(s)) {
                os << "if ";
                expr(i->cond.get(), d);
                os << " {\n";
                for (const auto& st : i->then_body) stmt(st.get(), d + 1);
                indent(d);
                os << "}";
                if (!i->else_body.empty()) {
                    os << " else {\n";
                    for (const auto& st : i->else_body) stmt(st.get(), d + 1);
                    indent(d);
                    os << "}";
                }
                os << "\n";
                return;
            }
            if (auto* w = dynamic_cast<const WhileStmt*>(s)) {
                os << "while ";
                expr(w->cond.get(), d);
                os << " {\n";
                for (const auto& st : w->body) stmt(st.get(), d + 1);
                indent(d);
                os << "}\n";
                return;
            }
            if (auto* b = dynamic_cast<const BlockStmt*>(s)) {
                os << "{\n";
                for (const auto& st : b->body) stmt(st.get(), d + 1);
                indent(d);
                os << "}\n";
                return;
            }
            os << "<stmt>\n";
        }
    };

    Printer p{os};
    for (size_t k = 0; k < program.globals.size(); ++k) {
        p.stmt(program.globals[k].get(), 0);
    }
    if (!program.globals.empty() && !program.functions.empty()) os << "\n";
    for (size_t k = 0; k < program.functions.size(); ++k) {
        const auto& fn = program.functions[k];
        if (k) os << "\n";
        p.fn(fn.get(), 0);
    }
}

}  // namespace breeze
