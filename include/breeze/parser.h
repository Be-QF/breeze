// Breeze toolchain - recursive descent parser
// Part of Breeze 0.5. See LICENSE / README.md.
#pragma once

#include "breeze/ast.h"
#include "breeze/lexer.h"

#include <string>
#include <vector>

namespace breeze {

struct ParseError {
    std::string message;
    int line = 0;
    int col = 0;
};

// Parses a whole program. Returns false and fills `err` on the first syntax error.
bool parse(const std::vector<Token>& tokens, Program& out, ParseError& err);

}  // namespace breeze
