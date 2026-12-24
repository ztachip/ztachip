// Desktop startup only. The board application owns all graphs, demo switching,
// drawing and chatbot commands. The simulator has no copy of that logic.
#include <cstdio>
#include <filesystem>
#include "hal/hal.h"
#include "apps/gdi/gdi.h"

extern void ztachip_demo();

int main(int argc, char **argv) {
    namespace fs = std::filesystem;
    if (argc > 3) {
        std::fprintf(stderr, "Usage: sim_pc [image.bmp [model_directory]]\n");
        return 1;
    }
    // Resolve user paths before entering the directory used by the board's
    // relative fopen calls (font, SSD model and labels).
    const fs::path assets(SIM_PC_FS_DIR);
    // The two default camera frames belong to the PC project. Supplying
    // one image on the command line keeps the camera fixed on that image.
    const auto cameraDir = assets.parent_path() / "sim_pc";
    const auto first = argc > 1 ? fs::absolute(argv[1]) : cameraDir / "camera.bmp";
    const auto second = cameraDir / "camera2.bmp";
    const auto models = argc > 2 ? fs::absolute(argv[2]) : assets.parent_path() / "apps/llm/models/generated_pc";
    std::error_code error;
    fs::current_path(assets, error);
    if (error) {
        std::fprintf(stderr, "Cannot open board assets in %s\n", SIM_PC_FS_DIR);
        return 1;
    }
    // These assets belong to the vision demo, not to the camera driver.
    for (const char *asset : {"detect.tflite", "labelmap.txt"}) {
        FILE *file = std::fopen(asset, "rb");
        if (!file) {
            std::fprintf(stderr, "Missing board asset: %s\n", asset);
            return 1;
        }
        std::fclose(file);
    }
    const auto firstPath = first.u8string();
    const auto secondPath = second.u8string();
    const auto modelPath = models.u8string();
    const HalVideoConfig video = {firstPath.c_str(), argc > 1 ? nullptr : secondPath.c_str(),
                                  modelPath.c_str()};
    if (HalInit() != ZtaStatusOk || HalVideoInit(&video) != ZtaStatusOk)
        return 1;
    if (!GdiInit()) {
        std::fprintf(stderr, "Cannot load alphabet2.bmp\n");
        return 1;
    }
    ztachip_demo();
    return 0;
}
