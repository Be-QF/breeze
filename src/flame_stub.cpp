// Breeze toolchain - Flame backend stub for non-Windows hosts
// Part of Breeze 0.4.0. See LICENSE / README.md.
//
// The JIT emits x86-64 machine code and calls WriteFile for output, both via
// Win32. Porting it means: mmap(PROT_EXEC) instead of VirtualAlloc, write(2)
// instead of WriteFile, and the SysV register mapping instead of Win64.
// Until then the rest of the toolchain (run / asm / dis / compile) stays usable.

#include "breeze/commands.h"

#include <iostream>

bool cmd_flame(const std::string&) {
    std::cerr << "breeze: Flame JIT is not available on this platform yet "
                 "(only the Windows x86-64 backend is implemented)\n";
    return false;
}
