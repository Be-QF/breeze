// Breeze toolchain - lexer implementation
// Part of Breeze 0.5. See LICENSE / README.md.
#include "breeze/lexer.h"

#include <cctype>
#include <unordered_map>

namespace breeze {

namespace {

struct Kw { const char* text; Tok kind; };

const Kw kKeywords[] = {
    {"fn", Tok::KwFn},
    {"let", Tok::KwLet},
    {"if", Tok::KwIf},
    {"else", Tok::KwElse},
    {"while", Tok::KwWhile},
    {"return", Tok::KwReturn},
    {"print", Tok::KwPrint},
    {"break", Tok::KwBreak},
    {"continue", Tok::KwContinue},
    {"extern", Tok::KwExtern},
    // 中文别名（同义关键字，不改变语义）
    {"\xE5\x87\xBD\xE6\x95\xB0", Tok::KwFn},          // 函数
    {"\xE8\xAE\xA9", Tok::KwLet},                          // 让
    {"\xE5\xA6\x82\xE6\x9E\x9C", Tok::KwIf},            // 如果
    {"\xE5\x90\xA6\xE5\x88\x99", Tok::KwElse},          // 否则
    {"\xE5\xBD\x93", Tok::KwWhile},                        // 当
    {"\xE8\xBF\x94\xE5\x9B\x9E", Tok::KwReturn},        // 返回
    {"\xE6\x89\x93\xE5\x8D\xB0", Tok::KwPrint},         // 打印
    {"\xE7\x9C\x9F", Tok::KwTrue},                         // 真
    {"\xE5\x81\x87", Tok::KwFalse},                        // 假
    {"\xE8\xB7\xB3\xE5\x87\xBA", Tok::KwBreak},         // 跳出
    {"\xE7\xBB\xA7\xE7\xBB\xAD", Tok::KwContinue},      // 继续
    {"true", Tok::KwTrue},
    {"false", Tok::KwFalse},
};

bool is_ident_start(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    // UTF-8 lead/continuation bytes are accepted so non-ASCII identifiers work.
    return std::isalpha(u) || c == '_' || u >= 0x80;
}
bool is_ident_char(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '_' || u >= 0x80;
}

// Full-width punctuation, so Chinese source reads naturally.
struct PunctSeq { const char* seq; Tok kind; };
const PunctSeq kFullWidthPunct[] = {
    {"\xEF\xBC\x8C", Tok::Comma},   // ，
    {"\xEF\xBC\x9B", Tok::Semi},    // ；
    {"\xEF\xBC\x88", Tok::LParen},  // （
    {"\xEF\xBC\x89", Tok::RParen},  // ）
    {"\xEF\xBD\x9B", Tok::LBrace},  // ｛
    {"\xEF\xBD\x9D", Tok::RBrace},  // ｝
};

}  // namespace

const char* token_name(Tok kind) {
    switch (kind) {
        case Tok::End: return "<eof>";
        case Tok::Ident: return "identifier";
        case Tok::Int: return "integer";
        case Tok::Str: return "string";
        case Tok::KwFn: return "'fn'";
        case Tok::KwLet: return "'let'";
        case Tok::KwIf: return "'if'";
        case Tok::KwElse: return "'else'";
        case Tok::KwWhile: return "'while'";
        case Tok::KwReturn: return "'return'";
        case Tok::KwPrint: return "'print'";
        case Tok::KwBreak: return "'break'";
        case Tok::KwContinue: return "'continue'";
        case Tok::KwExtern: return "'extern'";
        case Tok::KwTrue: return "'true'";
        case Tok::KwFalse: return "'false'";
        case Tok::LParen: return "'('";
        case Tok::RParen: return "')'";
        case Tok::LBrace: return "'{'";
        case Tok::LBracket: return "'['";
        case Tok::RBracket: return "']'";
        case Tok::RBrace: return "'}'";
        case Tok::Comma: return "','";
        case Tok::Semi: return "';'";
        case Tok::Plus: return "'+'";
        case Tok::Minus: return "'-'";
        case Tok::Star: return "'*'";
        case Tok::Slash: return "'/'";
        case Tok::Percent: return "'%'";
        case Tok::Lt: return "'<'";
        case Tok::Gt: return "'>'";
        case Tok::Le: return "'<='";
        case Tok::Ge: return "'>='";
        case Tok::EqEq: return "'=='";
        case Tok::Ne: return "'!='";
        case Tok::Assign: return "'='";
        case Tok::AndAnd: return "'&&'";
        case Tok::OrOr: return "'||'";
        case Tok::Bang: return "'!'";
    }
    return "?";
}

bool lex(const std::string& src, std::vector<Token>& out, LexError& err) {
    size_t i = 0;
    int line = 1;
    int col = 1;
    const size_t n = src.size();

    auto advance = [&](size_t k = 1) {
        for (size_t j = 0; j < k && i < n; ++j) {
            if (src[i] == '\n') { ++line; col = 1; }
            else { ++col; }
            ++i;
        }
    };
    auto make = [&](Tok kind, std::string text, int l, int c) {
        Token t;
        t.kind = kind;
        t.text = std::move(text);
        t.line = l;
        t.col = c;
        out.push_back(std::move(t));
    };
    auto fail = [&](const std::string& msg, int l, int c) {
        err.message = msg;
        err.line = l;
        err.col = c;
        return false;
    };

    while (i < n) {
        char c = src[i];

        // whitespace
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { advance(); continue; }

        // line comments: // ... and # ...
        if (c == '/' && i + 1 < n && src[i + 1] == '/') {
            while (i < n && src[i] != '\n') advance();
            continue;
        }
        if (c == '#') {
            while (i < n && src[i] != '\n') advance();
            continue;
        }

        // block comment: /* ... */
        if (c == '/' && i + 1 < n && src[i + 1] == '*') {
            int sl = line, sc = col;
            advance(2);
            bool closed = false;
            while (i < n) {
                if (src[i] == '*' && i + 1 < n && src[i + 1] == '/') { advance(2); closed = true; break; }
                advance();
            }
            if (!closed) return fail("unterminated block comment", sl, sc);
            continue;
        }

        const int tl = line, tc = col;

        // full-width punctuation (UTF-8, 3 bytes each)
        if (static_cast<unsigned char>(c) >= 0x80) {
            bool matched = false;
            for (const auto& ps : kFullWidthPunct) {
                if (i + 2 < n && src[i] == ps.seq[0] && src[i + 1] == ps.seq[1] &&
                    src[i + 2] == ps.seq[2]) {
                    make(ps.kind, std::string(ps.seq, 3), tl, tc);
                    advance(3);
                    matched = true;
                    break;
                }
            }
            if (matched) continue;
        }

        // identifier / keyword
        if (is_ident_start(c)) {
            size_t start = i;
            while (i < n && is_ident_char(src[i])) advance();
            std::string word = src.substr(start, i - start);
            Tok kind = Tok::Ident;
            for (const auto& kw : kKeywords) {
                if (word == kw.text) { kind = kw.kind; break; }
            }
            make(kind, word, tl, tc);
            continue;
        }

        // number
        if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t start = i;
            while (i < n && std::isdigit(static_cast<unsigned char>(src[i]))) advance();
            std::string digits = src.substr(start, i - start);
            Token t;
            t.kind = Tok::Int;
            t.text = digits;
            t.line = tl;
            t.col = tc;
            try {
                t.ival = std::stoll(digits);
            } catch (...) {
                return fail("integer literal out of range: " + digits, tl, tc);
            }
            out.push_back(std::move(t));
            continue;
        }

        // string
        if (c == '"') {
            advance();
            std::string value;
            bool closed = false;
            while (i < n) {
                char ch = src[i];
                if (ch == '"') { advance(); closed = true; break; }
                if (ch == '\n') return fail("unterminated string literal", tl, tc);
                if (ch == '\\' && i + 1 < n) {
                    advance();
                    char e = src[i];
                    switch (e) {
                        case 'n': value.push_back('\n'); break;
                        case 't': value.push_back('\t'); break;
                        case 'r': value.push_back('\r'); break;
                        case '\\': value.push_back('\\'); break;
                        case '"': value.push_back('"'); break;
                        case '0': value.push_back('\0'); break;
                        default: return fail(std::string("unknown escape \\") + e, tl, tc);
                    }
                    advance();
                    continue;
                }
                value.push_back(ch);
                advance();
            }
            if (!closed) return fail("unterminated string literal", tl, tc);
            Token t;
            t.kind = Tok::Str;
            t.text = value;
            t.line = tl;
            t.col = tc;
            out.push_back(std::move(t));
            continue;
        }

        // operators / punctuation
        auto two = [&](char a, char b, Tok kind) -> bool {
            if (i + 1 < n && src[i] == a && src[i + 1] == b) {
                make(kind, std::string{a, b}, tl, tc);
                advance(2);
                return true;
            }
            return false;
        };

        if (two('=', '=', Tok::EqEq)) continue;
        if (two('!', '=', Tok::Ne)) continue;
        if (two('<', '=', Tok::Le)) continue;
        if (two('>', '=', Tok::Ge)) continue;
        if (two('&', '&', Tok::AndAnd)) continue;
        if (two('|', '|', Tok::OrOr)) continue;

        switch (c) {
            case '(': make(Tok::LParen, "(", tl, tc); advance(); continue;
            case ')': make(Tok::RParen, ")", tl, tc); advance(); continue;
            case '{': make(Tok::LBrace, "{", tl, tc); advance(); continue;
            case '[': make(Tok::LBracket, "[", tl, tc); advance(); continue;
            case ']': make(Tok::RBracket, "]", tl, tc); advance(); continue;
            case '}': make(Tok::RBrace, "}", tl, tc); advance(); continue;
            case ',': make(Tok::Comma, ",", tl, tc); advance(); continue;
            case ';': make(Tok::Semi, ";", tl, tc); advance(); continue;
            case '+': make(Tok::Plus, "+", tl, tc); advance(); continue;
            case '-': make(Tok::Minus, "-", tl, tc); advance(); continue;
            case '*': make(Tok::Star, "*", tl, tc); advance(); continue;
            case '/': make(Tok::Slash, "/", tl, tc); advance(); continue;
            case '%': make(Tok::Percent, "%", tl, tc); advance(); continue;
            case '<': make(Tok::Lt, "<", tl, tc); advance(); continue;
            case '>': make(Tok::Gt, ">", tl, tc); advance(); continue;
            case '=': make(Tok::Assign, "=", tl, tc); advance(); continue;
            case '!': make(Tok::Bang, "!", tl, tc); advance(); continue;
            default: break;
        }

        return fail(std::string("unexpected character '") + c + "'", tl, tc);
    }

    Token eof;
    eof.kind = Tok::End;
    eof.line = line;
    eof.col = col;
    out.push_back(eof);
    return true;
}

}  // namespace breeze
