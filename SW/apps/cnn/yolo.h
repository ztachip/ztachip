// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "cnn.h"

#ifdef ZTA_YOLO_PROFILE
using YoloProfile = CnnProfile;
#endif

// Input is planar RGB at the model's square resolution. Results use
// normalized (left, top, right, bottom) coordinates in the original frame.
class GraphNodeYolo : public GraphNodeCNN {
public:
    struct Detection {
        int id;
        float score, x1, y1, x2, y2;
    };
    static constexpr int MaxResults = 4;
    ZtaStatus Create(TENSOR *input, const char *id = "YOLOV10");
    // Query only after the graph completes. A new frame replaces the list.
    int Count() const { return count; }
    // Borrow an entry in [0, Count()). Copy it if drawing spans multiple frames.
    const Detection &Result(int i) const { return results[i]; }
    static const char *Label(int id);
#ifdef ZTA_YOLO_PROFILE
    void PrintProfile(unsigned frame,unsigned width,unsigned height,
                      uint32_t screenMs,uint32_t previousMs) const {
        GraphNodeCNN::PrintProfile(frame,width,height,screenMs,previousMs,0,Count());
    }
#endif

    // The standalone kernel test drives the same partial self-attention
    // operator as RunCustom. Its packing and row schedule belong to YOLO.
    // Two consecutive [Q32 K32 V64] groups per token. Process steps in order.
    // The 10x10 fast path issues two rows per call, one per hart.
    struct Psa {
        struct Factors {
            float score, twiceRatio, negativeZero;
        };
        // Hoist 1/sqrt(32) and tensor scales out of the dot products. The factor two
        // preserves signed half ties before integer rounding.
        static Factors factors(int zx,float sx,float sy);

        int grid, inputZero, outputZero;
        Factors scales;
        const int8_t *input;
        int8_t *output;
        void *workspace; // 4096-byte aligned
        // Only K needs an external staging page for the 10x10 fast path. Other grids also
        // need padded BF16 values.
        static constexpr unsigned bytes(int grid) {
            // One transposed, padded INT8 key tensor. Larger and smaller
            // resolutions retain the original BF16 QKV path.
            return grid==10 ? 4096 : 4096 + ((grid*grid+7)&~7)*128*sizeof(uint16_t);
        }
        const int16_t *clip;
        // Gen1 320 board total for PSA layer 055, both heads / 10 calls, 3415 us.
        // Keep query groups in head order. Step zero of each head rebuilds the transposed
        // keys.
        int steps() const { return grid==10 ? 10 : 2*grid; }
        void run(int step) const;
    };
protected:
    ZtaStatus RunCustom(int queue, unsigned layer, unsigned step) override;
private:
    int count = 0;
    Detection results[MaxResults] = {};
    bool ReadMetadata(cnn::Model &m) override;
    bool Configure(cnn::Model &m) override;
    void Decode(int queue) override;
};
