// SPDX-License-Identifier: Apache-2.0
// Desktop replacement for the board TFTP reader. The application always
// requests ID.ZUF. Only this driver knows about a separate PC layout.
#include "sim_pc.h"
#include "base/net.h"
#include <SDL.h>
#include <cstdio>
#include <filesystem>
#include <string>

namespace fs = std::filesystem;
static fs::path modelDirectory;

void SimPcSetModelDirectory(const char *root) {
    modelDirectory = fs::u8path(root);
}

static fs::path resolveModel(const std::string &name) {
    fs::path root = modelDirectory;
    if (root.empty()) {
        const char *dir = SDL_getenv("ZTA_MODELS");
        if (dir && *dir) root = fs::u8path(dir);
#ifdef ZTA_MODEL_DIR
        else root = fs::u8path(ZTA_MODEL_DIR);
#else
        else root = ".";
#endif
    }
    // Discover mixed-case folders on case-sensitive hosts. No model names
    // are compiled into the simulator. A flat ZTA_MODELS folder also works.
    const auto id = fs::path(name).stem().string();
    fs::path generated;
    std::error_code ec;
    for (fs::directory_iterator it(root,ec), end; !ec && it!=end; it.increment(ec)) {
        if (SDL_strcasecmp(it->path().filename().u8string().c_str(),id.c_str())==0 &&
            it->is_directory(ec)) {
            if (!generated.empty()) {
                fprintf(stderr,"Multiple model folders match %s\n",id.c_str());
                return {};
            }
            generated = it->path()/"generated";
        }
    }
    // Search only the selected model directory. A stale copy next to the
    // demo assets must not hide a missing export. Prefer a PC layout when
    // present and let the normal ZUF checks diagnose an incompatible file.
    for (const auto &file : {id+"_PC.ZUF",name}) {
        if (fs::exists(root/file,ec) || ec) return root/file;
        if (!generated.empty() && (fs::exists(generated/file,ec) || ec)) return generated/file;
    }
    return (generated.empty() ? root : generated)/name;
}

size_t NetTftpDownload(uint32_t, char *name, uint8_t *buf, size_t size, bool progress) {
    const auto path = resolveModel(name).u8string();
    if (path.empty()) return 0;
    SDL_RWops *file = SDL_RWFromFile(path.c_str(),"rb");
    if (!file) {
        fprintf(stderr,"Cannot open %s.\n",path.c_str());
        return 0;
    }
    if (progress) printf("Reading %s\n",path.c_str());
    size_t count = SDL_RWread(file,buf,1,size);
    SDL_RWclose(file);
    return count;
}
