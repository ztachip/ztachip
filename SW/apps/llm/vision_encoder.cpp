//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]
//
// Author: Vuong Nguyen
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except IN compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to IN writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//------------------------------------------------------------------------------

// Vision graph node: orchestration, checkpoint views and temporary memory.
// The arithmetic kernels themselves live in the following repository files:
//   SW/apps/llm/kernels/vlm.m
//     kernel_llm_projection_exe, kernel_llm_linear_exe,
//     kernel_llm_linear_i16_strided_exe, kernel_llm_quantize_reorder_strided.
//     Their integer dot-product PCORE workers are in kernels/vlm.p.
//   SW/apps/llm/kernels/llm.m
//     kernel_llm_quantize_exe, kernel_llm_layer_norm_exe,
//     kernel_llm_f32_softmax_exe, kernel_llm_f32_residual_exe,
//     kernel_llm_f32_gelu_exe. PCORE helpers, where used, are in kernels/llm.p.
//   kernel_llm_f32_pixel_shuffle_exe appears in both vlm.m and llm.m in
//     the supplied sources; it rearranges FP32 values without arithmetic.
//   SW/apps/llm/reference/llm_ref.c
//     kernel_ref_llm_* CPU counterparts selected for __WIN32__.
//     quantizeHead/stridedLinear below adapt the two different storage layouts.
//
// Notation used below: T = patch tokens (256 or 1024), C = 768 channels,
// H = 12 heads, D = C/H = 64, F = 3072 FFN channels, B = 32 quantization group.
// Images are 256x256 or 512x512; output is respectively [16,576] or [64,576].
// All activation matrices between major stages are FP32. Quantized dot products
// use INT16 activations with BF16 scales; checkpoint linear weights are INT8
// with IEEE FP16 scales. float16_t alone does not identify the scale encoding.
//
// Each of the 12 pre-normalized transformer layers implements, logically:
//   U = LN1(X); Q = U*Wq^T+bq; K = U*Wk^T+bk; V = U*Wv^T+bv;
//   A_h = softmax(Q_h*K_h^T/sqrt(64))*V_h, h = 0..11;
//   R = X + concat(A_0,...,A_11)*Wo^T+bo;
//   Xnext = R + GELU(LN2(R)*W1^T+b1)*W2^T+b2.
// There is no causal mask, dropout or RoPE in this encoder. Actual matrix
// products use group quantization as documented at Run::linear/stridedLinear.
// Final output = connector(pixel_shuffle(post_layernorm(X))).

#include "vision_encoder.h"
#include "gguf/zuf.h"
#include "kernels/llm_m.h"
#include "../../src/soc.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <utility>

#ifdef __WIN32__
#include "reference/llm_ref.h"
#include <chrono>
#define VISION_KERNEL(name) kernel_ref_llm_##name
#else
#define VISION_KERNEL(name) kernel_llm_##name
#endif

namespace {
// Checkpoint dimensions are fixed. Smaller images reuse selected positions
// from the learned 32x32 grid; they do not change the channel/head/layer counts.
constexpr int modelImageSize = 512, patchSize = 16, modelGrid = modelImageSize / patchSize;
constexpr int modelTokens = modelGrid * modelGrid, width = 768, ff = 3072, heads = 12, layers = 12;
constexpr int hd = width / heads, shuffle = 4, connectorWidth = width * shuffle * shuffle;
constexpr int modelOutputTokens = modelTokens / (shuffle * shuffle), textWidth = 576, block = 32;
constexpr int batch = 32;

// Maximum query rows per attention slice. Scores occupy attentionBatch*T
// floats rather than a full T*T matrix; Run clamps the configured value to T.
#ifndef VLM_ATTENTION_BATCH_TOKENS
#define VLM_ATTENTION_BATCH_TOKENS 32
#endif

static_assert(VLM_ATTENTION_BATCH_TOKENS > 0, "Attention batch must be positive");

// Monotonic elapsed-time clock for scheduling and statistics, in milliseconds.
// The uint32_t subtraction used by callers supports ordinary counter wraparound.
uint32_t milliseconds() {
#ifdef __WIN32__
    using namespace std::chrono;
    return uint32_t(duration_cast<std::chrono::milliseconds>(steady_clock::now().time_since_epoch()).count());
#else
    return TimeGet();
#endif
}

// Each encoder run owns one contiguous allocation. Every temporary view is
// 16-byte aligned; Reset() releases the complete allocation.

class WorkingMemory {
public:
    // Reserve an arena plus alignment slack. Keep the original malloc pointer
    // for free; next points to the first 16-byte-aligned address. No zero fill.
    explicit WorkingMemory(size_t bytes) : memory(std::malloc(bytes+15),&std::free), remaining(bytes) {
        next = memory ? reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(memory.get())+15)&~uintptr_t(15)) : nullptr;
    }
    // Return a non-owning aligned slice and consume its padded size. Return null
    // on allocation failure or insufficient capacity; there is no per-slice free.
    void* take(size_t bytes) {
        const size_t aligned = (bytes+15)&~size_t(15);
        if (!next || aligned > remaining) return nullptr;
        void* result = next;
        next += aligned; remaining -= aligned;
        return result;
    }
private:
    std::unique_ptr<void,decltype(&std::free)> memory;
    uint8_t* next;
    size_t remaining;
};

// Typed non-owning view of an arena slice. Construction reserves count elements;
// get() returns the pointer, possibly null. WorkingMemory owns the lifetime.
template<typename T> class Buffer {
public:
    Buffer(WorkingMemory& memory, size_t count) : data(static_cast<T*>(memory.take(count*sizeof(T)))) {}
    T* get() const { return data; }
private:
    T* data;
};

// Borrowed ZUF views for a logical weight matrix [output,input]. values are
// signed INT8; scales contain one IEEE FP16 scale per 32 weights; bias is
// optional FP32 [output]. PC stores scales [output,input/32]; target stores
// [input/32,output] and packed weights. Model::file keeps these views alive.
struct Linear {
    int8_t* values;
    float16_t* scales;
    float* bias;
};

// One pre-normalized encoder block. Both LayerNorm gamma/beta pairs are FP32
// [768]. q/k/v/out map 768->768; fc1 maps 768->3072; fc2 maps 3072->768.
struct Layer {
    float *norm1, *bias1, *norm2, *bias2;
    Linear q, k, v, out, fc1, fc2;
};

// Read a scalar checkpoint property and require its exact expected value.
// Missing properties and mismatched values both fail the format contract.
static bool matches(ZUF& file, const char* name, uint32_t expected) {
    uint32_t value;
    return file.ReadItemU32(name, value) && value == expected;
}

// Read a borrowed FP32 array view only when its element count is exact.
// No copy or allocation is performed here; null means missing/wrong-sized data.
static float* floats(ZUF& file, const std::string& name, uint32_t count) {
    float* data;
    uint32_t size;
    return file.ReadArrayFloat(name.c_str(), size, &data) && size == count ? data : nullptr;
}

// Bind one Q8 linear operator from prefix.weight.{f,q,s} and optional bias.
// Require format marker f=1, input*output quantized bytes and input/32*output
// 16-bit scales. These checks validate sizes/format, not every numerical value.
// The global layout/scale-format properties are checked by Model::load.
static bool linearWeights(ZUF& file, const std::string& prefix, int input, int output, bool bias, Linear& w) {
    const std::string name = prefix + ".weight";
    uint8_t* values;
    uint32_t count;
    if (!matches(file, (name + ".f").c_str(), 1) ||
        !file.ReadArrayU8((name + ".q").c_str(), count, &values) || count != uint32_t(input * output) ||
        !file.ReadArrayFP16((name + ".s").c_str(), count, &w.scales) || count != uint32_t(input / block * output))
        return false;
    w.values = reinterpret_cast<int8_t*>(values);
    w.bias = bias ? floats(file, prefix + ".bias", output) : nullptr;
    return !bias || w.bias;
}

// Quantize a strided FP32 view X[r,c]=x[r*rowStride+c*colStride], with
// r=0..d-1 and c=0..n-1. Strides count float elements; n is a multiple of 32.
// Each group reconstructs Xhat[r,32*g+j] = q[r,32*g+j]*decodeBF16(s[r,g]).
// The quantizer uses a max-absolute-value scale targeting about +/-8191;
// exact rounding/zero handling belongs to the selected quantization kernel.
//
// PC: gather each group and call kernel_ref_llm_quantize_exe (llm_ref.c),
// producing contiguous q[d,n] and scales[d,n/32]. Target: call
// kernel_llm_quantize_reorder_strided (vlm.m), which produces packed INT16
// weights and group-major scales[n/32,d] for the target INT16 linear kernel.
// K head: n=64,d=T,strides=(768,1), logical weight rows are token keys.
// V head: n=T,d=64,strides=(1,768), logical weight rows are V transposed.
// Only the current head is materialized, limiting the K/V working memory.
static void quantizeHead(const float* x, int n, int d, int rowStride, int colStride,
                  float16_t* scales, int16_t* values) {
#ifdef __WIN32__
    // The PC reference linear kernel consumes row-major weights and block scales.
    float group[block];
    for (int row = 0; row < d; ++row) {
        for (int col = 0; col < n; col += block) {
            for (int i = 0; i < block; ++i)
                group[i] = x[row * rowStride + (col + i) * colStride];
            const int offset = row * n + col;
            kernel_ref_llm_quantize_exe(-1, block, group, TensorDataTypeFloat32, scales + offset / block, values + offset);
        }
    }
#else
    kernel_llm_quantize_reorder_strided(-1, n, d, x, scales, values, rowStride, colStride);
#endif
}

// Apply an INT16-by-INT16 grouped matrix product to count rows:
//   y[t*outputStride+o] = scale * SUM(g=0..n/32-1)
//     SX[t,g]*SW[o,g]*SUM(j=0..31) qx[t,32*g+j]*qw[o,32*g+j].
// Here t=0..count-1, o=0..d-1 and both SX/SW decode BF16 storage. No bias.
// inputStride counts INT16 values, outputStride counts FP32 values; activation
// scale rows have pitch inputStride/32. Weight indices above are logical.
// PC calls contiguous kernel_ref_llm_linear_i16_exe once per row (llm_ref.c).
// Target calls kernel_llm_linear_i16_strided_exe once per batch (vlm.m).
// For QK use (n,d,scale)=(64,T,1/sqrt(64)); for PV use (T,64,1).
static void stridedLinear(int count, int n, int d, int16_t* x, float16_t* xs, int16_t* w,
                   float16_t* ws, float* y, float scale, int inputStride, int outputStride) {
#ifdef __WIN32__
    for (int i = 0; i < count; ++i)
        kernel_ref_llm_linear_i16_exe(-1, 1, n, d, block, x + i * inputStride, xs + i * (inputStride / block),
                                     w, ws, y + i * outputStride, nullptr, scale);
#else
    kernel_llm_linear_i16_strided_exe(-1, count, n, d, block, x, xs, w, ws, y, nullptr, scale, inputStride, outputStride);
#endif
}

} // namespace

// Persistent checkpoint owner. All weight pointers borrow storage from file;
// Run owns only temporary activations. Reset preserves this model; Close frees it.
// Position storage is writable and is compacted/bias-adjusted once during load.
struct GraphNodeVisionEncoder::Model {
    ZUF file;
    float *patchScales, *position, *postNorm, *postBias;
    int16_t* patch;
    float epsilon;
    Layer weights[layers];
    Linear connector;

    // Load the schema-2 vision checkpoint for the selected image dimensions.
    // Require block32, SIM layout0 on PC or ZTA layout1 on target, IEEE FP16 Q8
    // weight scales, and INT16 patch weights with FP32 output-channel scales.
    // Patch metadata records weight_limit=21845 and input_divisor=127; input
    // normalization is already incorporated in the saved patch scales.
    // Read ten config entries and compare the first eight with this fixed model.
    // Require positive finite LayerNorm epsilon and exact sizes of all weight arrays.
    // No runtime weight quantization is done. Return false on the first mismatch;
    // the temporary Model created by Open owns cleanup when loading fails.
    //
    // For patch grid (Gw,Gh), select learned position index
    //   src(y,x)=floor(32*y/Gh)*32 + floor(32*x/Gw).
    // Store position[y*Gw+x,c]=learned[src(y,x),c]+patch_bias[c].
    // Forward compaction is safe because src >= destination for supported sizes.
    // This changes the backing position array; load is intended for a fresh file.
    bool load(const char* path, int imageWidth, int imageHeight) {
        const int gridWidth = imageWidth / patchSize, gridHeight = imageHeight / patchSize;
#ifdef __WIN32__
        const int layout = 0;
#else
        const int layout = 1;
#endif
        uint32_t count, *cfg;
        if (file.Open(path) != ZtaStatusOk || !matches(file,"vision.schema",2) ||
            !matches(file,"vision.linear.block",block) || !matches(file,"vision.linear.layout",layout) ||
            !matches(file,"vision.linear.scale_format",16) ||
            !matches(file,"vision.patch.format",1) || !matches(file,"vision.patch.layout",0) ||
            !matches(file,"vision.patch.weight_limit",21845) || !matches(file,"vision.patch.input_divisor",127) ||
            !matches(file,"vision.patch.scale_format",32) || !file.ReadArrayU32("vision.config",count,&cfg) || count != 10)
            return false;
        const uint32_t dims[] = {modelImageSize, patchSize, width, ff, heads, layers, shuffle, textWidth};
        if (!std::equal(dims, dims + 8, cfg)) return false;
        const float* eps = floats(file,"vision.norm_eps",1);
        float* bias = floats(file,"embeddings.patch_embedding.bias",width);
        uint8_t* bytes;
        patchScales = floats(file,"embeddings.patch_embedding.weight.s",width);
        position = floats(file,"embeddings.position_embedding.weight",modelTokens * width);
        postNorm = floats(file,"post_layernorm.weight",width);
        postBias = floats(file,"post_layernorm.bias",width);
        if (!eps || !std::isfinite(*eps) || !(*eps > 0) || !bias || !patchScales || !position || !postNorm || !postBias ||
            !file.ReadArrayU8("embeddings.patch_embedding.weight.q",count,&bytes) || count != width * width * sizeof(int16_t))
            return false;
        epsilon = *eps;
        patch = reinterpret_cast<int16_t*>(bytes);
        for (int l = 0; l < layers; ++l) {
            Layer& w = weights[l];
            const std::string b = "encoder.layers." + std::to_string(l) + ".";
            w.norm1 = floats(file,b+"layer_norm1.weight",width); w.bias1 = floats(file,b+"layer_norm1.bias",width);
            w.norm2 = floats(file,b+"layer_norm2.weight",width); w.bias2 = floats(file,b+"layer_norm2.bias",width);
            if (!w.norm1 || !w.bias1 || !w.norm2 || !w.bias2 ||
                !linearWeights(file,b+"self_attn.q_proj",width,width,true,w.q) ||
                !linearWeights(file,b+"self_attn.k_proj",width,width,true,w.k) ||
                !linearWeights(file,b+"self_attn.v_proj",width,width,true,w.v) ||
                !linearWeights(file,b+"self_attn.out_proj",width,width,true,w.out) ||
                !linearWeights(file,b+"mlp.fc1",width,ff,true,w.fc1) ||
                !linearWeights(file,b+"mlp.fc2",ff,width,true,w.fc2))
                return false;
        }
        if (!linearWeights(file,"connector",connectorWidth,textWidth,false,connector)) return false;

        // SmolVLM buckets normalized patch coordinates into its learned 32x32
        // position grid. 256 pixels selects rows/columns 0,2,...,30; 512 keeps all.
        // Compact forward in writable ZUF storage (source >= destination), then
        // fold bias once. No extra persistent allocation or per-run conversion.
        for (int y = 0; y < gridHeight; ++y)
            for (int x = 0; x < gridWidth; ++x) {
                const int source = (y * modelGrid / gridHeight) * modelGrid + x * modelGrid / gridWidth;
                const int target = y * gridWidth + x;
                for (int c = 0; c < width; ++c)
                    position[target * width + c] = position[source * width + c] + bias[c];
            }
        return true;
    }
};

// Per-run state machine and one temporary arena, allocated lazily by execute.
// Tensor shapes use token-major rows. layer/head/row track the current encoder
// layer, attention head and batch start; partial progress persists between polls.
struct GraphNodeVisionEncoder::Run {
    const int imageWidth, imageHeight, grid, tokens, outputTokens, attentionBatch;
    // Derive patch/output counts and attention scratch size from the image.
    // Member initialization then reserves all arena views; allocated() checks them.
    Run(int w, int h) : imageWidth(w), imageHeight(h), grid(w / patchSize),
        tokens(grid * (h / patchSize)), outputTokens(tokens / (shuffle * shuffle)),
        attentionBatch(std::min(VLM_ATTENTION_BATCH_TOKENS,tokens)) {}
    // Execution order; Norm1..Residual2 repeat for each of 12 layers. Attention
    // processes all token batches for one head before moving to the next head.
    enum Stage { Patch, Norm1, QKV, QuantizeQ, HeadKV, Attention, Out,
                 Residual1, Norm2, FC1, Gelu, FC2, Residual2, PostNorm, Shuffle, Connector, Done };
    // Rewind logical progress without clearing bytes or reallocating the arena.
    // Later stages overwrite the temporary values before consuming them.
    void restart() { stage=Patch; layer=head=row=0; }
    Stage stage = Patch;
    int layer = 0, head = 0, row = 0;

    // All counts below are multiples of 16 bytes. a and projected have disjoint
    // lifetimes except for Out, where each input batch is quantized completely
    // before its output overwrites the same rows.
    // Arena size is the sum of all FP32, INT16 and BF16 views below; aliases
    // are counted once. These fixed shapes already satisfy 16-byte slice alignment.
    size_t workingBytes() const { return
        (2 * tokens * width + tokens * ff + attentionBatch * tokens) * sizeof(float) +
        (batch * connectorWidth + tokens * width + attentionBatch * tokens + 2 * tokens * hd) * sizeof(int16_t) +
        (batch * connectorWidth + tokens * width + attentionBatch * tokens + 2 * tokens * hd) / block * sizeof(float16_t); }
    // Buffer layout (T=tokens, A=attentionBatch):
    //   hidden[T,768]: residual stream, retained across a full transformer layer.
    //   a/projected[T,768]: normalization, concatenated attention, linear output.
    //   expanded[T,3072]: first Q/K/V (three T*768 regions), later FFN values;
    //     finally shuffled features [T/16,12288], which fit in the same allocation.
    //   values/scales: reusable quantization workspace for <=32 rows of width12288.
    //   qValues/qScales: all Q tokens and heads, token-major INT16/BF16.
    //   scores[A,T] and pValues/pScales: one batch of attention scores/probabilities.
    //   kValues/vValues and their scales: one head's packed K and transposed V.
    // All float16_t scale buffers in Run hold BF16, unlike Linear::scales (FP16).
    WorkingMemory memory{workingBytes()};
    Buffer<float> hidden{memory,size_t(tokens) * width}, a{memory,size_t(tokens) * width}, expanded{memory,size_t(tokens) * ff};
    Buffer<float>& projected = a;
    Buffer<int16_t> values{memory,batch * connectorWidth}, qValues{memory,size_t(tokens) * width};
    Buffer<float16_t> scales{memory,batch * connectorWidth / block}, qScales{memory,size_t(tokens) * width / block};
    Buffer<float> scores{memory,size_t(attentionBatch) * tokens};
    Buffer<int16_t> pValues{memory,size_t(attentionBatch) * tokens}, kValues{memory,size_t(tokens) * hd}, vValues{memory,size_t(tokens) * hd};
    Buffer<float16_t> pScales{memory,size_t(attentionBatch) * tokens / block}, kScales{memory,size_t(tokens) * hd / block}, vScales{memory,size_t(tokens) * hd / block};

    // Check every view after arena construction; false prevents kernel submission.
    bool allocated() const {
        return hidden.get() && a.get() && expanded.get() && projected.get() &&
               values.get() && scales.get() && qValues.get() && qScales.get() && scores.get() &&
               pValues.get() && kValues.get() && vValues.get() && pScales.get() && kScales.get() && vScales.get();
    }
    // Consume a batch; reaching exactly total resets row and selects next stage.
    // Callers clamp count to the remaining rows, so row cannot overshoot total.
    void advance(int count, int total, Stage next) {
        row += count;
        if (row == total) { row = 0; stage = next; }
    }

    // Process up to 32 FP32 input rows, quantizing once before Q8 multiplication.
    // Implements Y[t,o]=bias[o]+SUM(g=0..n/32-1) SX[t,g]*SW[o,g]
    //   *SUM(j=0..31) qx[t,32*g+j]*qw[o,32*g+j], o=0..d-1.
    // SX is BF16, SW is IEEE FP16; missing bias means zero. Final scale is 1.
    // Uses quantize_exe in llm.m then linear_exe in vlm.m (PC: llm_ref.c).
    // The full batch is quantized before output is written, permitting the in-place
    // Out projection where input/output both refer to a. Other uses are FC1,
    // FC2 and the bias-free connector. Advance row/stage after submission.
    void linear(float* input, int n, int d, const Linear& w, float* output, int total, Stage next) {
        const int count = std::min(batch, total - row);
        VISION_KERNEL(quantize_exe)(-1, count * n, input + row * n, TensorDataTypeFloat32, scales.get(), values.get());
        VISION_KERNEL(linear_exe)(-1, count, n, d, block, values.get(), scales.get(), w.values, w.scales,
                                  output + row * d, w.bias, 1.f);
        advance(count, total, next);
    }

    // Submit one batch or whole-stage operation. This function does not poll the
    // graph completion fence; execute() serializes slices and submits their fence.
    // Most calls use reqId=-1 and the outer graph queue provides completion tracking.
    // The following comments describe logical math; quantization and FPU rounding
    // mean reference and target results need not be bit-identical.
    void step(Model& model, TENSOR& image, float* output) {
        // expanded holds Q, K, V until the attention output projection finishes.
        float* q = expanded.get();
        float* k = q + tokens * width;
        float* v = k + tokens * width;
        const Layer& w = model.weights[layer];
        switch (stage) {
        // 16x16 RGB patch projection (projection_exe, vlm.m):
        // For token t=(py*grid+px), channel o=0..767,
        //   hidden[t,o]=position[t,o]+patchScales[o]*
        //     SUM(c=0..2,r=0..15,u=0..15)
        //       image[c,16*py+r,16*px+u]*patch[o,c,r,u].
        // Position already includes bias. Cache flush exposes producer input writes.
        case Patch:
            FLUSH_DATA_CACHE();
            VISION_KERNEL(projection_exe)(-1, static_cast<int8_t*>(image.GetBuf()), hidden.get(), model.patch, model.patchScales, model.position,
                                          imageWidth, imageHeight);
            stage = Norm1;
            break;
        // LayerNorm over each token's 768 channels (layer_norm_exe, llm.m):
        //   mu[t]=SUM(c=0..767) hidden[t,c]/768;
        //   var[t]=SUM(c=0..767) (hidden[t,c]-mu[t])^2/768;
        //   a[t,c]=(hidden[t,c]-mu[t])/sqrt(var[t]+epsilon)*norm1[c]+bias1[c].
        // The residual stream hidden is preserved.
        case Norm1:
            VISION_KERNEL(layer_norm_exe)(-1,tokens,width,1.f/width,hidden.get(),a.get(),w.norm1,w.bias1,model.epsilon);
            stage = QKV;
            break;
        // Quantize each normalized batch once, reuse it for three Q8 projections
        // Q=a*Wq^T+bq, K=a*Wk^T+bk, V=a*Wv^T+bv (linear_exe, vlm.m).
        // Each output is [T,768]; each head occupies 64 adjacent columns.
        case QKV: {
            const int count = std::min(batch, tokens-row);
            VISION_KERNEL(quantize_exe)(-1,count*width,a.get()+row*width,TensorDataTypeFloat32,scales.get(),values.get());
            const Linear weights[] = {w.q, w.k, w.v};
            float* outputs[] = {q, k, v};
            for (int i = 0; i < 3; ++i)
                VISION_KERNEL(linear_exe)(-1,count,width,width,block,values.get(),scales.get(),weights[i].values,
                                          weights[i].scales,outputs[i]+row*width,weights[i].bias,1.f);
            advance(count,tokens,QuantizeQ);
            break;
        }
        // Quantize all Q rows into token-major INT16 values and BF16 block scales
        // (quantize_exe, llm.m). Head boundaries align with the 32-value groups.
        case QuantizeQ:
            VISION_KERNEL(quantize_exe)(-1,tokens*width,q,TensorDataTypeFloat32,qScales.get(),qValues.get());
            stage = HeadKV;
            break;
        // Prepare logical K_h[T,64] and V_h^T[64,T] as weight matrices for
        // INT16 linear. quantizeHead chooses PC row-major or target packed storage.
        case HeadKV:
            quantizeHead(k + head*hd,hd,tokens,width,1,kScales.get(),kValues.get());
            quantizeHead(v + head*hd,tokens,hd,1,width,vScales.get(),vValues.get());
            stage = Attention;
            break;
        // For the current head h and query rows t in this batch:
        //   S[t,k]=SUM(c=0..63) Q[t,h*64+c]*K[k,h*64+c]/sqrt(64), k=0..T-1;
        //   m[t]=max(k=0..T-1) S[t,k];
        //   P[t,k]=exp(S[t,k]-m[t])/SUM(j=0..T-1) exp(S[t,j]-m[t]);
        //   a[t,h*64+c]=SUM(k=0..T-1) P[t,k]*V[k,h*64+c].
        // Both products use stridedLinear (INT16/BF16 approximations); softmax is
        // f32_softmax_exe in llm.m. P is requantized before PV. Q rows have stride768,
        // score rows strideT; PV writes only this head's 64 columns at stride768.
        // After all query rows, repack the next head; after head11, select Out.
        case Attention: {
            const int count = std::min(attentionBatch,tokens-row), offset = row*width+head*hd;
            stridedLinear(count,hd,tokens,qValues.get()+offset,qScales.get()+offset/block,
                          kValues.get(),kScales.get(),scores.get(),1.f/std::sqrt(float(hd)),width,tokens);
            for (int i = 0; i < count; ++i) VISION_KERNEL(f32_softmax_exe)(scores.get()+i*tokens,tokens);
            VISION_KERNEL(quantize_exe)(-1,count*tokens,scores.get(),TensorDataTypeFloat32,pScales.get(),pValues.get());
            stridedLinear(count,tokens,hd,pValues.get(),pScales.get(),vValues.get(),vScales.get(),a.get()+offset,1.f,tokens,width);
            advance(count,tokens,HeadKV);
            if (stage == HeadKV && ++head == heads) { head = 0; stage = Out; }
            break;
        }
        // Q8 attention output projection: projected=a*Wo^T+bo. Both names alias
        // the same buffer; linear() quantizes the input batch before overwriting it.
        case Out: linear(a.get(),width,width,w.out,projected.get(),tokens,Residual1); break;
        // First residual: hidden[t,c] += projected[t,c]
        // (f32_residual_exe, llm.m). This produces R in the file-level equations.
        case Residual1:
            VISION_KERNEL(f32_residual_exe)(-1,tokens*width,hidden.get(),hidden.get(),projected.get());
            stage = Norm2;
            break;
        // Second LayerNorm uses the same mean/variance equation as Norm1, with
        // norm2/bias2. Write projected and preserve hidden for the second residual.
        case Norm2:
            VISION_KERNEL(layer_norm_exe)(-1,tokens,width,1.f/width,hidden.get(),projected.get(),w.norm2,w.bias2,model.epsilon);
            stage = FC1;
            break;
        // First FFN projection: expanded=LN2(hidden)*W1^T+b1, shape [T,3072].
        // The Q/K/V contents formerly occupying expanded are now dead.
        case FC1: linear(projected.get(),width,ff,w.fc1,expanded.get(),tokens,Gelu); break;
        // In-place tanh approximation (f32_gelu_exe, llm.m), elementwise:
        //   GELU(x)=0.5*x*(1+tanh(sqrt(2/pi)*(x+0.044715*x^3))).
        // The selected kernel supplies its own floating-point approximation.
        case Gelu:
            VISION_KERNEL(f32_gelu_exe)(expanded.get(),tokens*ff);
            stage = FC2;
            break;
        // Second FFN projection: projected=GELU(FC1)*W2^T+b2, shape [T,768].
        case FC2: linear(expanded.get(),ff,width,w.fc2,projected.get(),tokens,Residual2); break;
        // Second residual: hidden += projected (f32_residual_exe, llm.m).
        // Proceed to the next transformer layer or final post-normalization.
        case Residual2:
            VISION_KERNEL(f32_residual_exe)(-1,tokens*width,hidden.get(),hidden.get(),projected.get());
            if (layer + 1 == layers) stage = PostNorm;
            else { ++layer; stage = Norm1; }
            break;
        // LayerNorm with postNorm/postBias; same channel-wise equation as Norm1.
        // All 12 transformer layers have completed; write final normalized features.
        case PostNorm:
            VISION_KERNEL(layer_norm_exe)(-1,tokens,width,1.f/width,hidden.get(),a.get(),model.postNorm,model.postBias,model.epsilon);
            stage = Shuffle;
            break;
        // Spatial-to-channel rearrangement (f32_pixel_shuffle_exe, vlm.m/llm.m).
        // For gy,gx=0..grid/4-1, dy,dx=0..3 and c=0..767:
        //   expanded[gy,gx,(dy*4+dx)*768+c] = a[4*gy+dy,4*gx+dx,c].
        // Here a is viewed as [grid,grid,768]. Output has T/16 rows of width12288;
        // this operation reduces token count by16 without discarding feature values.
        case Shuffle:
            VISION_KERNEL(f32_pixel_shuffle_exe)(-1,grid,width,shuffle,a.get(),expanded.get());
            stage = Connector;
            break;
        // Bias-free Q8 projection [T/16,12288] -> [T/16,576], using linear().
        // Write directly into the caller's output tensor. Done still requires the
        // outer completion fence before the caller may consume these embeddings.
        case Connector: linear(expanded.get(),connectorWidth,textWidth,model.connector,output,outputTokens,Done); break;
        // No arithmetic. execute() reports Ok only after the final fence completes.
        case Done: break;
        }
    }
};

// Construct an unloaded node with one statistics bucket for setup and one
// for every Run::Stage, including Done. No model or activation arena is loaded.
GraphNodeVisionEncoder::GraphNodeVisionEncoder() : m_stageStats(Run::Done + 2) {}

// Reset overall and per-stage call counts/max durations. Does not alter
// execution progress, weights, tensors or working memory.
void GraphNodeVisionEncoder::ClearStat() {
    m_maxExecuteMs = 0;
    m_executeCalls = 0;
    for (auto& stat : m_stageStats) stat = ExecuteStat();
}

// Print call counts and maximum duration of individual Execute calls, with
// 1ms clock resolution and CRLF line endings. These are poll durations, not
// accumulated stage times or end-to-end inference latency. Includes pending
// completion polls and failed calls; counters persist until ClearStat().
void GraphNodeVisionEncoder::PrintStat() const {
    static const char* const names[] = {
        "Setup", "Patch", "Norm1", "QKV", "QuantizeQ", "HeadKV",
        "Attention", "Out", "Residual1", "Norm2", "FC1", "Gelu", "FC2",
        "Residual2", "PostNorm", "Shuffle", "Connector", "Done"
    };
    static_assert(sizeof(names)/sizeof(names[0]) == Run::Done + 2, "Stage names must match Run::Stage");
    printf("Vision encoder Execute timing (1 ms clock resolution):\r\n");
    printf("  %-12s %12s %14s\r\n", "Stage", "Calls", "Max poll (ms)");
    for (size_t i = 0; i < m_stageStats.size(); ++i)
        printf("  %-12s %12u %14u\r\n",names[i],unsigned(m_stageStats[i].calls),unsigned(m_stageStats[i].maxMs));
    printf("  %-12s %12u %14u\r\n", "Overall",unsigned(m_executeCalls),unsigned(m_maxExecuteMs));
    fflush(stdout);
}

// Drain active work and release owned model/workspace through Close().
GraphNodeVisionEncoder::~GraphNodeVisionEncoder() { Close(); }

// Block until outstanding jobs on the active queue finish, then mark the node
// idle and rewind progress. Keep weights, workspace, verified state, statistics
// and caller tensors. Partial output is not a completed result after this reset.
void GraphNodeVisionEncoder::Clear() {
    if (m_queue >= 0) while (!AllRequestAreCompleted(m_queue)) {}
    m_queue = -1;
    if (m_run) m_run->restart();
}

// Clear/drain work and free the full temporary arena. Keep model and caller
// output storage resident. The next Execute lazily recreates the arena.
void GraphNodeVisionEncoder::Reset() {
    Clear();
    m_run.reset();
}

// Reset/drain work, release the ZUF model and invalidate verification. Tensor
// pointers and dimension settings remain bound; caller tensor storage is not freed.
void GraphNodeVisionEncoder::Close() {
    Reset();
    m_model.reset();
    m_verified = false;
}

// Bind distinct caller-owned input/output TENSOR objects and image dimensions.
// Reject null/aliased tensors, an existing Run, unsupported/non-square sizes,
// or a dimension change while a model is resident. Does not allocate or resize
// the image. A later Verify validates it and may allocate the output buffer.
ZtaStatus GraphNodeVisionEncoder::Create(TENSOR* image, TENSOR* visionTokens, int imageWidth, int imageHeight) {
    if (m_run || !image || !visionTokens || image == visionTokens ||
        imageWidth != imageHeight || (imageWidth != 256 && imageWidth != 512) ||
        (m_model && (m_imageWidth != imageWidth || m_imageHeight != imageHeight))) return ZtaStatusFail;
    m_imageWidth = imageWidth; m_imageHeight = imageHeight;
    m_image = image; m_tokens = visionTokens; m_verified = false;
    return ZtaStatusOk;
}

// Return Busy during an active run; null/empty checkpoint fails. Otherwise
// Close the old model/workspace before loading the replacement. A load failure
// leaves the node unloaded. Success needs Verify before Execute. Dimensions
// must already be selected: position compaction depends on them.
ZtaStatus GraphNodeVisionEncoder::Open(const char* checkpoint) {
    if (m_queue >= 0) return ZtaStatusBusy;
    if (!checkpoint || !*checkpoint) return ZtaStatusFail;
    Close();
    std::unique_ptr<Model> model(new Model);
    if (!model->load(checkpoint,m_imageWidth,m_imageHeight)) return ZtaStatusFail;
    m_model = std::move(model);
    return ZtaStatusOk;
}

// Validate the bound planar RGB INT8 input and exact byte count. Input pixels
// must already follow the documented signed preprocessing convention; this
// function checks metadata, not pixel values. Output must be FP32 Split with
// shape [T/16,576] and exact byte count. If it has no buffer, create one via the
// caller-owned TENSOR; an existing incompatible buffer fails instead of resizing.
// Return Busy during a run, Fail on any invalid state, Ok and set m_verified
// on success. No Run arena allocation or numerical kernel work occurs here.
ZtaStatus GraphNodeVisionEncoder::Verify() {
    if (m_queue >= 0) return ZtaStatusBusy;
    m_verified = false;
    if (!m_model || !m_image || !m_tokens || !m_image->GetBuf() ||
        m_image->GetDimension()->size() != 3 || m_image->GetDimension(0) != 3 ||
        m_image->GetDimension(1) != m_imageHeight || m_image->GetDimension(2) != m_imageWidth ||
        m_image->GetDataType() != TensorDataTypeInt8 ||
        m_image->GetFormat() != TensorFormatSplit || m_image->GetObjType() != TensorObjTypeRGB ||
        m_image->GetBufLen() != 3 * m_imageWidth * m_imageHeight) return ZtaStatusFail;
    const int outputTokens = (m_imageWidth / patchSize) * (m_imageHeight / patchSize) / (shuffle * shuffle);
    std::vector<int> shape = {outputTokens,textWidth};
    if (!m_tokens->GetBuf()) {
        if (m_tokens->Create(TensorDataTypeFloat32,TensorFormatSplit,TensorObjTypeUnknown,shape) != ZtaStatusOk)
            return ZtaStatusFail;
    }
    if (!m_tokens->GetBuf() || m_tokens->GetDataType() != TensorDataTypeFloat32 ||
        m_tokens->GetFormat() != TensorFormatSplit || *m_tokens->GetDimension() != shape ||
        m_tokens->GetBufLen() != outputTokens*textWidth*int(sizeof(float))) return ZtaStatusFail;
    m_verified = true;
    return ZtaStatusOk;
}

// Public timed wrapper around execute(). Every call contributes to statistics,
// including Pending and Fail. Attribute duration to the stage at call entry,
// or Setup when idle. That bucket can include waiting for the previous slice's
// fence because the logical stage advances at submission time.
ZtaStatus GraphNodeVisionEncoder::Execute(int queue, int stepMode) {
    const uint32_t start = milliseconds();
    // Index 0 covers setup. Other entries are the stage at call entry, including
    // its completion polls. One Execute call never advances into another stage.
    const size_t stage = m_queue >= 0 ? size_t(m_run->stage) + 1 : 0;
    const ZtaStatus status = execute(queue, stepMode);
    const uint32_t elapsed = milliseconds() - start;
    m_stageStats[stage].maxMs = std::max(m_stageStats[stage].maxMs, elapsed);
    ++m_stageStats[stage].calls;
    m_maxExecuteMs = std::max(m_maxExecuteMs, elapsed);
    ++m_executeCalls;
    return status;
}

// Poll/submit the encoder on a valid nonnegative graph queue. Requires Verify;
// switching queues during an active run fails. On the first call, allocate/reuse
// Run, restart, submit a queue marker and return Pending. The marker also orders
// the encoder after an upstream image producer on the same graph queue.
//
// Later calls first poll AllRequestAreCompleted; unfinished work returns Pending.
// When ready, process only the stage selected at entry, possibly several batches:
//   stepMode > 0: approximate CPU submission budget of stepMode milliseconds;
//   stepMode = 0: default budget of 1 millisecond;
//   stepMode < 0: finish the current stage without a time budget.
// At least one step runs; a single kernel/step may exceed the budget. Stage
// boundaries always yield, even with negative stepMode. Submit a completion
// marker after the slice and return Pending. Done becomes Ok only on a later
// poll after the final marker, followed by a cache flush and clearing m_queue.
// Keep workspace for reuse; a further Execute after Ok starts a new image run.
// Output is ready only at Ok. This is cooperative polling, not a hard timeout.
ZtaStatus GraphNodeVisionEncoder::execute(int queue, int stepMode) {
    if (!m_verified || !m_model || (m_queue >= 0 && queue != m_queue)) return ZtaStatusFail;
    if (m_queue < 0) {
        // Allocate once, then reuse until an explicit Reset().
        if (!m_run) m_run.reset(new Run(m_imageWidth,m_imageHeight));
        if (!m_run->allocated()) return ZtaStatusFail;
        m_run->restart();
        m_queue = queue;
        // ztaInit starts a fresh queue with last response 0xffffff and last job 0.
        // Submit a marker before polling, also fencing any upstream image producer.
        ztaJobDone(GetJobId(queue));
        return ZtaStatusPending;
    }
    if (!AllRequestAreCompleted(queue)) return ZtaStatusPending;
    if (m_run->stage == Run::Done) {
        FLUSH_DATA_CACHE();
        m_queue = -1;
        // Keep workspace for reuse. The application chooses when to Reset().
        return ZtaStatusOk;
    }
    const uint32_t start = milliseconds();
    const uint32_t budget = stepMode > 0 ? uint32_t(stepMode) : 1;
    const Run::Stage stage = m_run->stage;
    do {
        m_run->step(*m_model,*m_image,static_cast<float*>(m_tokens->GetBuf()));
    } while (m_run->stage == stage && (stepMode < 0 || milliseconds()-start < budget));
    // Fence this slice on the owning graph queue. Scratch and weight views stay
    // alive until the fence completes, including across the final connector.
    ztaJobDone(GetJobId(queue));
    return ZtaStatusPending;
}
