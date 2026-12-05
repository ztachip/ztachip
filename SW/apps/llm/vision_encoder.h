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

#ifndef ZTACHIP_VISION_ENCODER_H
#define ZTACHIP_VISION_ENCODER_H

#include <memory>
#include <string>
#include "../../base/graph.h"

// SmolVLM vision encoder graph node; implementation in vision_encoder.cpp.
// Pipeline: 16x16 patch projection -> 12 pre-norm transformer layers ->
// post-LayerNorm -> 4x4 spatial-to-channel shuffle -> 576-channel connector.
// The .cpp documents each stage's formula and kernel source location.
//
// Typical lifecycle: Create(image,tokens,size,size), Open(checkpoint), Verify(),
// then poll Execute(queue,stepMode) until Ok. Graph scheduling may call Verify
// and Execute for you. Provide already-preprocessed input; the node performs no
// image loading/resizing/cropping. An upstream color/reshape node may fill it.
//
// Output is FP32 TensorFormatSplit [16,576] for a 256x256 image or [64,576] for
// 512x512. It contains vision embeddings, suitable for a matching-width LLM,
// not vocabulary IDs or generated text. The caller owns both TENSOR objects;
// Verify may allocate the output's data through its Create method. Keep input
// and output objects/buffers valid during execution and output alive while its
// consumer uses it. Weights and temporary storage are owned separately by node.
// This mutable, queue-bound node is intended for serialized graph execution.
class GraphNodeVisionEncoder : public GraphNode {
public:
    // Construct an idle, unloaded node; allocate only statistics bookkeeping.
    GraphNodeVisionEncoder();
    // Close the node, waiting for outstanding work before freeing owned memory.
    ~GraphNodeVisionEncoder() override;
    // Input: [3,imageHeight,imageWidth], TensorDataTypeInt8, TensorFormatSplit,
    // TensorObjTypeRGB: planar R/G/B, each byte max(-127, uint8_pixel-128).
    // The caller owns preprocessing and keeps the input alive through completion.
    // Supported sizes: 256x256 and 512x512, using the same 512-pixel checkpoint.
    // Select the dimensions before Open; they remain fixed while weights reside.
    // Bind tensors/dimensions only; no image allocation or pixel conversion.
    // Returns Fail for invalid arguments, an existing Run workspace, or changing
    // dimensions with resident weights. Reset releases a Run before rebinding;
    // Close is needed before selecting different dimensions with a loaded model.
    ZtaStatus Create(TENSOR* image, TENSOR* visionTokens, int imageWidth = 512, int imageHeight = 512);
    // Load once during graph construction; Execute keeps these weights resident.
    // Busy while executing; Fail for invalid/incompatible checkpoint. A valid
    // replacement attempt unloads the old model first. Require SIM layout0 on PC
    // or ZTA layout1 on target. Successful Open still needs Verify before Execute.
    ZtaStatus Open(const char* checkpoint);
    // Validate input metadata and exact byte count; create output storage only
    // if absent, otherwise require its exact shape/type/size. Does not allocate
    // temporary activations. Returns Busy during a run, otherwise Ok or Fail.
    ZtaStatus Verify() override;
    // Advance/poll one stage on the same graph queue until it returns Ok.
    // Pending means more calls are needed, including a final completion-fence poll.
    // Fail means unverified/missing model, queue mismatch or workspace failure.
    // stepMode >0 is an approximate submission budget in ms; 0 means 1ms;
    // <0 processes the current stage without a budget. A single step can exceed
    // the budget. Read output only after Ok; the next call starts another run.
    ZtaStatus Execute(int queue, int stepMode) override;
    // Clear rewinds execution but retains workspace. Reset additionally frees
    // workspace; Close also unloads weights. Caller-owned tensors are untouched.
    // Wait for active jobs and rewind progress. Retain model, workspace,
    // verification and tensor contents. Does not reset timing statistics.
    void Clear();
    // Clear, then free workspace; retain model, verification and output tensor.
    void Reset();
    // Reset, unload weights and invalidate Verify; retain caller tensor bindings.
    void Close();
    // Zero timing counters without affecting model or execution state.
    void ClearStat();
    // Print per-stage call counts/max poll times; these are not total stage times.
    void PrintStat() const;
    // Longest individual Execute call in milliseconds since the last ClearStat.
    uint32_t GetStatMaxExecuteMs() const { return m_maxExecuteMs; }
    // Number of Execute calls, including setup, pending polls and failures.
    uint32_t GetStatExecuteCalls() const { return m_executeCalls; }

private:
    // Untimed state-machine implementation; Execute records its wall duration.
    ZtaStatus execute(int queue, int stepMode);
    // Persistent ZUF owner and borrowed weight views; defined in the .cpp.
    struct Model;
    // Stage progress plus one temporary arena; defined in the .cpp.
    struct Run;
    std::unique_ptr<Model> m_model;
    std::unique_ptr<Run> m_run;
    // Borrowed graph tensors. Destruction/Reset/Close never delete either object.
    TENSOR* m_image = nullptr;
    TENSOR* m_tokens = nullptr;
    // Configured before Open; controls position selection and derived shapes.
    int m_imageWidth = 512, m_imageHeight = 512;
    // Negative means idle; otherwise the owning graph queue until final completion.
    int m_queue = -1;
    // Readiness set by Verify; invalidated by Create, Close and a Verify attempt.
    bool m_verified = false;
    uint32_t m_maxExecuteMs = 0, m_executeCalls = 0;
    // Counts and maxima for Setup and each stage; no accumulated-duration field.
    struct ExecuteStat {
        uint32_t calls = 0, maxMs = 0;
    };
    // Index0=Setup; index(stage)+1=stage at entry to an Execute call.
    std::vector<ExecuteStat> m_stageStats;
};

#endif
