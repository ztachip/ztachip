// Host only. Reuse the box filter and SPU builders local to the PC reference.
#include <cstdio>
#include <cstdint>
#include "apps/resize/reference/resize_ref.c"

template <typename T, size_t N>
static void emit(const char *type, const char *name, const T (&values)[N], int alignment = 16) {
    if (alignment)
        std::printf("alignas(%d) const %s %s[%zu] = ", alignment, type, name, N);
    std::printf("{");
    for (size_t i = 0; i < N; ++i)
        std::printf("%s%d,", i % 16 ? " " : "\n    ", int(values[i]));
    std::printf(alignment ? "\n};\n" : "\n},\n");
}

int main() {
    // One planar byte image. Different X and Y scales exercise both SPU tables.
    constexpr int sw = 96, sh = 64, dw = 64, dh = 32;
    constexpr int group = BOX_RESIZE_MAX_OUTBUF;
    static_assert(sw * group % dw == 0 && sh * group % dh == 0,
                  "The ratio must be expressible in whole samples per group");
    constexpr int sx = sw * group / dw, sy = sh * group / dh;
    uint8_t input[sw*sh], temp[dw*sh], output[dw*dh];
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x)
            input[y*sw+x] = uint8_t(x*17 + y*29 + (x^y)*7 + (x*y)%251);

    int16_t wx[group*BOX_RESIZE_MAX_FILTER] = {}, wy[group*BOX_RESIZE_MAX_FILTER] = {};
    uint8_t ix[group], iy[group];
    int nx = build_filter(sx, wx, ix);
    int ny = build_filter(sy, wy, iy);
    int16_t spu[1+2*SPU_LOOKUP_SIZE] = {2};
    build_table(sx, spu+1);
    build_table(sy, spu+1+SPU_LOOKUP_SIZE);

    // The host and firmware independently compute the reference output.
    std::printf("constexpr int sw=%d, sh=%d, dw=%d, dh=%d, sx=%d, sy=%d, nx=%d, ny=%d;\n",
                sw, sh, dw, dh, sx, sy, nx, ny);
    // Start a page with the 256-byte filter. The next 4 KiB boundary then
    // falls exactly between two 24-byte source tiles, including on RV32.
    // Keep both arrays together even when gcc reorders individual sections.
    std::printf("struct Fixture { int16_t wx[%zu]; uint8_t input[sw*sh]; };\n"
                "alignas(4096) const Fixture fixture = {\n", sizeof(wx)/sizeof(wx[0]));
    emit(nullptr, nullptr, wx, 0);
    emit(nullptr, nullptr, input, 0);
    std::printf("};\n");
    emit("int16_t", "wy", wy);
    emit("uint8_t", "ix", ix);
    emit("uint8_t", "iy", iy);
    // Keep the SPU bundle and the following PCORE program on a fresh page.
    emit("int16_t", "spu", spu, 4096);

    // The PC implementation computes its own default filters and SPU tables.
    kernel_ref_resize_exe(0, uintptr_t(input), uintptr_t(output), uintptr_t(temp),
                          0, 0, 0, 0, 0, 0, 0, 1, sw, sh, dw, dh, sx, sy);
    if (std::fflush(stdout) != 0 || std::ferror(stdout)) return 1;
    FILE *f = std::fopen("expected.bin", "wb");
    if (!f) return 1;
    bool ok = std::fwrite(temp, 1, sizeof temp, f) == sizeof temp &&
              std::fwrite(output, 1, sizeof output, f) == sizeof output;
    return std::fclose(f) || !ok;
}
