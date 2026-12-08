// Breeze toolchain - AST (source language, not assembly)
// Part of Breeze 0.5. See LICENSE / README.md.
//
// The assembly dialect (.bz, opcode level) stays as the "raw" layer: it is what
// the interpreter, the assembler and Flame speak, and it is the target of
// bootstrap. This AST is the *product* layer that compiles down to it.
#pragma once

#include <memory>
#include <string>
#include <vector>

namespace breeze {

struct Expr;
struct Stmt;

using ExprPtr = std::unique_ptr<Expr>;
using StmtPtr = std::unique_ptr<Stmt>;

enum class BinOp {
    Add, Sub, Mul, Div, Mod,
    Lt, Gt, Le, Ge, Eq, Ne,
    And, Or,
};

enum class UnOp { Neg, Not };

struct Expr {
    int line = 0;
    int col = 0;
    virtual ~Expr() = default;
};
using ExprBase = Expr;

struct IntLit : Expr { long long value = 0; };
struct StrLit : Expr { std::string value; };
struct BoolLit : Expr { bool value = false; };
struct VarRef : Expr { std::string name; };
struct Unary : Expr { UnOp op = UnOp::Neg; ExprPtr operand; };
struct Binary : Expr { BinOp op = BinOp::Add; ExprPtr lhs; ExprPtr rhs; };
struct Assign : Expr { std::string name; ExprPtr value; };
struct Call : Expr { std::string callee; std::vector<ExprPtr> args; };
struct Index : Expr { ExprPtr base; ExprPtr index; };
struct ArrayLit : Expr { std::vector<ExprPtr> elements; };
struct IndexAssign : Expr { ExprPtr base; ExprPtr index; ExprPtr value; };

struct Stmt {
    int line = 0;
    int col = 0;
    virtual ~Stmt() = default;
};

struct LetStmt : Stmt { std::string name; ExprPtr init; };
struct ExprStmt : Stmt { ExprPtr expr; };
struct IfStmt : Stmt { ExprPtr cond; std::vector<StmtPtr> then_body; std::vector<StmtPtr> else_body; };
struct WhileStmt : Stmt { ExprPtr cond; std::vector<StmtPtr> body; };
struct ReturnStmt : Stmt { ExprPtr value; };
struct BlockStmt : Stmt { std::vector<StmtPtr> body; };
struct PrintStmt : Stmt { ExprPtr value; };
struct BreakStmt : Stmt {};
struct ContinueStmt : Stmt {};

struct FnDecl {
    std::string name;
    std::vector<std::string> params;
    std::vector<ExprPtr> defaults;   // parallel to params; nullptr = required argument
    std::vector<StmtPtr> body;
    int line = 0;
    int col = 0;
};

struct FnStmt : Stmt { std::unique_ptr<FnDecl> fn; };

// extern fn name(a, b) from "lib.dll";   -> FFI declaration (interpreter only)
struct ExternDecl {
    std::string name;
    std::vector<std::string> params;
    std::string lib;
    int line = 0;
    int col = 0;
};

struct Program {
    std::vector<std::unique_ptr<ExternDecl>> externs;
    std::vector<StmtPtr> globals;   // top-level `let`, evaluated before main()
    std::vector<std::unique_ptr<FnDecl>> functions;
};

}  // namespace breeze
