// Breeze toolchain - lexer for the source language
// Part of Breeze 0.5. See LICENSE / README.md.
#pragma once

#include <string>
#include <vector>

namespace breeze {

enum class Tok {
    End,
    Ident,
    Int,
    Str,

    // keywords
    KwFn, KwLet, KwIf, KwElse, KwWhile, KwReturn, KwPrint, KwBreak, KwContinue, KwExtern,
    KwTrue, KwFalse,

    // punctuation
    LParen, RParen, LBrace, RBrace, LBracket, RBracket, Comma, Semi,
    Plus, Minus, Star, Slash, Percent,
    Lt, Gt, Le, Ge, EqEq, Ne, Assign,
    AndAnd, OrOr, Bang,
};

struct Token {
    Tok kind = Tok::End;
    std::string text;
    long long ival = 0;
    int line = 0;
    int col = 0;
};

struct LexError {
    std::string message;
    int line = 0;
    int col = 0;
};

// Tokenize a whole file. Returns false and fills `err` on the first bad byte.
bool lex(const std::string& source, std::vector<Token>& out, LexError& err);

const char* token_name(Tok kind);

}  // namespace breeze
