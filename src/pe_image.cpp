// Breeze toolchain - PE32+ writer implementation
// Part of Breeze 0.7. See LICENSE / README.md.
#include "breeze/pe_image.h"

#include <algorithm>
#include <cstring>

namespace breeze {

namespace {

constexpr uint32_t kFileAlign = 0x200;
constexpr uint32_t kSectionAlign = 0x1000;
constexpr uint32_t kHeadersSize = 0x200;
constexpr uint32_t kImportStart = 0x400;   // inside .rdata
constexpr uint32_t kRdataSize = 0x4000;    // data + imports + heap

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

}  // namespace

PeImportPlan plan_pe_imports(const std::vector<PeImportLib>& libs) {
    PeImportPlan plan;
    plan.libs = libs;

    // descriptor table: one 20-byte entry per library + terminator
    uint32_t off = kImportStart;
    const uint32_t desc_bytes = static_cast<uint32_t>((libs.size() + 1) * 20);
    uint32_t cursor = off + desc_bytes;

    // First pass: ILT/IAT sizes per library
    std::vector<uint32_t> ilt_rva(libs.size(), 0), iat_rva(libs.size(), 0);
    for (size_t i = 0; i < libs.size(); ++i) {
        ilt_rva[i] = cursor;
        cursor += static_cast<uint32_t>((libs[i].functions.size() + 1) * 8);
    }
    for (size_t i = 0; i < libs.size(); ++i) {
        iat_rva[i] = cursor;
        cursor += static_cast<uint32_t>((libs[i].functions.size() + 1) * 8);
    }

    // hint/name entries
    std::vector<std::vector<uint32_t>> hint_rva(libs.size());
    for (size_t i = 0; i < libs.size(); ++i) {
        hint_rva[i].resize(libs[i].functions.size());
        for (size_t k = 0; k < libs[i].functions.size(); ++k) {
            hint_rva[i][k] = cursor;
            cursor += 2 + static_cast<uint32_t>(libs[i].functions[k].size()) + 1;
            if (cursor & 1) ++cursor;  // keep entries WORD aligned
        }
    }

    // dll names
    std::vector<uint32_t> dll_rva(libs.size(), 0);
    for (size_t i = 0; i < libs.size(); ++i) {
        dll_rva[i] = cursor;
        cursor += static_cast<uint32_t>(libs[i].dll.size()) + 1;
    }

    plan.total_size = cursor - kImportStart;

    // publish absolute IAT addresses
    for (size_t i = 0; i < libs.size(); ++i) {
        for (size_t k = 0; k < libs[i].functions.size(); ++k) {
            plan.iat_va[libs[i].functions[k]] =
                kPeImageBase + kPeRdataRva + iat_rva[i] + static_cast<uint32_t>(k * 8);
        }
    }

    // remember the RVAs for the writer via a side channel inside plan.libs order
    // (writer recomputes them deterministically, so nothing else is needed)
    return plan;
}

bool build_pe_image(const std::vector<uint8_t>& code,
                    const std::vector<uint8_t>& data,
                    const PeImportPlan& plan,
                    PeImage& out) {
    if (code.empty()) return false;
    if (code.size() > kSectionAlign) return false;

    const uint32_t text_raw_size = align_up(static_cast<uint32_t>(code.size()), kFileAlign);
    const uint32_t text_raw_off = kHeadersSize;
    const uint32_t rdata_raw_off = text_raw_off + text_raw_size;
    const uint32_t rdata_raw_size = align_up(kRdataSize, kFileAlign);
    const uint32_t file_size = rdata_raw_off + rdata_raw_size;

    std::vector<uint8_t> img(file_size, 0);

    // ---------------- DOS header ----------------
    img[0] = 'M';
    img[1] = 'Z';
    put16(img, 0x3C, 0x40);

    // ---------------- PE signature ----------------
    const size_t pe = 0x40;
    img[pe + 0] = 'P';
    img[pe + 1] = 'E';

    // ---------------- COFF header ----------------
    const size_t coff = pe + 4;
    put16(img, coff + 0, 0x8664);
    put16(img, coff + 2, 2);
    put16(img, coff + 16, 240);
    put16(img, coff + 18, 0x0022);

    // ---------------- Optional header ----------------
    const size_t opt = coff + 20;
    put16(img, opt + 0, 0x20B);
    img[opt + 2] = 1;
    put32(img, opt + 4, text_raw_size);
    put32(img, opt + 8, rdata_raw_size);
    put32(img, opt + 16, static_cast<uint32_t>(kPeTextRva));
    put32(img, opt + 20, static_cast<uint32_t>(kPeTextRva));
    put64(img, opt + 24, kPeImageBase);
    put32(img, opt + 32, kSectionAlign);
    put32(img, opt + 36, kFileAlign);
    put16(img, opt + 40, 6);
    put16(img, opt + 48, 6);
    const uint32_t image_size = align_up(
        static_cast<uint32_t>(kPeRdataRva) + kRdataSize, kSectionAlign);
    put32(img, opt + 56, image_size);
    put32(img, opt + 60, kHeadersSize);
    put16(img, opt + 68, 3);
    put16(img, opt + 70, 0);
    put64(img, opt + 72, 0x100000);
    put64(img, opt + 80, 0x1000);
    put64(img, opt + 88, 0x100000);
    put64(img, opt + 96, 0x1000);
    put32(img, opt + 108, 16);

    // DataDirectory[1] = import table
    const size_t dd = opt + 112;
    put32(img, dd + 8, static_cast<uint32_t>(kPeRdataRva + kImportStart));
    put32(img, dd + 12, 40 + static_cast<uint32_t>(plan.total_size));

    // ---------------- Section headers ----------------
    const size_t sec = opt + 240;
    auto section = [&](size_t at, const char* name, uint32_t vsize, uint32_t rva,
                       uint32_t raw_size, uint32_t raw_off, uint32_t chars) {
        std::memset(img.data() + at, 0, 40);
        std::memcpy(img.data() + at, name, std::min<size_t>(std::strlen(name), 8));
        put32(img, at + 8, vsize);
        put32(img, at + 12, rva);
        put32(img, at + 16, raw_size);
        put32(img, at + 20, raw_off);
        put32(img, at + 36, chars);
    };
    section(sec, ".text", static_cast<uint32_t>(code.size()),
            static_cast<uint32_t>(kPeTextRva), text_raw_size, text_raw_off, 0x60000020);
    section(sec + 40, ".rdata", kRdataSize, static_cast<uint32_t>(kPeRdataRva),
            rdata_raw_size, rdata_raw_off, 0xC0000040);

    // ---------------- .text ----------------
    std::memcpy(img.data() + text_raw_off, code.data(), code.size());

    // ---------------- .rdata ----------------
    const size_t rd = rdata_raw_off;
    if (data.size() + 0x18 > kImportStart) return false;
    if (!data.empty()) std::memcpy(img.data() + rd + 0x18, data.data(), data.size());

    // Recompute the layout exactly like plan_pe_imports did.
    const size_t nlibs = plan.libs.size();
    const uint32_t desc_base = kImportStart;
    uint32_t cursor = desc_base + static_cast<uint32_t>((nlibs + 1) * 20);
    std::vector<uint32_t> ilt_rva(nlibs), iat_rva(nlibs);
    for (size_t i = 0; i < nlibs; ++i) {
        ilt_rva[i] = cursor;
        cursor += static_cast<uint32_t>((plan.libs[i].functions.size() + 1) * 8);
    }
    for (size_t i = 0; i < nlibs; ++i) {
        iat_rva[i] = cursor;
        cursor += static_cast<uint32_t>((plan.libs[i].functions.size() + 1) * 8);
    }
    std::vector<std::vector<uint32_t>> hint_rva(nlibs);
    for (size_t i = 0; i < nlibs; ++i) {
        hint_rva[i].resize(plan.libs[i].functions.size());
        for (size_t k = 0; k < plan.libs[i].functions.size(); ++k) {
            hint_rva[i][k] = cursor;
            cursor += 2 + static_cast<uint32_t>(plan.libs[i].functions[k].size()) + 1;
            if (cursor & 1) ++cursor;
        }
    }
    std::vector<uint32_t> dll_rva(nlibs);
    for (size_t i = 0; i < nlibs; ++i) {
        dll_rva[i] = cursor;
        cursor += static_cast<uint32_t>(plan.libs[i].dll.size()) + 1;
    }

    // NOTE: the plan's offsets are relative to the start of .rdata (kImportStart
    // onwards), so mapping to a file offset is a plain addition.
    auto rva_to_off = [&](uint32_t off_in_rdata) -> size_t {
        return rd + off_in_rdata;
    };

    for (size_t i = 0; i < nlibs; ++i) {
        const size_t d = rva_to_off(desc_base + static_cast<uint32_t>(i * 20));
        put32(img, d + 0, static_cast<uint32_t>(kPeRdataRva + ilt_rva[i]));
        put32(img, d + 4, 0);
        put32(img, d + 8, 0);
        put32(img, d + 12, static_cast<uint32_t>(kPeRdataRva + dll_rva[i]));
        put32(img, d + 16, static_cast<uint32_t>(kPeRdataRva + iat_rva[i]));

        for (size_t k = 0; k < plan.libs[i].functions.size(); ++k) {
            const uint32_t hint_abs = static_cast<uint32_t>(kPeRdataRva + hint_rva[i][k]);
            put64(img, rva_to_off(ilt_rva[i]) + k * 8, hint_abs);
            put64(img, rva_to_off(iat_rva[i]) + k * 8, hint_abs);
        }
        // terminators are already zero

        for (size_t k = 0; k < plan.libs[i].functions.size(); ++k) {
            const size_t hp = rva_to_off(hint_rva[i][k]);
            put16(img, hp, 0);
            const std::string& fn = plan.libs[i].functions[k];
            std::memcpy(img.data() + hp + 2, fn.c_str(), fn.size() + 1);
        }
        const size_t dp = rva_to_off(dll_rva[i]);
        std::memcpy(img.data() + dp, plan.libs[i].dll.c_str(), plan.libs[i].dll.size() + 1);
    }

    out.bytes = std::move(img);
    out.image_base = kPeImageBase;
    out.text_rva = kPeTextRva;
    out.rdata_rva = kPeRdataRva;
    out.stdout_slot_va = kPeImageBase + kPeRdataRva;
    out.iat_va = plan.iat_va;
    return true;
}

}  // namespace breeze
