// Breeze toolchain - reference interpreter for the source language
// Part of Breeze 0.5. See LICENSE / README.md.
//
// This is the semantic ground truth for the high level language: whatever
// `breeze eval` prints is the definition of correct. Flame and the AOT path are
// validated against it, exactly like `breeze run` is the truth for the bytecode
// layer.
#pragma once

#include "breeze/ast.h"

#include <string>

namespace breeze {

struct RuntimeError {
    std::string message;
    int line = 0;
    int col = 0;
};

// Executes `program`, starting at fn main(). Returns false and fills `err`
// on the first runtime error.
bool run_program(const Program& program, RuntimeError& err);

// Prints the AST in a stable, diff-friendly form (used by `breeze ast`).
void dump_program(const Program& program, std::ostream& os);

}  // namespace breeze
