// Offline checks for local custom textures: names, DDS/PNG decoding limits, folder listing and the
// local settings codec. Run with an empty scratch directory: LocalTextureFilesTests.exe <directory>
#include <Windows.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include "LocalTextures/LocalTextureFiles.h"
#include "UI/SpritePng.h"
#include "LocalTextures/TextureCompanion.h"
#include "PaletteMode.h"
#include "PaletteJobs.h"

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

void TestResourcePolling() {
    PaletteJobs::Resource<DWORD> job;
    const auto caller=GetCurrentThreadId();
    std::promise<void> release;
    auto gate=release.get_future().share();
    auto load=[gate]{gate.wait();return GetCurrentThreadId();};
    Check(!job.Poll(load) && !job.Poll(load),"Pending resource blocked or completed early");
    release.set_value();
    Check(job.pending.wait_for(std::chrono::seconds(5))==std::future_status::ready,"Resource worker timeout");
    const auto* result=job.Poll(load);
    Check(result && *result!=caller && job.Poll(load)==result && !job.pending.valid(),"Resource was not cached off-thread");

    PaletteJobs::Resource<int> missing;
    auto fail=[]()->int {throw std::runtime_error("missing");};
    Check(!missing.Poll(fail),"Cold error poll");
    Check(missing.pending.wait_for(std::chrono::seconds(5))==std::future_status::ready,"Failure worker timeout");
    Check(Rejects([&]{missing.Poll(fail);}) && Rejects([&]{missing.Poll(fail);}) &&
          !missing.pending.valid(),"Missing resource retried on draw");
}
int main(int argc,char** argv) {try {
    TestResourcePolling();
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

    // Runtime slot assignments never enter the global configuration.
    Check(!FromJson(nlohmann::json::object()).enabled,"Default on");
    Check(FromJson({{"enabled",true},{"bindings",{"old"}}}).bindings.empty(),"Stale slots restored");
    {
        namespace C=TextureCompanion;
        PaletteData::Document d;
        d.character="Peacock";d.colors={0,0xff343434,0xffababab};d.groupSizes={1,1,1};
        d.overlay=PaletteData::Overlay{"Space",{1},1,0};
        d.secondOverlay=PaletteData::Overlay{"Fire",{2},1,0};
        d.lineEffects=PaletteData::LineEffects{"Water",85};
        d.superShadow=PaletteData::SuperShadow{"Space"};
        const auto bytes=PaletteData::EncodePal(d);
        const auto path=root/"one.pal",side=C::Beside(path),copy=root/"two.pal";
        const C::Choices choices={{Target::Primary,"Galaxy"},{Target::Secondary,"Stars"},
            {Target::Lines,"Pink"},{Target::Trail,"Blue"}};
        Check(C::Hash({'a','b','c'})=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","SHA-256");
        C::CheckColorsOnlyTarget(path);
        C::Save(path,d,false,true,choices);
        Check(Rejects([&]{C::CheckColorsOnlyTarget(path);}),"Legacy mode would overwrite a texture pair");
        auto source=C::Load(path,false).document;
        source.legacyHueSpeed=3;source.legacyHueInterval=8;
        source.transformations.emplace_back();
        const auto plain=PaletteMode::ColorsOnly(source);
        Check(plain.legacy && plain.colors==source.colors && plain.character==source.character &&
            plain.lineColor==source.lineColor && plain.shadow1==source.shadow1 && plain.shadow2==source.shadow2,
            "Colors-only mode changed a base color");
        Check(!plain.overlay && !plain.secondOverlay && !plain.lineEffects && !plain.superShadow &&
            !plain.rainbow && !plain.colorLinks && plain.transformations.empty() && !plain.legacyHueSpeed &&
            !plain.legacyHueInterval,"Colors-only mode retained effects");
        Check(!plain.legacyKeepsLineAndShadows,"Colors-only mode dropped a file's line and shadow colors");
        auto trailerless=source;trailerless.legacyKeepsLineAndShadows=true;
        Check(PaletteMode::ColorsOnly(trailerless).legacyKeepsLineAndShadows,"Colors-only mode replaced live line and shadow colors");
        Check(C::ReadBytes(path)==bytes && C::Load(path,true).choices==choices,"Pair round trip");
        Check(C::Load(path,false).choices.empty(),"Disabled load");
        auto original=C::ReadText(side);
        C::Save(path,d,false,false,{});
        Check(C::ReadText(side)==original,"Disabled save changed companion");
        C::Save(copy,d,false,true,choices);
        auto fewer=choices;fewer.erase(Target::Secondary);
        C::Save(copy,d,false,true,fewer);
        Check(C::Load(copy,true).choices==fewer && C::ReadText(side)==original,"Save As / clear one");
        C::Save(copy,d,false,true,{});
        Check(!fs::exists(C::Beside(copy)) && C::Load(copy,true).choices.empty(),"Clear last");
        Check(Rejects([&]{C::CheckColorsOnlyTarget(copy);}),"Unpaired advanced file was not protected");
        C::Save(copy,d,true,true,choices);
        C::CheckColorsOnlyTarget(copy);
        Check(!fs::exists(C::Beside(copy)) && C::Load(copy,true).document.legacy,"Legacy export");
        auto malformed=[&](std::string text){
            PaletteData::AtomicWriteText(side,text);
            const auto result=C::Load(path,true);
            Check(!result.warning.empty() && result.choices.empty() && PaletteData::EncodePal(result.document)==bytes,
                "Invalid companion changed palette");
        };
        for(auto [key,value]:std::map<std::string,std::string>{{"primary","../escape"},{"lines","C:bad"},
            {"character","Filia"},{"sha256","wrong"},{"unknown","field"},{"trail","bad.png"}}) {
            auto j=C::Json::parse(original);j[key]=value;malformed(j.dump());
        }
        malformed("{");malformed(std::string(4097,' '));malformed("{\"version\":1,"+original.substr(1));
        for(auto value:{C::Json(2),C::Json(1.0),C::Json::array(),C::Json::object()}) {
            auto j=C::Json::parse(original);j["version"]=value;malformed(j.dump());
        }
        Check(Rejects([&]{C::Save(path,d,false,true,{});}),"Unrecognized companion removed");
        auto optional=C::Json::parse(original);optional.erase("sha256");
        PaletteData::AtomicWriteText(side,optional.dump());
        Check(C::Load(path,true).choices==choices,"Optional fingerprint");
        PaletteData::AtomicWriteText(side,original);
        d.lineColor=123;PaletteData::AtomicWrite(path,PaletteData::EncodePal(d));
        Check(C::Load(path,true).choices.empty(),"Stale companion");
        fs::remove(side);fs::create_directory(side);
        Check(C::Load(path,true).choices.empty(),"Directory accepted");
    }

    fs::remove_all(root);
    std::cout<<"Local texture file tests passed.\n";
    return 0;
}catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<"\n";return 1;}}
