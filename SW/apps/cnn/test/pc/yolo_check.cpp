// SPDX-License-Identifier: Apache-2.0
// Run the same resize + detection graph on an RGB24 BMP, without a display.
#include "apps/cnn/yolo.h"
#include "apps/resize/resize.h"
#include "sim_pc/base/sim_pc.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <cmath>
#include "tensors.h"

// Replay only. Keep the standard PC detector on its mathematical reference.
// Here we independently compute the 10x10 attention using Gen1 precision.
// Compile with FP contraction disabled. Each multiply and add in the FPU
// rounds separately. FLOOR discards fractional bits even for negative x.
static int q15Weight(float x) {
    const int k=int(1.442695f*x);
    const float t=x-0.69314718f*k;
    float p=0.00833333f+t*0.00138889f;
    p=0.04166667f+t*p;
    p=0.16666667f+t*p;
    p=0.5f+t*p;
    p=1.f+t*p;
    p=1.f+t*p;
    return int(0.5f+32767.f*std::ldexp(p,k));
}

// The maximum score contributes 32767, so the denominator is positive
// and normal. Use the eight seeds in falu.vhd and the three refinements
// in llm.m. A host division can change an output at a rounding boundary.
static float inverseMass(float x) {
    static const uint32_t lut[]={63,50,38,29,21,15,9,4};
    uint32_t bits;
    memcpy(&bits,&x,sizeof bits);
    bits=((253-(bits>>23))<<23) | (lut[(bits>>20)&7]<<17);
    float r;
    memcpy(&r,&bits,sizeof r);
    for(int i=0;i<3;i++) r=r*(2.f-x*r);
    return r;
}

// Save the exact planar input after the PC resize and every signed byte
// of all six live heads. The hardware test reads them after decode.
class YoloProbe : public TensorProbe<GraphNodeYolo> {
public:
    bool replay=false;

    // Only the attention arithmetic differs. Keep the adapter's Value
    // extraction and all ordinary operators on the independent PC paths.
    ZtaStatus RunCustom(int queue,unsigned layer,unsigned step) override {
        constexpr unsigned Attention=7;  // Detector export, same opcode as yolo.cpp.
        const auto &op=model->ops[layer];
        if(!replay || op.kind!=Attention) return GraphNodeYolo::RunCustom(queue,layer,step);
        const auto &a=model->t[op.in[0]], &b=model->t[op.out];
        if(a.size!=10 || a.channels!=256 || b.size!=10 || b.channels!=128 || step)
            return ZtaStatusFail;
        const auto f=Psa::factors(a.zero,a.scale,b.scale);
        const int8_t *input=model->ptr(op.in[0]);
        int8_t *out=model->ptr(op.out);
        for(int h=0;h<2;h++) for(int i=0;i<100;i++) {
            const int8_t *src=input+h*128;
            float score[100],peak=0;
            for(int j=0;j<100;j++) {
                int dot=0;
                for(int d=0;d<32;d++)
                    dot+=(src[i*256+d]-a.zero)*src[j*256+32+d];
                score[j]=float(dot)*f.score;
                if(!j || score[j]>peak) peak=score[j];
            }
            int mass=0, sum[64]={};
            for(int j=0;j<100;j++) {
                int w=q15Weight(score[j]-peak);
                mass+=w;
                for(int c=0;c<64;c++) sum[c]+=w*src[j*256+64+c];
            }
            float inv=inverseMass(float(mass));
            for(int c=0;c<64;c++) {
                int twice=int((float(sum[c])*inv-a.zero)*f.twiceRatio);
                int v=(twice+(twice<0?-1:1))/2+b.zero;
                out[i*128+h*64+c]=(int8_t)(v>127?127:v< -128?-128:v);
            }
        }
        return ZtaStatusOk;
    }

    bool save(const std::filesystem::path &dir,TENSOR &image) const {
        if(Size()!=320 || model->config.outputs!=6) return false;
        std::ofstream rgb(dir/"input.rgb",std::ios::binary);
        std::ofstream heads(dir/"heads.bin",std::ios::binary);
        rgb.write((const char *)image.GetBuf(),3*Size()*Size());
        for(unsigned i=0;i<model->config.outputs;i++) {
            unsigned id=model->config.heads[i];
            heads.write((const char *)model->ptr(id),model->t[id].bytes());
        }
        rgb.close();
        heads.close();
        return bool(rgb) && bool(heads);
    }
};

// This host reference uses the same resolution and model checks as the board.
// Compare output boxes and scores here. Measure accelerator cycles separately.
int main(int argc,char **argv) {
    const bool replay=argc==5 && !strcmp(argv[3],"--replay");
    if(argc!=3 && !replay) {
        fprintf(stderr,"Usage: yolo_check YOLOV10.ZUF frame.bmp [--replay DIR]\n");
        return 2;
    }
    const auto file=std::filesystem::absolute(argv[1]);
    const auto frame=std::filesystem::absolute(argv[2]).u8string();
    std::filesystem::path dir;
    if(replay) dir=std::filesystem::absolute(argv[4]);
    if(HalInit()!=ZtaStatusOk) return 1;
    SimPcSetModelDirectory(file.parent_path().u8string().c_str());
    TENSOR image, input;
    GraphNodeResize resize;
    YoloProbe detector;
    detector.replay=replay;
    if(replay && !detector.record(dir/"tensors.bin")) return 1;
    Graph graph;
    if(image.CreateWithBitmap(frame.c_str())!=ZtaStatusOk) return 1;
    if(detector.Create(&input,file.stem().u8string().c_str())!=ZtaStatusOk) return 1;
    if(image.GetDimension(1)==detector.Size() && image.GetDimension(2)==detector.Size()) {
        if(input.Clone(&image)!=ZtaStatusOk || input.Alias(&image)!=ZtaStatusOk) return 1;
    } else {
        if(resize.Create(&image,&input,detector.Size(),detector.Size())!=ZtaStatusOk) return 1;
        graph.Add(&resize);
    }
    graph.Add(&detector);
    if(graph.Verify()!=ZtaStatusOk || graph.Prepare()!=ZtaStatusOk ||
       graph.RunUntilCompletion()!=ZtaStatusOk) return 1;
    if(replay && !detector.save(dir,input)) return 1;
    printf("YOLOv10n %d  %d detections\n",detector.Size(),detector.Count());
    for(int i=0;i<detector.Count();i++) {
        const auto &r=detector.Result(i);
        printf("%d %s %.4f %.4f %.4f %.4f %.4f\n",r.id,detector.Label(r.id),
               r.score,r.x1,r.y1,r.x2,r.y2);
    }
    return 0;
}
