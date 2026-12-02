// Texture storage layout (docs/NVN.md, N4): how many bytes of a memory pool an NVN texture occupies, and how it is
// aligned. The SDK driver computes this through its device's surface-layout object, which only its own
// nvnDeviceInitialize (talking to the GPU kernel driver) sets up, so we compute it here: Maxwell block-linear.
//
// Format facts come from the driver's own format table (sdk+0xd34198 in SDK 16.2, 0x30 bytes per NVNformat):
//   word 2: block width (byte 0), block height (byte 1); word 4: bytes per block (byte 0).
// Block linear: the image is cut into GOBs of 64 bytes x 8 rows; GOBs stack vertically into blocks of
// 1..16 GOBs (the block height, picked per mip level from the level's height); a level's rows of blocks are
// 64-byte aligned in width and block-aligned in height. Pre-tiled data (BNTX) is laid out the same way, so the
// sizes must not come out smaller than the real driver's.
#include <algorithm>
#include <array>

#include "nvn.h"

namespace nx::nvn {

namespace {

constexpr uint64_t kFormatTable = 0xd34198;  // in sdk (SDK 16.2: Wonder)
constexpr uint32_t kFormatCount = 0xd0;
constexpr uint32_t kFormatEntry = 0x30;

struct FormatInfo {
    uint32_t block_w = 1, block_h = 1, bytes = 4;
};

// The table moves with the SDK (P5R's 13.3.2 has it at sdk+0xcd0d90; 0xd34198 is past the end of that module, and
// every format came out 1x1, 4 bytes). It is found by its entries: R8 (0x1) 1x1 of 1 byte, BC3 (0x44) 4x4 of 16,
// ASTC 12x12 (0x86) 12x12. Wonder's offset is tried first.
bool format_table_at(const LoadedModule& m, uint64_t off) {
    if (off + uint64_t(kFormatCount) * kFormatEntry > m.size) return false;
    auto word = [&](uint32_t format, int k) {
        return reinterpret_cast<const uint32_t*>(m.base + off + uint64_t(format) * kFormatEntry)[k];
    };
    return (word(0x1, 2) & 0xFFFF) == 0x0101 && (word(0x1, 4) & 0xFF) == 1 && (word(0x44, 2) & 0xFFFF) == 0x0404 &&
           (word(0x44, 4) & 0xFF) == 16 && (word(0x86, 2) & 0xFFFF) == 0x0C0C;
}

uint64_t format_table() {
    const LoadedModule* m = module_at(find_symbol("nvnBootstrapLoader"));
    if (!m) return 0;
    if (format_table_at(*m, kFormatTable)) return m->base + kFormatTable;
    for (uint64_t off = 0; off + uint64_t(kFormatCount) * kFormatEntry <= m->size; off += 4)
        if (format_table_at(*m, off)) {
            log("nvn: format table at %s", describe(m->base + off).c_str());
            return m->base + off;
        }
    log("nvn: sdk format table not found; using built-in NVN format table");
    return 0;
}

FormatInfo fallback_format_info(uint32_t format) {
    if (format >= 0x79 && format <= 0x94) {
        static constexpr std::array<std::pair<uint32_t, uint32_t>, 14> kAstcBlocks = {{
            {4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6},
            {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12},
        }};
        uint32_t idx = format <= 0x86 ? (format - 0x79) : (format - 0x87);
        auto [bw, bh] = kAstcBlocks[idx];
        return {bw, bh, 16};
    }
    if (format >= 0x41 && format <= 0x50) {
        bool b8 = format == 0x41 || format == 0x42 || format == 0x45 || format == 0x46 ||
                  format == 0x49 || format == 0x4a;
        return {4, 4, b8 ? 8u : 16u};
    }
    if ((format >= 0x01 && format <= 0x04) || format == 0x31) return {1, 1, 1};
    if ((format >= 0x05 && format <= 0x09) || (format >= 0x0d && format <= 0x10) ||
        format == 0x32 || (format >= 0x39 && format <= 0x3c) || (format >= 0x95 && format <= 0x98))
        return {1, 1, 2};
    if (format >= 0x19 && format <= 0x1c) return {1, 1, 3};
    if ((format >= 0x0a && format <= 0x0c) || (format >= 0x11 && format <= 0x15) ||
        (format >= 0x25 && format <= 0x28) || (format >= 0x33 && format <= 0x35) ||
        format == 0x37 || format == 0x38 || (format >= 0x3d && format <= 0x40) ||
        (format >= 0x99 && format <= 0x9c))
        return {1, 1, 4};
    if (format >= 0x1d && format <= 0x21) return {1, 1, 6};
    if ((format >= 0x16 && format <= 0x18) || (format >= 0x29 && format <= 0x2d) || format == 0x36)
        return {1, 1, 8};
    if (format >= 0x22 && format <= 0x24) return {1, 1, 12};
    if (format >= 0x2e && format <= 0x30) return {1, 1, 16};
    static bool logged[0x100] = {};
    if (format < 0x100 && !logged[format]) {
        logged[format] = true;
        log("nvn: unknown format %#x in built-in layout table, defaulting to 1x1 4 bytes", format);
    }
    return {1, 1, 4};
}

FormatInfo format_info(uint32_t format) {
    static const uint64_t table = format_table();
    if (!table || format >= kFormatCount) return fallback_format_info(format);
    const uint32_t* e = reinterpret_cast<const uint32_t*>(table + uint64_t(format) * kFormatEntry);
    uint32_t bw = e[2] & 0xFF, bh = (e[2] >> 8) & 0xFF, bytes = e[4] & 0xFF;
    return (bw && bh && bytes) ? FormatInfo{bw, bh, bytes} : fallback_format_info(format);
}

uint32_t div_up(uint32_t a, uint32_t b) { return (a + b - 1) / b; }

// Block height in GOBs for a level `rows` block rows tall: the smallest power of two >= rows / 8, at most 16.
uint32_t block_height_gobs(uint32_t rows) {
    uint32_t gobs = div_up(rows, 8), h = 1;
    while (h < gobs && h < 16) h <<= 1;
    return h;
}

struct Layout {
    uint64_t size = 0, alignment = 512;
};

Layout compute(CPU& c, uint64_t builder) {
    uint32_t format = uint32_t(driver(c, "nvnTextureBuilderGetFormat", {builder}));
    uint32_t width = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetWidth", {builder})));
    uint32_t height = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetHeight", {builder})));
    uint32_t depth = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetDepth", {builder})));
    uint32_t levels = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetLevels", {builder})));
    uint32_t samples = std::max<uint32_t>(1, uint32_t(driver(c, "nvnTextureBuilderGetSamples", {builder})));
    uint32_t stride = uint32_t(driver(c, "nvnTextureBuilderGetStride", {builder}));
    uint32_t flags = uint32_t(driver(c, "nvnTextureBuilderGetFlags", {builder}));
    // A cube map's six faces are layers its builder's depth does not count (nvnTextureBuilderSetSize2D); the SDK
    // driver sizes six. With one, NieR's environment cube maps were refused at upload (storage for one face, the
    // layout needing six) and stayed empty: the flight units and the enemies, lit by them, came out black.
    if (driver(c, "nvnTextureBuilderGetTarget", {builder}) == 8 && depth < 6) depth = 6;  // NVN_TEXTURE_TARGET_CUBEMAP
    FormatInfo f = format_info(format);
    Layout l;
    uint32_t linear_align = (flags & 0x40) ? 0x80u : 0x20u;
    if (stride || (flags & 0x50)) {  // linear (pitch) texture: sdk+0x4cd000 returns 0x20 or 0x80 alignment
        uint32_t rows = div_up(height, f.block_h);
        uint64_t row_bytes = stride ? uint64_t(stride) : ((uint64_t(div_up(width, f.block_w)) * f.bytes + linear_align - 1) & ~uint64_t(linear_align - 1));
        l.size = row_bytes * rows * depth;
        l.alignment = linear_align;
        return l;
    }
    uint64_t layer = 0;
    uint32_t bh0 = block_height_gobs(div_up(height, f.block_h));
    for (uint32_t level = 0; level < levels; level++) {
        uint32_t w = std::max(1u, width >> level), h = std::max(1u, height >> level);
        uint32_t cols = div_up(w, f.block_w), rows = div_up(h, f.block_h);
        uint32_t bh = std::min(bh0, block_height_gobs(rows));
        uint64_t pitch = (uint64_t(cols) * f.bytes + 63) & ~63ull;
        uint64_t tall = (uint64_t(rows) + 8 * bh - 1) / (8 * bh) * (8 * bh);
        layer += pitch * tall;
    }
    uint64_t block = 512ull * bh0;  // one block: 64 bytes x 8 rows x block height
    layer = (layer + block - 1) / block * block;
    l.size = layer * depth * samples;
    l.alignment = 0x200;  // sdk+0x4cd000: uncompressed block-linear alignment is 512 bytes
    return l;
}

void GetStorageSize(CPU& c) { c.x[0] = compute(c, c.x[0]).size; }            // size_t (const NVNtextureBuilder*)
void GetStorageAlignment(CPU& c) { c.x[0] = compute(c, c.x[0]).alignment; }  // size_t (const NVNtextureBuilder*)
void GetStorageClass(CPU& c) { c.x[0] = 0; }  // NVNstorageClass: only matters for compression / sparse tiles

}  // namespace

uint64_t texture_storage_size(CPU& c, uint64_t builder) { return compute(c, builder).size; }

void format_block(uint32_t format, uint32_t& block_w, uint32_t& block_h, uint32_t& bytes) {
    FormatInfo f = format_info(format);
    block_w = f.block_w, block_h = f.block_h, bytes = f.bytes;
}

NX_HLE("nvnTextureBuilderGetStorageSize", GetStorageSize);
NX_HLE("nvnTextureBuilderGetStorageAlignment", GetStorageAlignment);
NX_HLE("nvnTextureBuilderGetStorageClass", GetStorageClass);
NX_HLE("nvnTextureBuilderGetRawStorageClass", GetStorageClass);

}  // namespace nx::nvn
