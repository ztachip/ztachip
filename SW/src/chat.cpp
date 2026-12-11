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

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include "soc.h"
#include "../base/zta.h"
#include "../base/util.h"
#include "../apps/color/color.h"
#include "../apps/llm/llm.h"
#include "../apps/llm/vision_encoder.h"
#include <cstring>
#include <memory>
#include <limits>
#include <algorithm>
#if defined(__WIN32__) && defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// Recompile with 256 or 512. Both sizes use the same resident model weights.
#ifndef VLM_IMAGE_SIZE
#define VLM_IMAGE_SIZE 512
#endif
static_assert(VLM_IMAGE_SIZE == 256 || VLM_IMAGE_SIZE == 512, "VLM_IMAGE_SIZE must be 256 or 512");


namespace {
// Read Ctrl+C as input, including while a graph is running. On Windows this
// avoids the default process-termination behavior; restore console mode on exit.
class ChatConsole {
public:
    explicit ChatConsole(bool interactive) {
#if defined(__WIN32__) && defined(_WIN32)
        if (interactive) {
            HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
            if (GetConsoleMode(input,&m_savedMode) &&
                SetConsoleMode(input,m_savedMode & ~(ENABLE_PROCESSED_INPUT | ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)))
                m_input = input;
        }
#else
        (void)interactive;
#endif
    }
    ~ChatConsole() {
#if defined(__WIN32__) && defined(_WIN32)
        if (m_input != INVALID_HANDLE_VALUE) SetConsoleMode(m_input,m_savedMode);
#endif
    }
    bool interrupted() {
        bool cancel = false;
        for (int ch; (ch = read()) >= 0; )
            if (ch == 3) cancel = true;
        return cancel; // Other keyboard input is discarded while inference runs.
    }
    char* getInput() {
        printf("\r\n>"); fflush(stdout);
#ifdef __WIN32__
#if defined(_WIN32)
        if (m_input == INVALID_HANDLE_VALUE)
#endif
        { // Redirected stdin, or the non-Windows host test build.
            if (!fgets(m_line,sizeof(m_line),stdin)) return nullptr;
            m_line[strcspn(m_line,"\r\n")] = 0;
            if (strchr(m_line,3)) { m_line[0] = 3; m_line[1] = 0; }
            return m_line;
        }
#endif
        size_t length = 0;
        for (;;) {
            const int ch = read();
            if (ch < 0) {
#if defined(__WIN32__) && defined(_WIN32)
                Sleep(1);
#endif
                continue;
            }
            if (m_ignoreLF && ch == '\n') { m_ignoreLF = false; continue; }
            m_ignoreLF = false;
            if (ch == 3) {
                m_line[0] = 3; m_line[1] = 0;
                printf("^C\r\n"); fflush(stdout);
                return m_line;
            }
            if (ch == '\r' || ch == '\n') {
                m_ignoreLF = ch == '\r';
                m_line[length] = 0;
                printf("\r\n"); fflush(stdout);
                return m_line;
            }
            if (ch == '\b' || ch == 127) {
                if (length) { --length; printf("\b \b"); }
            } else if (length < sizeof(m_line)-1) {
                m_line[length++] = char(ch);
                putchar(ch);
            }
            fflush(stdout);
        }
    }
private:
    int read() {
#ifndef __WIN32__
        return UartReadAvailable() ? UartRead() : -1;
#elif defined(_WIN32)
        if (m_repeats) { --m_repeats; return m_lastChar; }
        DWORD count;
        INPUT_RECORD event;
        while (m_input != INVALID_HANDLE_VALUE && GetNumberOfConsoleInputEvents(m_input,&count) && count) {
            if (!ReadConsoleInputA(m_input,&event,1,&count) || !count) break;
            if (event.EventType == KEY_EVENT && event.Event.KeyEvent.bKeyDown && event.Event.KeyEvent.uChar.AsciiChar) {
                m_lastChar = static_cast<unsigned char>(event.Event.KeyEvent.uChar.AsciiChar);
                m_repeats = event.Event.KeyEvent.wRepeatCount > 0 ? event.Event.KeyEvent.wRepeatCount-1 : 0;
                return m_lastChar;
            }
        }
        return -1;
#else
        return -1;
#endif
    }
    char m_line[256];
    bool m_ignoreLF = false;
#if defined(__WIN32__) && defined(_WIN32)
    HANDLE m_input = INVALID_HANDLE_VALUE;
    DWORD m_savedMode = 0;
    int m_lastChar = 0, m_repeats = 0;
#endif
};
} // namespace

namespace {
#ifdef __WIN32__
const char* const visionModel = "SMOLVLM2_VISION_PC_FTZ_APPEND.ZUF";
#if LLM_TOKEN_EMBEDDING_INT8
const char* const textModel = "SMOLVLM2_TEXT.ZUF";
#else
const char* const textModel = "SMOLVLM2_TEXT_FP16.ZUF";
#endif
#else
const char* const visionModel = "VISION_ZTA_Z.ZUF";
#if LLM_TOKEN_EMBEDDING_INT8
const char* const textModel = "TEXT_ZTA.ZUF";
#else
const char* const textModel = "SMOLVLM2_TEXT_FP16.ZUF";
#endif
#endif

unsigned le16(const uint8_t* p) { return unsigned(p[0]) | unsigned(p[1]) << 8; }
uint32_t le32(const uint8_t* p) { return le16(p) | uint32_t(le16(p+2)) << 16; }

constexpr int imageSize = VLM_IMAGE_SIZE;

// Preserve the demo's 24/32-bit BMP support, including row padding and top-down BMPs.
// Read UINT8 BGR at its original size once; keep it resident for every $LOAD.
// The color node handles clipping, padding and conversion to signed INT8 RGB.
bool readBitmap(const char* filename, TENSOR& image) {
    std::unique_ptr<FILE,int (*)(FILE*)> file(fopen(filename,"rb"),&fclose);
    uint8_t header[54];
    if (!file || fread(header,1,sizeof(header),file.get()) != sizeof(header)) return false;
    const uint32_t dib = le32(header+14), offset = le32(header+10);
    const int32_t w = int32_t(le32(header+18)), signedHeight = int32_t(le32(header+22));
    const unsigned bpp = le16(header+28);
    if (header[0] != 'B' || header[1] != 'M' || dib < 40 || dib > 124 || offset < 14+dib ||
        le16(header+26) != 1 || le32(header+30) != 0 || (bpp != 24 && bpp != 32) ||
        w <= 0 || w > 32768 || !signedHeight || signedHeight < -32768 || signedHeight > 32768 ||
        offset > uint64_t((std::numeric_limits<long>::max)())) return false;
    const int h = std::abs(signedHeight), channels = bpp/8;
    const size_t stride = (size_t(w)*channels+3) & ~size_t(3);
    if (uint64_t(stride)*h > 256u*1024u*1024u ||
        uint64_t(w)*h*3 >= (uint64_t(1) << (DP_ADDR_WIDTH-1)) ||
        fseek(file.get(),long(offset),SEEK_SET) != 0) return false;
    std::vector<int> dims = {3,h,w};
    if (image.Create(TensorDataTypeUint8,TensorFormatInterleaved,TensorObjTypeBGR,dims) != ZtaStatusOk ||
        !image.GetBuf()) return false;
    std::vector<uint8_t> row(stride);
    for (int r = 0; r < h; ++r) {
        if (fread(row.data(),1,stride,file.get()) != stride) return false;
        const int y = signedHeight > 0 ? h-1-r : r;
        uint8_t* dst = static_cast<uint8_t*>(image.GetBuf()) + size_t(y)*w*3;
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                dst[3*x+c] = uint8_t(row[channels*x+c]);
    }
    printf("Source image: %dx%d; vision region: %dx%d.\r\n",
           int(w),h,imageSize,imageSize);
    fflush(stdout);
    return true;
}

ZtaStatus runGraph(Graph& graph, ChatConsole* console = nullptr) {
    if (graph.Prepare() != ZtaStatusOk) return ZtaStatusFail;
    ZtaStatus rc;
    do {
        if (console && console->interrupted()) return ZtaStatusBusy; // Cancelled by Ctrl+C.
        rc = graph.Run(1);
    } while (rc == ZtaStatusPending);
    return rc;
}
} // namespace

// Two fixed graphs share visionTokens. Only $LOAD schedules the encoder in
// interactive mode. The non-interactive helper retains the one-image test API.
int chatImage(const char* filename, std::string& answer, bool interactive) {
    ChatConsole console(interactive);
    TENSOR source, image, visionTokens;
    GraphNodeColorAndReshape color;
    GraphNodeVisionEncoder vision;
    GraphNodeLLM llm;
    Graph visionGraph, llmGraph;
    answer.clear();
    if (!filename) filename = "photo.bmp";
    if (vision.Create(&image,&visionTokens,imageSize,imageSize) != ZtaStatusOk ||
        llm.Create() != ZtaStatusOk) return -1;
    visionGraph.Add(&color);
    visionGraph.Add(&vision);
    llmGraph.Add(&llm);
    llm.SetSamplingPolicyGreedy(-1);
    llm.SetConsoleOutput(true);

    // Construct and verify both graphs once. Both models remain resident; no
    // graph execution or image embedding takes place during initialization.
    printf("VLM graph: vision=%s, text=%s.\r\n",visionModel,textModel);
    printf("Reading source image %s...\r\n",filename);
    fflush(stdout);
    if (!readBitmap(filename,source)) {
        printf("Cannot read image %s.\r\n",filename);
        return -1;
    }
    // Center the vision region on the unpadded source. Negative offsets are
    // intentional: the color kernel pads samples outside the source image.
    const int clip_x = (source.GetDimension(2)-imageSize)/2;
    const int clip_y = (source.GetDimension(1)-imageSize)/2;
    // For a 640x480 source and 512x512 region: clip_x=64, clip_y=-16.
    // The color node alone allocates image during visionGraph.Verify().
    if (color.Create(&source,&image,TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeInt8,
                     clip_x,clip_y,imageSize,imageSize,0,0,imageSize,imageSize) != ZtaStatusOk) return -1;
    FLUSH_DATA_CACHE();
    printf("Initializing vision encoder model...\r\n");
    fflush(stdout);
    if (vision.Open(visionModel) != ZtaStatusOk ||
        visionGraph.Verify() != ZtaStatusOk) {
        printf("Cannot initialize vision encoder image/model (%s).\r\n",visionModel);
        return -1;
    }
    if (llm.Open(textModel) != ZtaStatusOk ||
        llmGraph.Verify() != ZtaStatusOk) {
        printf("Cannot initialize text model %s.\r\n",textModel);
        return -1;
    }

    auto clearConversation = [&]() {
        // No further graph polls: drain queued work before clearing node state.
        if (visionGraph.IsRunning()) {
            while (!color.AllRequestAreCompleted(visionGraph.m_queue)) {}
            vision.Reset(); // Do not retain encoder scratch alongside the LLM.
            visionGraph.Clear();
            visionGraph.Add(&color);
            visionGraph.Add(&vision);
        }
        llm.Clear(); // Clear both KV history and any staged vision tensor.
        if (llmGraph.IsRunning()) {
            llmGraph.Clear();
            llmGraph.Add(&llm);
        }
        answer.clear();
        printf("\r\nConversation cleared. Subsequent prompts are text-only.\r\n");
        fflush(stdout);
    };

    auto loadImage = [&]() -> bool {
        printf("Vision encoder busy: encoding %s...\r\n",filename);
        fflush(stdout);
        // Release the entire LLM workspace before the encoder allocates any.
        llm.Reset();
        std::string().swap(answer);
        vision.ClearStat();
        const ZtaStatus status = runGraph(visionGraph,interactive ? &console : nullptr);
        if (status == ZtaStatusBusy) { clearConversation(); return true; }
        vision.Reset(); // Also drains/releases temporary storage on failure.
        printf("Vision encoder %s. Execute calls=%u, max Execute=%u ms (budget=1 ms).\r\n",
               status == ZtaStatusOk ? "completed" : "failed",
               unsigned(vision.GetStatExecuteCalls()),unsigned(vision.GetStatMaxExecuteMs()));
        fflush(stdout);
        vision.PrintStat();
        if (status != ZtaStatusOk) return false;
        if (llm.VisionPrompt(&visionTokens) != ZtaStatusOk) return false;
        printf("Image loaded: %d vision tokens staged for the next question.\r\n",
               visionTokens.GetDimension(0));
        fflush(stdout);
        return true;
    };

    auto ask = [&](char* question) -> bool {
        // Execute the new turn; earlier text and image context stay in KV.
        llm.ClearStat();
        ZtaStatus status = llm.UserPrompt(question);
        if (status == ZtaStatusOk) status = runGraph(llmGraph,interactive ? &console : nullptr);
        if (status == ZtaStatusBusy) { clearConversation(); return true; }
        if (status != ZtaStatusOk) {
            llm.Reset();
            printf("\r\nLLM graph failed (text model %s).\r\n",textModel);
            fflush(stdout);
            return false;
        }
        answer = llm.m_output;
        // Token pieces have already been printed and flushed by GraphNodeLLM.
        printf("\r\n(tok=%u tok/sec=%.2f)\r\n",unsigned(llm.GetStatNumTokens()),llm.GetStatTokPerSec());
        fflush(stdout);
        return true;
    };

    if (!interactive) {
        if (!loadImage()) return -1;
        char question[] = "What do you see?";
        return ask(question) ? 0 : -1;
    }

    printf("Text-only chat. $LOAD: start chat with photo; $CLEAR / Ctrl+C: clear conversation.\r\n");
    fflush(stdout);
    for (;;) {
        char* question = console.getInput();
        if (!question) break;
        if (!*question) continue;
        std::string().swap(answer); // No previous response allocation pins a hole.
        if (strcmp(question,"$LOAD") == 0) {
            if (!loadImage()) return -1;
        } else if (question[0] == 3 || strcmp(question,"$CLEAR") == 0) {
            clearConversation();
        } else if (!ask(question)) return -1;
    }
    return 0;
}

// Called by RunVLMTest() in the attached test2.cpp.
int chat() {
    std::string answer;
    return chatImage(nullptr,answer,true);
}
