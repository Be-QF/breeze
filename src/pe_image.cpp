// Breeze toolchain - PE32+ writer implementation
// Part of Breeze 0.6. See LICENSE / README.md.
#include "breeze/pe_image.h"

#include <algorithm>
#include <cstring>
#include <string>

namespace breeze {

namespace {

constexpr uint32_t kFileAlign = 0x200;
constexpr uint32_t kSectionAlign = 0x1000;
constexpr uint32_t kHeadersSize = 0x200;

// .rdata layout inside the image (offsets are from the section start):
//   0x000  stdout cell (8) + reserved (8)
//   0x010  program globals
//   0x400  import descriptor (2 x 20)
//   0x428  ILT   (2 thunks + terminator = 24 bytes)
//   0x440  IAT   (2 thunks + terminator = 24 bytes)   <- no overlap with ILT
//   0x458  hint/name GetStdHandle
//   0x468  hint/name WriteFile
//   0x474  "kernel32.dll"
constexpr uint32_t kRdataImportDesc = 0x400;
constexpr uint32_t kRdataIlt = 0x428;        // 3 thunks + terminator = 32
constexpr uint32_t kRdataIat = 0x448;        // 3 thunks + terminator = 32
constexpr uint32_t kRdataHintGetstd = 0x468;
constexpr uint32_t kRdataHintWritefile = 0x478;
constexpr uint32_t kRdataHintExit = 0x488;
constexpr uint32_t kRdataDllName = 0x498;
constexpr uint32_t kRdataSize = 0x2000;  // data + imports + concat/array heap

inline uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1) & ~(a - 1); }

void put16(std::vector<uint8_t>& b, size_t at, uint16_t v) {
    b[at] = static_cast<uint8_t>(v & 0xFF);
    b[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}
void put32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFF);
}
void put64(std::vector<uint8_t>& b, size_t at, uint64_t v) {
    for (int i = 0; i < 8; ++i) b[at + i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFF);
}
void put_bytes(std::vector<uint8_t>& b, size_t at, const void* src, size_t n) {
    std::memcpy(b.data() + at, src, n);
}

}  // namespace

bool build_pe_image(const std::vector<uint8_t>& code,
                   const std::vector<uint8_t>& data,
                   PeImage& out) {
    if (code.empty()) return false;
    if (code.size() > kSectionAlign) return false;  // one page of code is plenty for now

    const uint32_t text_raw_size = align_up(static_cast<uint32_t>(code.size()), kFileAlign);
    const uint32_t text_raw_off = kHeadersSize;
    const uint32_t rdata_raw_off = text_raw_off + text_raw_size;
    const uint32_t rdata_raw_size = align_up(kRdataSize, kFileAlign);
    const uint32_t file_size = rdata_raw_off + rdata_raw_size;

    std::vector<uint8_t> img(file_size, 0);

    // ---------------- DOS header ----------------
    img[0] = 'M';
    img[1] = 'Z';
    put16(img, 0x3C, 0x40);  // e_lfanew

    // ---------------- PE signature ----------------
    const size_t pe = 0x40;
    img[pe + 0] = 'P';
    img[pe + 1] = 'E';
    img[pe + 2] = 0;
    img[pe + 3] = 0;

    // ---------------- COFF header ----------------
    const size_t coff = pe + 4;
    put16(img, coff + 0, 0x8664);   // Machine = x64
    put16(img, coff + 2, 2);        // NumberOfSections
    put32(img, coff + 4, 0);        // TimeDateStamp
    put32(img, coff + 8, 0);        // PointerToSymbolTable
    put32(img, coff + 12, 0);       // NumberOfSymbols
    put16(img, coff + 16, 240);     // SizeOfOptionalHeader (PE32+)
    put16(img, coff + 18, 0x0022);  // EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE

    // ---------------- Optional header (PE32+) ----------------
    const size_t opt = coff + 20;
    put16(img, opt + 0, 0x20B);                 // Magic = PE32+
    img[opt + 2] = 1;                           // MajorLinkerVersion
    put32(img, opt + 4, text_raw_size);         // SizeOfCode
    put32(img, opt + 8, rdata_raw_size);        // SizeOfInitializedData
    put32(img, opt + 12, 0);                    // SizeOfUninitializedData
    put32(img, opt + 16, static_cast<uint32_t>(kPeTextRva));  // AddressOfEntryPoint
    put32(img, opt + 20, static_cast<uint32_t>(kPeTextRva));  // BaseOfCode
    // ImageBase at opt+24 (8 bytes)
    put64(img, opt + 24, kPeImageBase);
    put32(img, opt + 32, kSectionAlign);
    put32(img, opt + 36, kFileAlign);
    put16(img, opt + 40, 6);      // MajorOperatingSystemVersion
    put16(img, opt + 42, 0);      // Minor
    put16(img, opt + 44, 0);      // MajorImageVersion
    put16(img, opt + 46, 0);      // MinorImageVersion
    put16(img, opt + 48, 6);      // MajorSubsystemVersion
    put16(img, opt + 50, 0);      // MinorSubsystemVersion
    put32(img, opt + 52, 0);      // Win32VersionValue
    const uint32_t image_size = align_up(
        static_cast<uint32_t>(kPeRdataRva) + kRdataSize, kSectionAlign);
    put32(img, opt + 56, image_size);            // SizeOfImage
    put32(img, opt + 60, kHeadersSize);          // SizeOfHeaders
    put32(img, opt + 64, 0);                     // CheckSum
    put16(img, opt + 68, 3);                     // Subsystem = console
    put16(img, opt + 70, 0);                     // DllCharacteristics: no ASLR
    put64(img, opt + 72, 0x100000);              // SizeOfStackReserve
    put64(img, opt + 80, 0x1000);                // SizeOfStackCommit
    put64(img, opt + 88, 0x100000);              // SizeOfHeapReserve
    put64(img, opt + 96, 0x1000);                // SizeOfHeapCommit
    put32(img, opt + 104, 0);                    // LoaderFlags
    put32(img, opt + 108, 16);                   // NumberOfRvaAndSizes

    // DataDirectory: index 1 = import table
    const size_t dd = opt + 112;
    put32(img, dd + 1 * 8 + 0, static_cast<uint32_t>(kPeRdataRva + kRdataImportDesc));
    put32(img, dd + 1 * 8 + 4, 40);  // 2 descriptors

    // ---------------- Section headers ----------------
    const size_t sec = opt + 240;

    auto section = [&](size_t at, const char* name, uint32_t vsize, uint32_t rva,
                       uint32_t raw_size, uint32_t raw_off, uint32_t chars) {
        std::memset(img.data() + at, 0, 8);
        std::memcpy(img.data() + at, name, std::min<size_t>(std::strlen(name), 8));
        put32(img, at + 8, vsize);                 // VirtualSize
        put32(img, at + 12, rva);                  // VirtualAddress
        put32(img, at + 16, raw_size);             // SizeOfRawData
        put32(img, at + 20, raw_off);              // PointerToRawData
        put32(img, at + 24, 0);                    // PointerToRelocations
        put32(img, at + 28, 0);                    // PointerToLinenumbers
        put16(img, at + 32, 0);                    // NumberOfRelocations
        put16(img, at + 34, 0);                    // NumberOfLinenumbers
        put32(img, at + 36, chars);                // Characteristics
    };

    section(sec, ".text", static_cast<uint32_t>(code.size()),
            static_cast<uint32_t>(kPeTextRva), text_raw_size, text_raw_off,
            0x60000020);  // CODE | EXECUTE | READ
    section(sec + 40, ".rdata", kRdataSize, static_cast<uint32_t>(kPeRdataRva), rdata_raw_size,
            rdata_raw_off, 0xC0000040);  // INITIALIZED_DATA | READ | WRITE

    // ---------------- .text ----------------
    put_bytes(img, text_raw_off, code.data(), code.size());

    // ---------------- .rdata ----------------
    const size_t rd = rdata_raw_off;

    // Program data (globals + string pool) starts after the 16-byte slot area.
    if (data.size() + 0x18 > kRdataImportDesc) return false;  // would collide with imports
    if (!data.empty()) put_bytes(img, rd + 0x18, data.data(), data.size());
    const uint64_t base = kPeImageBase;
    const uint64_t rdata_va = base + kPeRdataRva;

    // import descriptor[0]
    const size_t d0 = rd + kRdataImportDesc;
    put32(img, d0 + 0, static_cast<uint32_t>(kPeRdataRva + kRdataIlt));   // OriginalFirstThunk
    put32(img, d0 + 4, 0);                                               // TimeDateStamp
    put32(img, d0 + 8, 0);                                               // ForwarderChain
    put32(img, d0 + 12, static_cast<uint32_t>(kPeRdataRva + kRdataDllName));  // Name
    put32(img, d0 + 16, static_cast<uint32_t>(kPeRdataRva + kRdataIat));  // FirstThunk
    // descriptor[1] stays all zeros (terminator)

    // ILT + IAT: GetStdHandle first, WriteFile second
    const uint32_t hint_getstd = static_cast<uint32_t>(kPeRdataRva + kRdataHintGetstd);
    const uint32_t hint_writefile = static_cast<uint32_t>(kPeRdataRva + kRdataHintWritefile);

    const uint32_t hint_exit = static_cast<uint32_t>(kPeRdataRva + kRdataHintExit);

    put64(img, rd + kRdataIlt + 0, hint_getstd);
    put64(img, rd + kRdataIlt + 8, hint_writefile);
    put64(img, rd + kRdataIlt + 16, hint_exit);
    put64(img, rd + kRdataIlt + 24, 0);

    put64(img, rd + kRdataIat + 0, hint_getstd);
    put64(img, rd + kRdataIat + 8, hint_writefile);
    put64(img, rd + kRdataIat + 16, hint_exit);
    put64(img, rd + kRdataIat + 24, 0);

    // hint/name entries: WORD hint + ASCII name + NUL
    {
        size_t p = rd + kRdataHintGetstd;
        put16(img, p, 0);
        const char* n = "GetStdHandle";
        std::memcpy(img.data() + p + 2, n, std::strlen(n) + 1);
    }
    {
        size_t p = rd + kRdataHintWritefile;
        put16(img, p, 0);
        const char* n = "WriteFile";
        std::memcpy(img.data() + p + 2, n, std::strlen(n) + 1);
    }
    {
        size_t p = rd + kRdataHintExit;
        put16(img, p, 0);
        const char* n = "ExitProcess";
        std::memcpy(img.data() + p + 2, n, std::strlen(n) + 1);
    }
    {
        size_t p = rd + kRdataDllName;
        const char* n = "kernel32.dll";
        std::memcpy(img.data() + p, n, std::strlen(n) + 1);
    }

    out.bytes = std::move(img);
    out.image_base = base;
    out.text_rva = kPeTextRva;
    out.rdata_rva = kPeRdataRva;
    out.stdout_slot_va = rdata_va;                                    // .rdata + 0x000
    out.getstd_iat_va = rdata_va + kRdataIat;                         // IAT[0]
    out.writefile_iat_va = rdata_va + kRdataIat + 8;                  // IAT[1]
    out.exit_iat_va = rdata_va + kRdataIat + 16;                      // IAT[2]
    return true;
}

}  // namespace breeze
