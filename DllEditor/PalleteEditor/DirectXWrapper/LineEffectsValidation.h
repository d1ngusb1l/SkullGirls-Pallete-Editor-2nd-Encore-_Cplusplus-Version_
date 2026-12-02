#pragma once
// Validation-only experiment: line effects on the lit character draw (PaletteGradient).
// The native line blend uses one flat gLineColor. This swaps the lit shader for a variant built by
// scripts/build-line-shader.ps1 that adds a line texture (s6), rainbow lines, line opacity and a
// brightness pulse (c35-c36). It wraps the innermost draw, so it composes with the two-texture
// overlay replacement: the native lit shader maps to lines.bin, the overlay prototype to
// lines-dual.bin and the native unlit shader (PaletteGradientNoLight) to lines-nolight.bin. Device state is restored after each draw.
//
// Request: line-effects.request.json in the runner working directory, for example
//   {"seconds":20,"slot":0,"texture":"Space","textureStrength":1,"rainbow":0,"rainbowSpeed":90,
//    "rainbowScale":0.5,"opacity":1,"pulse":0,"pulseSpeed":1,"textureScale":256}
// Result: line-effects-result.json.
#ifdef SGPE_DLL_VALIDATION
#include <array>
#include <map>
#include <set>

namespace RendererTrace::LineEffectsValidation {
using Microsoft::WRL::ComPtr;

constexpr UINT kNativeSize=10812, kDualSize=11556, kUnlitSize=7592;
constexpr const char* kNative="4f2d54bdda78e7fd";
constexpr const char* kDual="f50754ec8baa626f";
constexpr const char* kUnlit="f2ea7116985d8e29";

inline ULONGLONG deadline=0, startTick=0;
inline ComPtr<IDirect3DPixelShader9> linesShader, dualShader, unlitShader;
inline ComPtr<IDirect3DTexture9> lineTexture;
inline float textureStrength=0, rainbow=0, rainbowSpeed=0, rainbowScale=0, opacity=1, pulse=0, pulseSpeed=0, textureScale=256;
inline int targetSlot=-1;
inline unsigned nativeDraws=0, dualDraws=0, unlitDraws=0, skippedOtherSlot=0;
inline std::map<std::string,unsigned> otherCharacterShaders;   // identity -> draws with a character palette bound
inline std::map<IDirect3DPixelShader9*,std::string> identities;
struct SlotColors {bool valid=false;std::set<uint32_t> rgb;};
inline std::array<SlotColors,6> slots;
inline ULONGLONG slotsTick=0;
struct Owner {ULONGLONG checked=0;unsigned mask=0;};
inline std::map<IDirect3DBaseTexture9*,Owner> owners;
inline std::map<std::string,unsigned> ownersSeen;

// Feature watch (feature-watch.request.json {"seconds":30,"slot":0}): records every change of the
// target fighter's palette (s1) and group-data (s2) texture rows on its character draws, to find
// how a transformation rule's activation becomes visible at draw time. Result: feature-watch-result.json.
inline ULONGLONG watchDeadline=0, watchStart=0;
inline int watchSlot=0;
struct WatchedTexture {std::string kind;std::vector<uint32_t> rows;unsigned draws=0;};
inline std::map<IDirect3DBaseTexture9*,WatchedTexture> watched;
inline Json watchEvents=Json::array();
inline unsigned watchDropped=0;

inline std::optional<std::vector<uint32_t>> ReadRows(IDirect3DBaseTexture9* base) {
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return std::nullopt;
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 || desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return std::nullopt;
    D3DLOCKED_RECT lock{};if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return std::nullopt;
    std::vector<uint32_t> texels(16*256);
    for(int row=0;row<256 && lock.pBits;row++)memcpy(&texels[row*16],static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch,64);
    texture->UnlockRect(0);
    return texels;
}
inline std::string HexWord(uint32_t v){char b[9];snprintf(b,sizeof(b),"%08x",v);return b;}
inline void Watch(IDirect3DBaseTexture9* texture,const char* kind) {
    auto rows=ReadRows(texture);
    if(!rows)return;
    auto& entry=watched[texture];
    ++entry.draws;
    if(entry.kind.empty())entry.kind=kind;
    if(!entry.rows.empty()) {
        for(int row=0;row<256;row++) {
            if(std::equal(rows->begin()+row*16,rows->begin()+row*16+16,entry.rows.begin()+row*16))continue;
            if(watchEvents.size()>=600){++watchDropped;continue;}
            Json before=Json::array(),after=Json::array();
            for(int x=0;x<16;x++){before.push_back(HexWord(entry.rows[row*16+x]));after.push_back(HexWord((*rows)[row*16+x]));}
            watchEvents.push_back({{"ms",GetTickCount64()-watchStart},{"texture",Pointer(texture)},{"kind",kind},{"row",row},{"before",before},{"after",after}});
        }
    }
    entry.rows=std::move(*rows);
}
inline void FinishWatch() {
    Json textures=Json::object();
    for(auto& [texture,entry]:watched)textures[Pointer(texture)]={{"kind",entry.kind},{"draws",entry.draws}};
    PaletteData::AtomicWriteText("feature-watch-result.json",Json{{"finished",true},{"slot",watchSlot},{"textures",textures},
        {"changes",watchEvents},{"changesDropped",watchDropped}}.dump(1));
    watchDeadline=0;watched.clear();watchEvents=Json::array();watchDropped=0;
}

inline void Reset() {
    deadline=0;linesShader.Reset();dualShader.Reset();unlitShader.Reset();lineTexture.Reset();
    owners.clear();identities.clear();targetSlot=-1;
}

inline uint32_t Swap(uint32_t c){return (c&0xff00ff00u)|((c&0xffu)<<16)|((c>>16)&0xffu);}

// Each slot's palette colors (RGB, both byte orders), read through the same chain as the editor.
inline void ReadSlots() {
    auto& process=ProcessManager::instance();
    for(int i=0;i<6;i++) {
        SlotColors entry;
        const uintptr_t base=AddressTable::Base_Adress(), character=AddressTable::Offset_Character()+i*4, data=AddressTable::Offset_PaletteData();
        int palette=-1,count=0;
        if(MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
               {base,character,(uintptr_t)AddressTable::Offset_CurrentPalette()},&palette,sizeof(palette)) &&
           palette>=0 && palette<64 &&
           MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
               {base,character,data,(uintptr_t)AddressTable::Offset_NumberOfColor()},&count,sizeof(count)) &&
           count>1 && count<=4096) {
            std::vector<uint32_t> colors(count);
            if(MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
                   {base,character,data,(uintptr_t)AddressTable::Offset_ColorCodeOffset(),4*static_cast<uintptr_t>(palette),0},
                   colors.data(),4*colors.size())) {
                for(size_t c=1;c<colors.size();c++){entry.rgb.insert(colors[c]&0xffffff);entry.rgb.insert(Swap(colors[c])&0xffffff);}
                entry.valid=true;
            }
        }
        slots[i]=std::move(entry);
    }
}

// A main palette texture belongs to a slot when nearly every non-empty row's two endpoint colors
// (the group's first and last color, stored exactly) are among that slot's colors.
inline unsigned Owner(IDirect3DBaseTexture9* base) {
    auto& owner=owners[base];
    const auto now=GetTickCount64();
    if(owner.checked && now-owner.checked<500)return owner.mask;
    owner.checked=now;owner.mask=0;
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return 0;
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 || desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return 0;
    D3DLOCKED_RECT lock{};if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return 0;
    std::vector<std::pair<uint32_t,uint32_t>> rows;
    for(int row=1;row<256 && lock.pBits;row++) {
        const auto* p=reinterpret_cast<const DWORD*>(static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch);
        if(!(p[0]&0xffffff) && !(p[15]&0xffffff))continue;
        rows.emplace_back(p[0]&0xffffff,p[15]&0xffffff);
    }
    texture->UnlockRect(0);
    if(rows.size()<4)return 0;
    for(int i=0;i<6;i++) {
        if(!slots[i].valid)continue;
        size_t hits=0;
        for(auto& [a,b]:rows)if(slots[i].rgb.count(a) && slots[i].rgb.count(b))++hits;
        if(hits*10>=rows.size()*9)owner.mask|=1u<<i;
    }
    ownersSeen[Pointer(base)]=owner.mask;
    return owner.mask;
}

inline ComPtr<IDirect3DPixelShader9> LoadShader(IDirect3DDevice9* device,const char* path) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    const auto size=file.tellg();
    if(size<8 || size>65536 || static_cast<size_t>(size)%4)throw std::runtime_error(std::string("Missing or invalid ")+path);
    std::vector<DWORD> tokens(static_cast<size_t>(size)/4);
    file.seekg(0);
    if(!file.read(reinterpret_cast<char*>(tokens.data()),size) || tokens.front()!=D3DPS_VERSION(3,0) || tokens.back()!=0xffff)
        throw std::runtime_error(std::string("Expected ps_3_0 bytecode in ")+path);
    ComPtr<IDirect3DPixelShader9> shader;
    if(FAILED(device->CreatePixelShader(tokens.data(),shader.GetAddressOf())))throw std::runtime_error(std::string("Device rejected ")+path);
    return shader;
}

inline Json Summary(bool finished) {
    Json others=Json::object();for(auto& [id,count]:otherCharacterShaders)others[id]=count;
    Json seen=Json::object();for(auto& [id,mask]:ownersSeen)seen[id]=mask;
    return Json{{"finished",finished},{"slot",targetSlot},{"nativeDrawsModified",nativeDraws},{"dualOverlayDrawsModified",dualDraws},{"unlitDrawsModified",unlitDraws},
        {"skippedOtherSlot",skippedOtherSlot},{"paletteOwners",seen},{"otherCharacterShaders",others}};
}

inline void Tick(IDirect3DDevice9* device) {
    if(watchDeadline) {
        if(GetTickCount64()-slotsTick>=500){ReadSlots();slotsTick=GetTickCount64();}
        if(GetTickCount64()>=watchDeadline)FinishWatch();
    }
    if(!watchDeadline && std::filesystem::exists("feature-watch.request.json")) {
        try {
            Json data;
            {std::ifstream input("feature-watch.request.json");input>>data;}
            std::filesystem::remove("feature-watch.request.json");
            const int seconds=data.value("seconds",30);
            watchSlot=data.value("slot",0);
            if(seconds<1 || seconds>120 || watchSlot<0 || watchSlot>5)throw std::runtime_error("seconds 1-120 and slot 0-5 required.");
            ReadSlots();slotsTick=GetTickCount64();
            watched.clear();watchEvents=Json::array();watchDropped=0;
            watchStart=GetTickCount64();watchDeadline=watchStart+static_cast<ULONGLONG>(seconds)*1000;
            PaletteData::AtomicWriteText("feature-watch-result.json",Json{{"started",true},{"seconds",seconds}}.dump(2));
        }catch(const std::exception& e){
            std::error_code ignored;std::filesystem::remove("feature-watch.request.json",ignored);
            PaletteData::AtomicWriteText("feature-watch-result.json",Json{{"error",e.what()}}.dump(2));
        }
    }
    if(deadline) {
        if(GetTickCount64()-slotsTick>=500){ReadSlots();slotsTick=GetTickCount64();}
        if(GetTickCount64()>=deadline) {
            const auto summary=Summary(true);Reset();
            PaletteData::AtomicWriteText("line-effects-result.json",summary.dump(2));
        }
    }
    const std::filesystem::path request="line-effects.request.json";
    if(!std::filesystem::exists(request))return;
    try {
        if(std::filesystem::file_size(request)>2048)throw std::runtime_error("Request too large.");
        Json data;
        {std::ifstream input(request);input>>data;}
        std::filesystem::remove(request);
        if(data.value("action",std::string("start"))=="stop") {
            const auto summary=Summary(true);Reset();
            PaletteData::AtomicWriteText("line-effects-result.json",summary.dump(2));
            return;
        }
        if(deadline)throw std::runtime_error("Line effect test already active.");
        Reset();
        const int seconds=data.value("seconds",20);
        if(seconds<1 || seconds>120)throw std::runtime_error("seconds must be 1-120.");
        auto unit=[&](const char* name,float fallback,float low,float high) {
            const float value=data.value(name,fallback);
            if(!(value>=low && value<=high))throw std::runtime_error(std::string(name)+" is out of range.");
            return value;
        };
        textureStrength=unit("textureStrength",data.contains("texture")?1.f:0.f,0,1);
        rainbow=unit("rainbow",0,0,1);rainbowSpeed=unit("rainbowSpeed",90,-720,720);rainbowScale=unit("rainbowScale",0.5f,0,10);
        opacity=unit("opacity",1,0,1);pulse=unit("pulse",0,0,1);pulseSpeed=unit("pulseSpeed",1,0,10);
        textureScale=unit("textureScale",256,16,4096);
        targetSlot=data.value("slot",-1);
        if(targetSlot<-1 || targetSlot>5)throw std::runtime_error("slot must be 0-5.");
        linesShader=LoadShader(device,"line-shader/lines.bin");
        dualShader=LoadShader(device,"line-shader/lines-dual.bin");
        unlitShader=LoadShader(device,"line-shader/lines-nolight.bin");
        if(data.contains("texture"))lineTexture=OverlayDrawValidation::LoadOverlayTexture(device,data.at("texture").get<std::string>());
        ReadSlots();slotsTick=GetTickCount64();
        nativeDraws=dualDraws=unlitDraws=skippedOtherSlot=0;otherCharacterShaders.clear();ownersSeen.clear();
        startTick=GetTickCount64();deadline=startTick+static_cast<ULONGLONG>(seconds)*1000;
        PaletteData::AtomicWriteText("line-effects-result.json",Json{{"started",true},{"seconds",seconds}}.dump(2));
    }catch(const std::exception& e){
        Reset();
        PaletteData::AtomicWriteText("line-effects-result.json",Json{{"error",e.what()}}.dump(2));
    }
}

inline std::string ShaderIdentity(IDirect3DPixelShader9* shader,UINT size) {
    auto found=identities.find(shader);
    if(found!=identities.end())return found->second;
    std::vector<unsigned char> bytes(size);
    std::string id=SUCCEEDED(shader->GetFunction(bytes.data(),&size))?Identity(bytes):std::string();
    identities[shader]=id;
    return id;
}

template<class Draw>
HRESULT Run(IDirect3DDevice9* device,Draw draw) {
    if(!deadline && !watchDeadline)return draw();
    ComPtr<IDirect3DPixelShader9> shader;UINT size=0;
    if(FAILED(device->GetPixelShader(shader.GetAddressOf())) || !shader || FAILED(shader->GetFunction(nullptr,&size)))return draw();
    ComPtr<IDirect3DBaseTexture9> palette;
    if(FAILED(device->GetTexture(1,palette.GetAddressOf())) || !palette || palette->GetType()!=D3DRTYPE_TEXTURE)return draw();
    D3DSURFACE_DESC desc{};
    if(FAILED(static_cast<IDirect3DTexture9*>(palette.Get())->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256)return draw();
    const auto id=ShaderIdentity(shader.Get(),size);
    // Ownership is sticky during a watch: an active rule may rewrite rows the endpoint match relies on.
    if(watchDeadline && (id==kNative || id==kDual || id==kUnlit) &&
       (watched.count(palette.Get()) || (Owner(palette.Get())&(1u<<watchSlot)))) {
        Watch(palette.Get(),"palette");
        ComPtr<IDirect3DBaseTexture9> feature;
        if(SUCCEEDED(device->GetTexture(2,feature.GetAddressOf())) && feature)Watch(feature.Get(),"feature");
    }
    if(!deadline)return draw();
    IDirect3DPixelShader9* replacement=nullptr;
    unsigned* counter=&nativeDraws;
    if(size==kNativeSize && id==kNative)replacement=linesShader.Get();
    else if(size==kDualSize && id==kDual){replacement=dualShader.Get();counter=&dualDraws;}
    else if(size==kUnlitSize && id==kUnlit){replacement=unlitShader.Get();counter=&unlitDraws;}
    else {
        if(id!="bd9652e9a6b70540")++otherCharacterShaders[id];   // trail draws are expected
        return draw();
    }
    if(targetSlot>=0 && !(Owner(palette.Get())&(1u<<targetSlot))){++skippedOtherSlot;return draw();}
    ComPtr<IDirect3DStateBlock9> state;
    if(FAILED(device->CreateStateBlock(D3DSBT_ALL,state.GetAddressOf())) || FAILED(state->Capture()))return draw();
    const double seconds=(GetTickCount64()-startTick)/1000.0;
    const double pi=3.14159265358979;
    const float fx[8]={textureStrength,rainbow,opacity,static_cast<float>(fmod(rainbowSpeed*seconds,360.0)*pi/180.0),
        static_cast<float>(rainbowScale*pi/180.0),pulse,static_cast<float>(fmod(pulseSpeed*seconds,1.0)*2*pi),textureScale};
    const bool ok=SUCCEEDED(device->SetPixelShader(replacement)) &&
        SUCCEEDED(device->SetPixelShaderConstantF(35,fx,2)) &&
        SUCCEEDED(device->SetTexture(6,lineTexture.Get())) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_MINFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_SRGBTEXTURE,FALSE));
    if(!ok){state->Apply();return draw();}
    const auto result=draw();
    state->Apply();
    if(SUCCEEDED(result))++*counter;
    return result;
}
}
#endif
