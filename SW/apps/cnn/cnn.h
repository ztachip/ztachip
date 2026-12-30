// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "../../base/graph.h"
#include "../../base/zuf.h"
#include "kernels/move.h"

// Keep existing YOLO profiling builds compatible with the shared counters.
#if defined(ZTA_YOLO_PROFILE) && !defined(ZTA_CNN_PROFILE)
#define ZTA_CNN_PROFILE
#endif
#ifdef ZTA_CNN_PROFILE
struct CnnProfile;
#endif

namespace cnn { struct Model; struct Op; }

// One graph node owns a complete offline-compiled CNN. The parent graph
// can yield between slices while the input and output tensors stay live.
// Model adapters supply the expected identity and interpret declared outputs.
// No ONNX parser, memory planner or weight reordering runs on the board.
class GraphNodeCNN : public GraphNode {
public:
    GraphNodeCNN() = default;
    ~GraphNodeCNN() override;
    GraphNodeCNN(const GraphNodeCNN &) = delete;
    GraphNodeCNN &operator=(const GraphNodeCNN &) = delete;
    ZtaStatus Verify() override;
    ZtaStatus Execute(int queue, int stepMode) override;
    int Size() const;
#ifdef ZTA_CNN_PROFILE
    CnnProfile &Profile();
#endif
protected:
    // ReadMetadata binds the input and live output indices. Configure runs
    // after common validation, before reserving temporary storage. An adapter
    // that accepts extra operators must also implement RunCustom for them.
    ZtaStatus Load(TENSOR *input, const char *id, const char *name,
                   const char *component, uint32_t maxBytes);
    virtual bool ReadMetadata(cnn::Model &m);
    virtual bool Configure(cnn::Model &m);
    virtual ZtaStatus RunCustom(int queue, unsigned layer, unsigned step);
    virtual void Decode(int queue) = 0;
    cnn::Model *model = nullptr;
private:
    TENSOR *image = nullptr;
    unsigned op = 0, row = 0;
};

#ifdef ZTA_CNN_PROFILE
// Keep enough slots for the largest CNN graph. Store the samples in the model,
// off the small RV32 stack. Each interval belongs to exactly one bucket.
struct CnnProfile {
    enum { NumOps=188, Color=NumOps, Resize, Pack, Decode, Camera, Other, NumSlots };
    struct Sample {
        uint64_t ticks;
        unsigned calls;
    } samples[NumSlots];
    bool active=false;
    uint32_t last;

    void begin();
    void mark(unsigned slot);
    void complete(unsigned slot,int queue);
    void end();
};
#endif

// The base class owns the ZUF and workspace used by model adapters.
// SW/models/tools/cnn/cnn_format.py writes little-endian records. Only
// Tensor and Op map directly to file bytes. Config is a validated view.
namespace cnn {
enum Kind { Conv=1, Slice, Concat, Add, Pool, Upsample };
// 1088 bytes of the first page hold the RGB pack and saturation tables.
// Put one 16-byte coefficient slot per op in the rest of that page.
constexpr unsigned MaxOps=(4096-1088)/sizeof(CnnAdd);
struct Config {
    uint32_t bytes, size, tensors, ops, workspace, outputs;
    uint32_t *heads; // output tensor indices borrowed from the ZUF
};
struct Tensor {
    uint32_t size, channels, offset;
    int32_t zero;
    float scale;
    // One signed byte per NHWC element, after dimension checks.
    unsigned bytes() const { return size * size * channels; }
};
struct Op {
    uint32_t kind, out, in[4], k, stride, depthwise, arg;
    uint32_t weight, scale, bias, spu;
};
static_assert(sizeof(Tensor)==20 && sizeof(Op)==56, "CNN ZUF record layout");

struct Model {
    ZUF file;
    Config config={};
    const Tensor *t=nullptr;
    const Op *ops=nullptr;
    const uint8_t *data=nullptr; // immutable graph.parameters
    void *work=nullptr;
    int8_t *arena=nullptr;
    // Scratch is shared between completed operations. State must survive
    // between calls (e.g. the adapter's precomputed decode tables).
    void *scratch=nullptr, *state=nullptr;
    unsigned scratchBytes=0, stateBytes=0;
    int16_t *clamp=nullptr;
#ifdef ZTA_SIM
    void cpu(const Op &o,unsigned first,unsigned end);
#else
    const int16_t *stream[MaxOps][4]={};
    int16_t *pack=nullptr;
    CnnAdd *coeff=nullptr;
    unsigned routes(uint8_t *base);
    void submit(uint32_t job,unsigned i);
#endif
#ifdef ZTA_CNN_PROFILE
    static_assert(CnnProfile::NumOps==MaxOps,"profile capacity");
    CnnProfile profile;
#endif
    ~Model();
    bool bind();
    bool validate();
    bool allocate();
    // The planner can reuse a slot only after its last consumer. Adapters
    // may read declared outputs at decode time, never expired intermediates.
    int8_t *ptr(unsigned id) const { return arena+t[id].offset; }
};
}
