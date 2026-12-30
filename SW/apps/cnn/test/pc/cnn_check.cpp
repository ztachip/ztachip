// SPDX-License-Identifier: Apache-2.0
// A two-op graph with one live output, linked without the YOLO decoder,
// attention implementation or LLM reference. See SW/models/tools/cnn/test_cnn.py.
#include "apps/cnn/cnn.h"
#include "sim_pc/base/sim_pc.h"
#include <cstring>
#include <filesystem>

class Probe : public GraphNodeCNN {
public:
    ZtaStatus Create(TENSOR *image,const char *id) {
        return Load(image,id,"Probe","features",1024*1024);
    }
    bool ok=false;
private:
    void Decode(int) override {
        const auto &h=model->config;
        if(h.outputs!=1 || h.ops!=2 || h.heads[0]!=2) return;
        const auto &out=model->t[2];
        if(out.size!=16 || out.channels!=16) return;
        // Every filter samples the center red pixel. The add doubles its
        // range, so both extrema still represent the same signed codes.
        const auto *data=model->ptr(2);
        for(unsigned i=0;i<out.bytes();i++)
            if(data[i]!=(i<out.bytes()/2 ? -128 : 127)) return;
        ok=true;
    }
};

int main(int argc,char **argv) {
    if(argc!=2) return 1;
    const auto file=std::filesystem::absolute(argv[1]);
    if(HalInit()!=ZtaStatusOk) return 1;
    SimPcSetModelDirectory(file.parent_path().u8string().c_str());
    TENSOR image;
    std::vector<int> shape{3,32,32};
    if(image.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeRGB,shape)!=ZtaStatusOk)
        return 1;
    auto *rgb=(uint8_t *)image.GetBuf();
    memset(rgb,0,3*32*32);
    memset(rgb+16*32,255,16*32);
    Probe probe;
    if(probe.Create(&image,file.stem().u8string().c_str())!=ZtaStatusOk) return 2;
    Graph graph;
    graph.Add(&probe);
    if(graph.Verify()!=ZtaStatusOk) return 1;
    for(int frame=0;frame<2;frame++) {
        probe.ok=false;
        if(graph.Prepare()!=ZtaStatusOk || graph.RunUntilCompletion()!=ZtaStatusOk || !probe.ok)
            return 1;
    }
    return 0;
}
