// Breeze toolchain - command line entry point
// Part of Breeze 0.5. See LICENSE / README.md.
//
// Exit codes:
//   0  success
//   1  usage error (unknown command / missing argument)
//   2  source or file error (assembly, lexing, parsing, file not found)
//   3  execution error (runtime error, or Flame JIT rejected the program)

#include "breeze/commands.h"
#include "breeze/version.h"

#include <exception>
#include <iostream>
#include <string>

namespace {

void print_usage(std::ostream& os) {
    os << "Breeze " BREEZE_VERSION_STRING " - a small self-hosting language toolchain\n"
          "\n"
          "Usage:\n"
          "  breeze                      start the REPL\n"
          "  breeze <command> <file>     run a command on a source or binary file\n"
          "\n"
          "Source language:\n"
          "  eval     <file.bz>    run the high level language (reference interpreter)\n"
          "  ast      <file.bz>    dump the syntax tree\n"
          "  jit      <file.bz>    compile to x86-64 and run (v0.6)\n"
          "  build    <file.bz>    emit a standalone .exe (no linker)\n"
          "\n"
          "Bytecode layer:\n"
          "  run      <file.bz>    interpret the assembly dialect\n"
          "  flame    <file.bz>    JIT-compile to x86-64 machine code and execute\n"
          "  asm      <file.bz>    assemble to <file>.bin\n"
          "  dis      <file.bin>   disassemble\n"
          "  compile  <file.bz>    translate to C++ (then build with g++)\n"
          "  repl                  start the interactive REPL\n"
          "\n"
          "Options:\n"
          "  -h, --help            show this help\n"
          "  -v, --version         show version\n"
          "\n"
          "Exit codes:\n"
          "  0  success\n"
          "  1  usage error (unknown command / missing argument)\n"
          "  2  source or file error\n"
          "  3  execution error (runtime failure or rejected by a backend)\n"
          "\n"
          "Examples:\n"
          "  breeze                                   interactive REPL\n"
          "  breeze eval  examples\\lang\\fib.bz       run the reference interpreter\n"
          "  breeze jit   examples\\lang\\fib.bz       compile to x86-64 and run\n"
          "  breeze build examples\\bench\\fib30.bz    emit a standalone .exe\n";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 2) {
        std::string first = argv[1];
        if (first == "-h" || first == "--help" || first == "help") {
            print_usage(std::cout);
            return 0;
        }
        if (first == "-v" || first == "--version" || first == "version") {
            std::cout << "breeze " BREEZE_VERSION_STRING "\n";
            return 0;
        }
        if (first == "repl") {
            run_repl();
            return 0;
        }
    }

    if (argc == 1) {
        run_repl();
        return 0;
    }

    if (argc < 3) {
        std::cerr << "breeze: missing <file> for command '" << argv[1] << "'\n\n";
        print_usage(std::cerr);
        return 1;
    }

    const std::string cmd = argv[1];
    const std::string path = argv[2];

    try {
        if (cmd == "eval")           return cmd_eval(path) ? 0 : 2;
        else if (cmd == "ast")       return cmd_ast(path) ? 0 : 2;
        else if (cmd == "jit")       return cmd_jit(path) ? 0 : 3;
        else if (cmd == "build")     return cmd_build(path) ? 0 : 3;
        else if (cmd == "run")       cmd_run(path);
        else if (cmd == "asm")       cmd_asm(path);
        else if (cmd == "dis")       cmd_dis(path);
        else if (cmd == "compile")   cmd_compile(path);
        else if (cmd == "flame")     return cmd_flame(path) ? 0 : 3;
        else {
            std::cerr << "breeze: unknown command '" << cmd << "'\n\n";
            print_usage(std::cerr);
            return 1;
        }
    } catch (const std::exception& e) {
        std::cerr << "breeze: " << e.what() << "\n";
        return 2;
    }
    return 0;
}
