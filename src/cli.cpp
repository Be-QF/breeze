// Breeze toolchain - interpreter-facing commands (run / asm / dis)
// Part of Breeze 0.4.0. See LICENSE / README.md.

#include "breeze/breeze.h"
#include "breeze/commands.h"

#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <vector>


void cmd_run(const std::string& path) {
    auto r = assemble(read_file(path));
    std::cout << "Assemble: " << path << " -> code " << r.code.size()
              << " bytes, data " << r.data.size() << " bytes, "
              << r.symbols.size() << " labels\n";
    VM vm; vm.load(r.code, r.data); vm.run();
    std::cout << "\nExecution finished: PC=0x" << std::hex << std::setw(4) << std::setfill('0')
              << vm.pc << std::dec << ", steps=" << vm.steps << "\n";
    for (int i = 0; i < 8; i++)
        std::cout << "  R" << i << " = " << vm.regs[i] << " (0x"
                  << std::hex << std::setw(4) << std::setfill('0')
                  << vm.regs[i] << std::dec << ")\n";
}

void cmd_asm(const std::string& path) {
    auto r = assemble(read_file(path));
    std::string out = path.substr(0, path.rfind('.')) + ".bin";
    std::ofstream f(out, std::ios::binary);
    f.write((const char*)r.code.data(), r.code.size());
    f.write((const char*)r.data.data(), r.data.size());
    std::cout << "Generated: " << out << " (code " << r.code.size()
              << " + data " << r.data.size() << " = "
              << r.code.size() + r.data.size() << " bytes)\n";
}

void cmd_dis(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open file: " + path);
    std::vector<uint8_t> code((std::istreambuf_iterator<char>(f)),
                              std::istreambuf_iterator<char>());
    std::cout << disassemble(code);
}
