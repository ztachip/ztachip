// SPDX-License-Identifier: Apache-2.0
// Exercise the board reader with an aligned built-in file and a bounded
// local-file replacement for TFTP. The embedded path must never call TFTP.
#include "base/zuf.h"
#include "base/net.h"
#include "base/builtin_files.h"
#include <cassert>
#include <cstring>

static unsigned transfers;
alignas(4096) static uint8_t image[8192];
static size_t imageBytes;

const uint8_t *ztaBuiltinFile(const char *name, size_t *bytes) {
    *bytes = strcmp(name, "Y10N.ZUF") == 0 ? imageBytes : 0;
    return *bytes ? image : nullptr;
}

size_t NetTftpDownload(uint32_t, char *name, uint8_t *buf, size_t bytes, bool) {
    ++transfers;
    FILE *file = fopen(name, "rb");
    if (!file) return 0;
    size_t n = fread(buf, 1, bytes, file);
    fclose(file);
    return n;
}

int main(int argc, char **argv) {
    assert(argc == 5);
    ZUF file;
    const char *src = argv[1];
    FILE *in = fopen(src, "rb");
    assert(in);
    imageBytes = fread(image, 1, sizeof(image), in);
    assert(feof(in) && imageBytes > 4096);
    fclose(in);

    // The synthetic file has a single 512-byte payload at offset 4096.
    // A copied model would give a different address. Closing this view
    // must leave the static bytes intact for the next graph.
    uint8_t *ptr, *again;
    uint32_t n;
    for (int i = 0; i < 2; ++i) {
        assert(file.Open("Y10N.ZUF", "YOLOv10", "detection") == ZtaStatusOk);
        assert(file.ReadArrayU8("weights", n, &ptr) && n == 512 && ptr == image + 4096);
        file.Close();
    }
    assert(file.Open("Y10N.ZUF", "SmolVLM2", "text") == ZtaStatusFail);
    assert(file.Open("Y10N.ZUF", "YOLOv10", "detection", 128) == ZtaStatusFail);
    --imageBytes;
    assert(file.Open("Y10N.ZUF", "YOLOv10", "detection") == ZtaStatusFail);
    ++imageBytes;
    image[imageBytes-1] = 1;
    assert(file.Open("Y10N.ZUF", "YOLOv10", "detection") == ZtaStatusFail);
    assert(transfers == 0 && !file.ReadArrayU8("weights", n, &ptr));

    // Non-embedded files still probe identity before a full download.
    assert(file.Open(src, "SmolVLM2", "text") == ZtaStatusFail && transfers == 1);
    assert(file.Open(src, "YOLOv10", "vision") == ZtaStatusFail && transfers == 2);
    assert(file.Open(src, "YOLOv10", "detection", 128) == ZtaStatusFail && transfers == 3);
    assert(file.Open(src, "YOLOv10", "detection") == ZtaStatusOk && transfers == 5);
    assert(file.ReadArrayU8("weights", n, &ptr) && n == 512);
    assert(file.ReadArrayU8("weights", n, &again) && ptr == again);
    assert(reinterpret_cast<uintptr_t>(ptr) % 4096 == 0);
    for (unsigned i=0; i<n; ++i) assert(ptr[i] == (uint8_t)i);
    assert(file.Open(argv[2], "YOLOv10", "detection") == ZtaStatusFail && transfers == 6);
    assert(!file.ReadArrayU8("weights", n, &ptr));
    assert(file.Open(argv[3], "YOLOv10", "detection") == ZtaStatusFail && transfers == 8);
    assert(!file.ReadArrayU8("weights", n, &ptr));

    // Write an independent fixture. Python checks it byte for byte.
    uint32_t shape[] = {8, 2};
    uint8_t values[] = {0, 128, 127, 255};
    assert(file.Create(argv[4], "Fixture", "test") == ZtaStatusOk);
    file.WriteItemArrayU32("shape", 2, shape);
    file.WriteItemArrayU8("bytes", 4, values);
    assert(file.CreateComplete() == ZtaStatusOk);
}
