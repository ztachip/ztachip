// SPDX-License-Identifier: Apache-2.0
// Optional 320x320 detector replay. The standalone tests have no model
// dependency. Only the replay ELF includes these local test inputs.
#ifdef ZTA_YOLO_REPLAY
#include "tests/test.h"
#include "../yolo.h"
#include "base/builtin_files.h"
#include <cstring>

extern "C" const uint8_t modelStart[],modelEnd[],planar[],golden[],goldenEnd[];
asm(".pushsection .rodata.replay,\"a\"\n"
    ".balign 4096\nmodelStart:\n.incbin \"../build/yolov10-replay/model.zuf\"\nmodelEnd:\n"
    ".balign 4096\nplanar:\n.incbin \"../build/yolov10-replay/input.rgb\"\n"
    "golden:\n.incbin \"../build/yolov10-replay/heads.bin\"\ngoldenEnd:\n.popsection\n");

const uint8_t *ztaBuiltinFile(const char *name,size_t *bytes) {
    *bytes=0;
    if(strcmp(name,"YOLOV10.ZUF")) return nullptr;
    *bytes=modelEnd-modelStart;
    return modelStart;
}

class DetectorReplay : public GraphNodeYolo {
public:
    void check() const {
        const uint8_t *expected=golden;
        if(model->config.outputs!=6) TEST_FAIL();
        for(unsigned i=0;i<model->config.outputs;i++) {
            unsigned id=model->config.heads[i], n=model->t[id].bytes();
            if(n>unsigned(goldenEnd-expected)) TEST_FAIL();
            const int8_t *actual=model->ptr(id);
            if(memcmp(actual,expected,n)) {
                for(unsigned j=0;j<n;j++) if(actual[j]!=(int8_t)expected[j])
                    test_fail(50000000+1000000*i+j,(int8_t)expected[j],actual[j]);
            }
            expected+=n;
        }
        if(expected!=goldenEnd) TEST_FAIL();
    }
};

// The profile separates every slice, including the 9+1 split at width 10.
// Start with the exact PC input, then include pack, inference and decode.
// File loading and the CPU comparison stay outside the measured interval.
volatile uint32_t cnn_replay_cycles;
CnnProfile cnn_replay_profile;
void testCnnReplay() {
    TENSOR image;
    Graph graph;
    DetectorReplay detector;
    std::vector<int> dim={3,320,320};
    if(image.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeRGB,dim,
                    (ZTA_SHARED_MEM)planar)!=ZtaStatusOk) TEST_FAIL();
    if(detector.Create(&image)!=ZtaStatusOk) TEST_FAIL();
    graph.Add(&detector);
    if(graph.Verify()!=ZtaStatusOk || graph.Prepare()!=ZtaStatusOk) TEST_FAIL();
    detector.Profile().begin();
    const uint32_t start=cnnRtlTicks();
    do {
        ZtaStatus rc=graph.Run(1);
        if(rc!=ZtaStatusOk && rc!=ZtaStatusPending) TEST_FAIL();
    } while(graph.IsRunning());
    cnn_replay_cycles=cnnRtlTicks()-start;
    detector.Profile().end();
    cnn_replay_profile=detector.Profile();
    FLUSH_DATA_CACHE();
    detector.check();
}
#endif
