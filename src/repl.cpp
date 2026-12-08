// Breeze toolchain - interactive REPL
// Part of Breeze 0.4.0. See LICENSE / README.md.

#include "breeze/breeze.h"
#include "breeze/commands.h"

#include <iostream>
#include <string>


void run_repl() {
    std::cout << "Breeze REPL v0.3\n";
    std::cout << "Enter assembly code, leave an empty line to execute. Type 'exit' to quit.\n\n";
    std::string line, source;
    while (true) {
        std::cout << (source.empty() ? "bz> " : "... ");
        std::getline(std::cin, line);

        if (line == "exit" || line == "quit") break;

        if (line.empty()) {
            if (source.empty()) continue;
            try {
                auto r = assemble(source);
                VM vm; vm.load(r.code, r.data); vm.run();
                std::cout << "\n[Finished: steps=" << vm.steps << "]\n\n";
            } catch (const std::exception& e) {
                std::cerr << "Error: " << e.what() << "\n\n";
            }
            source.clear();
        } else {
            source += line + "\n";
        }
    }
}
