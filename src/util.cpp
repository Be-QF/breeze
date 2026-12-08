// Breeze toolchain - file helpers
// Part of Breeze 0.4.0. See LICENSE / README.md.

#include "breeze/commands.h"

#include <fstream>
#include <sstream>
#include <stdexcept>


std::string read_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Cannot open file: " + path);
    std::ostringstream ss; ss << f.rdbuf(); return ss.str();
}
