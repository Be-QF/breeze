// Breeze toolchain - interactive REPL
// Part of Breeze 0.8. See LICENSE / README.md.
//
// Defaults to the source language: a bare statement like `print(1 + 2);` is
// wrapped in `fn main() { ... }` and run through the reference interpreter.
// If the input parses as neither a source program nor a wrapped snippet, it is
// handed to the bytecode assembler, so the old assembly REPL still works.
#include "breeze/breeze.h"
#include "breeze/commands.h"
#include "breeze/interp.h"
#include "breeze/lexer.h"
#include "breeze/parser.h"

#include <iostream>
#include <string>
#include <vector>

namespace {

bool run_source(const std::string& text) {
    // A complete program declares `fn`; otherwise treat the input as statements.
    const bool complete = text.find("fn ") != std::string::npos;
    const std::string program = complete ? text : ("fn main() {\n" + text + "\n}\n");

    std::vector<breeze::Token> tokens;
    breeze::LexError le;
    if (!breeze::lex(program, tokens, le)) {
        std::cerr << ":" << le.line << ":" << le.col << ": error: " << le.message << "\n";
        return false;
    }
    breeze::Program ast;
    breeze::ParseError pe;
    if (!breeze::parse(tokens, ast, pe)) {
        std::cerr << ":" << pe.line << ":" << pe.col << ": error: " << pe.message << "\n";
        return false;
    }
    breeze::RuntimeError re;
    if (!breeze::run_program(ast, re)) {
        std::cerr << ":" << re.line << ":" << re.col << ": runtime error: " << re.message << "\n";
        return false;
    }
    return true;
}

bool run_assembly(const std::string& text) {
    try {
        auto r = assemble(text);
        VM vm;
        vm.load(r.code, r.data);
        vm.run();
        std::cout << "\n[finished: steps=" << vm.steps << "]\n";
        return true;
    } catch (const std::exception& e) {
        std::cerr << "assembly error: " << e.what() << "\n";
        return false;
    }
}

}  // namespace

void run_repl() {
    std::cout << "Breeze REPL  (source language)\n";
    std::cout << "  print(1 + 2);        -> runs immediately\n";
    std::cout << "  fn main() { ... }    -> whole programs accepted\n";
    std::cout << "  :asm                 -> switch to the bytecode dialect\n";
    std::cout << "  exit                 -> quit\n\n";

    bool asm_mode = false;
    std::string source;

    for (;;) {
        std::cout << (source.empty() ? (asm_mode ? "bz> " : "bz> ") : "... ");
        std::cout.flush();
        std::string line;
        if (!std::getline(std::cin, line)) break;

        if (line == "exit" || line == "quit") break;
        if (line == ":asm") { asm_mode = true; std::cout << "[assembly mode]\n"; continue; }
        if (line == ":lang") { asm_mode = false; std::cout << "[source mode]\n"; continue; }

        if (line.empty()) {
            if (source.empty()) continue;
            const bool ok = asm_mode ? run_assembly(source) : run_source(source);
            if (!ok && !asm_mode) {
                // last resort: maybe it was assembly
                run_assembly(source);
            }
            std::cout << "\n";
            source.clear();
        } else {
            source += line + "\n";
        }
    }
    std::cout << "bye\n";
}
