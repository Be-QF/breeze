// Breeze toolchain - source-language commands (eval / ast)
// Part of Breeze 0.5. See LICENSE / README.md.
#include "breeze/commands.h"
#include "breeze/interp.h"
#include "breeze/lexer.h"
#include "breeze/parser.h"

#include <exception>
#include <iostream>
#include <vector>

// Loads, lexes and parses a source file. Diagnostics are printed in the
// standard `file:line:col: error: ...` form so editors and CI can parse them.
// Public so other backends (Flame, x64) share exactly one front-end.
bool load_program_file(const std::string& path, breeze::Program& program) {
    std::string source;
    try {
        source = read_file(path);
    } catch (const std::exception& e) {
        std::cerr << "breeze: " << e.what() << "\n";
        return false;
    }

    std::vector<breeze::Token> tokens;
    breeze::LexError le;
    if (!breeze::lex(source, tokens, le)) {
        std::cerr << path << ":" << le.line << ":" << le.col << ": error: " << le.message << "\n";
        return false;
    }

    breeze::ParseError pe;
    if (!breeze::parse(tokens, program, pe)) {
        std::cerr << path << ":" << pe.line << ":" << pe.col << ": error: " << pe.message << "\n";
        return false;
    }
    return true;
}

bool cmd_eval(const std::string& path) {
    breeze::Program program;
    if (!load_program_file(path, program)) return false;

    breeze::RuntimeError re;
    if (!breeze::run_program(program, re)) {
        std::cerr << path << ":" << re.line << ":" << re.col << ": runtime error: " << re.message
                  << "\n";
        return false;
    }
    return true;
}

bool cmd_ast(const std::string& path) {
    breeze::Program program;
    if (!load_program_file(path, program)) return false;
    breeze::dump_program(program, std::cout);
    return true;
}
