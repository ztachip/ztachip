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

#include <assert.h>
#include <algorithm>
#include <utility>
#include <cmath>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <time.h>
#include <math.h>
#include <string.h>
#include <fcntl.h>
#include <stdint.h>
#ifdef __WIN32__
#include <chrono>
#endif
#ifndef __WIN32__
#include <unistd.h>
#endif
#include <sys/stat.h>
#include "../../base/types.h"
#include "../../base/util.h"
#include "../../src/soc.h"
#include "../../base/zta.h"
#include "../../base/ztalib.h"
#include "../../base/ztalog.h"
#include "kernels/llm_m.h"
#include "reference/llm_ref.h"
#include "llm.h"
#include "gguf/zuf.h"
#include "tokenizer.h"

//-------------------------------------------------------------------------
//
// Stateful Llama-style text decoder with optional precomputed vision embeddings.
//
//--------------------------------------------------------------------------

#ifdef __WIN32__
// When running on PC, replace kernel functions with reference implementation version
#define kernel_llm_matmul_q4_exe kernel_ref_llm_matmul_q4_exe
#define kernel_llm_matmul_q8_exe kernel_ref_llm_matmul_q8_exe
// The decoder activation format remains BFLOAT16.
#define kernel_llm_quantize_exe kernel_ref_llm_quantize_exe
#define kernel_llm_rms_exe kernel_ref_llm_rms_exe
#define kernel_llm_dot_product_exe kernel_ref_llm_dot_product_exe
#define kernel_llm_dot_product2_exe kernel_ref_llm_dot_product2_exe
#define kernel_llm_rope_exe kernel_ref_llm_rope_exe
#define kernel_llm_cosine_exe kernel_ref_llm_cosine_exe
#define kernel_llm_sine_exe kernel_ref_llm_sine_exe
#define kernel_llm_residual_exe kernel_ref_llm_residual_exe
#define kernel_llm_SwiGLU_exe kernel_ref_llm_SwiGLU_exe
#define kernel_llm_softmax_exe kernel_ref_llm_softmax_exe
#define kernel_llm_find_max kernel_ref_llm_find_max
#define kernel_llm_scale_exe kernel_ref_llm_scale_exe
#define kernel_llm_find_k_max
#define kernel_llm_token_embedding_exe kernel_ref_llm_token_embedding_exe
#endif


#ifdef __WIN32__
// --------------------------------------------------------------------------
// PC completion shim
//
// Reference kernels run synchronously; this __WIN32__ completion function is empty.
// --------------------------------------------------------------------------
extern "C" void kernel_llm_done()
{
}
// --------------------------------------------------------------------------
// PC timer shim
//
// Return steady-clock milliseconds reduced to 32 bits and cast to int.
// Target builds instead alias TIMEGET to TimeGet; timeout/stat code expects ms.
// --------------------------------------------------------------------------
int TIMEGET()
{
    using namespace std::chrono;
    return int(uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count()));
}
#else
#define TIMEGET TimeGet
#endif

#define K_MAX  100 // Maximum number of highest priority tokens to be chosen from during sampling

// --------------------------------------------------------------------------
// GraphNodeLLM::GraphNodeLLM
//
// Construct an unloaded, idle decoder. Zero runtime/config descriptors and
// statistics; other control members use their in-class initializers.
// No model file, tokenizer or numeric workspace is allocated here.
// --------------------------------------------------------------------------
GraphNodeLLM::GraphNodeLLM() {
    memset(&m_runtime,0,sizeof(m_runtime));
    memset(&m_config,0,sizeof(m_config));
    ClearStat();
}

// --------------------------------------------------------------------------
// GraphNodeLLM::~GraphNodeLLM
//
// Release the node via Close(): drain active graph work, release runtime
// storage/tokenizer, and close the ZUF backing the weight pointers.
// --------------------------------------------------------------------------
GraphNodeLLM::~GraphNodeLLM() { Close(); }

// --------------------------------------------------------------------------
// GraphNodeLLM::Create
//
// Graph-node creation hook. Returns Ok when Idle, Busy otherwise.
// It does not load a model or allocate tensors; use Open(path) for model setup.
// A successful Create() alone does not imply Verify() will succeed.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::Create() {
    return m_state == State::Idle && m_pendingPrompts.empty() ? ZtaStatusOk : ZtaStatusBusy;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::Open
//
// Open a ZUF checkpoint while Idle; null/empty path fails, active state is Busy.
// Closes any previous model before loading the new one. On load failure calls
// Close() again, leaving no usable model. Success retains model/tokenizer but
// defers the numeric workspace allocation until the first Execute prefill.
// The file must match the compile-time token-embedding format and kernel layout.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::Open(const char* path) {
    if (!path || !*path) return ZtaStatusFail;
    if (m_state != State::Idle || !m_pendingPrompts.empty()) return ZtaStatusBusy;
    Close();
    const ZtaStatus status = loadModel(path);
    if (status != ZtaStatusOk) Close();
    return status;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::Verify
//
// Return Ok only when a model is loaded and a tokenizer exists, Fail otherwise.
// This is a readiness check, not an exhaustive tensor-shape/numerical validation;
// it does not require the lazily allocated working arena to exist.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::Verify() {
    return m_modelLoaded && m_tokenizer ? ZtaStatusOk : ZtaStatusFail;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::loadModel
//
// Internal ZUF reader used by Open. Reads llama.* metadata, caps context at
// MAX_LLM_SEQ_LEN and validates basic dimensions/head ratios/layer capacity.
// Define d=dim, hq=n_heads, hkv=n_kv_heads, dh=d/hq, dk=dh*hkv.
// Derived scalars are inv_dim=1/d and inv_sqrtf_head_size=1/sqrt(dh).
//
// With LLM_TOKEN_EMBEDDING_INT8=1, require row-major signed INT8 [vocab,d],
// IEEE FP16 scales [vocab,d/32], block=32, layout=0, scale_format=16. Reject
// negative/non-finite scales, -128 weights, and nonzero weights in zero-scale
// groups. Positive FP16 subnormal scales are not rejected by this validation.
// With the switch off, load an IEEE FP16 [vocab,d] table directly.
//
// Bind attention/FFN/output weight buffers from m_zuf, without creating another
// copy here. Norm weights are FP32; quantized matrix scale arrays are read as
// FP16. Matrix metadata chooses Q4/Q8 dispatch later. Unlike embeddings, most
// other arrays are checked for successful reads, not exact element counts.
// Initialize tokenizer/framing, set m_modelLoaded and flush cache on success.
// Open handles partial-failure cleanup. Static key buffers imply this loader is
// not designed for concurrent calls from different threads.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::loadModel(const char* checkpoint_path) {
    int head_size;
    uint32_t sz;
    uint32_t quant;
    static char key[100];
    static char keyf[100];
    static char keyq[100];
    static char keys[100];

    printf("Opening model\r\n");

    if(m_zuf.Open(checkpoint_path) != ZtaStatusOk)
        return ZtaStatusFail;

    if(!m_zuf.ReadItemU32("llama.embedding_length", m_config.dim))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemU32("llama.feed_forward_length", m_config.hidden_dim))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemU32("llama.block_count", m_config.n_layers))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemU32("llama.attention.head_count", m_config.n_heads))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemU32("llama.attention.head_count_kv", m_config.n_kv_heads))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemU32("llama.vocab_size", m_config.vocab_size))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemU32("llama.context_length", m_config.seq_len))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemFloat("llama.rope.freq_base", m_config.freq_base))
        return ZtaStatusFail;

    if(m_config.seq_len > MAX_LLM_SEQ_LEN)
        m_config.seq_len = MAX_LLM_SEQ_LEN;

    if (!m_config.n_layers || m_config.n_layers > MAX_NLAYERS || !m_config.hidden_dim ||
        m_config.hidden_dim % GS || !m_config.dim || m_config.dim % GS || !m_config.n_heads ||
        !m_config.n_kv_heads || m_config.n_heads % m_config.n_kv_heads ||
        m_config.dim % m_config.n_heads || m_config.seq_len < 2) return ZtaStatusFail;

    m_config.inv_dim = 1/(float)m_config.dim;

    head_size = m_config.dim / m_config.n_heads;

    m_config.inv_sqrtf_head_size=1/sqrtf(head_size);

    const uint64_t embeddingCount = uint64_t(m_config.vocab_size) * m_config.dim;
    if (!m_config.dim || !m_config.vocab_size || embeddingCount > UINT32_MAX)
        return ZtaStatusFail;
#if LLM_TOKEN_EMBEDDING_INT8
    m_tokenEmbeddingQ = nullptr;
    m_tokenEmbeddingS = nullptr;
    m_weights.token_embedding_table = nullptr;
    uint32_t format = 0, block = 0, layout = 0, scaleFormat = 0, nq = 0, ns = 0;
    uint8_t* q = nullptr;
    float16_t* scales = nullptr;
    if (!m_zuf.ReadItemU32("token_embd.weight.f", format) || format != ZUF_QUANT_INT8 ||
        m_config.dim % 32 != 0 ||
        !m_zuf.ReadItemU32("token_embd.weight.block", block) || block != 32 ||
        !m_zuf.ReadItemU32("token_embd.weight.layout", layout) || layout != 0 ||
        !m_zuf.ReadItemU32("token_embd.weight.scale_format", scaleFormat) || scaleFormat != 16 ||
        !m_zuf.ReadArrayU8("token_embd.weight.q", nq, &q) || nq != embeddingCount ||
        !m_zuf.ReadArrayFP16("token_embd.weight.s", ns, &scales) || ns != embeddingCount / 32) {
        fprintf(stderr, "Expected INT8/FP16 block32 token embeddings (LLM_TOKEN_EMBEDDING_INT8=1).\r\n");
        return ZtaStatusFail;
    }
    const int8_t* signedQ = reinterpret_cast<const int8_t*>(q);
    for (size_t g = 0; g < ns; ++g) {
        const uint16_t bits = uint16_t(scales[g]);
        if ((bits & 0x8000u) || (bits & 0x7c00u) == 0x7c00u) return ZtaStatusFail;
        for (int k = 0; k < 32; ++k)
            if (signedQ[g * 32 + k] == -128 || (!bits && signedQ[g * 32 + k]))
                return ZtaStatusFail;
    }
    m_tokenEmbeddingQ = signedQ;
    m_tokenEmbeddingS = scales;
#else
    if (!m_zuf.ReadArrayFP16("token_embd.weight", sz, &m_weights.token_embedding_table) || sz != embeddingCount) {
        fprintf(stderr, "Expected FP16 token embeddings (LLM_TOKEN_EMBEDDING_INT8=0).\r\n");
        return ZtaStatusFail;
    }
#endif

    for(int i=0;i < (int)m_config.n_layers;i++) {
        sprintf(key, "blk.%d.attn_norm.weight", i);
        if(!m_zuf.ReadArrayFloat(key, sz, &m_weights.rms_att_weight[i]))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(keyf, "blk.%d.attn_q.weight.f", i);
        sprintf(keyq, "blk.%d.attn_q.weight.q", i);
        sprintf(keys, "blk.%d.attn_q.weight.s", i);
        if(!m_zuf.ReadItemU32(keyf,quant))
            return ZtaStatusFail;
        m_weights.wqq[i].quant = (ZUF_QUANT)quant;
        if(!m_zuf.ReadArrayU8(keyq, sz, &m_weights.wqq[i].q))
            return ZtaStatusFail;
        if(!m_zuf.ReadArrayFP16(keys, sz, (float16_t **)&m_weights.wqq[i].s))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(keyf, "blk.%d.attn_k.weight.f", i);
        sprintf(keyq, "blk.%d.attn_k.weight.q", i);
        sprintf(keys, "blk.%d.attn_k.weight.s", i);
        if(!m_zuf.ReadItemU32(keyf,quant))
            return ZtaStatusFail;
        m_weights.wkq[i].quant = (ZUF_QUANT)quant;
        if(!m_zuf.ReadArrayU8(keyq, sz, &m_weights.wkq[i].q))
            return ZtaStatusFail;
        if(!m_zuf.ReadArrayFP16(keys, sz, (float16_t **) & m_weights.wkq[i].s))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(keyf, "blk.%d.attn_v.weight.f", i);
        sprintf(keyq, "blk.%d.attn_v.weight.q", i);
        sprintf(keys, "blk.%d.attn_v.weight.s", i);
        if(!m_zuf.ReadItemU32(keyf,quant))
            return ZtaStatusFail;
        m_weights.wvq[i].quant = (ZUF_QUANT)quant;
        if(!m_zuf.ReadArrayU8(keyq, sz, &m_weights.wvq[i].q))
            return ZtaStatusFail;
        if(!m_zuf.ReadArrayFP16(keys, sz, (float16_t **) & m_weights.wvq[i].s))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(keyf, "blk.%d.attn_output.weight.f", i);
        sprintf(keyq, "blk.%d.attn_output.weight.q", i);
        sprintf(keys, "blk.%d.attn_output.weight.s", i);
        if(!m_zuf.ReadItemU32(keyf,quant))
            return ZtaStatusFail;
        m_weights.woq[i].quant = (ZUF_QUANT)quant;
        if(!m_zuf.ReadArrayU8(keyq, sz, &m_weights.woq[i].q))
            return ZtaStatusFail;
        if(!m_zuf.ReadArrayFP16(keys, sz, (float16_t **) & m_weights.woq[i].s))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(key, "blk.%d.ffn_norm.weight", i);
        if(!m_zuf.ReadArrayFloat(key,sz,&m_weights.rms_ffn_weight[i]))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(keyf, "blk.%d.ffn_gate.weight.f", i);
        sprintf(keyq, "blk.%d.ffn_gate.weight.q", i);
        sprintf(keys, "blk.%d.ffn_gate.weight.s", i);
        if(!m_zuf.ReadItemU32(keyf,quant))
            return ZtaStatusFail;
        m_weights.w1q[i].quant = (ZUF_QUANT)quant;
        if(!m_zuf.ReadArrayU8(keyq, sz, &m_weights.w1q[i].q))
            return ZtaStatusFail;
        if(!m_zuf.ReadArrayFP16(keys, sz, (float16_t **) & m_weights.w1q[i].s))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(keyf, "blk.%d.ffn_down.weight.f", i);
        sprintf(keyq, "blk.%d.ffn_down.weight.q", i);
        sprintf(keys, "blk.%d.ffn_down.weight.s", i);
        if(!m_zuf.ReadItemU32(keyf,quant))
            return ZtaStatusFail;
        m_weights.w2q[i].quant = (ZUF_QUANT)quant;
        if(!m_zuf.ReadArrayU8(keyq, sz, &m_weights.w2q[i].q))
            return ZtaStatusFail;
        if(!m_zuf.ReadArrayFP16(keys, sz, (float16_t **) & m_weights.w2q[i].s))
            return ZtaStatusFail;
    }

    for (int i = 0; i < (int)m_config.n_layers; i++) {
        sprintf(keyf, "blk.%d.ffn_up.weight.f", i);
        sprintf(keyq, "blk.%d.ffn_up.weight.q", i);
        sprintf(keys, "blk.%d.ffn_up.weight.s", i);
        if(!m_zuf.ReadItemU32(keyf,quant))
            return ZtaStatusFail;
        m_weights.w3q[i].quant = (ZUF_QUANT)quant;
        if(!m_zuf.ReadArrayU8(keyq, sz, &m_weights.w3q[i].q))
            return ZtaStatusFail;
        if(!m_zuf.ReadArrayFP16(keys, sz, (float16_t **) & m_weights.w3q[i].s))
            return ZtaStatusFail;
    }

    if(!m_zuf.ReadArrayFloat("output_norm.weight", sz, &m_weights.rms_final_weight))
        return ZtaStatusFail;
    if(!m_zuf.ReadItemU32("output.weight.f",quant))
        return ZtaStatusFail;
    m_weights.wclsq.quant = (ZUF_QUANT)quant;
    if(!m_zuf.ReadArrayU8("output.weight.q", sz, &m_weights.wclsq.q))
        return ZtaStatusFail;
    if(!m_zuf.ReadArrayFP16("output.weight.s", sz, (float16_t **)(&m_weights.wclsq.s)))
        return ZtaStatusFail;

    if (initializeTokenizer() != ZtaStatusOk) return ZtaStatusFail;
    m_modelLoaded = true;
    FLUSH_DATA_CACHE();
    return ZtaStatusOk;
}

namespace {
// --------------------------------------------------------------------------
// workingArray<T> -- aligned arena layout helper
//
// Align offset upward to 16 bytes; return base+offset as T*, then advance by
// count*sizeof(T). With base==nullptr, return nullptr but compute the same size.
// The two-pass allocator relies on identical call order/counts. No allocation,
// bounds check or object construction occurs here; used only for numeric arrays.
// --------------------------------------------------------------------------
template<typename T>
T* workingArray(uint8_t* base, size_t& offset, size_t count) {
    offset = (offset + 15) & ~size_t(15);
    T* result = base ? reinterpret_cast<T*>(base + offset) : nullptr;
    offset += count * sizeof(T);
    return result;
}
}

// --------------------------------------------------------------------------
// GraphNodeLLM::allocateWorkingMemory
//
// Lazily allocate every numeric runtime tensor in one owned arena; return Ok
// if already allocated, Fail if model/tokenizer are missing or malloc fails.
// workingArray supplies a shared sizing/binding layout with 16-byte-aligned
// starts. Keep the original malloc pointer for free; aligned base is interior.
//
// For d=dim, f=hidden_dim, L=n_layers, S=seq_len, dk=d*n_kv_heads/n_heads:
//   each KV cache contains L*S*dk 16-bit elements (both caches: 4*L*S*dk bytes).
// Other buffers hold embeddings, residuals, FFN activations, quantized vectors,
// attention scores, logits and FP32 RoPE tables. Zero the arena on allocation.
// For even i=0,2,...,d-2: freq[i/2]=freq_base^(-(i%head_size)/head_size).
// Frequencies repeat per head; cosine/sine are calculated later for each position.
// Reset frees the arena; Clear retains it. No model weights are allocated here.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::allocateWorkingMemory() {
    if (m_workingMemory && m_tokenizer) return ZtaStatusOk;
    if (!m_modelLoaded || !m_tokenizer) return ZtaStatusFail;
    const size_t dim = m_config.dim, hidden = m_config.hidden_dim;
    const size_t kv = dim * m_config.n_kv_heads / m_config.n_heads;
    const size_t cache = size_t(m_config.n_layers) * m_config.seq_len * kv;
    // One block for every numeric working tensor, including KV. A sizing pass
    // and a binding pass share the same layout, with 16-byte alignment throughout.
    auto bind = [&](uint8_t* base) -> size_t {
        size_t offset = 0;
        m_runtime.input = workingArray<float16_t>(base,offset,dim);
        m_runtime.x = workingArray<float16_t>(base,offset,dim);
        m_runtime.xb = workingArray<float16_t>(base,offset,dim);
        m_runtime.xb2 = workingArray<float16_t>(base,offset,dim);
        m_runtime.hb = workingArray<float16_t>(base,offset,hidden);
        m_runtime.hb2 = workingArray<float16_t>(base,offset,hidden);
        m_runtime.q = workingArray<float16_t>(base,offset,dim);
        m_runtime.key_cache = workingArray<float16_t>(base,offset,cache);
        m_runtime.value_cache = workingArray<float16_t>(base,offset,cache);
        m_runtime.att = workingArray<float16_t>(base,offset,size_t(m_config.seq_len+16)*m_config.n_heads);
        m_runtime.logits = workingArray<float16_t>(base,offset,m_config.vocab_size);
        m_runtime.xbq.q = workingArray<int16_t>(base,offset,dim);
        m_runtime.xbq.s = workingArray<float16_t>(base,offset,dim/GS);
        m_runtime.hbq.q = workingArray<int16_t>(base,offset,hidden);
        m_runtime.hbq.s = workingArray<float16_t>(base,offset,hidden/GS);
        m_runtime.xq.q = workingArray<int16_t>(base,offset,dim);
        m_runtime.xq.s = workingArray<float16_t>(base,offset,dim/GS);
        m_runtime.freq = workingArray<float>(base,offset,dim);
        m_runtime.cosine = workingArray<float>(base,offset,dim);
        m_runtime.sine = workingArray<float>(base,offset,dim);
        return offset;
    };
    m_workingBytes = bind(nullptr);
    m_workingMemory = malloc(m_workingBytes + 15);
    if (!m_workingMemory) { m_workingBytes = 0; return ZtaStatusFail; }
    uint8_t* base = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(m_workingMemory)+15)&~uintptr_t(15));
    memset(base,0,m_workingBytes);
    bind(base);
    const int head_size = int(dim / m_config.n_heads);
    for (uint32_t i = 0; i < dim; i += 2)
        m_runtime.freq[i/2] = 1.0f / powf(m_config.freq_base,(i % head_size)/(float)head_size);
    FLUSH_DATA_CACHE();
    return ZtaStatusOk;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::initializeTokenizer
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
ZtaStatus GraphNodeLLM::initializeTokenizer() {
    uint32_t count, maxLength, mergeSize;
    float* scores;
    char *vocab, *merges;
    if (!m_zuf.ReadItemU32("tokenizer.maxlen",maxLength) ||
        !m_zuf.ReadArrayString("tokenizer.tokens",count,&vocab) || count != m_config.vocab_size)
        return ZtaStatusFail;
    if (m_zuf.ReadArrayFloat("tokenizer.scores",count,&scores)) {
        auto* tokenizer = new TokenizerSPM;
        m_tokenizer = tokenizer;
        tokenizer->Build(scores,vocab,m_config.vocab_size,maxLength);
    } else if (m_zuf.ReadArrayString("tokenizer.merges",mergeSize,&merges)) {
        auto* tokenizer = new TokenizerBFE;
        m_tokenizer = tokenizer;
        tokenizer->Build(m_config.vocab_size,vocab,mergeSize,merges,maxLength);
    } else return ZtaStatusFail;

    m_endToken = m_tokenizer->m_special.EOS;
    uint32_t imageId;
    if (m_zuf.ReadItemU32("smolvlm.image_token_id",imageId)) {
        if (imageId >= m_config.vocab_size) return ZtaStatusFail;
        m_imageToken = int(imageId);
        m_endToken = -1;
        const char* piece = vocab;
        for (uint32_t i=0;i<m_config.vocab_size;++i) {
            if (!strcmp(piece,"<end_of_utterance>")) m_endToken = int(i);
            if (!strcmp(piece,"<fake_token_around_image>")) m_imageBoundary = int(i);
            if (!strcmp(piece,"<global-img>")) m_globalImage = int(i);
            piece += strlen(piece)+1;
        }
        if (m_endToken < 0 || m_imageBoundary < 0 || m_globalImage < 0) return ZtaStatusFail;
    }
    if (m_tokenizer->m_special.NL < 0) return ZtaStatusFail;
    auto prefix = [&](const char* role, std::vector<int>& tokens) -> ZtaStatus {
        if (m_imageToken < 0) tokens.push_back(m_tokenizer->m_special.BOS);
        if (m_tokenizer->StringToToken(const_cast<char*>(role),0,0,tokens) != ZtaStatusOk)
            return ZtaStatusFail;
        if (m_imageToken < 0) tokens.push_back(m_tokenizer->m_special.NL);
        return ZtaStatusOk;
    };
    if (prefix(m_imageToken >= 0 ? "User:" : "user",m_userPrefix) != ZtaStatusOk ||
        prefix(m_imageToken >= 0 ? "Assistant:" : "assistant",m_assistantPrefix) != ZtaStatusOk ||
        prefix(m_imageToken >= 0 ? "System:" : "system",m_systemPrefix) != ZtaStatusOk)
        return ZtaStatusFail;
    m_tokenizer->Clear();
    return ZtaStatusOk;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::VisionPrompt
//
// Stage or queue a borrowed image-embedding tensor; no inference or copy.
// Requires a loaded image-capable
// model, and a nonempty FP32 TensorFormatSplit tensor of shape [V,dim] whose
// byte length is exactly V*dim*sizeof(float). Returns Fail on rejection.
// Caller owns the TENSOR and its buffer and must keep both valid through image
// prefill (safest: until the turn finishes). Values are checked/converted per
// row in Execute. Once committed, the image survives as KV history; the pointer
// is released, not deleted. A valid new VisionPrompt discards previous image and
// user/assistant KV when activated, rewinding to the completed system prefix
// without freeing RAM. Active work finishes before this queued replacement.
// Invalid input leaves the existing context/staged image unchanged.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::VisionPrompt(TENSOR* tokens) {
    if (m_state == State::Failed) return ZtaStatusFail;
    if (!m_modelLoaded || m_imageToken < 0 || !tokens || !tokens->GetBuf() ||
        tokens->GetDataType() != TensorDataTypeFloat32 || tokens->GetFormat() != TensorFormatSplit ||
        tokens->GetDimension()->size() != 2 || tokens->GetDimension(0) <= 0 ||
        tokens->GetDimension(1) != int(m_config.dim) ||
        int64_t(tokens->GetDimension(0))*m_config.dim*sizeof(float) != uint64_t(tokens->GetBufLen()))
        return ZtaStatusFail;
    if (m_state != State::Idle || !m_pendingPrompts.empty())
        m_pendingPrompts.push_back({tokens,{}});
    else
        stageVision(tokens);
    return ZtaStatusOk;
}

void GraphNodeLLM::stageVision(TENSOR* tokens) {
    clearCurrentPrompt(); // Preserve requests queued after this image.
    m_pos = m_prefixPos = m_systemPos;
    m_prefixHasImage = false;
    m_visionTokens = tokens;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::submit
//
// Shared prompt submission: copy text into m_userPrompt and enter Pending.
// Requires Idle, loaded model and nonnull text. A system prompt additionally
// requires m_pos==0 and no staged image. Empty text is allowed by this method.
// Fresh SmolVLM text-only turns receive a leading space. A question resumed
// after Clear continues the saved image framing with its original spacing.
// Clear only streamed output/console newline state; retain previous KV history.
// No tokenization or forward pass occurs here. Concurrent submissions return Busy.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::submit(const char* text, bool system) {
    if (m_state != State::Idle) return ZtaStatusBusy;
    if (!m_modelLoaded || !text || (system && (m_pos || m_visionTokens))) return ZtaStatusFail;
    const bool resumeImage = m_prefixHasImage && m_pos == m_prefixPos;
    m_userPrompt = m_imageToken >= 0 && !m_visionTokens && !resumeImage ? " " : "";
    m_userPrompt += text;
    m_systemPrompt = system;
    m_output.clear();
    m_consoleLastCR = false;
    m_state = State::Pending;
    return ZtaStatusOk;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::UserPrompt
//
// Submit or queue a user turn. The string is copied, so its
// original storage need not survive. A previously staged image is included;
// existing conversation KV is retained. Execute must be polled to get a reply.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::UserPrompt(const char* text) {
    if (!m_modelLoaded || !text || m_state == State::Failed) return ZtaStatusFail;
    if (m_state == State::Idle && m_pendingPrompts.empty()) return submit(text,false);
    m_pendingPrompts.push_back({nullptr,text});
    return ZtaStatusOk;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::SystemPrompt
//
// Submit initial context via submit(text,true). Allowed only before any KV
// positions and with no staged image. Execute prefills the system message but
// does not generate an assistant reply; a later UserPrompt continues from it.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::SystemPrompt(const char* text) {
    if (!m_pendingPrompts.empty()) return ZtaStatusBusy;
    return submit(text,true);
}

// --------------------------------------------------------------------------
// GraphNodeLLM::Clear
//
// Drain outstanding jobs on the active graph queue, then reset conversation
// state to Idle at the completed system/current-image prefix. Drop prompt/image
// references, queued requests and streamed output. The borrowed image is no
// longer needed once its prefix has been committed. With no completed image,
// retain system KV only;
// clear tokenizer state. Keep model weights, tokenizer, prefixes and the numeric
// arena allocated. KV bytes beyond m_pos are logically invalid and will be
// overwritten by the next prompt; the retained prefix is never recomputed/copied.
// Sampling policy and cumulative statistics are retained; use ClearStat separately.
// Also provides recovery from Failed. This is a blocking operation when jobs remain.
// --------------------------------------------------------------------------
void GraphNodeLLM::Clear() {
    clearCurrentPrompt();
    m_pendingPrompts.clear();
}

// Internal rewind without cancelling the requests that follow a queued image.
void GraphNodeLLM::clearCurrentPrompt() {
    if (m_activeQueue >= 0) while (!AllRequestAreCompleted(m_activeQueue)) {}
    m_activeQueue = -1;
    m_state = State::Idle;
    m_pos = m_prefixPos;
    m_promptIndex = m_imageBegin = m_imageEnd = 0;
    m_endingIndex = 0;
    m_fwInProgress = m_fwWaitForCompletion = false;
    m_logits = nullptr;
    m_visionTokens = nullptr;
    m_promptTokens.clear();
    m_userPrompt.clear();
    m_output.clear();
    m_systemPrompt = false;
    m_consoleLastCR = false;
    m_numTokenResponse = 0;
    m_lastToken = -1;
    if (m_tokenizer) m_tokenizer->Clear();
}

// --------------------------------------------------------------------------
// GraphNodeLLM::Reset
//
// Drain via Clear, forget both saved prefixes, then release tokenizer working
// memory, queued request/prompt/output capacities and the numeric arena; null all
// runtime pointers. Weights, loaded-model
// flag, tokenizer object and role prefixes remain resident. The next turn lazily
// reallocates working memory. Use before another graph needs the working RAM.
// Sampling policy/statistics are retained. No borrowed vision tensor is freed.
// --------------------------------------------------------------------------
void GraphNodeLLM::Reset() {
    Clear();
    m_pos = m_systemPos = m_prefixPos = 0;
    m_prefixHasImage = false;
    if (m_tokenizer) m_tokenizer->ClearWorkingMemory();
    std::vector<int>().swap(m_promptTokens);
    std::vector<PendingPrompt>().swap(m_pendingPrompts);
    std::string().swap(m_userPrompt);
    std::string().swap(m_output);
    free(m_workingMemory);
    m_workingMemory = nullptr;
    m_workingBytes = 0;
    memset(&m_runtime,0,sizeof(m_runtime));
}

// --------------------------------------------------------------------------
// GraphNodeLLM::Close
//
// Full teardown: Reset conversation/runtime storage, delete tokenizer, release
// role prefixes, clear special-token IDs and close ZUF. Borrowed weight pointers
// must not be used after this call; m_modelLoaded becomes false. Reset already
// drains active graph work. Also used for Open failure cleanup and destruction.
// Sampling settings/statistics are not explicitly reset by Close.
// --------------------------------------------------------------------------
void GraphNodeLLM::Close() {
    Reset();
    delete m_tokenizer;
    m_tokenizer = nullptr;
    std::vector<int>().swap(m_userPrefix);
    std::vector<int>().swap(m_systemPrefix);
    std::vector<int>().swap(m_assistantPrefix);
    m_imageToken = m_imageBoundary = m_globalImage = m_endToken = -1;
#if LLM_TOKEN_EMBEDDING_INT8
    m_tokenEmbeddingQ = nullptr;
    m_tokenEmbeddingS = nullptr;
#endif
    m_modelLoaded = false;
    m_zuf.Close();
}

// --------------------------------------------------------------------------
// GraphNodeLLM::SetSamplingPolicy
//
// Configure non-greedy sampling: logits are multiplied by 1/temperature, top k
// candidates selected, then softmax/filtering/random selection applied.
// p is the cumulative cutoff; min_p is relative to the top candidate probability.
// maxTokenResponse<0 means no count cap; >=0 limits generated display tokens.
// Checks only temperature!=0, 0<=p<=1 and 1<=k<=K_MAX (100 here); positive finite
// temperature and sensible min_p are caller responsibilities. No Idle-state guard.
// See sampling for actual cutoff semantics and the current PC top-K binding.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::SetSamplingPolicy(float temperature,float p,float min_p,int k,int maxTokenResponse) {
    if(temperature==0)
        return ZtaStatusFail;
    if(p < 0.0 || p > 1.0)
        return ZtaStatusFail;
    if(k <= 0 || k > K_MAX)
        return ZtaStatusFail;
    m_samplingGreedy = false;
    m_samplingThreshold = p;
    m_minp = min_p;
    m_samplingScale = 1/temperature;
    m_samplingK = k;
    m_maxTokenResponse = maxTokenResponse;
    return ZtaStatusOk;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::SetSamplingPolicyGreedy
//
// Select the highest-logit token, set K=1 and clear threshold/min_p/scale.
// Returns Ok without a state check. Does NOT reset m_maxTokenResponse; a limit
// set by a previous non-greedy policy remains in force.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::SetSamplingPolicyGreedy(int maxTokenResponse) {
    m_samplingGreedy = true;
    m_samplingThreshold = 0;
    m_minp = 0.0f;
    m_samplingScale = 0;
    m_samplingK = 1;
    m_maxTokenResponse = maxTokenResponse;
    return ZtaStatusOk;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::matmul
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
void GraphNodeLLM::matmul(int req_id,int N,int D,int gs,int16_t *x_v,float16_t *x_s,WeightTensor *w,float16_t *result) {
    if(w->quant==ZUF_QUANT_INT4)
        kernel_llm_matmul_q4_exe(req_id,N,D,gs,x_v,x_s,w->q,w->s,result);
    else
        kernel_llm_matmul_q8_exe(req_id,N,D,gs,x_v,x_s,w->q,w->s,result);
}

// --------------------------------------------------------------------------
// GraphNodeLLM::forward
//
// Run or resume the decoder for ONE sequence position; borrowed return pointer
// is m_runtime.logits. token>=0 starts at layer zero and records token/pos;
// token<0 resumes stored m_l/m_fwPos/m_fwToken after a timed yield.
// inputEmbedding, when supplied, is one IEEE FP16 [dim] row (not FP32 vision data).
// Otherwise select/dequantize the text embedding. The row must remain valid
// across resumes. First-layer input is IEEE FP16; later activations are BF16.
//
// Logical pre-norm decoder equations (quantized kernels approximate the products):
//   RMS(x,w)[i]=w[i]*x[i]/sqrt(SUM(j=0..d-1) x[j]^2/d + 1e-5)
//   z=RMS(x,w_att); Q=Wq*z; K=Wk*z; V=Wv*z.
// Rotate adjacent Q/K pairs using theta=pos*freq and the supplied RoPE kernels.
// Store current K/V at [layer,pos,:], with dk=dim*n_kv_heads/n_heads values.
// For query head h, let r=floor(h/(n_heads/n_kv_heads)), dh=dim/n_heads:
//   score[h,t]=SUM(j=0..dh-1) Q[h,j]*Kcache[layer,t,r,j]/sqrt(dh)
//   prob[h,:]=softmax(score[h,0..pos])
//   context[h,j]=SUM(t=0..pos) prob[h,t]*Vcache[layer,t,r,j].
// Only positions through pos participate, providing causal attention.
//   x = x + Wo*concat(context)
//   z = RMS(x,w_ffn)
//   gate=W1*z; up=W3*z; hidden=gate*sigmoid(gate)*up
//   x = x + W2*hidden.
// After all layers: logits=Wcls*RMS(x,w_final), a BF16 [vocab_size] vector.
//
// If timeout>0, check elapsed TIMEGET units after each complete layer and
// return nullptr to yield; m_l already points to the next layer. No partial
// layer resume. A nonnull result with timeout>0 may still have queued hardware
// work: Execute's job marker establishes completion before sampling/commit.
// With timeout==0, finish the entire token and call kernel_llm_done before return.
// This method does not increment conversation position or statistics itself.
// --------------------------------------------------------------------------
float16_t* GraphNodeLLM::forward(int token, int pos,int timeout,float16_t* inputEmbedding) {
    float16_t *x = m_runtime.x;
    float16_t *k_start;
    float16_t *k;
    float16_t *v;
    int dim = m_config.dim;
    int kv_dim = (m_config.dim * m_config.n_kv_heads) / m_config.n_heads;
    int kv_mul = m_config.n_heads / m_config.n_kv_heads;
    int hidden_dim =  m_config.hidden_dim;
    int head_size = dim / m_config.n_heads;
    float16_t *att;
    uint32_t tick,tock;

    // copy the token embedding into x

    tick = TIMEGET();

    if(token >= 0) {
        m_l = 0;
        m_fwToken = token;
        m_fwPos = pos;
    }

    // Image vectors enter at exactly the same point as FP16 token embeddings.
    // The workspace keeps this row alive through all timed resumes.
    float16_t* content_row = inputEmbedding;
#if LLM_TOKEN_EMBEDDING_INT8
    if (!content_row) {
        // Decode once per new text token. Preserve the row across timed resumes.
        if (token >= 0) {
            assert(uint32_t(token) < m_config.vocab_size);
            kernel_llm_token_embedding_exe(-1, dim, GS,
                m_tokenEmbeddingQ + size_t(token) * dim,
                m_tokenEmbeddingS + size_t(token) * (dim / 32),
                m_runtime.input);

            FLUSH_DATA_CACHE();
        }
        content_row = m_runtime.input;
    }
#else
    if (!content_row)
        content_row = m_weights.token_embedding_table + size_t(m_fwToken) * dim;
#endif

    // forward all the layers
    for(;m_l < m_config.n_layers; m_l++) {

        x = (m_l==0)?content_row:m_runtime.x;

        kernel_llm_rms_exe(-1,dim,m_config.inv_dim,x,(m_l==0),m_runtime.xb,m_weights.rms_att_weight[m_l]);
  
        // key and value point to the kv cache
        int loff = m_l * m_config.seq_len * kv_dim; // kv cache layer offset for convenience
        k = m_runtime.key_cache + (loff + m_fwPos * kv_dim);
        v = m_runtime.value_cache + (loff + m_fwPos * kv_dim);

        kernel_llm_quantize_exe(-1,dim,m_runtime.xb,TensorDataTypeBFLOAT,m_runtime.xbq.s,m_runtime.xbq.q);

        matmul(-1,dim, dim, GS, m_runtime.xbq.q,m_runtime.xbq.s, &m_weights.wqq[m_l], m_runtime.q);

        matmul(-1,dim, kv_dim, GS, m_runtime.xbq.q,m_runtime.xbq.s, &m_weights.wkq[m_l], k);

        matmul(-1,dim, kv_dim, GS, m_runtime.xbq.q,m_runtime.xbq.s, &m_weights.wvq[m_l], v);

        // RoPE relative positional encoding: complex-valued rotate q and k in each head
        kernel_llm_cosine_exe(-1,dim/2,m_runtime.freq,(float)m_fwPos,m_runtime.cosine);

        kernel_llm_sine_exe(-1,dim/2,m_runtime.freq,(float)m_fwPos,m_runtime.sine); 

        assert((kv_dim%2)==0);

        kernel_llm_rope_exe(-1,kv_dim/2,m_runtime.cosine,m_runtime.sine,m_runtime.q,m_runtime.q);

        kernel_llm_rope_exe(-1,kv_dim/2,m_runtime.cosine,m_runtime.sine,k,k);

        kernel_llm_rope_exe(-1,(dim-kv_dim)/2,
                            &m_runtime.cosine[kv_dim/2],
                            &m_runtime.sine[kv_dim/2],
                            &m_runtime.q[kv_dim],
                            &m_runtime.q[kv_dim]);

        // multihead attention. iterate over all heads
        int h;
        for (h = 0,att=m_runtime.att; h < (int)m_config.n_heads; h++,att+=m_config.seq_len) {
            // get the query vector for this head
            float16_t* q = m_runtime.q + (h * head_size);
            // attention scores for this head
            // iterate over all timesteps, including the current one
            k_start = m_runtime.key_cache + (loff + (h / kv_mul) * head_size);

            kernel_llm_dot_product_exe(-1,head_size,(m_fwPos+1),q,k_start,kv_dim,att,m_config.inv_sqrtf_head_size);
        }
        for (h = 0,att=m_runtime.att; h < (int)m_config.n_heads; h++,att+=m_config.seq_len) {
            kernel_llm_softmax_exe(att,m_fwPos + 1);
        }
        for (h = 0,att=m_runtime.att; h < (int)m_config.n_heads; h++,att+=m_config.seq_len) {
            // weighted sum of the values, store back into xb
            float16_t* xb = m_runtime.xb + (h * head_size);
            k_start = m_runtime.value_cache + (loff + (h / kv_mul) * head_size);
            kernel_llm_dot_product2_exe(-1,head_size,(m_fwPos+1),att,k_start,kv_dim,xb);
        }
    

        kernel_llm_quantize_exe(-1,dim,m_runtime.xb,TensorDataTypeBFLOAT,m_runtime.xbq.s,m_runtime.xbq.q);

        matmul(-1,dim, dim, GS, m_runtime.xbq.q,m_runtime.xbq.s, &m_weights.woq[m_l], m_runtime.xb2);

        kernel_llm_residual_exe(-1,dim,x,(m_l==0),m_runtime.x,m_runtime.xb2);

        kernel_llm_rms_exe(-1,dim,m_config.inv_dim,m_runtime.x,false,m_runtime.xb,m_weights.rms_ffn_weight[m_l]);

        kernel_llm_quantize_exe(-1,dim,m_runtime.xb,TensorDataTypeBFLOAT,m_runtime.xbq.s,m_runtime.xbq.q);

        matmul(-1,dim, hidden_dim, GS,m_runtime.xbq.q,m_runtime.xbq.s, &m_weights.w1q[m_l], m_runtime.hb);

        matmul(-1,dim, hidden_dim, GS,m_runtime.xbq.q,m_runtime.xbq.s, &m_weights.w3q[m_l], m_runtime.hb2);

        // SwiGLU non-linearity

        kernel_llm_SwiGLU_exe(-1,m_runtime.hb,m_runtime.hb2,hidden_dim);

        // final matmul to get the output of the ffn

        kernel_llm_quantize_exe(-1,hidden_dim,m_runtime.hb,TensorDataTypeBFLOAT,m_runtime.hbq.s,m_runtime.hbq.q);

        matmul(-1,hidden_dim, dim, GS,m_runtime.hbq.q,m_runtime.hbq.s, &m_weights.w2q[m_l],m_runtime.xb);

        kernel_llm_residual_exe(-1,dim,m_runtime.x,false,m_runtime.x,m_runtime.xb); 

        if(timeout > 0) {
            tock = TIMEGET();
            if(tock - tick >= uint32_t(timeout)) {
                m_l++;
                return 0; // to be continued;
            }
        }
    }

    kernel_llm_rms_exe(-1,dim,m_config.inv_dim,m_runtime.x,false,m_runtime.x,m_weights.rms_final_weight);
    // classifier into logits

    kernel_llm_quantize_exe(-1,dim,m_runtime.x,TensorDataTypeBFLOAT,m_runtime.xq.s,m_runtime.xq.q);

    matmul(-1,m_config.dim, m_config.vocab_size, GS,m_runtime.xq.q,m_runtime.xq.s, &m_weights.wclsq,m_runtime.logits);

    if(timeout==0)
        kernel_llm_done();

    return m_runtime.logits;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::sampling
//
// Return a vocabulary ID from BF16 logits after caller-established completion.
// Greedy path uses argmax. Non-greedy path intends: top-K of logits/temperature,
// softmax over those K values, filter by cumulative p and relative min_p,
// renormalize retained candidates, then draw from their cumulative distribution.
// For retained candidates i: P[i]=exp(z[i])/SUM(j) exp(z[j]); sample from P.
//
// Actual filter loop adds P[ksz], then breaks if P[ksz]<P[0]*min_p or cumulative
// sum>p. It subsequently keeps indices [0,ksz), forcing ksz>=1. Thus the
// threshold-crossing candidate is excluded except when the first is forced;
// this is not the conventional include-the-crossing-token top-p rule.
// Random state is static: seed=1664525*seed+1013904223 modulo 2^32;
// u=(seed & 0xFFFFFF)/2^24. Seed/candidate arrays are shared across instances.
//
// In this file the __WIN32__ kernel_llm_find_k_max macro is empty: the call does
// not populate candidates via a reference kernel. Non-greedy PC sampling is
// therefore not fully wired here; greedy argmax is mapped to a reference kernel.
// Target top-K also inherits its kernel's score/padding constraints. This method
// waits and flushes caches around CPU probability reads.
// --------------------------------------------------------------------------
int GraphNodeLLM::sampling(float16_t* _logits) {
    static int top[K_MAX];
    static float topp[K_MAX];
    static float16_t toppbf[K_MAX];
    static uint32_t seed = 123456789;
    float accum = 0;
    float prob;
    int cutoff, select;
    float randf;
    float sum;
    int ksz;

    FLUSH_DATA_CACHE();

    if(m_samplingGreedy)
        return kernel_llm_find_max(_logits, m_config.vocab_size);

    kernel_llm_find_k_max(_logits,m_config.vocab_size,m_samplingK,m_samplingScale,top,toppbf);

    kernel_llm_done();  
    
    kernel_llm_softmax_exe(toppbf, m_samplingK);
        
    kernel_llm_done(); 

    FLUSH_DATA_CACHE();

    for(int i=0;i < m_samplingK;i++)
        topp[i] = BF2F(toppbf[i]);

    sum = 0;
    for (ksz = 0;ksz < m_samplingK; ksz++) {
        sum += topp[ksz];
        if(topp[ksz] < topp[0]*m_minp)
            break;
        if (sum > m_samplingThreshold)
            break;
    }
    if (ksz > m_samplingK)
        ksz = m_samplingK;
    if (ksz == 0)
        ksz = 1;

    sum=0;
    for(int i=0;i < ksz;i++) {
        sum += topp[i];
    }
    for(int i=0;i < ksz;i++) {
        topp[i] = topp[i]/sum;
    }

    seed = (seed * 1664525 + 1013904223);
    randf = (float)(seed & 0xFFFFFF) / (float)0x1000000;
    for (select=0,accum=0.0;select < ksz;select++)
    {
        accum += topp[select];
        if (accum >= randf)
            break;
    }
    if(select >= ksz)
        select = ksz-1;
    return top[select];
}

// --------------------------------------------------------------------------
// GraphNodeLLM::printPiece
//
// Print exactly length bytes if console output is enabled. Insert CR before
// an LF not already preceded by CR, remembering state across token boundaries;
// flush stdout immediately. Does not append to m_output. The caller supplies
// valid byte storage; this is output normalization, not token decoding.
// --------------------------------------------------------------------------
void GraphNodeLLM::printPiece(const char* piece, size_t length) {
    if (!m_consoleOutput) return;
    // Token pieces can contain LF or split a CRLF pair across two tokens.
    // Normalize only the console output, leaving m_output unchanged.
    for (size_t i = 0; i < length; ++i) {
        if (piece[i] == '\n' && !m_consoleLastCR) putchar('\r');
        putchar(static_cast<unsigned char>(piece[i]));
        m_consoleLastCR = piece[i] == '\r';
    }
    fflush(stdout);
}

// --------------------------------------------------------------------------
// GraphNodeLLM::safe_printf
//
// Filter a tokenizer display piece, print it and append accepted bytes to
// m_output. Ignore null/empty strings; for image-capable models also suppress
// whole pieces enclosed in angle brackets. Reject single low control bytes
// except whitespace; allow bytes >=0x80 and multi-byte pieces.
// Console CRLF normalization does not alter bytes appended to m_output.
// Disabling console output still allows m_output to collect text.
// --------------------------------------------------------------------------
void GraphNodeLLM::safe_printf(char *piece) {
    // piece might be a raw byte token, and we only want to print printable chars or whitespace
    // because some of the other bytes can be various control codes, backspace, etc.
    if (piece == NULL) { return; }
    if (piece[0] == '\0') { return; }
    // SmolVLM special tags have empty display pieces in the checkpoint.
    if (m_imageToken >= 0 && piece[0] == '<' && piece[strlen(piece)-1] == '>') return;
    if (piece[1] == '\0') {
        unsigned char byte_val = piece[0];
        if (!(byte_val >= 0x80 || isprint(byte_val) || isspace(byte_val))) {
            return; // bad byte, don't print it
        }
    }
    printPiece(piece,strlen(piece));
    m_output.append(piece);
}

// --------------------------------------------------------------------------
// GraphNodeLLM::preparePrompt
//
// Build only the new turn; existing history is already in KV. After Clear
// restores an image prefix, User: and image framing are already in KV, so append
// only the new question and its normal ending/assistant framing.
// Pending starts framing and Tokenizing resumes StringToToken with nullptr.
// Framing: optional first SmolVLM BOS; role prefix; optional image boundary,
// global-image marker, V placeholder image IDs, closing boundary; user/system
// text; end marker; NL; and (for user turns) assistant prefix.
// [m_imageBegin,m_imageEnd) identifies placeholders whose embeddings are replaced
// by vision rows. Text token IDs alone are not used for those positions.
//
// Tokenization may return Pending. On success validate IDs and reserve two
// positions for assistant end marker/NL. If the whole new turn cannot fit,
// warn and finish(Ok) WITHOUT prefill; previous KV remains intact. Otherwise
// reset turn counters and enter Prefill. No sliding-window eviction is performed.
// System prompts reserve no assistant ending pair because they generate no reply.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::preparePrompt(int timeout) {
    const bool first = m_state == State::Pending;
    if (first) {
        m_promptTokens.clear();
        if (m_imageToken >= 0 && !m_pos) m_promptTokens.push_back(m_tokenizer->m_special.BOS);
        const bool resumeImage = !m_systemPrompt && !m_visionTokens &&
                                 m_prefixHasImage && m_pos == m_prefixPos;
        if (!resumeImage) {
            const auto& prefix = m_systemPrompt ? m_systemPrefix : m_userPrefix;
            m_promptTokens.insert(m_promptTokens.end(),prefix.begin(),prefix.end());
        }
        m_imageBegin = m_imageEnd = 0;
        if (m_visionTokens) {
            m_promptTokens.push_back(m_imageBoundary);
            m_promptTokens.push_back(m_globalImage);
            m_imageBegin = m_promptTokens.size();
            m_promptTokens.insert(m_promptTokens.end(),m_visionTokens->GetDimension(0),m_imageToken);
            m_imageEnd = m_promptTokens.size();
            m_promptTokens.push_back(m_imageBoundary);
        }
        m_state = State::Tokenizing;
    }
    ZtaStatus rc = m_tokenizer->StringToToken(first ? const_cast<char*>(m_userPrompt.c_str()) : nullptr,
                                             0,0,m_promptTokens,timeout);
    if (rc != ZtaStatusOk) return rc;
    m_promptTokens.push_back(m_endToken);
    m_promptTokens.push_back(m_tokenizer->m_special.NL);
    if (!m_systemPrompt)
        m_promptTokens.insert(m_promptTokens.end(),m_assistantPrefix.begin(),m_assistantPrefix.end());
    for (int token : m_promptTokens)
        if (uint32_t(token) >= m_config.vocab_size) return ZtaStatusFail;
    // Keep room for the assistant's end marker and newline. An oversized new
    // turn is rejected whole; existing history is never silently overwritten.
    if (m_pos + m_promptTokens.size() + (m_systemPrompt ? 0 : 2) > m_config.seq_len) {
        warnContextLimit();
        return finish(ZtaStatusOk);
    }
    m_promptIndex = 0;
    m_numTokenResponse = 0;
    m_lastToken = -1;
    m_state = State::Prefill;
    return ZtaStatusOk;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::warnContextLimit
//
// Append a context-limit message to m_output and optionally print it with CRLF.
// Does not clear history or change state itself. The caller decides whether to
// reject the new turn or finish generation with ending tokens.
// --------------------------------------------------------------------------
void GraphNodeLLM::warnContextLimit() {
    static const char warning[] = "\r\n*** Context limit reached. Call Clear() or Reset() to start a new conversation.\r\n";
    printPiece(warning,sizeof(warning)-1);
    m_output.append(warning);
}

// --------------------------------------------------------------------------
// GraphNodeLLM::finish
//
// Complete a turn: accumulate elapsed milliseconds, release active queue ID,
// set Idle on Ok or Failed otherwise, and drop temporary prompt/image references.
// Retain KV/m_pos, weights, runtime allocation, output text and sampling policy.
// Does not delete the borrowed image or independently drain queued jobs; callers
// establish the appropriate completion boundary before finishing.
// Keep the graph pending while another request is queued. Failure discards
// queued requests; Clear/Reset is required before retrying.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::finish(ZtaStatus status) {
    m_stat.totalTime += uint32_t(TIMEGET()) - m_startTime;
    m_activeQueue = -1;
    m_state = status == ZtaStatusOk ? State::Idle : State::Failed;
    m_fwInProgress = m_fwWaitForCompletion = false;
    m_visionTokens = nullptr;
    m_promptTokens.clear();
    m_userPrompt.clear();
    if (status != ZtaStatusOk) m_pendingPrompts.clear();
    return status == ZtaStatusOk && !m_pendingPrompts.empty() ? ZtaStatusPending : status;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::Execute
//
// Cooperative graph polling entry point. Idle activates the next queued request
// (or returns Ok if none remains); Failed returns Fail;
// a queue different from the active queue returns Busy. First call records the
// queue/start time and posts a marker; later calls wait via Pending until that
// queue is complete. Keep polling the same queue until Ok/Fail.
// stepMode<0 sets timeout=0 (no layer time slicing); otherwise timeout=max(1,
// stepMode) milliseconds with the expected TIMEGET clock. PC tokenization is
// unsliced even when forward uses a time budget. A call may enqueue work and
// return Pending; this is not a hard wall-clock bound on individual operations.
//
// Pending -> Tokenizing -> Prefill -> Generate -> Ending -> Idle.
// System turns finish directly after Prefill. Errors go to Failed; Clear/Reset
// recover. Oversized new turns can finish Ok after warning without any prefill.
//
// m_fwInProgress means forward yielded between layers. m_fwWaitForCompletion
// means all layers/logits were submitted but the queue must finish before the
// token is committed. Only after completion increment m_pos and stat.numTokens.
// During image prefill, validate each FP32 row is finite and |value|<=65504,
// convert to IEEE FP16 in m_runtime.input, flush and reuse it across resumes.
// After prefill, release the borrowed vision pointer: its content is now in KV.
//
// Generate samples completed logits. Display non-end tokens immediately, then
// forward them; therefore display can precede KV commit. On end token, response
// limit or context limit, Ending forwards end marker and NL without displaying
// them, commits both, then finishes. Two context slots are reserved for these.
// Stats count every committed position, including prompt, image placeholders and
// ending tokens, not just displayed response tokens. No vision encoder runs here.
// --------------------------------------------------------------------------
ZtaStatus GraphNodeLLM::Execute(int queue,int stepMode) {
    if (m_state == State::Idle) {
        if (m_pendingPrompts.empty()) return ZtaStatusOk;
        PendingPrompt prompt = std::move(m_pendingPrompts.front());
        m_pendingPrompts.erase(m_pendingPrompts.begin());
        // Preserve unread output across queued turns and image replacements.
        std::string output = std::move(m_output);
        ZtaStatus rc = ZtaStatusOk;
        if (prompt.vision) stageVision(prompt.vision);
        else rc = submit(prompt.text.c_str(),false);
        m_output = std::move(output);
        if (rc != ZtaStatusOk) {
            m_state = State::Failed;
            m_pendingPrompts.clear();
            return rc;
        }
        if (m_state == State::Idle)
            return m_pendingPrompts.empty() ? ZtaStatusOk : ZtaStatusPending;
    }
    if (m_state == State::Failed) return ZtaStatusFail;
    if (m_activeQueue >= 0 && m_activeQueue != queue) return ZtaStatusBusy;
    if (m_activeQueue < 0) {
        m_activeQueue = queue;
        m_startTime = TIMEGET();
        ztaJobDone(GetJobId(queue));
        return ZtaStatusPending;
    }
    if (!AllRequestAreCompleted(queue)) return ZtaStatusPending;
    const int timeout = stepMode < 0 ? 0 : std::max(1,stepMode);
#ifdef __WIN32__
    const int tokenizerTimeout = 0;
#else
    const int tokenizerTimeout = timeout;
#endif
    if (m_state == State::Pending || m_state == State::Tokenizing) {
        const ZtaStatus rc = preparePrompt(tokenizerTimeout);
        if (rc == ZtaStatusPending) return rc;
        if (rc != ZtaStatusOk) return finish(rc);
        if (m_state == State::Idle) return ZtaStatusOk;
        // Finish prompt allocations before placing the large workspace on the heap.
        if (allocateWorkingMemory() != ZtaStatusOk) return finish(ZtaStatusFail);
    }

    // Commit a token only after its last accelerator work has completed.
    if (m_fwWaitForCompletion) {
        m_fwWaitForCompletion = false;
        ++m_pos;
        ++m_stat.numTokens;
        if (m_state == State::Prefill) {
            ++m_promptIndex;
            // Include the closing image boundary, but none of the question.
            // This also preserves the open User: framing for a later Clear.
            if (m_visionTokens && m_promptIndex == m_imageEnd + 1) {
                m_prefixPos = m_pos;
                m_prefixHasImage = true;
            }
            if (m_promptIndex == m_promptTokens.size()) {
                m_visionTokens = nullptr; // Image is now represented by KV history.
                if (m_systemPrompt) {
                    m_systemPos = m_prefixPos = m_pos;
                    m_prefixHasImage = false;
                    return finish(ZtaStatusOk);
                }
                m_state = State::Generate;
            }
        } else if (m_state == State::Ending && ++m_endingIndex == 2) {
            return finish(ZtaStatusOk);
        }
    }

    float16_t* embedding = nullptr;
    if (!m_fwInProgress) {
        if (m_state == State::Generate) {
            if (m_pos + 2 >= m_config.seq_len) {
                warnContextLimit();
                m_state = State::Ending;
            } else if (m_maxTokenResponse >= 0 && m_numTokenResponse >= m_maxTokenResponse) {
                m_state = State::Ending;
            } else {
                m_token = sampling(m_logits);
                if (uint32_t(m_token) >= m_config.vocab_size) return finish(ZtaStatusFail);
                if (m_token == m_endToken) {
                    m_state = State::Ending;
                } else {
                    safe_printf(m_tokenizer->TokenToString(m_lastToken,m_token));
                    m_lastToken = m_token;
                    ++m_numTokenResponse;
                }
            }
            if (m_state == State::Ending) m_endingIndex = 0;
        }
        if (m_state == State::Prefill) m_token = m_promptTokens[m_promptIndex];
        if (m_state == State::Ending) m_token = m_endingIndex ? m_tokenizer->m_special.NL : m_endToken;
    }
    if (m_state == State::Prefill && m_promptIndex >= m_imageBegin && m_promptIndex < m_imageEnd) {
        if (!m_fwInProgress) {
            const float* row = static_cast<float*>(m_visionTokens->GetBuf()) + (m_promptIndex-m_imageBegin)*m_config.dim;
            for (uint32_t i=0;i<m_config.dim;++i) {
                if (!std::isfinite(row[i]) || std::fabs(row[i]) > 65504.f) return finish(ZtaStatusFail);
                m_runtime.input[i] = F2FP16(row[i]);
            }
            FLUSH_DATA_CACHE();
        }
        embedding = m_runtime.input;
    }
    m_logits = forward(m_fwInProgress ? -1 : m_token,m_fwInProgress ? -1 : int(m_pos),timeout,embedding);
    m_fwInProgress = m_logits == nullptr;
    m_fwWaitForCompletion = !m_fwInProgress;
    ztaJobDone(GetJobId(queue));
    return ZtaStatusPending;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::ClearStat
//
// Reset cumulative committed-position count and elapsed completed-turn time.
// Does not clear conversation, weights or sampling settings. Calling during an
// active turn does not reset that turn's start timestamp; normally use between turns.
// --------------------------------------------------------------------------
void GraphNodeLLM::ClearStat() {
    m_stat.numTokens=0;
    m_stat.totalTime=0;
}

// --------------------------------------------------------------------------
// GraphNodeLLM::GetStatTokPerSec
//
// Return numTokens*1000/totalTime, or zero when totalTime is zero.
// Assumes totalTime is milliseconds. Numerator counts all committed positions
// (prefill/image/generated/ending); elapsed time is added only by finish.
// Therefore this is aggregate processing throughput, not response-only decode
// speed, and an in-progress turn can temporarily mix counters/time intervals.
// --------------------------------------------------------------------------
float GraphNodeLLM::GetStatTokPerSec() {
    return m_stat.totalTime ? float(m_stat.numTokens) * 1000.f / float(m_stat.totalTime) : 0.f;
}

// Get statistics about number of tokens

// --------------------------------------------------------------------------
// GraphNodeLLM::GetStatNumTokens
//
// Return cumulative committed forward positions since ClearStat. Includes
// prompt tokens, vision-placeholder positions, generated tokens and ending markers.
// Clear/Reset do not reset this counter; it is not m_numTokenResponse.
// --------------------------------------------------------------------------
uint32_t GraphNodeLLM::GetStatNumTokens() {
    return (uint32_t)(m_stat.numTokens);
}
