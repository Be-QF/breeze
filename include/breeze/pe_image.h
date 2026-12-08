// Breeze toolchain - minimal PE32+ (x64) image writer
// Part of Breeze 0.7. See LICENSE / README.md.
//
// Emits a console executable with:
//   .text   R-X   code, entry at RVA 0x1000
//   .rdata  RW    [0x000] stdout cell + reserved cells
//                 [0x018] program globals + string/array heap
//                 [0x400] import descriptor, ILT, IAT, hint/name table, dll name
//
// The import list is built at compile time: three runtime functions
// (GetStdHandle, WriteFile, ExitProcess) plus every `extern fn` the program
// declares. All of them come from kernel32-compatible modules; user externs
// declare their own library, and each library gets its own descriptor.
//
// No relocation table and no ASLR: the image is fixed at 0x140000000, so the
// generated code addresses its cells and the IAT with absolute constants.
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace breeze {

struct PeImportLib {
    std::string dll;                    // e.g. "kernel32.dll" / "msvcrt.dll"
    std::vector<std::string> functions; // in declaration order
};

struct PeImage {
    std::vector<uint8_t> bytes;
    uint64_t image_base = 0;
    uint64_t text_rva = 0;
    uint64_t rdata_rva = 0;
    uint64_t stdout_slot_va = 0;
    std::unordered_map<std::string, uint64_t> iat_va;  // exported name -> absolute IAT cell
};

constexpr uint64_t kPeImageBase = 0x140000000ull;
constexpr uint64_t kPeTextRva = 0x1000ull;
constexpr uint64_t kPeRdataRva = 0x2000ull;

// Plans the .rdata import area for the given libraries. Fills the absolute
// address of every IAT cell so the code generator can emit direct calls.
struct PeImportPlan {
    std::vector<PeImportLib> libs;
    std::unordered_map<std::string, uint64_t> iat_va;  // name -> absolute address
    uint32_t total_size = 0;                            // bytes used inside .rdata
};

PeImportPlan plan_pe_imports(const std::vector<PeImportLib>& libs);

// Builds a PE32+ image around `code` (+ `data` for program data at 0x18).
bool build_pe_image(const std::vector<uint8_t>& code,
                    const std::vector<uint8_t>& data,
                    const PeImportPlan& plan,
                    PeImage& out);

}  // namespace breeze
