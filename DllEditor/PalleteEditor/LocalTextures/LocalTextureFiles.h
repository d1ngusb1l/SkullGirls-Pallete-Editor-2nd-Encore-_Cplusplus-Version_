#pragma once
// Local custom textures: file rules, decoding and the local settings codec. No Direct3D here;
// everything in this header runs on a worker thread (decoding) or the UI (settings).
//
// Custom textures are a local-only option. They are read from one fixed folder beside the game
// executable and chosen by name; a path is never accepted, stored or shared. Saved .pal files are
// never changed: the palette keeps its built-in texture, which is what anyone else sees.
#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>
#include "Include/json.hpp"
#pragma comment(lib,"windowscodecs.lib")
#pragma comment(lib,"ole32.lib")

namespace LocalTextureFiles {
inline constexpr char FolderName[]="custom-textures";
inline constexpr size_t MaxNameLength=32;
inline constexpr std::uintmax_t MaxFileBytes=16u*1024*1024;
inline constexpr unsigned MinSide=4,MaxSide=2048;
inline constexpr size_t MaxBindings=512;

// Letters, digits, '_' and '-', 1-32 characters. Names never contain a path separator, a drive,
// a dot or a device prefix, so a name can only refer to a file directly inside the folder.
inline bool ValidName(const std::string& name) {
    if(name.empty() || name.size()>MaxNameLength)return false;
    std::string device=name;
    for(auto& c:device)if(c>='a' && c<='z')c=char(c-'a'+'A');
    if(device=="CON" || device=="PRN" || device=="AUX" || device=="NUL")return false;
    if(device.size()==4 && (device.starts_with("COM") || device.starts_with("LPT")) &&
        device.back()>='0' && device.back()<='9')return false;
    return std::all_of(name.begin(),name.end(),[](char c) {
        return (c>='A' && c<='Z') || (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_' || c=='-';
    });
}
inline bool PowerOfTwo(unsigned value){return value && !(value&(value-1));}
inline void CheckSize(unsigned width,unsigned height) {
    if(width<MinSide || height<MinSide || width>MaxSide || height>MaxSide || !PowerOfTwo(width) || !PowerOfTwo(height))
        throw std::runtime_error("Width and height must each be a power of two from 4 to 2048 (for example 512 x 512 or 1024 x 512).");
}

enum class Format {BGRA8,DXT5};
struct Image {
    Format format=Format::BGRA8;
    unsigned width=0,height=0;
    std::vector<unsigned char> pixels;   // BGRA8: width*4 bytes per row. DXT5: 16 bytes per 4x4 block.
    size_t RowBytes() const {return format==Format::DXT5?size_t((width+3)/4)*16:size_t(width)*4;}
    size_t Rows() const {return format==Format::DXT5?size_t((height+3)/4):size_t(height);}
};

inline uint32_t Word(const std::vector<unsigned char>& bytes,size_t offset) {
    uint32_t value=0;std::memcpy(&value,bytes.data()+offset,4);return value;
}

// DDS: a 2D DXT5 (BC3) texture without the DX10 header. Only the top mip level is used.
inline Image ParseDds(const std::vector<unsigned char>& bytes) {
    if(bytes.size()<128 || Word(bytes,0)!=0x20534444 || Word(bytes,4)!=124 || Word(bytes,76)!=32)
        throw std::runtime_error("Not a DDS file.");
    const uint32_t fourCC=Word(bytes,84);
    if(!(Word(bytes,80)&0x4) || fourCC!=0x35545844u)   // DDPF_FOURCC, 'DXT5'
        throw std::runtime_error(fourCC==0x30315844u?"DDS files with a DX10 header are not supported. Save as DXT5 (BC3) in the legacy format.":
            "Only DXT5 (BC3) DDS files are supported. Save as DXT5, or use PNG.");
    if(Word(bytes,112)!=0)throw std::runtime_error("Cube maps and volume textures are not supported.");
    Image image;image.format=Format::DXT5;image.height=Word(bytes,12);image.width=Word(bytes,16);
    CheckSize(image.width,image.height);
    const size_t length=image.RowBytes()*image.Rows();
    if(bytes.size()-128<length)throw std::runtime_error("The DDS file is shorter than its pixel data.");
    image.pixels.assign(bytes.begin()+128,bytes.begin()+128+length);
    return image;
}

inline void Require(HRESULT result,const char* message){if(FAILED(result))throw std::runtime_error(message);}
struct Apartment {
    HRESULT result=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    Apartment(){if(FAILED(result) && result!=RPC_E_CHANGED_MODE)throw std::runtime_error("Could not start the Windows image decoder.");}
    ~Apartment(){if(SUCCEEDED(result))CoUninitialize();}
};

// PNG through the Windows Imaging Component's PNG decoder only (no other codecs are reachable).
// Size is checked before any pixels are decoded.
inline Image ParsePng(const std::vector<unsigned char>& bytes) {
    static const unsigned char signature[8]={137,'P','N','G',13,10,26,10};
    if(bytes.size()<8 || std::memcmp(bytes.data(),signature,8)!=0)throw std::runtime_error("Not a PNG file.");
    Apartment apartment;
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    Require(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(factory.GetAddressOf())),"Could not create the PNG decoder.");
    ComPtr<IWICStream> stream;
    Require(factory->CreateStream(stream.GetAddressOf()),"Could not create the PNG stream.");
    Require(stream->InitializeFromMemory(const_cast<BYTE*>(bytes.data()),DWORD(bytes.size())),"Could not read the PNG data.");
    ComPtr<IWICBitmapDecoder> decoder;
    Require(factory->CreateDecoder(GUID_ContainerFormatPng,nullptr,decoder.GetAddressOf()),"PNG decoding is unavailable.");
    Require(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnDemand),"The PNG file is damaged.");
    ComPtr<IWICBitmapFrameDecode> frame;
    Require(decoder->GetFrame(0,frame.GetAddressOf()),"The PNG file has no image.");
    Image image;image.format=Format::BGRA8;
    Require(frame->GetSize(&image.width,&image.height),"Could not read the PNG size.");
    CheckSize(image.width,image.height);
    ComPtr<IWICFormatConverter> converter;
    Require(factory->CreateFormatConverter(converter.GetAddressOf()),"Could not create the PNG converter.");
    Require(converter->Initialize(frame.Get(),GUID_WICPixelFormat32bppBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom),
        "Could not convert the PNG to 32-bit color.");
    image.pixels.resize(image.RowBytes()*image.Rows());
    Require(converter->CopyPixels(nullptr,UINT(image.RowBytes()),UINT(image.pixels.size()),image.pixels.data()),"The PNG file is damaged.");
    return image;
}

inline std::string Utf8(const std::filesystem::path& path) {
    const auto text=path.u8string();
    return std::string(text.begin(),text.end());
}
inline std::string Lower(std::string text) {
    for(auto& c:text)if(c>='A' && c<='Z')c=char(c-'A'+'a');
    return text;
}
// A plain file directly in the folder: symbolic links and other reparse points are refused so a
// name cannot lead outside the folder.
inline bool PlainFile(const std::filesystem::path& path,std::uintmax_t& size) {
    std::error_code error;
    const auto status=std::filesystem::symlink_status(path,error);
    if(error || status.type()!=std::filesystem::file_type::regular)return false;
    const DWORD attributes=GetFileAttributesW(path.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES || (attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    size=std::filesystem::file_size(path,error);
    return !error;
}

struct Scan {
    std::vector<std::string> names;                         // sorted, usable
    std::vector<std::pair<std::string,std::string>> skipped;   // file name, reason
};
// Lists the folder (not its subfolders). Creates the folder when it is missing.
inline void CheckFolder(const std::filesystem::path& folder) {
    const DWORD flags=GetFileAttributesW(folder.c_str());
    if(flags==INVALID_FILE_ATTRIBUTES || !(flags&FILE_ATTRIBUTE_DIRECTORY) || (flags&FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Expected a regular custom-textures folder beside the game.");
}
inline Scan ScanFolder(const std::filesystem::path& folder) {
    std::error_code error;
    std::filesystem::create_directories(folder,error);
    CheckFolder(folder);
    Scan result;
    std::map<std::string,std::vector<std::string>> byName;   // lower-case name -> file names
    std::map<std::string,std::string> spelling;
    for(std::filesystem::directory_iterator it(folder,error),end;!error && it!=end;it.increment(error)) {
        const auto path=it->path();
        const auto fileName=Utf8(path.filename());
        const auto extension=Lower(Utf8(path.extension()));
        if(extension!=".png" && extension!=".dds") {
            std::error_code typeError;
            if(it->is_regular_file(typeError))result.skipped.push_back({fileName,"Not a .png or .dds file."});
            continue;
        }
        const auto name=Utf8(path.stem());
        std::uintmax_t size=0;
        if(!ValidName(name)){result.skipped.push_back({fileName,"Use only letters, digits, - and _ in the name (at most 32)."});continue;}
        if(!PlainFile(path,size)){result.skipped.push_back({fileName,"Not a plain file (links are not followed)."});continue;}
        if(size>MaxFileBytes){result.skipped.push_back({fileName,"Larger than 16 MB."});continue;}
        byName[Lower(name)].push_back(fileName);spelling[Lower(name)]=name;
    }
    if(error)throw std::runtime_error("Could not read the "+std::string(FolderName)+" folder.");
    for(const auto& [key,files]:byName) {
        if(files.size()==1){result.names.push_back(spelling[key]);continue;}
        for(const auto& file:files)result.skipped.push_back({file,"Another file has the same name. Keep one."});
    }
    std::sort(result.names.begin(),result.names.end());
    return result;
}

// Finds and decodes one texture by name. The name is checked again here, so only files directly
// inside the folder can be opened, whatever the caller passes.
inline Image Load(const std::filesystem::path& folder,const std::string& name) {
    if(!ValidName(name))throw std::runtime_error("Invalid custom texture name.");
    CheckFolder(folder);
    std::vector<std::filesystem::path> found;
    std::error_code error;
    for(std::filesystem::directory_iterator it(folder,error),end;!error && it!=end;it.increment(error)) {
        const auto extension=Lower(Utf8(it->path().extension()));
        if((extension==".png" || extension==".dds") && Lower(Utf8(it->path().stem()))==Lower(name))found.push_back(it->path());
    }
    if(found.empty())throw std::runtime_error("The file is no longer in the "+std::string(FolderName)+" folder.");
    if(found.size()>1)throw std::runtime_error("More than one file has this name. Keep one.");
    std::uintmax_t size=0;
    if(!PlainFile(found[0],size))throw std::runtime_error("Not a plain file (links are not followed).");
    if(size>MaxFileBytes)throw std::runtime_error("Larger than 16 MB.");
    std::ifstream input(found[0],std::ios::binary);
    std::vector<unsigned char> bytes(static_cast<size_t>(size));
    if(!input || (size && !input.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(size))))
        throw std::runtime_error("Could not read the file.");
    return Lower(Utf8(found[0].extension()))==".dds"?ParseDds(bytes):ParsePng(bytes);
}

// Local settings (editor config file only; never written into a palette).
enum class Target {Lines,Trail,Primary,Secondary};
inline const char* TargetName(Target target){return target==Target::Lines?"lines":target==Target::Trail?"trail":target==Target::Primary?"primary":"secondary";}
struct Key {
    std::string character;int palette=0;Target target=Target::Lines;
    bool operator<(const Key& other) const {return std::tie(character,palette,target)<std::tie(other.character,other.palette,other.target);}
    bool operator==(const Key&) const=default;
};
struct Settings {
    bool enabled=false;
    std::map<Key,std::string> bindings;   // character, palette number (0-based), target -> texture name
};
inline bool ValidCharacter(const std::string& name) {
    return !name.empty() && name.size()<16 && std::all_of(name.begin(),name.end(),[](char c){return c>' ' && c<0x7f;});
}
// Invalid entries are dropped rather than failing the whole file.
inline Settings FromJson(const nlohmann::json& value) {
    Settings settings;
    if(!value.is_object())return settings;
    if(value.contains("enabled") && value["enabled"].is_boolean())settings.enabled=value["enabled"].get<bool>();
    if(!settings.enabled || !value.contains("bindings") || !value["bindings"].is_array())return settings;
    for(const auto& entry:value["bindings"]) {
        if(settings.bindings.size()>=MaxBindings)break;
        if(!entry.is_object())continue;
        auto field=[&](const char* name){return entry.contains(name)?entry[name]:nlohmann::json();};
        const auto character=field("character"),palette=field("palette"),target=field("target"),texture=field("texture");
        if(!character.is_string() || !palette.is_number_integer() || !target.is_string() || !texture.is_string())continue;
        if(palette<0 || palette>255)continue;
        Key key{character.get<std::string>(),palette.get<int>(),Target::Lines};
        const auto targetName=target.get<std::string>();
        if(targetName=="primary")key.target=Target::Primary;
        else if(targetName=="secondary")key.target=Target::Secondary;
        else if(targetName=="trail")key.target=Target::Trail; else if(targetName!="lines")continue;
        const auto name=texture.get<std::string>();
        if(!ValidCharacter(key.character) || key.palette<0 || key.palette>255 || !ValidName(name))continue;
        settings.bindings.insert_or_assign(key,name);
    }
    return settings;
}
inline nlohmann::json ToJson(const Settings& settings) {
    auto bindings=nlohmann::json::array();
    for(const auto& [key,name]:settings.bindings)
        bindings.push_back({{"character",key.character},{"palette",key.palette},{"target",TargetName(key.target)},{"texture",name}});
    return {{"enabled",settings.enabled},{"bindings",bindings}};
}
}
