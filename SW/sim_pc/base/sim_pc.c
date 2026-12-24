// PC implementations of the board services used by src/vision_ai.cpp.
// Each section names the target implementation it replaces, relative to SW/.
//
// The application still runs ztachip_demo, builds graphs and draws with GDI.
// For each frame it aliases CameraGetCapture() as input and DisplayGetBuffer()
// as output. DisplayUpdateBuffer() presents the result, including overlays.
// All SDL calls run on the demo thread. The camera and display use separate
// buffers so drawing on one frame cannot change the next camera input.
//
// Kernel selection is separate from device simulation. With ZTA_SIM, the
// kernel headers redirect calls such as kernel_canny_exe to kernel_ref_canny_exe.
// apps/llm/kernels/llm_m.h selects the LLM reference kernels the same way.
// CPU kernels finish before returning, so there is no DMA wait on the PC.
#define SDL_MAIN_HANDLED
#include <SDL.h>
#ifdef ZTA_DEMO_FS
#ifdef _WIN32
#include <direct.h>
#define zta_chdir _chdir
#else
#include <unistd.h>
#define zta_chdir chdir
#endif
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sim_pc.h"
#include "base/ztalib.h"
#include "base/net.h"

static SDL_Window *window;
static struct {
    SDL_Surface *frames[2];
    unsigned count;
    unsigned current;   // Last capture published to the graph.
    unsigned selected;  // Camera picture selected by F2.
    uint32_t deadline;
} camera;
static SDL_Surface *canvas;
static char *modelDirectory;
static uint32_t jobs[MAX_JOB_QUEUE];

ZtaStatus HalInit(void) {
    // PC jobs finish synchronously. No SDL window or filesystem is needed.
#ifdef ZTA_DEMO_FS
    // The shared board entry point opens files by name before video startup.
    if (zta_chdir(ZTA_DEMO_FS) != 0) {
        perror(ZTA_DEMO_FS);
        return ZtaStatusFail;
    }
#endif
    memset(jobs, 0, sizeof(jobs));
    return ZtaStatusOk;
}

// PC-only cleanup registered by SimPcInit. The surfaces own the pixels that
// TENSOR::Alias borrows. Release them here after the demo has stopped.
static void shutdownPc(void) {
    SDL_StopTextInput();
    SDL_FreeSurface(canvas);
    for (unsigned i = 0; i < camera.count; ++i)
        SDL_FreeSurface(camera.frames[i]);
    SDL_DestroyWindow(window);
    SDL_free(modelDirectory);
    canvas = NULL;
    window = NULL;
    modelDirectory = NULL;
    memset(&camera, 0, sizeof(camera));
    SDL_Quit();
}

// DisplayInit and DisplayUpdateBuffer replace the drivers in src/soc.cpp.
// The board registers two frame buffers with APB_VIDEO_BUFFER and enables
// video output. The PC creates one drawing surface and a resizable window.
// Reject row padding because the graph indexes pixels as (y*w + x)*3.
ZtaStatus DisplayInit(int w, int h) {
    if (canvas)
        return canvas->w == w && canvas->h == h ? ZtaStatusOk : ZtaStatusFail;
    const char *title = camera.count > 1
        ? "ztachip PC Simulator  |  F1  Next demo   F2  Switch image   Esc  Quit"
        : "ztachip PC Simulator  |  F1  Next demo   Esc  Quit";
    window = SDL_CreateWindow(title,
                              SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              w, h, SDL_WINDOW_RESIZABLE);
    if (!window)
        return ZtaStatusFail;
    canvas = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
    return canvas && canvas->pitch == 3*w ? ZtaStatusOk : ZtaStatusFail;
}

// The FPGA display driver returns the current DisplayCanvas.
// On the PC the address stays valid after display updates and window resizes.
uint8_t *DisplayGetBuffer(void) {
    return canvas ? (uint8_t *)canvas->pixels : NULL;
}

// The board publishes the completed buffer and advances DisplayCanvas.
// Here SDL copies the canvas to the window, scaling only the displayed image.
ZtaStatus DisplayUpdateBuffer(void) {
    // SDL can replace the window surface on resize. Reacquire it each time.
    if (!window || !canvas) return ZtaStatusFail;
    SDL_Surface *screen = SDL_GetWindowSurface(window);
    if (!screen || SDL_BlitScaled(canvas, NULL, screen, NULL) < 0 ||
        SDL_UpdateWindowSurface(window) < 0) {
        fprintf(stderr, "Display update failed: %s\n", SDL_GetError());
        return ZtaStatusFail;
    }
    return ZtaStatusOk;
}

// CameraInit, CameraGetCapture and CameraCaptureReady replace the camera
// driver in src/soc.cpp. The board arms four capture buffers for camera DMA.
// SimPcInit selects one or two frames and fills each RGB24 surface once.
ZtaStatus CameraInit(int w, int h) {
    if (!camera.count)
        return ZtaStatusFail;
    if (camera.frames[0])
        return camera.frames[0]->w == w && camera.frames[0]->h == h ? ZtaStatusOk : ZtaStatusFail;
    for (unsigned i = 0; i < camera.count; ++i) {
        camera.frames[i] = SDL_CreateRGBSurfaceWithFormat(0, w, h, 24, SDL_PIXELFORMAT_RGB24);
        if (!camera.frames[i] || camera.frames[i]->pitch != 3*w)
            return ZtaStatusFail;
    }
    // Graph setup may ask for pixels before the first successful poll.
    camera.current = camera.selected = 0;
    return ZtaStatusOk;
}

// The board returns curr_camera_capture, the last completed capture.
// Reading the pointer never advances the camera. All consumers of a given
// capture see the same frame, and both buffers remain valid until shutdown.
uint8_t *CameraGetCapture(void) {
    return camera.count ? (uint8_t *)camera.frames[camera.current]->pixels : NULL;
}

// The board checks APB_CAMERA_CURR_FRAME and swaps out the completed buffer.
// Keep delivering the selected picture at about 30 Hz so the demo keeps
// refreshing. Publish an F2 change on the next poll, before the demo reads
// any pending chatbot command such as $IMAGE.
bool CameraCaptureReady(void) {
    if (!camera.count) return false;
    uint32_t now = TimeGet();
    if (camera.current == camera.selected && (int32_t)(now - camera.deadline) < 0) {
        SDL_Delay(1);
        return false;
    }
    camera.current = camera.selected;
    camera.deadline = now + 1000/30;
    return true;
}

// The PC HAL initializes SDL before opening the display and camera.
ZtaStatus SimPcInit(const char *bitmap, const char *bitmap2, const char *modelDir) {
    if (!bitmap || !modelDir || window)
        return ZtaStatusFail;
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) < 0) {
        fprintf(stderr, "Cannot initialize SDL: %s\n", SDL_GetError());
        return ZtaStatusFail;
    }
    modelDirectory = SDL_strdup(modelDir);
    camera.count = bitmap2 ? 2 : 1;
    if (!modelDirectory || DisplayInit(DISPLAY_WIDTH, DISPLAY_HEIGHT) != ZtaStatusOk ||
        CameraInit(WEBCAM_WIDTH, WEBCAM_HEIGHT) != ZtaStatusOk) {
        fprintf(stderr, "Cannot initialize PC devices: %s\n", SDL_GetError());
        shutdownPc();
        return ZtaStatusFail;
    }

    // SDL handles BMP row order, padding and BGR-to-RGB. Leave the VLM crop
    // and signed conversion to the original GraphNodeColorAndReshape.
    const char *paths[] = {bitmap, bitmap2};
    for (unsigned i = 0; i < camera.count; ++i) {
        SDL_Surface *source = SDL_LoadBMP(paths[i]);
        if (!source || SDL_BlitScaled(source, NULL, camera.frames[i], NULL) < 0) {
            fprintf(stderr, "Cannot load camera bitmap %s: %s\n", paths[i], SDL_GetError());
            SDL_FreeSurface(source);
            shutdownPc();
            return ZtaStatusFail;
        }
        SDL_FreeSurface(source);
        printf("Camera frame %u: %s\n", i + 1, paths[i]);
    }
    if (atexit(shutdownPc) != 0) {
        shutdownPc();
        return ZtaStatusFail;
    }
    SDL_StartTextInput();
    camera.deadline = TimeGet();
#ifdef ZTA_PC_REPL
    puts("MicroPython console ready in this terminal. Press Ctrl+D to exit.");
#else
    printf("%s\nType in the display window.\n", SDL_GetWindowTitle(window));
#endif
    return ZtaStatusOk;
}

// Button and UART replacements for src/soc.cpp. The board reads independent
// APB registers. Here PushButtonGetState pumps SDL events for both devices.
// The demo polls it even when it has no UART input to read.
static uint8_t uart[512];
static unsigned head, tail;
static bool button, closing;

// PC-only receive FIFO. Reserve one slot to distinguish full from empty.
// If full, drop the incoming byte and preserve the already queued command.
static void enqueue(uint8_t byte) {
    unsigned next = (tail + 1) % sizeof(uart);
    if (next != head) {
        uart[tail] = byte;
        tail = next;
    }
}

// PC-only event translation. SDL_TEXTINPUT supplies printable ASCII using
// the active keyboard layout (including '$'). Key events supply the button,
// quit requests and UART control bytes for Enter, Backspace and Ctrl+C.
static void pollEvents(void) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT) {
            closing = true;
        } else if (event.type == SDL_TEXTINPUT) {
            for (const char *p = event.text.text; *p; ++p)
                if (*p >= 32 && *p <= 126)
                    enqueue((uint8_t)*p);
        } else if (event.type == SDL_KEYDOWN) {
            switch (event.key.keysym.sym) {
            case SDLK_ESCAPE: closing = true; break;
            case SDLK_F1: if (!event.key.repeat) button = true; break;
            case SDLK_F2:
                // A PC-only control. Leave the board button and UART alone.
                if (!event.key.repeat && camera.count > 1)
                    camera.selected = (camera.selected + 1) % camera.count;
                break;
            case SDLK_RETURN:
            case SDLK_KP_ENTER: enqueue('\r'); break;
            case SDLK_BACKSPACE: enqueue('\b'); break;
            case SDLK_c:
                if (event.key.keysym.mod & KMOD_CTRL)
                    enqueue(3);
                break;
            }
        }
    }
}

// The board returns APB_PB. F1 produces one pressed sample so the release
// loop in ztachip_demo can finish. Discard unread text when switching demos.
// Esc or window close first lets the active demo release its graphs, then
// exits on the next button poll in the outer loop.
uint32_t PushButtonGetState(void) {
    if (closing)
        exit(EXIT_SUCCESS);
    pollEvents();
    if (button || closing) {
        button = false;
        head = tail = 0;
        return 1;
    }
    return 0;
}

// UartReadAvailable returns the hardware FIFO count on the board. The demo
// only tests for data, so the PC returns 0 or 1. UartRead consumes one byte
// from our FIFO in place of reading APB_UART_READ, or returns 0 if empty.
int UartReadAvailable(void) { return head != tail; }

uint8_t UartRead(void) {
    if (head == tail)
        return 0;
    uint8_t byte = uart[head];
    head = (head + 1) % sizeof(uart);
    return byte;
}

// UartWriteAvailable reports free transmit slots on the board. The PC
// always advertises one slot. UartWrite sends each byte to stdout.
int UartWriteAvailable(void) { return 1; }
void UartWrite(uint8_t byte) { putchar(byte); fflush(stdout); }

// TimeGet and Time2Get replace the APB timer macros in src/soc.h.
// TimeGet reports elapsed milliseconds. Time2Get converts the SDL counter
// to the board's 120 MHz units. It cannot predict FPGA execution time.
uint32_t TimeGet(void) { return SDL_GetTicks(); }

uint32_t Time2Get(void) {
    // Split whole seconds from the remainder before scaling to limit overflow.
    const uint64_t t = SDL_GetPerformanceCounter();
    const uint64_t hz = SDL_GetPerformanceFrequency();
    return (uint32_t)((t/hz)*120000000u + (t%hz)*120000000u/hz);
}

// ztaAllocSharedMem and ztaFreeSharedMem replace the pair in base/ztalib.c.
// The board aligns each allocation and stores a header for free(). On the
// PC, graph nodes and CPU kernels share ordinary process memory. Return the
// allocation directly and pass its address to reference kernels as uintptr_t.
ZTA_SHARED_MEM ztaAllocSharedMem(int size) {
    // A cleared first frame gives optical flow a deterministic history.
    void *mem = calloc(1, (size_t)size);
    if (!mem && size) {
        fprintf(stderr, "Cannot allocate %d bytes of shared memory\n", size);
        exit(EXIT_FAILURE);
    }
    return mem;
}

void ztaFreeSharedMem(ZTA_SHARED_MEM buf) { free(buf); }

// FLUSH_DATA_CACHE replaces the RISC-V cache instruction in src/soc.h.
// CPU kernels see the same memory as the caller without a device transfer.
void FLUSH_DATA_CACHE(void) {}

// Target completion has two ends. In apps/main/kernels/main.m, ztaJobDone
// sends CALLBACK(0, job_id) to the CPU. In base/ztalib.c, ztaIsJobQueueDone
// drains responses and compares the last completed ID with the last issued ID.
// A reference kernel has finished when it returns, so no callback is needed.
// The graph may still have more nodes or tokens to run when the queue is idle.
void ztaJobDone(unsigned int id) { (void)id; }
bool ztaIsJobQueueDone(int queue) { (void)queue; return true; }

// Preserve the job ID format of ztaGetNextJobId in base/ztalib.c. The top
// eight bits identify the queue and the low 24 bits count its submissions.
uint32_t ztaGetNextJobId(int queue) {
    assert(queue >= 0 && queue < MAX_JOB_QUEUE);
    return ((uint32_t)queue << 24) | (++jobs[queue] & 0xffffffu);
}

// NetTftpDownload replaces the Ethernet TFTP client in base/net.cpp.
// ZUF::Open calls it twice, first for the header and then for the entire
// file. Open from byte zero each time and return the actual byte count.
// Ignore the server address. Map only the two board model names into the
// configured directory and open other paths as supplied. Generate the PC
// files with --target sim_pc. Their weights are already in row-major order.
size_t NetTftpDownload(uint32_t server, char *name, uint8_t *buf, size_t size, bool progress) {
    (void)server;
    const char *local = name;
    if (strcmp(name, "VISION_ZTA_Z.ZUF") == 0)
        local = "VISION_SIM_PC.ZUF";
    else if (strcmp(name, "TEXT_ZTA.ZUF") == 0)
        local = "TEXT_SIM_PC.ZUF";

    char *path = NULL;
    if (local != name) {
        if (!modelDirectory) return 0;
        if (SDL_asprintf(&path, "%s/%s", modelDirectory, local) < 0)
            return 0;
        local = path;
    }
    SDL_RWops *file = SDL_RWFromFile(local, "rb");
    size_t count = 0;
    if (!file) {
        fprintf(stderr, "Cannot open %s. Generate the PC models with --target sim_pc.\n", local);
    } else {
        if (progress)
            printf("Reading %s\n", local);
        count = SDL_RWread(file, buf, 1, size);
        SDL_RWclose(file);
    }
    SDL_free(path);
    return count;
}

