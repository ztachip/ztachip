// SPDX-License-Identifier: Apache-2.0
// Headless reference for cropped RGB BMPs or one raw interleaved frame.
// Reuse one graph across crops to catch stale gates and arena lifetimes.
#include "apps/cnn/classification.h"
#include "apps/color/color.h"
#include "apps/resize/resize.h"
#include "sim_pc/base/sim_pc.h"
#include <cstdio>
#include <filesystem>
#include <cstring>
#include <fstream>
#include <vector>
#include <cstdlib>
#include "tensors.h"

// A test-only view of the live output. Comparing every signed logit
// catches defects that leave the winning class unchanged.
class Probe : public TensorProbe<GraphNodeClassification> {
public:
    bool save(const std::filesystem::path &path) const {
        unsigned id=model->config.heads[0];
        std::ofstream stream(path,std::ios::binary);
        stream.write((const char *)model->ptr(id),model->t[id].bytes());
        stream.close();
        return bool(stream);
    }
};

int main(int argc,char **argv) {
    const bool camera=(argc==5 || argc==6) && !strcmp(argv[3],"--camera-logits");
    const bool dump=camera || (argc==5 && !strcmp(argv[3],"--logits"));
    if(argc<3) {
        fprintf(stderr,"Usage: classification_check MODEL.ZUF crop.bmp ...\n"
                       "       classification_check MODEL.ZUF crop.bmp --logits OUT\n"
                       "       classification_check MODEL.ZUF frame.rgb --camera-logits OUT [PLANAR_RGB]\n");
        return 2;
    }
    // HalInit can change the process working directory to SW/fs.
    auto file=std::filesystem::absolute(argv[1]);
    std::filesystem::path output;
    std::filesystem::path pixels;
    if(camera && argc==6) pixels=std::filesystem::absolute(argv[5]);
    if(dump) output=std::filesystem::absolute(argv[4]);
    std::vector<std::filesystem::path> frames;
    for(int i=2;i<(dump?3:argc);i++) frames.push_back(std::filesystem::absolute(argv[i]));
    if(HalInit()!=ZtaStatusOk) return 1;
    SimPcSetModelDirectory(file.parent_path().u8string().c_str());
    TENSOR input,source,square;
    GraphNodeColorAndReshape color;
    GraphNodeResize resize;
    Probe node;
    if(dump) {
        const char *trace=std::getenv("CNN_TENSORS");
        if(trace && !node.record(trace)) return 1;
    }
    Graph graph;
    if(node.Create(&input,file.stem().u8string().c_str())!=ZtaStatusOk) return 2;
    std::vector<int> dim={3,node.Size(),node.Size()};
    if(camera) {
        // Feed the same interleaved RGB bytes to the PC camera nodes and
        // the RTL test. PIL bilinear resize is a different filter. Its
        // logits are a valid oracle only for the already cropped test.
        std::vector<int> shape={3,480,640};
        if(source.Create(TensorDataTypeUint8,TensorFormatInterleaved,TensorObjTypeRGB,shape)!=ZtaStatusOk ||
           color.Create(&source,&square,TensorObjTypeRGB,TensorFormatSplit,TensorDataTypeUint8,
                        110,30,420,420)!=ZtaStatusOk ||
           resize.Create(&square,&input,node.Size(),node.Size())!=ZtaStatusOk) return 1;
        graph.Add(&color);
        graph.Add(&resize);
    } else if(input.Create(TensorDataTypeUint8,TensorFormatSplit,TensorObjTypeRGB,dim)!=ZtaStatusOk)
        return 1;
    graph.Add(&node);
    if(graph.Verify()!=ZtaStatusOk) return 1;
    for(const auto &frame:frames) {
        if(camera) {
            std::ifstream in(frame,std::ios::binary);
            if(!in.read((char *)source.GetBuf(),640*480*3) || in.peek()!=EOF) return 1;
        } else {
            TENSOR image;
            if(image.CreateWithBitmap(frame.u8string().c_str())!=ZtaStatusOk ||
               *image.GetDimension()!=dim || image.GetFormat()!=TensorFormatSplit) return 1;
            memcpy(input.GetBuf(),image.GetBuf(),3*node.Size()*node.Size());
        }
        if(graph.Prepare()!=ZtaStatusOk || graph.RunUntilCompletion()!=ZtaStatusOk) return 1;
        if(dump && !node.save(output)) return 1;
        // Keep the PC color split and both resize passes independent
        // of the fused accelerator. A top-five match can hide a few
        // wrong edge pixels or a different Q8 rounding convention.
        if(!pixels.empty()) {
            std::ofstream out(pixels,std::ios::binary);
            out.write((const char *)input.GetBuf(),3*node.Size()*node.Size());
            out.close();
            if(!out) return 1;
        }
        for(int j=0;j<node.TopK;j++) {
            const auto &r=node.Result(j);
            printf("TOP %d %d %.7f %s\n",j+1,r.id,r.score,r.label);
        }
    }
    return 0;
}
