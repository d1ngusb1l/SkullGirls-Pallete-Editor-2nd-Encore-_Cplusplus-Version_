#pragma once
// Validation-only experiments on the super-shadow trail draws (native SuperShadow shader).
// The native trail shader is always kept; only texture bindings and constants are set around
// each trail draw and restored afterwards with a state block. The main sprite draw is untouched.
//
// mode "trail" (default): the trail is its own effect target. A generated group table marks every
//   palette group for the overlay (and optionally hue), with its own texture, tint, blend, anchor
//   and hue animation. Independent of the main sprite's effects.
// mode "mirror": copies the matching main draw's group table, overlay and constants onto its trail
//   (the trail inherits the main sprite's effects). Trails pair to main draws by draw order.
#ifdef SGPE_DLL_VALIDATION
#include <array>
#include <map>
#include "../Tools/MemoryWorker.hpp"
#include "../ProcessManager.h"
#include "../AddressesTable.h"

namespace RendererTrace::TrailBindingValidation {
using Microsoft::WRL::ComPtr;

constexpr UINT kMainShaderSize=10812, kTrailShaderSize=3256;
constexpr const char* kMainShader="4f2d54bdda78e7fd";
constexpr const char* kTrailShader="bd9652e9a6b70540";
constexpr std::array<D3DSAMPLERSTATETYPE,6> kSamplerStates{D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV,
    D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER,D3DSAMP_MIPFILTER,D3DSAMP_SRGBTEXTURE};

// Trail constant registers (SuperShadow): c4 gShaderFeatureColumns, c5 anchor mode,
// c6 Chowder palette index, c7 blend mode, c8 anchor position, c9 hue cos, c10 hue sin.
// Main draw equivalents: c27..c31, c33, c34.
struct Source {
    ComPtr<IDirect3DBaseTexture9> feature, overlay;
    std::array<float,32> constants{};          // c27..c34, 4 floats each
    std::array<DWORD,6> featureSampler{}, overlaySampler{};
};

inline ULONGLONG deadline=0, startTick=0;
inline bool mirror=false;
// mirror mode state
inline std::map<IDirect3DBaseTexture9*,Source> pairing;   // trail palette -> source (previous frame)
inline std::vector<IDirect3DBaseTexture9*> frameTrails;   // trail palettes in first-seen order (identity only)
inline std::vector<Source> frameSources;                  // main draws in first-seen order this frame
// trail mode state
inline ComPtr<IDirect3DTexture9> trailTexture, trailTable;
inline float trailConstants[20]{};                          // c4..c8
inline float hueDegrees=0, hueSpeed=0;
inline bool hueEnabled=false;
// per-player targeting: a trail palette belongs to a slot when it contains that slot's
// Shadow 1 and Shadow 2 colors (content match, independent of draw order).
struct SlotColors {bool valid=false;std::string name;int palette=-1;uint32_t line=0,shadow1=0,shadow2=0;};
inline std::array<SlotColors,6> slots;
inline ULONGLONG slotsTick=0;
struct TrailOwner {ULONGLONG tick=0;unsigned mask=0;};
inline std::map<IDirect3DBaseTexture9*,TrailOwner> owners;   // identity only, rechecked every 500 ms
inline int targetSlot=-1;
// dump
inline int dumpFrames=0;
inline Json dumpTextures;
// shared
inline std::string trailPaletteFilter;
inline unsigned drawsModified=0, ambiguousFrames=0, pairedFrames=0;
inline std::map<std::string,std::string> pairsSeen;
inline std::map<std::string,unsigned> trailPalettesSeen;

inline bool ShaderIs(IDirect3DDevice9* device,UINT expectedSize,const char* expectedId) {
    ComPtr<IDirect3DPixelShader9> shader;UINT size=0;
    if(FAILED(device->GetPixelShader(shader.GetAddressOf())) || !shader ||
       FAILED(shader->GetFunction(nullptr,&size)) || size!=expectedSize)return false;
    std::vector<unsigned char> bytes(size);
    return SUCCEEDED(shader->GetFunction(bytes.data(),&size)) && Identity(bytes)==expectedId;
}

inline void ReadSlots() {
    auto& process=ProcessManager::instance();
    for(int i=0;i<6;i++) {
        SlotColors c;char name[16]{};
        const uintptr_t base=AddressTable::Base_Adress(), character=AddressTable::Offset_Character()+i*4;
        if(MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
               {base,character,(uintptr_t)AddressTable::Offset_Name()},&name,sizeof(name)) &&
           MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
               {base,character,(uintptr_t)AddressTable::Offset_CurrentPalette()},&c.palette,sizeof(c.palette)) &&
           c.palette>=0 && c.palette<64) {
            name[15]=0;c.name=name;
            const uintptr_t pal=4*static_cast<uintptr_t>(c.palette), data=AddressTable::Offset_PaletteData();
            c.valid=!c.name.empty() &&
                MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
                    {base,character,data,(uintptr_t)AddressTable::NEW_Offset_LineColor(),pal},&c.line,sizeof(c.line)) &&
                MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
                    {base,character,data,(uintptr_t)AddressTable::NEW_Offset_SuperShadow(),pal,0},&c.shadow1,sizeof(c.shadow1)) &&
                MemoryWorker::ReadProcessMemoryWithOffsets(process.s_SG_Process,process.s_BaseAddress,
                    {base,character,data,(uintptr_t)AddressTable::NEW_Offset_SuperShadow(),pal,4},&c.shadow2,sizeof(c.shadow2));
        }
        slots[i]=c;
    }
}

inline std::optional<std::vector<uint32_t>> ReadPaletteTexture(IDirect3DBaseTexture9* base) {
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return std::nullopt;
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 ||
       desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return std::nullopt;
    D3DLOCKED_RECT lock{};if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return std::nullopt;
    std::vector<uint32_t> texels;
    if(lock.pBits && lock.Pitch>=64) {
        texels.resize(16*256);
        for(int row=0;row<256;row++)memcpy(&texels[row*16],static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch,64);
    }
    texture->UnlockRect(0);
    if(texels.empty())return std::nullopt;
    return texels;
}

// Texels are 0xAARRGGBB; memory colors may store red and blue the other way round, so accept both.
inline bool SameRgb(uint32_t texel,uint32_t color,bool swap) {
    for(int c=0;c<3;c++) {
        const int from=swap?(2-c):c;
        const int d=int((texel>>(c*8))&255)-int((color>>(from*8))&255);
        if(d<-3 || d>3)return false;
    }
    return true;
}
inline bool Contains(const std::vector<uint32_t>& texels,uint32_t color,bool swap) {
    for(auto t:texels)if(SameRgb(t,color,swap))return true;
    return false;
}
inline unsigned OwnerMask(const std::vector<uint32_t>& texels) {
    unsigned mask=0;
    for(int i=0;i<6;i++) {
        const auto& c=slots[i];if(!c.valid)continue;
        for(bool swap:{false,true})
            if(Contains(texels,c.shadow1,swap) && Contains(texels,c.shadow2,swap)){mask|=1u<<i;break;}
    }
    return mask;
}
inline unsigned Owner(IDirect3DBaseTexture9* palette) {
    auto& owner=owners[palette];
    const auto now=GetTickCount64();
    if(owner.tick && now-owner.tick<500)return owner.mask;
    owner.tick=now;owner.mask=0;
    if(auto texels=ReadPaletteTexture(palette))owner.mask=OwnerMask(*texels);
    return owner.mask;
}

inline std::string Hex(uint32_t v){std::ostringstream o;o<<std::hex<<std::setw(8)<<std::setfill('0')<<v;return o.str();}
inline Json SlotsJson() {
    Json result=Json::array();
    for(int i=0;i<6;i++) {
        const auto& c=slots[i];
        result.push_back(c.valid?Json{{"slot",i},{"name",c.name},{"palette",c.palette},{"line",Hex(c.line)},
            {"shadow1",Hex(c.shadow1)},{"shadow2",Hex(c.shadow2)}}:Json{{"slot",i},{"valid",false}});
    }
    return result;
}
inline void DumpTexture(IDirect3DBaseTexture9* palette,const char* kind) {
    const auto id=Pointer(palette);
    if(dumpTextures.contains(id))return;
    auto texels=ReadPaletteTexture(palette);
    Json rows=Json::array();
    if(texels)for(int row=0;row<256;row++) {
        bool any=false;for(int x=0;x<16;x++)any|=((*texels)[row*16+x]&0xffffff)!=0;
        if(!any)continue;
        Json values=Json::array();for(int x=0;x<16;x++)values.push_back(Hex((*texels)[row*16+x]));
        rows.push_back({{"row",row},{"texels",values}});
    }
    dumpTextures[id]={{"kind",kind},{"readable",texels.has_value()},{"ownerMask",texels?OwnerMask(*texels):0u},{"nonEmptyRows",rows}};
}

inline std::optional<Json> deferred;
inline void Reset() {
    deferred.reset();
    owners.clear();targetSlot=-1;
    deadline=0;pairing.clear();frameTrails.clear();frameSources.clear();
    trailTexture.Reset();trailTable.Reset();
}

inline Json Summary(bool finished) {
    Json trails=Json::object();for(auto& [palette,count]:trailPalettesSeen)trails[palette]=count;
    Json ownersJson=Json::object();
    for(auto& [palette,owner]:owners)ownersJson[Pointer(palette)]=owner.mask;
    Json result{{"finished",finished},{"mode",mirror?"mirror":"trail"},{"slot",targetSlot},{"slots",SlotsJson()},{"trailOwners",ownersJson},{"drawsModified",drawsModified},
        {"trailPalettesSeen",trails},{"trailPaletteFilter",trailPaletteFilter.empty()?Json(nullptr):Json(trailPaletteFilter)}};
    if(mirror) {
        Json pairs=Json::object();for(auto& [trail,feature]:pairsSeen)pairs[trail]=feature;
        result.update({{"pairedFrames",pairedFrames},{"framesWithAmbiguousSource",ambiguousFrames},{"pairsSeen",pairs}});
    }
    return result;
}

// Group table: 2 columns x 256 rows (one row per palette group). Column 0 is the band redirect
// (r=0: none). Column 1 is the effect info: g = hue mask, b = overlay mask, a = 0 (no lighting override).
inline void BuildTrailTable(IDirect3DDevice9* device) {
    if(FAILED(device->CreateTexture(2,256,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,trailTable.ReleaseAndGetAddressOf(),nullptr)))
        throw std::runtime_error("Could not create the trail group table.");
    D3DLOCKED_RECT lock{};
    if(FAILED(trailTable->LockRect(0,&lock,nullptr,0)))throw std::runtime_error("Could not write the trail group table.");
    const DWORD info=(hueEnabled?0x0000ff00u:0u) | (trailTexture?0x000000ffu:0u);
    for(int row=0;row<256;row++) {
        DWORD* line=reinterpret_cast<DWORD*>(static_cast<unsigned char*>(lock.pBits)+row*lock.Pitch);
        line[0]=0;line[1]=info;
    }
    if(FAILED(trailTable->UnlockRect(0)))throw std::runtime_error("Could not finish the trail group table.");
}

inline void Tick(IDirect3DDevice9* device) {
    if((deadline || dumpFrames) && GetTickCount64()-slotsTick>=500){ReadSlots();slotsTick=GetTickCount64();}
    if(dumpFrames && --dumpFrames==0)
        PaletteData::AtomicWriteText("trail-palettes.json",Json{{"slots",SlotsJson()},{"textures",dumpTextures}}.dump(1));
    if(deadline) {
        if(mirror) {
            pairing.clear();
            if(!frameTrails.empty() && frameTrails.size()==frameSources.size()) {
                for(size_t i=0;i<frameTrails.size();i++) {
                    pairsSeen[Pointer(frameTrails[i])]=Pointer(frameSources[i].feature.Get());
                    pairing[frameTrails[i]]=std::move(frameSources[i]);
                }
                ++pairedFrames;
            } else if(!frameTrails.empty())++ambiguousFrames;
            frameSources.clear();frameTrails.clear();
        }
        if(GetTickCount64()>=deadline) {
            const auto summary=Summary(true);
            Reset();
            PaletteData::AtomicWriteText("trail-binding-result.json",summary.dump(2));
        }
    }
    static OverlayDrawValidation::RequestReader reader;
    try {
        if(!deferred)deferred=reader.Poll("trail-binding.request.json",1024);
        if(!deferred)return;
        auto data=std::move(*deferred);
        deferred.reset();
        if(data.value("action","start")=="start" && (
            (data.contains("texture") && !OverlayDrawValidation::OverlayBytes(data.at("texture").get<std::string>())))) {
            deferred=std::move(data);return;
        }
        if(data.value("action",std::string("start"))=="dump") {
            ReadSlots();slotsTick=GetTickCount64();
            dumpTextures=Json::object();dumpFrames=2;
            return;
        }
        if(data.value("action",std::string("start"))=="stop") {
            const auto summary=Summary(true);Reset();
            PaletteData::AtomicWriteText("trail-binding-result.json",summary.dump(2));
            return;
        }
        if(deadline)throw std::runtime_error("Trail binding test already active.");
        Reset();
        const int seconds=data.value("seconds",15);
        if(seconds<1 || seconds>120)throw std::runtime_error("seconds must be 1-120.");
        const auto mode=data.value("mode",std::string("trail"));
        if(mode!="trail" && mode!="mirror")throw std::runtime_error("mode must be trail or mirror.");
        mirror=mode=="mirror";
        trailPaletteFilter=data.value("trailPalette",std::string());
        targetSlot=data.value("slot",-1);
        if(targetSlot<-1 || targetSlot>5)throw std::runtime_error("slot must be 0-5.");
        ReadSlots();slotsTick=GetTickCount64();
        if(targetSlot>=0 && !slots[targetSlot].valid)throw std::runtime_error("That slot has no readable character.");
        if(!mirror) {
            if(data.contains("texture"))
                trailTexture=OverlayDrawValidation::LoadOverlayTexture(device,data.at("texture").get<std::string>());
            const int tintBand=data.value("tintBand",0);
            if(tintBand<0 || tintBand>255)throw std::runtime_error("tintBand must be 0-255.");
            const int blend=data.value("blend",1), anchor=data.value("anchor",0);
            if(blend<0 || blend>1 || anchor<0 || anchor>1)throw std::runtime_error("blend and anchor must be 0 or 1.");
            hueEnabled=data.contains("hueDegrees") || data.contains("hueSpeed");
            hueDegrees=data.value("hueDegrees",0.0f);hueSpeed=data.value("hueSpeed",0.0f);
            if(!trailTexture && !hueEnabled)throw std::runtime_error("Give a texture and/or hueDegrees/hueSpeed.");
            const float values[20]={0.25f,0.75f,0,0, float(anchor),0,0,0, tintBand/255.0f,0,0,0, float(blend),0,0,0, 0,0,0,0};
            std::copy(std::begin(values),std::end(values),trailConstants);
            BuildTrailTable(device);
        }
        drawsModified=ambiguousFrames=pairedFrames=0;trailPalettesSeen.clear();pairsSeen.clear();
        startTick=GetTickCount64();
        deadline=startTick+static_cast<ULONGLONG>(seconds)*1000;
        PaletteData::AtomicWriteText("trail-binding-result.json",Json{{"started",true},{"mode",mode},{"seconds",seconds}}.dump(2));
    }catch(const std::exception& e){
        Reset();
        PaletteData::AtomicWriteText("trail-binding-result.json",Json{{"error",e.what()}}.dump(2));
    }
}

inline void ObserveMain(IDirect3DDevice9* device) {
    ComPtr<IDirect3DBaseTexture9> feature,overlay;
    if(FAILED(device->GetTexture(2,feature.GetAddressOf())) || !feature)return;
    device->GetTexture(3,overlay.GetAddressOf());
    for(auto& known:frameSources)if(known.feature.Get()==feature.Get())return;
    Source s;s.feature=feature;s.overlay=overlay;
    if(FAILED(device->GetPixelShaderConstantF(27,s.constants.data(),8)))return;
    for(size_t i=0;i<kSamplerStates.size();i++) {
        device->GetSamplerState(2,kSamplerStates[i],&s.featureSampler[i]);
        device->GetSamplerState(3,kSamplerStates[i],&s.overlaySampler[i]);
    }
    frameSources.push_back(std::move(s));
}

inline bool BindMirror(IDirect3DDevice9* device,const Source& source) {
    if(!source.overlay)return false;
    const float* c=source.constants.data();
    const float hue[8]={c[24],0,0,0,c[28],0,0,0};
    bool ok=SUCCEEDED(device->SetTexture(2,source.feature.Get())) &&
        SUCCEEDED(device->SetTexture(3,source.overlay.Get())) &&
        SUCCEEDED(device->SetPixelShaderConstantF(4,c,5)) &&        // c27..c31 -> c4..c8
        SUCCEEDED(device->SetPixelShaderConstantF(9,hue,2));         // c33,c34 -> c9,c10
    for(size_t i=0;ok && i<kSamplerStates.size();i++)
        ok=SUCCEEDED(device->SetSamplerState(2,kSamplerStates[i],source.featureSampler[i])) &&
           SUCCEEDED(device->SetSamplerState(3,kSamplerStates[i],source.overlaySampler[i]));
    return ok;
}

inline bool BindTrail(IDirect3DDevice9* device) {
    const double seconds=(GetTickCount64()-startTick)/1000.0;
    const double radians=(hueDegrees+hueSpeed*seconds)*3.14159265358979/180.0;
    const float hue[8]={static_cast<float>(cos(radians)),0,0,0,static_cast<float>(sin(radians)),0,0,0};
    return SUCCEEDED(device->SetTexture(2,trailTable.Get())) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_MINFILTER,D3DTEXF_POINT)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_MAGFILTER,D3DTEXF_POINT)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_SRGBTEXTURE,FALSE)) &&
        SUCCEEDED(device->SetTexture(3,trailTexture.Get())) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_MINFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_SRGBTEXTURE,FALSE)) &&
        SUCCEEDED(device->SetPixelShaderConstantF(4,trailConstants,5)) &&
        SUCCEEDED(device->SetPixelShaderConstantF(9,hue,2));
}

template<class Draw>
HRESULT Run(IDirect3DDevice9* device,Draw draw) {
    if(!deadline && !dumpFrames)return draw();
    ComPtr<IDirect3DPixelShader9> shader;UINT size=0;
    if(FAILED(device->GetPixelShader(shader.GetAddressOf())) || !shader || FAILED(shader->GetFunction(nullptr,&size)))return draw();
    if(size==kMainShaderSize) {
        if(ShaderIs(device,kMainShaderSize,kMainShader)) {
            if(dumpFrames) {
                ComPtr<IDirect3DBaseTexture9> palette;
                if(SUCCEEDED(device->GetTexture(1,palette.GetAddressOf())) && palette)DumpTexture(palette.Get(),"main");
            }
            if(deadline && mirror)ObserveMain(device);
        }
        return draw();
    }
    if(size!=kTrailShaderSize || !ShaderIs(device,kTrailShaderSize,kTrailShader))return draw();
    ComPtr<IDirect3DBaseTexture9> trailPalette;
    if(FAILED(device->GetTexture(1,trailPalette.GetAddressOf())) || !trailPalette)return draw();
    if(dumpFrames)DumpTexture(trailPalette.Get(),"trail");
    if(!deadline)return draw();
    const auto paletteId=Pointer(trailPalette.Get());
    ++trailPalettesSeen[paletteId];
    if(!trailPaletteFilter.empty() && paletteId!=trailPaletteFilter)return draw();
    if(targetSlot>=0 && !(Owner(trailPalette.Get())&(1u<<targetSlot)))return draw();
    const Source* source=nullptr;
    if(mirror) {
        if(std::find(frameTrails.begin(),frameTrails.end(),trailPalette.Get())==frameTrails.end())
            frameTrails.push_back(trailPalette.Get());
        const auto found=pairing.find(trailPalette.Get());
        if(found==pairing.end() || !found->second.overlay)return draw();
        source=&found->second;
    }
    ComPtr<IDirect3DStateBlock9> state;
    if(FAILED(device->CreateStateBlock(D3DSBT_ALL,state.GetAddressOf())) || FAILED(state->Capture()))return draw();
    if(!(mirror?BindMirror(device,*source):BindTrail(device))){state->Apply();return draw();}
    const auto result=draw();
    state->Apply();
    if(SUCCEEDED(result))++drawsModified;
    return result;
}
}
#endif
