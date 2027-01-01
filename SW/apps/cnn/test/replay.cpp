// SPDX-License-Identifier: Apache-2.0
// Opt-in end-to-end test built by SW/models/mobilenetv3/Makefile.
// The regular CNN tests have no dependency on downloaded weights.
#ifdef ZTA_CNN_REPLAY
#include "tests/test.h"
#include "../classification.h"
#include "apps/resize/resize.h"
#include "base/builtin_files.h"
#include <cstring>

// Link the binary once at a page boundary. This follows the same ZUF
// validation and direct weight views as firmware with an embedded model.
// Avoid several million slow simulated RISC-V byte copies during setup.
extern "C" const uint8_t modelStart[],modelEnd[],planar[],golden[],frame[],frameGolden[],resized[];
asm(".pushsection .rodata.replay,\"a\"\n"
    ".balign 4096\nmodelStart:\n.incbin \"../build/mobilenetv3-replay/model.zuf\"\nmodelEnd:\n"
    ".balign 4096\nplanar:\n.incbin \"../build/mobilenetv3-replay/camera.rgb\"\n"
    "golden:\n.incbin \"../build/mobilenetv3-replay/logits.bin\"\n"
    ".balign 4096\nframe:\n.incbin \"../build/mobilenetv3-replay/frame.rgb\"\n"
    "resized:\n.incbin \"../build/mobilenetv3-replay/resized.rgb\"\n"
    "frameGolden:\n.incbin \"../build/mobilenetv3-replay/frame.bin\"\n.popsection\n");

const uint8_t *ztaBuiltinFile(const char *name,size_t *bytes) {
    *bytes=0;
    if(strcmp(name,"MOBILENETV3.ZUF")) return nullptr;
    *bytes=modelEnd-modelStart;
    return modelStart;
}

class Replay : public GraphNodeClassification {
public:
    void check(bool camera) const {
        const uint8_t *expected=camera?frameGolden:golden;
        const int base=camera?43000000:41000000;
        unsigned id=model->config.heads[0];
        const int8_t *actual=model->ptr(id);
        for(unsigned i=0;i<model->t[id].bytes();i++)
            if((uint8_t)actual[i]!=expected[i]) test_fail(base+i,(int8_t)expected[i],actual[i]);
        if(Result(0).id!=282 || strcmp(Result(0).label,"tiger cat"))
            test_fail(base+1000000,282,Result(0).id);
    }
};

// GDB displays both intervals at kernel_passed. Both include RGB pack,
// every graph slice and top-five decode. The second adds color and resize.
// Capture, display, model setup and the comparison are outside both timers.
volatile uint32_t cnn_replay_cycles,cnn_camera_cycles;
#ifdef ZTA_CNN_PROFILE
// Copy the counters once, after timing. GDB can read all layers at the
// normal PASS breakpoint. Sending 79 rows through the simulated 115200
// baud UART would take many times longer than the inference itself.
CnnProfile cnn_replay_profile;
#endif
static void runFrame(bool camera) {
    TENSOR image,source;
    GraphNodeResize resize;
    Replay classifier;
    Graph graph;
    std::vector<int> dim={3,224,224};
    if(camera) {
        // The source crop begins at byte 330. Successive 30-pixel
        // groups cycle through different offsets within an AXI beat.
        std::vector<int> shape={3,480,640};
        if(source.Create(TensorDataTypeUint8,TensorFormatInterleaved,TensorObjTypeRGB,shape,
                         (ZTA_SHARED_MEM)frame)!=ZtaStatusOk ||
           // Width 448 would need a 32-pixel horizontal step. A crop
           // beginning at x=1 has no safe prefix for all base addresses.
           resize.CreateCropRGB(&source,&image,96,16,448,448,224,224) ||
           resize.CreateCropRGB(&source,&image,1,30,420,420,224,224) ||
           !resize.CreateCropRGB(&source,&image,110,30,420,420,224,224)) TEST_FAIL();
        graph.Add(&resize);
    } else if(image.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeRGB,dim,
                    (ZTA_SHARED_MEM)planar)!=ZtaStatusOk) TEST_FAIL();
    if(classifier.Create(&image)!=ZtaStatusOk) TEST_FAIL();
    graph.Add(&classifier);
    if(graph.Verify()!=ZtaStatusOk || graph.Prepare()!=ZtaStatusOk) TEST_FAIL();
#ifdef ZTA_CNN_PROFILE
    classifier.Profile().begin();
#endif
    const uint32_t start=cnnRtlTicks();
    do {
        // Match the camera's bounded submissions. RunUntilCompletion
        // selects unsliced kernels and would miss some tile boundaries.
        ZtaStatus rc=graph.Run(1);
        if(rc!=ZtaStatusOk && rc!=ZtaStatusPending) TEST_FAIL();
    } while(graph.IsRunning());
    const uint32_t elapsed=cnnRtlTicks()-start;
#ifdef ZTA_CNN_PROFILE
    classifier.Profile().end();
    cnn_replay_profile=classifier.Profile();
#endif
    if(camera) cnn_camera_cycles=elapsed;
    else cnn_replay_cycles=elapsed;
    FLUSH_DATA_CACHE();
    classifier.check(camera);
    if(camera) {
        // Compare every pixel with the two independent PC nodes.
        // Do this after stopping the timer. No target inference runs
        // a CPU pixel loop outside this opt-in regression.
        const auto *a=(const uint8_t*)image.GetBuf(),*b=resized;
        if(memcmp(a,b,3*224*224))
            for(int i=0;i<3*224*224;i++)
                if(a[i]!=b[i]) test_fail(45000000+i,b[i],a[i]);
    }
}

void testCnnReplay() {
    runFrame(false);
#ifndef ZTA_CNN_PROFILE
    // The profile measures the classifier alone. Keep the uninstrumented
    // two-input replay for frame timing and camera regression coverage.
    runFrame(true);
#endif
}
#endif
