// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../base/graph.h"
#ifdef ZTA_YOLO_PROFILE
#include "profile.h"
#endif

// Input is planar RGB at the model's square resolution. Results use
// normalized (left, top, right, bottom) coordinates in the original frame.
class GraphNodeYolo : public GraphNode {
public:
    struct Detection {
        int id;
        float score, x1, y1, x2, y2;
    };
    static constexpr int MaxResults = 4;
    GraphNodeYolo() = default;
    ~GraphNodeYolo() override;
    GraphNodeYolo(const GraphNodeYolo &) = delete;
    GraphNodeYolo &operator=(const GraphNodeYolo &) = delete;
    ZtaStatus Create(TENSOR *input, const char *file = "Y10N.ZUF");
    ZtaStatus Verify() override;
    ZtaStatus Execute(int queue, int stepMode) override;
    int Size() const;
    // Query only after the graph completes. A new frame replaces the list.
    int Count() const { return count; }
    // Borrow an entry in [0, Count()). Copy it if drawing spans multiple frames.
    const Detection &Result(int i) const { return results[i]; }
    static const char *Label(int id);
#ifdef ZTA_YOLO_PROFILE
    YoloProfile &Profile();
    void PrintProfile(unsigned frame,unsigned width,unsigned height,
                      uint32_t screenMs,uint32_t previousMs) const;
#endif
private:
    struct Model;
    Model *model = nullptr;
    TENSOR *image = nullptr;
    unsigned op = 0, row = 0;
    int count = 0;
    Detection results[MaxResults] = {};
    void decode(int queue);
};
