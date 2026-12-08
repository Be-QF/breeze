// Breeze toolchain - minimal PE32+ (x64) image writer
// Part of Breeze 0.6. See LICENSE / README.md.
//
// Emits a console executable with:
//   .text   R-X   code, entry at RVA 0x1000
//   .rdata  RW    [0x000] stdout cell + reserved cell
//                 [0x010] program globals
//                 [0x400] import descriptor (kernel32: GetStdHandle, WriteFile)
//                 [0x428] ILT, [0x438] IAT, then hint/name + dll name
//
// No relocation table and no ASLR: the image is fixed at 0x140000000, so the
// generated code can address its own cells and the IAT with absolute constants.
// That is exactly what makes this writer small and predictable.
#pragma once

#include <cstdint>
#include <vector>

namespace breeze {

struct PeImage {
    std::vector<uint8_t> bytes;
    uint64_t image_base = 0;
    uint64_t text_rva = 0;
    uint64_t rdata_rva = 0;
    uint64_t stdout_slot_va = 0;    // 8-byte cell the startup stub writes the handle into
    uint64_t getstd_iat_va = 0;     // IAT entry for GetStdHandle
    uint64_t writefile_iat_va = 0;  // IAT entry for WriteFile
    uint64_t exit_iat_va = 0;       // IAT entry for ExitProcess
};

constexpr uint64_t kPeImageBase = 0x140000000ull;
constexpr uint64_t kPeTextRva = 0x1000ull;
constexpr uint64_t kPeRdataRva = 0x2000ull;
constexpr uint64_t kPeGlobalsRva = kPeRdataRva + 0x10ull;  // first global slot

// Builds a PE32+ image around `code`. The code's entry point must be at offset 0.
bool build_pe_image(const std::vector<uint8_t>& code,
                   const std::vector<uint8_t>& data,
                   PeImage& out);

}  // namespace breeze
