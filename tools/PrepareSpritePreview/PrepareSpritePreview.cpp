// Command-line front end for the native sprite preview preparation.
// Usage: prepare-sprite-preview GAME_DIRECTORY OUTPUT_DIRECTORY
// Same arguments and output as scripts/prepare-dll-preview.py; used to check
// that both produce a byte-identical sprite-preview.bin.
#include "UI/SpritePreviewPreparation.h"
#include <chrono>
#include <cstdio>

int wmain(int argc,wchar_t** argv) {
    if(argc!=3) {
        std::fputs("Usage: prepare-sprite-preview GAME_DIRECTORY OUTPUT_DIRECTORY\n",stderr);
        return 2;
    }
    const auto started=std::chrono::steady_clock::now();
    try {
        SpritePreviewPreparation::Options options;
        options.progress=[](const std::string& message){std::fprintf(stderr,"%s\n",message.c_str());};
        const auto summary=SpritePreviewPreparation::Prepare(argv[1],argv[2],options);
        const auto seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
        std::printf("%s\n(%.1f s)\n",summary.c_str(),seconds);
        return 0;
    } catch(const std::exception& e) {
        std::fprintf(stderr,"Preview preparation failed: %s\n",e.what());
        return 1;
    }
}
