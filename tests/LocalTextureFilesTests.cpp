// Offline checks for local custom textures: names, DDS/PNG decoding limits, folder listing and the
// local settings codec. Run with an empty scratch directory: LocalTextureFilesTests.exe <directory>
#include <Windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include "LocalTextures/LocalTextureFiles.h"
#include "UI/SpritePng.h"

namespace fs=std::filesystem;
using namespace LocalTextureFiles;

void Check(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
template<class F> bool Rejects(F f){try{f();}catch(const std::exception&){return true;}return false;}

std::vector<unsigned char> Dds(unsigned width,unsigned height,uint32_t fourCC=0x35545844u,size_t pixelBytes=SIZE_MAX,uint32_t caps2=0) {
    std::vector<unsigned char> bytes(128,0);
    auto put=[&](size_t offset,uint32_t value){std::memcpy(bytes.data()+offset,&value,4);};
    put(0,0x20534444);put(4,124);put(12,height);put(16,width);put(76,32);put(80,0x4);put(84,fourCC);put(112,caps2);
    if(pixelBytes==SIZE_MAX)pixelBytes=size_t((width+3)/4)*((height+3)/4)*16;
    for(size_t i=0;i<pixelBytes;i++)bytes.push_back(static_cast<unsigned char>(i));
    return bytes;
}
void Write(const fs::path& path,const std::vector<unsigned char>& bytes) {
    std::ofstream output(path,std::ios::binary);output.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
}

int main(int argc,char** argv) {try {
    Check(argc==2,"Supply an empty scratch directory");
    const auto root=fs::absolute(argv[1])/"local-textures";
    Check(fs::create_directories(root),"Scratch folder already exists");

    // Names: no paths, dots, drives, devices or overlong names.
    Check(ValidName("Galaxy_01") && ValidName("a") && ValidName("my-texture") && ValidName(std::string(32,'x')),"Valid name rejected");
    for(const char* bad:{"","../x","..","a.b","C:x","a/b","a\\b","\\\\server\\share","con ","x y","CoN","COM1","nul","lpt9"})
        Check(!ValidName(bad),"Unsafe name accepted");
    Check(!ValidName(std::string(33,'x')),"Overlong name accepted");

    // DDS: DXT5 only, power-of-two sides 4-2048, enough pixel data, no DX10/cube/volume.
    auto dds=ParseDds(Dds(64,32));
    Check(dds.format==Format::DXT5 && dds.width==64 && dds.height==32 && dds.pixels.size()==16*8*16 && dds.pixels[1]==1,"DXT5 parse");
    Check(ParseDds(Dds(16,16,0x35545844u,16*16+500)).pixels.size()==16*16,"Mip levels or trailing data not ignored");
    Check(Rejects([]{ParseDds(Dds(64,64,0x31545844u));}),"DXT1 accepted");
    Check(Rejects([]{ParseDds(Dds(64,64,0x30315844u));}),"DX10 header accepted");
    Check(Rejects([]{ParseDds(Dds(64,64,0x35545844u,SIZE_MAX,0x200));}),"Cube map accepted");
    Check(Rejects([]{ParseDds(Dds(48,64));}),"Non-power-of-two width accepted");
    Check(Rejects([]{ParseDds(Dds(4096,4096,0x35545844u,0));}),"Oversized DDS accepted");
    Check(Rejects([]{ParseDds(Dds(2,4,0x35545844u,0));}),"Tiny DDS accepted");
    Check(Rejects([]{ParseDds(Dds(64,64,0x35545844u,100));}),"Truncated DDS accepted");
    Check(Rejects([]{auto bytes=Dds(64,64);bytes[0]='X';ParseDds(bytes);}),"Bad magic accepted");
    Check(Rejects([]{ParseDds(std::vector<unsigned char>(64,0));}),"Short header accepted");

    // PNG: decoded to straight-alpha BGRA, size checked, damaged data rejected.
    std::vector<uint32_t> pixels(8*4);
    for(size_t i=0;i<pixels.size();i++)pixels[i]=0x80000000u|uint32_t(i*0x010203);
    const auto png=SpritePng::Encode(8,4,pixels);
    auto image=ParsePng(png);
    Check(image.format==Format::BGRA8 && image.width==8 && image.height==4 && image.pixels.size()==8*4*4,"PNG decode size");
    Check(std::memcmp(image.pixels.data(),pixels.data(),image.pixels.size())==0,"PNG pixels or alpha changed");
    Check(Rejects([&]{ParsePng(SpritePng::Encode(6,4,std::vector<uint32_t>(24)));}),"Non-power-of-two PNG accepted");
    Check(Rejects([&]{auto damaged=png;damaged.resize(damaged.size()/2);ParsePng(damaged);}),"Truncated PNG accepted");
    Check(Rejects([&]{ParsePng(Dds(64,64));}),"DDS bytes accepted as PNG");

    // Folder listing and loading by name.
    Write(root/"Galaxy.png",png);
    Write(root/"Stars.DDS",Dds(32,32));
    Write(root/"twin.png",png);Write(root/"twin.dds",Dds(32,32));
    Write(root/"bad name.png",png);
    Write(root/"notes.txt",{1,2,3});
    Write(root/"huge.dds",std::vector<unsigned char>(size_t(MaxFileBytes)+1,0));
    fs::create_directories(root/"nested");Write(root/"nested"/"Hidden.png",png);
    const auto scan=ScanFolder(root);
    Check((scan.names==std::vector<std::string>{"Galaxy","Stars"}),"Folder listing names");
    auto skipped=[&](const std::string& file){for(auto& [name,reason]:scan.skipped)if(name==file)return true;return false;};
    Check(skipped("twin.png") && skipped("twin.dds") && skipped("bad name.png") && skipped("notes.txt") && skipped("huge.dds"),"Skipped files not reported");
    Check(!skipped("Hidden.png"),"Subfolder was listed");
    Check(Load(root,"galaxy").width==8 && Load(root,"Stars").format==Format::DXT5,"Load by name");
    Check(Rejects([&]{Load(root,"twin");}),"Ambiguous name loaded");
    Check(Rejects([&]{Load(root,"Missing");}),"Missing texture loaded");
    Check(Rejects([&]{Load(root,"../local-textures/Galaxy");}),"Path accepted as a name");
    Check(Rejects([&]{Load(root,"Hidden");}),"Subfolder file loaded");
    Check(Rejects([&]{Load(root,"huge");}),"Oversized file loaded");
    const auto created=root/"created";
    Check(ScanFolder(created).names.empty() && fs::is_directory(created),"Missing folder not created");

    // Local settings: round trip, invalid entries dropped, nothing but names stored.
    Settings settings;settings.enabled=true;
    settings.bindings[{"Beowulf",3,Target::Lines}]="Galaxy";
    settings.bindings[{"Beowulf",3,Target::Trail}]="Stars";
    settings.bindings[{"Beowulf",3,Target::Primary}]="Sky";
    settings.bindings[{"Beowulf",3,Target::Secondary}]="Cloud";
    const auto json=ToJson(settings);
    const auto back=FromJson(json);
    Check(back.enabled && back.bindings==settings.bindings,"Settings round trip");
    auto edited=json;
    edited["enabled"]=false;
    Check(FromJson(edited).bindings.empty(),"Disabled settings retained bindings");
    edited=json;
    edited["bindings"].push_back({{"character","Filia"},{"palette",1},{"target","lines"},{"texture","D:\\textures\\a.png"}});
    edited["bindings"].push_back({{"character","Filia"},{"palette",300},{"target","lines"},{"texture","a"}});
    edited["bindings"].push_back({{"character","Filia"},{"palette",1},{"target","overlay"},{"texture","a"}});
    edited["bindings"].push_back({{"character",""},{"palette",1},{"target","trail"},{"texture","a"}});
    edited["bindings"].push_back("junk");
    edited["bindings"].push_back({{"character","Filia"},{"palette","1"},{"target","trail"},{"texture","a"}});
    Check(FromJson(edited).bindings==settings.bindings,"Invalid settings entries kept");
    Check(!FromJson(nlohmann::json::array()).enabled && FromJson({{"enabled","yes"}}).bindings.empty(),"Malformed settings accepted");

    fs::remove_all(root);
    std::cout<<"Local texture file tests passed.\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<"\n";return 1;}}
