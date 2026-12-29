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

#ifndef _TARGET_APPS_LLM_LLM_H_
#define _TARGET_APPS_LLM_LLM_H_

#include "stdint.h"
#include <string>
#include <vector>
#include "../../base/types.h"
#include "../../base/graph.h"
#include "tokenizer.h"
#include "../../base/zuf.h"

// Text embedding format for PC AND target builds; define consistently project-wide.
// 1: row-major INT8 + IEEE FP16 block32 scales; 0: direct IEEE FP16 table.

#ifndef LLM_TOKEN_EMBEDDING_INT8
#define LLM_TOKEN_EMBEDDING_INT8 1
#endif
#if LLM_TOKEN_EMBEDDING_INT8 != 0 && LLM_TOKEN_EMBEDDING_INT8 != 1
#error LLM_TOKEN_EMBEDDING_INT8 must be 0 or 1
#endif

#define MAX_NLAYERS 32 

#define GS 32

#define MIN_TOKEN_PROBABILITY 0.1

// --------------------------------------------------------------------------
// WeightTensor -- borrowed ZUF matrix descriptor
//
// q points to packed Q4/Q8 weight storage, s to IEEE FP16 group scales.
// The PC reads [output,input] weights with [output,group] scales. The FPGA
// reads packed weights with [group,output] scales. Both borrow the ZUF data.
// No allocation/free belongs to this descriptor. Data is valid
// only while the owning node's m_zuf remains open.
// --------------------------------------------------------------------------
typedef struct {
    ZUF_QUANT quant;
    uint8_t* q;
    float16_t* s;
} WeightTensor;

// --------------------------------------------------------------------------
// ActivationTensor -- view into the owned runtime arena
//
// q holds contiguous signed INT16 activations; s holds BF16 dequantization
// scales, one per GS=32 values. Approximate decode: x[i]=q[i]*BF16(s[i/GS]).
// Pointers are invalidated by Reset/Close and must never be freed individually.
// --------------------------------------------------------------------------
typedef struct {
    int16_t* q;
    float16_t* s;
} ActivationTensor;

#ifndef MAX_LLM_SEQ_LEN
#define MAX_LLM_SEQ_LEN 1024
#endif

// --------------------------------------------------------------------------
// GraphNodeLLM -- one model, one conversation, one cooperative execution stream
//
// Typical use: Open -> optional SystemPrompt -> optional VisionPrompt ->
// UserPrompt, then Execute polls. Vision/user requests queue behind active work.
// Read/clear m_output between polls. SystemPrompt remains the initial request.
// Subsequent user turns reuse KV history; Clear rewinds to system + current image.
// Reset releases working RAM while preserving model/tokenizer; Close releases all.
//
// Ownership: m_zuf backs borrowed weight arrays; this node owns the tokenizer
// and one numeric arena. Vision tensors are borrowed, never deleted here.
// No image preprocessing/vision encoding is performed by this class.
// Methods and kernel scratch/static buffers assume serialized use, not thread safety.
// This documentation describes the attached implementation without changing behavior.
// --------------------------------------------------------------------------

class GraphNodeLLM : public GraphNode {
public:
    // --------------------------------------------------------------------------
    // GraphNodeLLM
    //
    // Construct unloaded/Idle; no model or workspace allocation.
    // --------------------------------------------------------------------------
    GraphNodeLLM();
    // --------------------------------------------------------------------------
    // ~GraphNodeLLM
    //
    // Close the node and release owned resources.
    // --------------------------------------------------------------------------
    ~GraphNodeLLM() override;
    // --------------------------------------------------------------------------
    // Create
    //
    // Graph hook: Ok when Idle; does not load or allocate a model.
    // --------------------------------------------------------------------------
    ZtaStatus Create();
    // --------------------------------------------------------------------------
    // Open
    //
    // Replace model from ZUF while Idle; failure leaves node unloaded.
    // --------------------------------------------------------------------------
    ZtaStatus Open(const char* checkpoint_path);
    // --------------------------------------------------------------------------
    // Close
    //
    // Drain and release conversation, arena, tokenizer and ZUF weights.
    // --------------------------------------------------------------------------
    void Close();
    // --------------------------------------------------------------------------
    // Verify
    //
    // Check model/tokenizer readiness; no exhaustive tensor validation.
    // --------------------------------------------------------------------------
    ZtaStatus Verify() override;
    // --------------------------------------------------------------------------
    // Execute
    //
    // Poll same graph queue until Ok/Fail; Pending includes queued prompts.
    // stepMode<0 disables layer time slicing; otherwise budget=max(1,stepMode) ms.
    // Ok can also mean context-limit rejection with a warning in m_output.
    // --------------------------------------------------------------------------
    ZtaStatus Execute(int queue, int stepMode) override;

    // Stage or queue an image for the next UserPrompt; no inference or tensor copy.
    // The caller owns the tensor and keeps its data valid through that turn.
    // Once consumed, Clear retains the image in the conversation's KV cache.
    // --------------------------------------------------------------------------
    // VisionPrompt
    //
    // Queue behind active work, or stage immediately when idle. When activated,
    // replace the previous image and later conversation, retaining system KV.
    // Borrow FP32 Split [vision_rows,dim] for the next user turn. Its image
    // prefix is processed immediately after system KV; no copy/encoding here.
    // Caller retains storage through the turn. An Idle staged image can be replaced.
    // --------------------------------------------------------------------------
    ZtaStatus VisionPrompt(TENSOR* visionTokens);
    // --------------------------------------------------------------------------
    // UserPrompt
    //
    // Copy user text; queue behind active work or stage Pending when idle.
    // Execute processes queued requests in order and generates the reply.
    // --------------------------------------------------------------------------
    ZtaStatus UserPrompt(const char* text);
    // --------------------------------------------------------------------------
    // SystemPrompt
    //
    // Copy initial system text; only at position zero without a staged image.
    // Execute prefills it but generates no reply.
    // --------------------------------------------------------------------------
    ZtaStatus SystemPrompt(const char* text); // First message; no reply generated.

    // Both operations drain outstanding jobs. Clear keeps allocated capacity;
    // Reset also releases all working storage. Weights/tokenizer stay resident.
    // --------------------------------------------------------------------------
    // Clear
    //
    // Drain and rewind to completed system + current image prefix (or system
    // alone if no image has completed). Drop subsequent user/assistant history,
    // any staged image and all queued requests. Retain the numeric workspace.
    // --------------------------------------------------------------------------
    void Clear();

    // --------------------------------------------------------------------------
    // Reset
    //
    // Forget all context, including saved system/image prefixes, and release
    // working arena/text capacities. Keep model weights/tokenizer resident.
    // --------------------------------------------------------------------------
    void Reset();
    // --------------------------------------------------------------------------
    // SetConsoleOutput
    //
    // Control stdout streaming only; accepted text still accumulates in m_output.
    // --------------------------------------------------------------------------
    void SetConsoleOutput(bool enabled) { m_consoleOutput = enabled; }
    // --------------------------------------------------------------------------
    // SetSamplingPolicy
    //
    // Configure temperature/top-K/cumulative-p/min-p and response cap.
    // See sampling() for the exact cutoff behavior.
    // --------------------------------------------------------------------------
    ZtaStatus SetSamplingPolicy(float temperature,float p,float min_p,int k,int maxTokenResponse);
    // --------------------------------------------------------------------------
    // SetSamplingPolicyGreedy
    //
    // Select argmax; retains any previously set maximum response length.
    // --------------------------------------------------------------------------
    ZtaStatus SetSamplingPolicyGreedy(int maxTokenResponse);
    // --------------------------------------------------------------------------
    // ClearStat
    //
    // Reset throughput counters independently of conversation state.
    // --------------------------------------------------------------------------
    void ClearStat();
    // --------------------------------------------------------------------------
    // GetStatTokPerSec
    //
    // All committed positions per second across finished turns, including prefill.
    // --------------------------------------------------------------------------
    float GetStatTokPerSec();
    // --------------------------------------------------------------------------
    // GetStatNumTokens
    //
    // Count all committed positions since ClearStat, not just generated text.
    // --------------------------------------------------------------------------
    uint32_t GetStatNumTokens();
    std::string m_output; // Streamed text; callers may consume/clear it between polls.

private:
    // --------------------------------------------------------------------------
    // Execution state
    //
    // Idle accepts input; Pending starts framing; Tokenizing can yield; Prefill
    // commits prompt/image positions; Generate samples and forwards reply tokens;
    // Ending commits end marker plus NL. Failed rejects Execute until cleared.
    // --------------------------------------------------------------------------
    enum class State { Idle, Pending, Tokenizing, Prefill, Generate, Ending, Failed };
    // --------------------------------------------------------------------------
    // loadModel
    //
    // Internal ZUF reader used by Open. Reads llama.* metadata, caps context at
    // MAX_LLM_SEQ_LEN and validates basic dimensions/head ratios/layer capacity.
    // Define d=dim, hq=n_heads, hkv=n_kv_heads, dh=d/hq, dk=dh*hkv.
    // Derived scalars are inv_dim=1/d and inv_sqrtf_head_size=1/sqrt(dh).
    // --------------------------------------------------------------------------
    ZtaStatus loadModel(const char* path);
    // --------------------------------------------------------------------------
    // initializeTokenizer
    //
    // Build the owned tokenizer from ZUF vocabulary. Prefer TokenizerSPM when
    // scores exist; otherwise use TokenizerBFE when merges exist; fail if neither.
    // Ordinary text framing uses tokenizer BOS, role text and NL; EOS ends a turn.
    // If smolvlm.image_token_id exists, locate <end_of_utterance>,
    // <fake_token_around_image> and <global-img> in the vocabulary and require them.
    // SmolVLM role strings are User:, Assistant:, System:; its end marker replaces EOS.
    // Precompute role prefixes once, then Clear tokenizer's current working state.
    // Image support is inferred from checkpoint metadata, not an external encoder
    // configuration. This method expects fresh framing vectors from Open/Close.
    // --------------------------------------------------------------------------
    ZtaStatus initializeTokenizer();
    // --------------------------------------------------------------------------
    // allocateWorkingMemory
    //
    // Lazily allocate every numeric runtime tensor in one owned arena; return Ok
    // if already allocated, Fail if model/tokenizer are missing or malloc fails.
    // workingArray supplies a shared sizing/binding layout with 16-byte-aligned
    // starts. Keep the original malloc pointer for free; aligned base is interior.
    // --------------------------------------------------------------------------
    ZtaStatus allocateWorkingMemory();
    // --------------------------------------------------------------------------
    // submit
    //
    // Shared prompt submission: copy text into m_userPrompt and enter Pending.
    // Requires Idle, loaded model and nonnull text. A system prompt additionally
    // requires m_pos==0 and no staged image. Empty text is allowed by this method.
    // Fresh SmolVLM text-only turns receive a leading space. Questions resumed
    // after Clear continue the saved image framing with its original spacing.
    // Clear only streamed output/console newline state; retain previous KV history.
    // No tokenization or forward pass occurs here. Concurrent submissions return Busy.
    // --------------------------------------------------------------------------
    ZtaStatus submit(const char* text, bool system);
    // Internal rewind/staging helpers preserve later queued requests. Public
    // Clear discards them. Queued text is owned; image tensors remain borrowed.
    void clearCurrentPrompt();
    void stageVision(TENSOR* tokens);
    // --------------------------------------------------------------------------
    // preparePrompt
    //
    // Build only the new turn; existing history is already in KV. When Clear
    // restored an image prefix, omit the already-cached User: and image framing.
    // Pending starts framing and Tokenizing resumes StringToToken with nullptr.
    // Framing: optional first SmolVLM BOS; role prefix; optional image boundary,
    // global-image marker, V placeholder image IDs, closing boundary; user/system
    // text; end marker; NL; and (for user turns) assistant prefix.
    // [m_imageBegin,m_imageEnd) identifies placeholders whose embeddings are replaced
    // by vision rows. Text token IDs alone are not used for those positions.
    // --------------------------------------------------------------------------
    ZtaStatus preparePrompt(int timeout);
    // --------------------------------------------------------------------------
    // finish
    //
    // Complete a turn: accumulate elapsed milliseconds, release active queue ID,
    // set Idle on Ok or Failed otherwise, and drop temporary prompt/image references.
    // Retain KV/m_pos, weights, runtime allocation, output text and sampling policy.
    // Does not delete the borrowed image or independently drain queued jobs; callers
    // establish the appropriate completion boundary before finishing. Returns
    // Pending when another prompt is queued; failures discard queued requests.
    // --------------------------------------------------------------------------
    ZtaStatus finish(ZtaStatus status);
    // --------------------------------------------------------------------------
    // warnContextLimit
    //
    // Append a context-limit message to m_output and optionally print it with CRLF.
    // Does not clear history or change state itself. The caller decides whether to
    // reject the new turn or finish generation with ending tokens.
    // --------------------------------------------------------------------------
    void warnContextLimit();
    // --------------------------------------------------------------------------
    // matmul
    //
    // Dispatch quantized matrix-vector product y[D]=W[D,N]*x[N]. x_v is INT16
    // and x_s contains one BF16 scale per gs inputs; w holds packed integer weights
    // and IEEE FP16 scales. For output o and G=N/gs, logical math is
    //   y[o] ~= SUM(g=0..G-1) sx[g]*sw[g,o]*
    //                   SUM(j=0..gs-1) qx[g*gs+j]*qw[o,g*gs+j].
    // The kernel returns BF16 values after INT32 group dots and FP32 accumulation.
    // INT4 selects q4; every other quant enum falls through to q8, not a validation
    // switch. No bias/activation. Target weights must already use target reordering.
    // --------------------------------------------------------------------------
    void matmul(int req_id,int N,int D,int gs,int16_t* x_v,float16_t* x_s,WeightTensor* w,float16_t* result);
    // --------------------------------------------------------------------------
    // forward
    //
    // Run or resume the decoder for ONE sequence position; borrowed return pointer
    // is m_runtime.logits. token>=0 starts at layer zero and records token/pos;
    // token<0 resumes stored m_l/m_fwPos/m_fwToken after a timed yield.
    // inputEmbedding, when supplied, is one IEEE FP16 [dim] row (not FP32 vision data).
    // Otherwise select/dequantize the text embedding. The row must remain valid
    // across resumes. First-layer input is IEEE FP16; later activations are BF16.
    // --------------------------------------------------------------------------
    float16_t* forward(int token,int pos,int timeout=0,float16_t* inputEmbedding=nullptr);
    // --------------------------------------------------------------------------
    // sampling
    //
    // Return a vocabulary ID from BF16 logits after caller-established completion.
    // Greedy path uses argmax. Non-greedy path intends: top-K of logits/temperature,
    // softmax over those K values, filter by cumulative p and relative min_p,
    // renormalize retained candidates, then draw from their cumulative distribution.
    // For retained candidates i: P[i]=exp(z[i])/SUM(j) exp(z[j]); sample from P.
    // --------------------------------------------------------------------------
    int sampling(float16_t* logits);
    // --------------------------------------------------------------------------
    // printPiece
    //
    // Print exactly length bytes if console output is enabled. Insert CR before
    // an LF not already preceded by CR, remembering state across token boundaries;
    // flush stdout immediately. Does not append to m_output. The caller supplies
    // valid byte storage; this is output normalization, not token decoding.
    // --------------------------------------------------------------------------
    void printPiece(const char* piece,size_t length);
    // --------------------------------------------------------------------------
    // safe_printf
    //
    // Filter a tokenizer display piece, print it and append accepted bytes to
    // m_output. Ignore null/empty strings; for image-capable models also suppress
    // whole pieces enclosed in angle brackets. Reject single low control bytes
    // except whitespace; allow bytes >=0x80 and multi-byte pieces.
    // Console CRLF normalization does not alter bytes appended to m_output.
    // Disabling console output still allows m_output to collect text.
    // --------------------------------------------------------------------------
    void safe_printf(char* piece);

    // Resident model ownership: tokenizer and ZUF survive Reset, not Close.
    ZUF m_zuf;
    Tokenizer* m_tokenizer = nullptr;
    bool m_modelLoaded = false;
    void* m_workingMemory = nullptr;
    size_t m_workingBytes = 0;
#if LLM_TOKEN_EMBEDDING_INT8
    const int8_t* m_tokenEmbeddingQ = nullptr;
    const float16_t* m_tokenEmbeddingS = nullptr;
#endif
    // Model-specific framing is prepared once by Open(), independently of images.
    std::vector<int> m_userPrefix, m_systemPrefix, m_assistantPrefix;
    int m_imageToken = -1, m_imageBoundary = -1, m_globalImage = -1, m_endToken = -1;
    TENSOR* m_visionTokens = nullptr; // Borrowed pending/current image, never deleted here.
    struct PendingPrompt {
        TENSOR* vision; // Nonnull: replace image; null: submit the owned user text.
        std::string text;
    };
    std::vector<PendingPrompt> m_pendingPrompts;
    // Current-turn metadata only; older turns survive in KV, not this vector.
    std::vector<int> m_promptTokens;
    std::string m_userPrompt;
    State m_state = State::Idle;
    bool m_systemPrompt = false;
    int m_activeQueue = -1;
    uint32_t m_pos = 0; // Number of committed KV positions across all turns.
    // Prefix boundaries are committed only after accelerator completion.
    // Clear restores m_prefixPos; a new image starts at m_systemPos.
    uint32_t m_systemPos = 0, m_prefixPos = 0;
    // Image prefix includes User: and its closing image marker, but no question.
    // When rewound here, the next question continues this already-open user turn.
    bool m_prefixHasImage = false;
    size_t m_promptIndex = 0, m_imageBegin = 0, m_imageEnd = 0;
    int m_endingIndex = 0;
    // Layer-resume flag versus submitted-token completion flag; mutually phased.
    bool m_fwInProgress = false, m_fwWaitForCompletion = false;
    float16_t* m_logits = nullptr;
    int m_token = 0, m_lastToken = -1;
    // Resumable forward cursor: next layer and original token/sequence position.
    uint32_t m_l = 0;
    int m_fwPos = 0, m_fwToken = 0;
    bool m_consoleOutput = true, m_consoleLastCR = false;
    bool m_samplingGreedy = true;
    float m_samplingThreshold = 0.f, m_minp = 0.f, m_samplingScale = 1.f;
    int m_samplingK = 1, m_maxTokenResponse = -1, m_numTokenResponse = 0;
    uint32_t m_startTime = 0;
    struct {
        uint32_t dim; // transformer dimension
        float inv_dim; // 1/dim
        uint32_t hidden_dim; // for ffn layers
        uint32_t n_layers; // number of layers
        uint32_t n_heads; // number of query heads
        uint32_t n_kv_heads; // number of key/value heads (can be < query heads because of multiquery)
        uint32_t vocab_size; // number of checkpoint vocabulary IDs, not byte alphabet size
        uint32_t seq_len; // max sequence length
        float inv_sqrtf_head_size; // 1/sqrt(dim/n_heads)
        float freq_base;
    } m_config;
    struct {
        // Numeric views into m_workingMemory: do not free individual members.
        // d=dim, f=hidden_dim, dk=d*n_kv_heads/n_heads, S=seq_len.
        float16_t *input; // IEEE FP16 [d], persists across timed forward resumes.
        float16_t *x; // BF16 [d], decoder residual stream after first layer input.
        ActivationTensor xq;
        float16_t *xb; // same, but inside a residual branch (dim,)
        ActivationTensor xbq;
        float16_t *xb2; // an additional buffer just for convenience (dim,)
        float16_t *hb; // buffer for hidden dimension in the ffn (hidden_dim,)
        ActivationTensor hbq;
        float16_t *hb2; // buffer for hidden dimension in the ffn (hidden_dim,)
        float16_t *q; // query (dim,)
        float16_t *att; // BF16; heads addressed with stride S, allocation (S+16)*n_heads.
        float16_t *logits; // BF16 [vocab_size]; sampled only after queue completion.
        float16_t* key_cache;   // BF16 [n_layers][S][dk], dk may be smaller than dim.
        float16_t* value_cache; // BF16 [n_layers][S][dk], dk may be smaller than dim.
        float *freq; // FP32 allocation [d]; first d/2 pairs initialized.
        float *cosine; // FP32 allocation [d]; first d/2 pairs used.
        float *sine; // FP32 allocation [d]; first d/2 pairs used.
    } m_runtime;
    struct {
        float16_t* token_embedding_table;    // IEEE FP16 [vocab_size,d] when INT8 embedding is disabled.
        float* rms_att_weight[MAX_NLAYERS]; // (layer, dim) rmsnorm weights
        float* rms_ffn_weight[MAX_NLAYERS]; // (layer, dim)
        float* rms_final_weight; // (dim,)
        WeightTensor  wqq[MAX_NLAYERS]; // Quantized query Wq [d,d]
        WeightTensor  wkq[MAX_NLAYERS]; // Quantized key Wk [dk,d]
        WeightTensor  wvq[MAX_NLAYERS]; // Quantized value Wv [dk,d]
        WeightTensor  woq[MAX_NLAYERS]; // Quantized attention output Wo [d,d]
        WeightTensor  w1q[MAX_NLAYERS]; // Quantized FFN gate W1 [f,d]
        WeightTensor  w2q[MAX_NLAYERS]; // Quantized FFN down W2 [d,f]
        WeightTensor  w3q[MAX_NLAYERS]; // Quantized FFN up W3 [f,d]
        WeightTensor  wclsq; // Quantized classifier Wcls [vocab_size,d]
    } m_weights;
    struct {
        int numTokens; // Every committed forward position, including prompt/ending.
        uint64_t totalTime; // Completed-turn elapsed milliseconds; updated by finish.
    } m_stat;
};

#endif
