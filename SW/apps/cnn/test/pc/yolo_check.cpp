// SPDX-License-Identifier: Apache-2.0
// Run the same resize + detection graph on an RGB24 BMP, without a display.
#include "apps/cnn/yolo.h"
#include "apps/resize/resize.h"
#include "sim_pc/base/sim_pc.h"
#include <cstdio>
#include <filesystem>

// This host reference uses the same resolution and model checks as the board.
// Compare output boxes and scores here. Measure accelerator cycles separately.
int main(int argc,char **argv) {
    if(argc!=3) {
        fprintf(stderr,"Usage: yolo_check YOLOV10.ZUF frame.bmp\n");
        return 2;
    }
    const auto file=std::filesystem::absolute(argv[1]);
    const auto frame=std::filesystem::absolute(argv[2]).u8string();
    if(HalInit()!=ZtaStatusOk) return 1;
    SimPcSetModelDirectory(file.parent_path().u8string().c_str());
    TENSOR image, input;
    GraphNodeResize resize;
    GraphNodeYolo detector;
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
    printf("YOLOv10n %d  %d detections\n",detector.Size(),detector.Count());
    for(int i=0;i<detector.Count();i++) {
        const auto &r=detector.Result(i);
        printf("%d %s %.4f %.4f %.4f %.4f %.4f\n",r.id,detector.Label(r.id),
               r.score,r.x1,r.y1,r.x2,r.y2);
    }
    return 0;
}
