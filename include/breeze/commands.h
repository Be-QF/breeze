// Breeze toolchain - public command surface
// Part of Breeze 0.5. See LICENSE / README.md.
#pragma once

#include "breeze/ast.h"

#include <string>

// --- file helpers -----------------------------------------------------------
std::string read_file(const std::string& path);

// --- bytecode layer (assembly dialect, .bz opcode files) --------------------
void cmd_run(const std::string& path);      // interpret .bz (semantic ground truth)
void cmd_asm(const std::string& path);      // assemble .bz -> .bin
void cmd_dis(const std::string& path);      // disassemble .bin
void cmd_compile(const std::string& path);  // Breeze -> C++ -> native EXE
bool cmd_flame(const std::string& path);    // JIT: Breeze -> x86-64 machine code (false = rejected)
void run_repl();                            // interactive REPL

// --- source language layer (.bz source, v0.5 grammar) ----------------------
bool load_program_file(const std::string& path, breeze::Program& program);  // shared front-end
bool cmd_eval(const std::string& path);     // tree-walking reference interpreter
bool cmd_ast(const std::string& path);      // dump the AST
bool cmd_jit(const std::string& path);      // native x86-64 backend, JIT execution
bool cmd_build(const std::string& path);    // native x86-64 backend, standalone .exe
