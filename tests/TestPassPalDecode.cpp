// Decodes the test .pal files written by tests/TestPassRecorderTests.ps1 -PalOut DIR with the
// editor's own codec (PaletteData::DecodePal), so a test palette the DLL would reject fails here.
//   TestPassPalDecode DIR
#include "Data/PaletteDocument.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

int main(int argc,char** argv) {
    if(argc!=2){std::cerr<<"usage: TestPassPalDecode DIR\n";return 2;}
    int files=0,failures=0;
    for(const auto& entry:std::filesystem::directory_iterator(argv[1])) {
        if(entry.path().extension()!=".pal")continue;
        ++files;
        std::ifstream in(entry.path(),std::ios::binary);
        std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
        try {
            const auto document=PaletteData::DecodePal(bytes);
            const auto json=PaletteData::Encode(document);
            if(PaletteData::Encode(PaletteData::DecodePal(PaletteData::EncodePal(document)))!=json)throw std::runtime_error("did not round-trip");
            std::cout<<entry.path().filename().string()<<": schema "<<json["version"]<<", "<<document.transformations.size()<<" rule(s)"<<(document.overlay?", overlay":"")<<"\n";
        } catch(const std::exception& error) {
            ++failures;std::cerr<<entry.path().filename().string()<<": "<<error.what()<<"\n";
        }
    }
    if(!files){std::cerr<<"No .pal files in "<<argv[1]<<"\n";return 1;}
    return failures?1:0;
}
