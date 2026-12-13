#pragma once
#include "LocalTextureFiles.h"
#include "../../../PalleteEditor/Data/AtomicFile.h"
#include "../../../PalleteEditor/Data/PaletteDocument.h"
#include <bcrypt.h>
#include <set>
#pragma comment(lib,"bcrypt.lib")

// Only called by file workers. The palette bytes are always the authority for the character
// and fingerprint. Never construct a path from anything inside the companion.
namespace TextureCompanion {
using namespace LocalTextureFiles;
using Path=std::filesystem::path;
using Bytes=std::vector<unsigned char>;
using Choices=std::map<Target,std::string>;
using Json=nlohmann::json;
inline constexpr size_t Limit=4096;
inline constexpr Target Targets[]={Target::Primary,Target::Secondary,Target::Lines,Target::Trail};
inline Path Beside(Path p){p+=L".textures.json";return p;}

inline std::string Hash(const Bytes& bytes) {
    BCRYPT_ALG_HANDLE alg=nullptr;
    if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)
        throw std::runtime_error("Cannot open SHA-256 provider.");
    unsigned char digest[32]{};
    const auto status=BCryptHash(alg,nullptr,0,const_cast<PUCHAR>(bytes.data()),ULONG(bytes.size()),digest,sizeof digest);
    BCryptCloseAlgorithmProvider(alg,0);
    if(status<0)throw std::runtime_error("Cannot fingerprint palette.");
    std::string result;
    constexpr char hex[]="0123456789abcdef";
    for(auto b:digest){result+=hex[b>>4];result+=hex[b&15];}
    return result;
}

inline Json Encode(const std::string& character,const Bytes& bytes,const Choices& choices) {
    Json j={{"version",1},{"character",character},{"sha256",Hash(bytes)}};
    for(const auto& [target,name]:choices) {
        if(!ValidName(name))throw std::runtime_error("Invalid texture name.");
        j[TargetName(target)]=name;
    }
    return j;
}

inline Choices Decode(const std::string& text,const std::string& character,const Bytes& bytes,bool requireHash=false) {
    if(text.empty() || text.size()>Limit)throw std::runtime_error("Invalid companion size.");
    std::set<std::string> keys;
    auto j=Json::parse(text,[&](int depth,Json::parse_event_t event,Json& value) {
        if(depth>1 || event==Json::parse_event_t::array_start ||
           (event==Json::parse_event_t::key && !keys.insert(value.get<std::string>()).second))
            throw std::runtime_error("Nested or duplicate companion field.");
        return true;
    });
    if(!j.is_object() || !j.at("version").is_number_integer() || j.at("version")!=1 ||
       j.at("character")!=character || !ValidCharacter(character))
        throw std::runtime_error("Wrong character or companion version.");
    if(j.contains("sha256") || requireHash)
        if(j.at("sha256")!=Hash(bytes))throw std::runtime_error("Palette fingerprint mismatch.");
    Choices choices;
    for(auto target:Targets) {
        auto key=TargetName(target);
        if(!j.contains(key))continue;
        auto name=j.at(key).get<std::string>();
        if(!ValidName(name))throw std::runtime_error("Invalid companion texture name.");
        choices.emplace(target,name);
    }
    if(choices.empty() || j.size()!=2+j.count("sha256")+choices.size())
        throw std::runtime_error("Unexpected companion fields.");
    return choices;
}

inline bool Exists(const Path& file) {
    DWORD flags=GetFileAttributesW(file.c_str());
    if(flags==INVALID_FILE_ATTRIBUTES) {
        if(GetLastError()==ERROR_FILE_NOT_FOUND)return false;
        throw std::runtime_error("Cannot inspect companion.");
    }
    if(flags&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Companion must be a regular file.");
    return true;
}
inline std::string ReadText(const Path& file) {
    HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot open companion.");
    BY_HANDLE_FILE_INFORMATION info{};
    char buffer[Limit+1];DWORD count=0;
    bool ok=GetFileInformationByHandle(h,&info) && info.nNumberOfLinks==1 &&
        !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
        !info.nFileSizeHigh && info.nFileSizeLow<=Limit &&
        ::ReadFile(h,buffer,sizeof buffer,&count,nullptr) && count==info.nFileSizeLow;
    CloseHandle(h);
    if(!ok)throw std::runtime_error("Unsafe or oversized companion.");
    return {buffer,count};
}
inline Bytes ReadBytes(const Path& path) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    const auto n=in.tellg();
    if(n<=0 || n>4194304)throw std::runtime_error("Cannot read palette or invalid size.");
    Bytes bytes(static_cast<size_t>(n));
    in.seekg(0);
    if(!in.read(reinterpret_cast<char*>(bytes.data()),n))throw std::runtime_error("Incomplete palette.");
    return bytes;
}
struct Loaded {
    PaletteData::Document document;
    Choices choices;
    std::string warning;
};
inline Loaded Load(const Path& path,bool enabled) {
    Loaded result;
    if(Lower(Utf8(path.extension()))!=".pal") {
        result.document=PaletteData::ReadFile(path);
        return result;
    }
    auto bytes=ReadBytes(path);
    result.document=PaletteData::DecodePal(bytes);
    if(enabled && !result.document.legacy)try {
        auto file=Beside(path);
        if(Exists(file))result.choices=Decode(ReadText(file),result.document.character,bytes);
    }catch(const std::exception&) {
        result.warning=" Ignored invalid or mismatched texture companion.";
    }
    return result;
}

// Called only on the file worker. A colors-only save must not silently
// overwrite advanced settings, including legacy files with an animation.
inline void CheckColorsOnlyTarget(const Path& target) {
    if(Exists(Beside(target)))
        throw std::runtime_error("A texture companion exists. Save colors to a new filename.");
    if(!Exists(target))return;
    auto existing=PaletteData::ReadFile(target);
    if(!existing.legacy || existing.legacyHueSpeed)
        throw std::runtime_error("This file has effects. Save colors to a new filename.");
}

// Only replace/remove an existing companion that matches the previous palette. Commit
// the palette first so an interrupted pair update fails closed via the fingerprint.
inline void Save(const Path& path,const PaletteData::Document& d,bool legacy,bool enabled,const Choices& choices) {
    auto bytes=PaletteData::EncodePal(d,legacy);
    if(!enabled || legacy || Lower(Utf8(path.extension()))!=".pal") {
        PaletteData::AtomicWrite(path,bytes);
        return;
    }
    const auto file=Beside(path);
    bool exists=Exists(file);
    if(exists) {
        try {
            auto previous=ReadBytes(path);
            Decode(ReadText(file),PaletteData::DecodePal(previous).character,previous,true);
        } catch(const std::exception&) {
            throw std::runtime_error("Existing companion does not match. Use Save As or move the companion aside.");
        }
    }
    const auto text=choices.empty()?std::string():Encode(d.character,bytes,choices).dump(2);
    PaletteData::AtomicWrite(path,bytes);
    try {
        if(!text.empty())PaletteData::AtomicWriteText(file,text);
        else if(exists && !DeleteFileW(file.c_str()))throw std::runtime_error("Cannot remove companion.");
    }catch(...) {throw std::runtime_error("Palette saved but companion update failed. Check file permissions.");}
}
}
