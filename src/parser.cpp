// Breeze toolchain - parser implementation
// Part of Breeze 0.5. See LICENSE / README.md.
//
// Grammar (v0.5):
//   program    := fnDecl*
//   fnDecl     := 'fn' IDENT '(' [IDENT (',' IDENT)*] ')' block
//   block      := '{' stmt* '}'
//   stmt       := 'let' IDENT '=' expr ';'
//               | 'if' '(' expr ')' block ['else' (block | ifStmt)]
//               | 'while' '(' expr ')' block
//               | 'return' [expr] ';'
//               | 'print' expr ';'
//               | block
//               | expr ';'
//   expr       := or
//   or         := and ('||' and)*
//   and        := eq ('&&' eq)*
//   eq         := rel (('==' | '!=') rel)*
//   rel        := add (('<' | '<=' | '>' | '>=') add)*
//   add        := mul (('+' | '-') mul)*
//   mul        := unary (('*' | '/' | '%') unary)*
//   unary      := ('-' | '!') unary | postfix
//   postfix    := primary ('(' [expr (',' expr)*] ')')*
//   primary    := INT | STRING | 'true' | 'false' | IDENT | '(' expr ')'
#include "breeze/parser.h"

#include <utility>

namespace breeze {

namespace {

class Parser {
public:
    Parser(const std::vector<Token>& tokens) : toks_(tokens) {}

    bool run(Program& out, ParseError& err) {
        while (!at(Tok::End)) {
            if (at(Tok::KwExtern)) {
                auto ext = parse_extern(err);
                if (!ext) return false;
                out.externs.push_back(std::move(ext));
                continue;
            }
            // Top-level `let` declares a global, evaluated before main().
            if (at(Tok::KwLet)) {
                auto s = parse_stmt(err);
                if (!s) return false;
                out.globals.push_back(std::move(s));
                continue;
            }
            auto fn = parse_fn(err);
            if (!fn) return false;
            out.functions.push_back(std::move(fn));
        }
        if (out.functions.empty()) return fail(err, cur(), "expected at least one 'fn' declaration");
        return true;
    }

private:
    const std::vector<Token>& toks_;
    size_t pos_ = 0;
    int loop_depth_ = 0;   // for compile-time break/continue checks

    const Token& cur() const { return toks_[pos_]; }
    const Token& peek(size_t k = 1) const {
        size_t i = pos_ + k;
        return i < toks_.size() ? toks_[i] : toks_.back();
    }
    bool at(Tok kind) const { return cur().kind == kind; }
    void advance() { if (pos_ + 1 < toks_.size()) ++pos_; }

    bool fail(ParseError& err, const Token& t, const std::string& msg) {
        err.message = msg + ", found " + std::string(token_name(t.kind));
        if (t.kind == Tok::Ident || t.kind == Tok::Int || t.kind == Tok::Str) {
            err.message += " '" + t.text + "'";
        }
        err.line = t.line;
        err.col = t.col;
        return false;
    }

    bool expect(Tok kind, ParseError& err, const char* what) {
        if (at(kind)) { advance(); return true; }
        return fail(err, cur(), std::string("expected ") + what);
    }

    std::unique_ptr<ExternDecl> parse_extern(ParseError& err) {
        const Token& kw = cur();
        advance();  // extern
        if (!expect(Tok::KwFn, err, "'fn'")) return nullptr;
        if (!at(Tok::Ident)) { fail(err, cur(), "expected foreign function name"); return nullptr; }
        auto ext = std::make_unique<ExternDecl>();
        ext->name = cur().text;
        ext->line = kw.line;
        ext->col = kw.col;
        advance();
        if (!expect(Tok::LParen, err, "'('")) return nullptr;
        if (!at(Tok::RParen)) {
            for (;;) {
                if (!at(Tok::Ident)) { fail(err, cur(), "expected parameter name"); return nullptr; }
                ext->params.push_back(cur().text);
                advance();
                if (at(Tok::Comma)) { advance(); continue; }
                break;
            }
        }
        if (!expect(Tok::RParen, err, "')'")) return nullptr;
        if (!at(Tok::Ident) || cur().text != "from") {
            fail(err, cur(), "expected 'from'");
            return nullptr;
        }
        advance();
        if (!at(Tok::Str)) { fail(err, cur(), "expected library name string"); return nullptr; }
        ext->lib = cur().text;
        advance();
        if (!expect(Tok::Semi, err, "';'")) return nullptr;
        return ext;
    }

    std::unique_ptr<FnDecl> parse_fn(ParseError& err) {
        if (!expect(Tok::KwFn, err, "'fn'")) return nullptr;
        if (!at(Tok::Ident)) { fail(err, cur(), "expected function name"); return nullptr; }
        auto fn = std::make_unique<FnDecl>();
        fn->name = cur().text;
        fn->line = cur().line;
        fn->col = cur().col;
        advance();

        if (!expect(Tok::LParen, err, "'('")) return nullptr;
        bool seen_default = false;
        if (!at(Tok::RParen)) {
            for (;;) {
                if (!at(Tok::Ident)) { fail(err, cur(), "expected parameter name"); return nullptr; }
                fn->params.push_back(cur().text);
                advance();
                ExprPtr def;
                if (at(Tok::Assign)) {
                    const Token& eq = cur();
                    advance();
                    def = parse_expr(err);
                    if (!def) return nullptr;
                    seen_default = true;
                    (void)eq;
                } else if (seen_default) {
                    fail(err, cur(), "parameter without default after one with default");
                    return nullptr;
                }
                fn->defaults.push_back(std::move(def));
                if (at(Tok::Comma)) { advance(); continue; }
                break;
            }
        }
        if (!expect(Tok::RParen, err, "')'")) return nullptr;

        if (!parse_block(fn->body, err)) return nullptr;
        return fn;
    }

    bool parse_block(std::vector<StmtPtr>& out, ParseError& err) {
        if (!expect(Tok::LBrace, err, "'{'")) return false;
        while (!at(Tok::RBrace)) {
            if (at(Tok::End)) return fail(err, cur(), "unexpected end of file inside block");
            auto s = parse_stmt(err);
            if (!s) return false;
            out.push_back(std::move(s));
        }
        return expect(Tok::RBrace, err, "'}'");
    }

    StmtPtr parse_stmt(ParseError& err) {
        const Token& t = cur();

        if (t.kind == Tok::KwFn) {
            auto s = std::make_unique<FnStmt>();
            s->line = t.line;
            s->col = t.col;
            s->fn = parse_fn(err);
            if (!s->fn) return nullptr;
            return s;
        }

        if (t.kind == Tok::KwLet) {
            advance();
            if (!at(Tok::Ident)) { fail(err, cur(), "expected variable name"); return nullptr; }
            auto s = std::make_unique<LetStmt>();
            s->line = t.line;
            s->col = t.col;
            s->name = cur().text;
            advance();
            if (!expect(Tok::Assign, err, "'='")) return nullptr;
            s->init = parse_expr(err);
            if (!s->init) return nullptr;
            if (!expect(Tok::Semi, err, "';'")) return nullptr;
            return s;
        }

        if (t.kind == Tok::KwIf) {
            advance();
            if (!expect(Tok::LParen, err, "'('")) return nullptr;
            auto s = std::make_unique<IfStmt>();
            s->line = t.line;
            s->col = t.col;
            s->cond = parse_expr(err);
            if (!s->cond) return nullptr;
            if (!expect(Tok::RParen, err, "')'")) return nullptr;
            if (!parse_block(s->then_body, err)) return nullptr;
            if (at(Tok::KwElse)) {
                advance();
                if (at(Tok::KwIf)) {
                    auto nested = parse_stmt(err);
                    if (!nested) return nullptr;
                    s->else_body.push_back(std::move(nested));
                } else {
                    if (!parse_block(s->else_body, err)) return nullptr;
                }
            }
            return s;
        }

        if (t.kind == Tok::KwBreak || t.kind == Tok::KwContinue) {
            if (loop_depth_ == 0) {
                fail(err, t, std::string("'") + (t.kind == Tok::KwBreak ? "break" : "continue") +
                                 "' outside of a loop");
                return nullptr;
            }
            StmtPtr s;
            if (t.kind == Tok::KwBreak) {
                s = std::make_unique<BreakStmt>();
            } else {
                s = std::make_unique<ContinueStmt>();
            }
            s->line = t.line;
            s->col = t.col;
            advance();
            if (!expect(Tok::Semi, err, "';'")) return nullptr;
            return s;
        }

        if (t.kind == Tok::KwWhile) {
            advance();
            if (!expect(Tok::LParen, err, "'('")) return nullptr;
            auto s = std::make_unique<WhileStmt>();
            s->line = t.line;
            s->col = t.col;
            s->cond = parse_expr(err);
            if (!s->cond) return nullptr;
            if (!expect(Tok::RParen, err, "')'")) return nullptr;
            ++loop_depth_;
            const bool ok = parse_block(s->body, err);
            --loop_depth_;
            if (!ok) return nullptr;
            return s;
        }

        if (t.kind == Tok::KwReturn) {
            advance();
            auto s = std::make_unique<ReturnStmt>();
            s->line = t.line;
            s->col = t.col;
            if (!at(Tok::Semi)) {
                s->value = parse_expr(err);
                if (!s->value) return nullptr;
            }
            if (!expect(Tok::Semi, err, "';'")) return nullptr;
            return s;
        }

        if (t.kind == Tok::KwPrint) {
            advance();
            auto s = std::make_unique<PrintStmt>();
            s->line = t.line;
            s->col = t.col;
            bool paren = at(Tok::LParen);
            if (paren) advance();
            s->value = parse_expr(err);
            if (!s->value) return nullptr;
            if (paren && !expect(Tok::RParen, err, "')'")) return nullptr;
            if (!expect(Tok::Semi, err, "';'")) return nullptr;
            return s;
        }

        if (t.kind == Tok::LBrace) {
            auto s = std::make_unique<BlockStmt>();
            s->line = t.line;
            s->col = t.col;
            if (!parse_block(s->body, err)) return nullptr;
            return s;
        }

        auto e = parse_expr(err);
        if (!e) return nullptr;

        // `a[i] = value` : turn the parsed Index into an IndexAssign
        if (at(Tok::Assign)) {
            if (auto* ix = dynamic_cast<Index*>(e.get())) {
                advance();  // '='
                auto ia = std::make_unique<IndexAssign>();
                ia->line = ix->line;
                ia->col = ix->col;
                ia->base = std::move(ix->base);
                ia->index = std::move(ix->index);
                ia->value = parse_expr(err);
                if (!ia->value) return nullptr;
                e = std::move(ia);
            }
        }

        auto s = std::make_unique<ExprStmt>();
        s->line = t.line;
        s->col = t.col;
        s->expr = std::move(e);
        if (!expect(Tok::Semi, err, "';'")) return nullptr;
        return s;
    }

    ExprPtr parse_expr(ParseError& err) { return parse_or(err); }

    ExprPtr parse_or(ParseError& err) {
        auto lhs = parse_and(err);
        if (!lhs) return nullptr;
        while (at(Tok::OrOr)) {
            auto node = std::make_unique<Binary>();
            node->op = BinOp::Or;
            node->line = cur().line;
            node->col = cur().col;
            node->lhs = std::move(lhs);
            advance();
            node->rhs = parse_and(err);
            if (!node->rhs) return nullptr;
            lhs = std::move(node);
        }
        return lhs;
    }

    ExprPtr parse_and(ParseError& err) {
        auto lhs = parse_eq(err);
        if (!lhs) return nullptr;
        while (at(Tok::AndAnd)) {
            auto node = std::make_unique<Binary>();
            node->op = BinOp::And;
            node->line = cur().line;
            node->col = cur().col;
            node->lhs = std::move(lhs);
            advance();
            node->rhs = parse_eq(err);
            if (!node->rhs) return nullptr;
            lhs = std::move(node);
        }
        return lhs;
    }

    ExprPtr parse_eq(ParseError& err) {
        auto lhs = parse_rel(err);
        if (!lhs) return nullptr;
        while (at(Tok::EqEq) || at(Tok::Ne)) {
            BinOp op = at(Tok::EqEq) ? BinOp::Eq : BinOp::Ne;
            auto node = std::make_unique<Binary>();
            node->op = op;
            node->line = cur().line;
            node->col = cur().col;
            node->lhs = std::move(lhs);
            advance();
            node->rhs = parse_rel(err);
            if (!node->rhs) return nullptr;
            lhs = std::move(node);
        }
        return lhs;
    }

    ExprPtr parse_rel(ParseError& err) {
        auto lhs = parse_add(err);
        if (!lhs) return nullptr;
        for (;;) {
            BinOp op;
            if (at(Tok::Lt)) op = BinOp::Lt;
            else if (at(Tok::Le)) op = BinOp::Le;
            else if (at(Tok::Gt)) op = BinOp::Gt;
            else if (at(Tok::Ge)) op = BinOp::Ge;
            else break;
            auto node = std::make_unique<Binary>();
            node->op = op;
            node->line = cur().line;
            node->col = cur().col;
            node->lhs = std::move(lhs);
            advance();
            node->rhs = parse_add(err);
            if (!node->rhs) return nullptr;
            lhs = std::move(node);
        }
        return lhs;
    }

    ExprPtr parse_add(ParseError& err) {
        auto lhs = parse_mul(err);
        if (!lhs) return nullptr;
        while (at(Tok::Plus) || at(Tok::Minus)) {
            BinOp op = at(Tok::Plus) ? BinOp::Add : BinOp::Sub;
            auto node = std::make_unique<Binary>();
            node->op = op;
            node->line = cur().line;
            node->col = cur().col;
            node->lhs = std::move(lhs);
            advance();
            node->rhs = parse_mul(err);
            if (!node->rhs) return nullptr;
            lhs = std::move(node);
        }
        return lhs;
    }

    ExprPtr parse_mul(ParseError& err) {
        auto lhs = parse_unary(err);
        if (!lhs) return nullptr;
        while (at(Tok::Star) || at(Tok::Slash) || at(Tok::Percent)) {
            BinOp op = at(Tok::Star) ? BinOp::Mul : (at(Tok::Slash) ? BinOp::Div : BinOp::Mod);
            auto node = std::make_unique<Binary>();
            node->op = op;
            node->line = cur().line;
            node->col = cur().col;
            node->lhs = std::move(lhs);
            advance();
            node->rhs = parse_unary(err);
            if (!node->rhs) return nullptr;
            lhs = std::move(node);
        }
        return lhs;
    }

    ExprPtr parse_unary(ParseError& err) {
        if (at(Tok::Minus) || at(Tok::Bang)) {
            UnOp op = at(Tok::Minus) ? UnOp::Neg : UnOp::Not;
            auto node = std::make_unique<Unary>();
            node->op = op;
            node->line = cur().line;
            node->col = cur().col;
            advance();
            node->operand = parse_unary(err);
            if (!node->operand) return nullptr;
            return node;
        }
        return parse_postfix(err);
    }

    ExprPtr parse_postfix(ParseError& err) {
        auto e = parse_primary(err);
        if (!e) return nullptr;
        for (;;) {
            if (at(Tok::LParen)) {
                // Only a bare identifier can be called: copy it into a Call node.
                auto* v = dynamic_cast<VarRef*>(e.get());
                if (!v) {
                    fail(err, cur(), "only named functions can be called");
                    return nullptr;
                }
                std::string name = v->name;
                auto call = std::make_unique<Call>();
                call->line = e->line;
                call->col = e->col;
                call->callee = std::move(name);
                advance();  // '('
                if (!at(Tok::RParen)) {
                    for (;;) {
                        auto arg = parse_expr(err);
                        if (!arg) return nullptr;
                        call->args.push_back(std::move(arg));
                        if (at(Tok::Comma)) { advance(); continue; }
                        break;
                    }
                }
                if (!expect(Tok::RParen, err, "')'")) return nullptr;
                e = std::move(call);
                continue;
            }
            if (at(Tok::LBracket)) {
                auto idx = std::make_unique<Index>();
                idx->line = cur().line;
                idx->col = cur().col;
                idx->base = std::move(e);
                advance();  // '['
                idx->index = parse_expr(err);
                if (!idx->index) return nullptr;
                if (!expect(Tok::RBracket, err, "']'")) return nullptr;
                e = std::move(idx);
                continue;
            }
            break;
        }
        return e;
    }

    ExprPtr parse_primary(ParseError& err) {
        const Token& t = cur();

        if (t.kind == Tok::Int) {
            auto e = std::make_unique<IntLit>();
            e->value = t.ival;
            e->line = t.line;
            e->col = t.col;
            advance();
            return e;
        }
        if (t.kind == Tok::Str) {
            auto e = std::make_unique<StrLit>();
            e->value = t.text;
            e->line = t.line;
            e->col = t.col;
            advance();
            return e;
        }
        if (t.kind == Tok::KwTrue || t.kind == Tok::KwFalse) {
            auto e = std::make_unique<BoolLit>();
            e->value = (t.kind == Tok::KwTrue);
            e->line = t.line;
            e->col = t.col;
            advance();
            return e;
        }
        if (t.kind == Tok::Ident) {
            // assignment?
            if (peek().kind == Tok::Assign) {
                auto a = std::make_unique<Assign>();
                a->name = t.text;
                a->line = t.line;
                a->col = t.col;
                advance();  // ident
                advance();  // '='
                a->value = parse_expr(err);
                if (!a->value) return nullptr;
                return a;
            }
            auto v = std::make_unique<VarRef>();
            v->name = t.text;
            v->line = t.line;
            v->col = t.col;
            advance();
            return v;
        }
        if (t.kind == Tok::LBracket) {
            auto arr = std::make_unique<ArrayLit>();
            arr->line = t.line;
            arr->col = t.col;
            advance();  // '['
            if (!at(Tok::RBracket)) {
                for (;;) {
                    auto el = parse_expr(err);
                    if (!el) return nullptr;
                    arr->elements.push_back(std::move(el));
                    if (at(Tok::Comma)) { advance(); continue; }
                    break;
                }
            }
            if (!expect(Tok::RBracket, err, "']'")) return nullptr;
            return arr;
        }
        if (t.kind == Tok::LParen) {
            advance();
            auto e = parse_expr(err);
            if (!e) return nullptr;
            if (!expect(Tok::RParen, err, "')'")) return nullptr;
            return e;
        }

        fail(err, t, "expected expression");
        return nullptr;
    }
};

}  // namespace

bool parse(const std::vector<Token>& tokens, Program& out, ParseError& err) {
    Parser p(tokens);
    return p.run(out, err);
}

}  // namespace breeze
