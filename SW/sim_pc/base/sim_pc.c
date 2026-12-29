// PC implementations of the board services used by src/vision_ai.cpp.
// Each section names the target implementation it replaces, relative to SW/.
//
// The application still runs ztachip_demo, builds graphs and draws with GDI.
// For each frame it aliases CameraGetCapture() as input and DisplayGetBuffer()
// as output. DisplayUpdateBuffer() presents the result, including overlays.
// All window calls stay on the SDL owner. The camera and display use separate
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

// Linux MicroPython can block indefinitely in input, native code, or GDB.
// A separate SDL owner keeps handling desktop events in all three cases.
// Fork once during startup, before SDL creates any threads. No additional
// process or shared frames are used by the bare-metal PC demo.
#if defined(ZTA_PC_REPL) && defined(__linux__)
#define REPL_WINDOW
#include <errno.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "Shared window indices need lock-free atomics");
enum { WIN_STARTING, WIN_READY, WIN_STOP, WIN_FAILED };
enum { FRAME_NEW = 4 };
static struct {
    atomic_uint state, button, selected, head, tail;
    uint8_t keys[512];
    // Producer, mailbox and reader each own one frame. Neither side
    // waits for the other, even if stopped midway through a frame copy.
    atomic_uint mailbox;
    uint8_t pixels[3][DISPLAY_WIDTH * DISPLAY_HEIGHT * 3];
} *shared;
static pid_t windowPid;
static unsigned writeSlot;
static bool startWindow(void);
static void stopWindow(void);
#endif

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
#ifdef REPL_WINDOW
    if (windowPid > 0) stopWindow();
#endif
    if (window) SDL_StopTextInput();
    SDL_FreeSurface(canvas);
    for (unsigned i = 0; i < camera.count; ++i)
        SDL_FreeSurface(camera.frames[i]);
    if (window) SDL_DestroyWindow(window);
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
#ifdef REPL_WINDOW
    if (!windowPid)
#endif
    {
        const char *title = camera.count > 1
            ? "ztachip PC Simulator  |  F1  Next demo   F2  Switch image   Esc  Quit"
            : "ztachip PC Simulator  |  F1  Next demo   Esc  Quit";
        window = SDL_CreateWindow(title,
                                  SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  w, h, SDL_WINDOW_RESIZABLE);
        if (!window)
            return ZtaStatusFail;
    }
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
#ifdef REPL_WINDOW
    if (windowPid > 0) {
        if (!canvas || shared->state != WIN_READY) return ZtaStatusFail;
        memcpy(shared->pixels[writeSlot], canvas->pixels, sizeof(shared->pixels[0]));
        writeSlot = atomic_exchange(&shared->mailbox, writeSlot | FRAME_NEW) & ~FRAME_NEW;
        return ZtaStatusOk;
    }
#endif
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
#ifdef REPL_WINDOW
    if (windowPid > 0) camera.selected = shared->selected;
#endif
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
    if (!bitmap || !modelDir || canvas)
        return ZtaStatusFail;
    SDL_SetMainReady();
    camera.count = bitmap2 ? 2 : 1;
#ifdef REPL_WINDOW
    if (!startWindow()) {
        camera.count = 0;
        return ZtaStatusFail;
    }
    // Keep Stop (SIGTERM) effective even inside native code.
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    const uint32_t flags = SDL_INIT_TIMER;
#else
    const uint32_t flags = SDL_INIT_VIDEO | SDL_INIT_TIMER;
#endif
    if (SDL_Init(flags) < 0) {
        fprintf(stderr, "Cannot initialize SDL: %s\n", SDL_GetError());
        shutdownPc();
        return ZtaStatusFail;
    }
    modelDirectory = SDL_strdup(modelDir);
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
    if (window) SDL_StartTextInput();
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
#ifdef REPL_WINDOW
    if (windowPid > 0) {
        if (shared->state != WIN_READY) closing = true;
        if (atomic_exchange(&shared->button, 0)) button = true;
        while (shared->head != shared->tail) {
            unsigned pos = shared->head;
            enqueue(shared->keys[pos]);
            shared->head = (pos + 1) % sizeof(shared->keys);
        }
        return;
    }
#endif
    SDL_Event event;
    bool repaint = false;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT) {
            closing = true;
        } else if (event.type == SDL_WINDOWEVENT &&
                   (event.window.event == SDL_WINDOWEVENT_EXPOSED ||
                    event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED)) {
            repaint = true;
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
    if (repaint && !closing && canvas)
        DisplayUpdateBuffer();
}

#ifdef REPL_WINDOW
static int windowLoop(pid_t owner) {
    // A breakpoint can pause the whole process group. Opt just this
    // MicroPython display out of X11's unresponsive-window dialog.
    // Keep event polling and WM_DELETE_WINDOW handling active.
    SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_PING, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) < 0 ||
        DisplayInit(DISPLAY_WIDTH, DISPLAY_HEIGHT) != ZtaStatusOk) {
        fprintf(stderr, "Cannot open MicroPython display: %s\n", SDL_GetError());
        shared->state = WIN_FAILED;
        return EXIT_FAILURE;
    }
    SDL_StartTextInput();
    unsigned readSlot = 2;
    shared->state = WIN_READY;
    while (getppid() == owner && shared->state == WIN_READY) {
        pollEvents();
        if (closing) break;
        if (button) {
            shared->button = 1;
            button = false;
        }
        shared->selected = camera.selected;
        while (head != tail) {
            unsigned pos = shared->tail;
            unsigned next = (pos + 1) % sizeof(shared->keys);
            if (next == shared->head) break;
            shared->keys[pos] = UartRead();
            shared->tail = next;
        }
        if (shared->mailbox & FRAME_NEW) {
            readSlot = atomic_exchange(&shared->mailbox, readSlot) & ~FRAME_NEW;
            memcpy(canvas->pixels, shared->pixels[readSlot], sizeof(shared->pixels[0]));
            DisplayUpdateBuffer();
        }
        SDL_Delay(16);
    }
    shared->state = WIN_STOP;
    return EXIT_SUCCESS;
}

static void stopWindow(void) {
    shared->state = WIN_STOP;
    while (waitpid(windowPid, NULL, 0) < 0 && errno == EINTR) {}
    windowPid = 0;
    munmap(shared, sizeof(*shared));
    shared = NULL;
}

static bool startWindow(void) {
    shared = mmap(NULL, sizeof(*shared), PROT_READ | PROT_WRITE,
                  MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) {
        perror("PC display memory");
        shared = NULL;
        return false;
    }
    writeSlot = 0;
    atomic_init(&shared->state, WIN_STARTING);
    atomic_init(&shared->button, 0);
    atomic_init(&shared->selected, 0);
    atomic_init(&shared->head, 0);
    atomic_init(&shared->tail, 0);
    atomic_init(&shared->mailbox, 1);
    pid_t owner = getpid();
    windowPid = fork();
    if (windowPid == 0) {
        int rc = windowLoop(owner);
        shutdownPc();
        _exit(rc); // Do not run interpreter cleanup or flush inherited stdio.
    }
    if (windowPid < 0) {
        perror("PC display process");
        munmap(shared, sizeof(*shared));
        shared = NULL;
        windowPid = 0;
        return false;
    }
    while (shared->state == WIN_STARTING) {
        if (waitpid(windowPid, NULL, WNOHANG) == windowPid) break;
        usleep(1000);
    }
    if (shared->state == WIN_READY) return true;
    stopWindow();
    return false;
}
#endif

// Deliver input and close requests to the interpreter at safe points.
void SimPcServiceEvents(void) {
    static uint32_t last;
    if (!canvas) return;
    uint32_t now = SDL_GetTicks();
    if (now - last < 16) return;
    last = now;
#ifdef REPL_WINDOW
    // A killed display cannot publish WIN_STOP. Reap it in stopWindow.
    if (windowPid > 0) {
        siginfo_t info = {0};
        if (waitid(P_PID, windowPid, &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid)
            closing = true;
    }
#endif
    pollEvents();
    if (closing) exit(EXIT_SUCCESS);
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
// These are local SDL reads. Keep explicit paths and the model directory
// override for testing alternate resolutions. The stock detector can also
// read the same SW/fs asset that newlib embeds in the FPGA program.
size_t NetTftpDownload(uint32_t server, char *name, uint8_t *buf, size_t size, bool progress) {
    (void)server;
    const char *local = name;
    if (strcmp(name, "VISION_ZTA_Z.ZUF") == 0)
        local = "VISION_SIM_PC.ZUF";
    else if (strcmp(name, "TEXT_ZTA.ZUF") == 0)
        local = "TEXT_SIM_PC.ZUF";

    char *path = NULL;
    if (local != name || strcmp(name, "Y10N.ZUF") == 0) {
        if (!modelDirectory) return 0;
        if (SDL_asprintf(&path, "%s/%s", modelDirectory, local) < 0)
            return 0;
        local = path;
    }
    SDL_RWops *file = SDL_RWFromFile(local, "rb");
#ifdef ZTA_DEMO_FS
    if (!file && strcmp(name, "Y10N.ZUF") == 0) {
        local = ZTA_DEMO_FS "/Y10N.ZUF";
        file = SDL_RWFromFile(local, "rb");
    }
#endif
    size_t count = 0;
    if (!file) {
        fprintf(stderr, "Cannot open %s.\n", local);
    } else {
        if (progress)
            printf("Reading %s\n", local);
        count = SDL_RWread(file, buf, 1, size);
        SDL_RWclose(file);
    }
    SDL_free(path);
    return count;
}

