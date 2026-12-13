#pragma once
#include <wrl/client.h>
#include <string_view>
#include <map>
#include "LiveOverlays.h"
namespace LineEffects {
bool HasLocalOverlay();
IDirect3DTexture9* LocalOverlay(IDirect3DDevice9*,IDirect3DBaseTexture9*,bool);
}
#include "DrawStateSnapshot.h"
#include "../../../PalleteEditor/Data/PaletteDocument.h"

#ifdef SGPE_DLL_VALIDATION
namespace AdvancedPalette { void FinishOverlayPreview(); }
#endif

namespace RendererTrace {
namespace OverlayDrawValidation {
using Microsoft::WRL::ComPtr;
inline ComPtr<IDirect3DBaseTexture9> first, second, feature;
inline ComPtr<IDirect3DPixelShader9> replacement;
inline ComPtr<IDirect3DTexture9> bandMap;
inline ULONGLONG deadline=0;
inline unsigned drawsReplaced=0;
inline int captureSlot=0;
inline std::string targetFeature;
inline unsigned tint[2]{};
// Pixel shaders already checked against the native lit PaletteGradient shader. Hashing the 10.8 KB
// shader on every character draw is avoided; cleared with device resources.
inline std::map<IDirect3DPixelShader9*,bool> targetShaders;
inline void ReleaseDevice(){targetShaders.clear();}
}
}

#include "OverlayTextureArchive.h"

namespace RendererTrace::OverlayDrawValidation {

#ifdef SGPE_DLL_VALIDATION
// Diagnostic builds also defer request reads, including optional palette
// parsing. Polling an empty directory must not queue a job on every draw.
class RequestReader {
    std::future<std::optional<Json>> pending;
    ULONGLONG next=0;
public:
    std::optional<Json> Poll(const char* filename,size_t limit,bool resolveOverlay=false) {
        if(pending.valid()) {
            if(pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return {};
            return pending.get();
        }
        const auto now=GetTickCount64();
        if(now<next)return {};
        next=now+100;
        pending=PaletteJobs::FileWork([path=std::string(filename),limit,resolveOverlay]() -> std::optional<Json> {
            if(!std::filesystem::exists(path))return {};
            if(std::filesystem::file_size(path)>limit)throw std::runtime_error("Request too large.");
            Json data;
            {std::ifstream input(path);input>>data;}
            std::filesystem::remove(path);
            if(resolveOverlay && data.value("action","")=="preview" && data.contains("paletteFile")) {
                const auto file=PaletteData::PathFromText(data.at("paletteFile").get<std::string>());
                if(file.extension()!=L".pal")throw std::runtime_error("Expected a .pal preview file.");
                const auto document=PaletteData::ReadFile(file);
                if(!document.secondOverlay)throw std::runtime_error("Preview file requires two overlays.");
                const auto& assignment=*document.secondOverlay;
                data["secondTexture"]=assignment.texture;
                data["secondTintBand"]=assignment.tintBand;
                data["secondBands"]=assignment.bands;
                data.erase("paletteFile");
            }
            return data;
        });
        return {};
    }
};
inline std::optional<Json> deferred;
inline void Reset() {
    deferred.reset();
    if(deadline)AdvancedPalette::FinishOverlayPreview();
    deadline=0;
    captureSlot=0;
    first.Reset(); second.Reset(); feature.Reset(); replacement.Reset(); bandMap.Reset();
}

#endif

inline void BuildResources(IDirect3DDevice9* device,const std::set<int>& bands,unsigned primaryTint,
    unsigned secondaryTint,ComPtr<IDirect3DPixelShader9>& shaderOut,ComPtr<IDirect3DTexture9>& bandMap) {
    const auto* tokens=ShaderBytes("overlay-shader/prototype.bin");
    if(!tokens || FAILED(device->CreatePixelShader(tokens->data(),shaderOut.ReleaseAndGetAddressOf())))
        throw std::runtime_error("Could not create the prototype shader.");
    if(FAILED(device->CreateTexture(1,256,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,bandMap.ReleaseAndGetAddressOf(),nullptr)))
        throw std::runtime_error("Could not create the band selector.");
    D3DLOCKED_RECT lock{};
    if(FAILED(bandMap->LockRect(0,&lock,nullptr,0)))throw std::runtime_error("Could not write the band selector.");
    for(int row=0;row<256;row++) {
        const bool alternate=bands.count(row)!=0;
        const DWORD value=0xff000000 | (alternate?0x00ff0000:0) | ((alternate?secondaryTint:primaryTint)<<8);
        memcpy(static_cast<unsigned char*>(lock.pBits)+row*lock.Pitch,&value,sizeof(value));
    }
    if(FAILED(bandMap->UnlockRect(0)))throw std::runtime_error("Could not finish the band selector.");
}

#ifdef SGPE_DLL_VALIDATION
inline void Tick(IDirect3DDevice9* device) {
    if(deadline && GetTickCount64()>=deadline) {
        const auto count=drawsReplaced;
        Reset();
        PaletteData::AtomicWriteText("overlay-draw-result.json",Json{{"drawsReplaced",count},{"finished",true}}.dump(2));
    }
    static OverlayDrawValidation::RequestReader reader;
    try {
        if(!deferred)deferred=reader.Poll("overlay-draw.request.json",1024,true);
        if(!deferred)return;
        auto data=std::move(*deferred);
        deferred.reset();
        if(data.value("action","")=="preview") {
            if(!ShaderBytes("overlay-shader/prototype.bin") ||
               (data.contains("secondTexture") && !OverlayBytes(data.at("secondTexture").get<std::string>()))) {
                deferred=std::move(data);return;
            }
        }
        const auto action=data.at("action").get<std::string>();
        if(action=="capture-first" || action=="capture-second") {
            if(deadline)throw std::runtime_error("Draw test already active.");
            targetFeature=data.at("feature").get<std::string>();
            captureSlot=action=="capture-first"?1:2;
            return;
        }
        if(action!="preview" || deadline || !first || !feature)
            throw std::runtime_error("Capture the target draw before starting the preview.");
        std::set<int> bands;
        if(data.contains("secondTexture")) {
            const int index=data.value("secondTintBand",0);
            if(index<0 || index>255)throw std::runtime_error("Invalid second overlay tint band.");
            second=LoadOverlayTexture(device,data.at("secondTexture").get<std::string>());
            tint[1]=static_cast<unsigned>(index);
        }
        if(!second || first.Get()==second.Get())throw std::runtime_error("Two distinct texture resources are required.");
        if(bands.empty()) {
            if(data.contains("secondBands"))bands=PaletteData::Bands(data.at("secondBands"));
            else bands.insert(PaletteData::Integer(data.at("secondBand"),1,255,"overlay band"));
        }
        BuildResources(device,bands,tint[0],tint[1],replacement,bandMap);
        drawsReplaced=0;
        deadline=GetTickCount64()+15000;
    }catch(const std::exception& e){
        Reset();
        PaletteData::AtomicWriteText("overlay-draw-result.json",Json{{"error",e.what()}}.dump(2));
    }
}

#endif
}

#include "LiveOverlays.inl"

namespace RendererTrace::OverlayDrawValidation {

template<class Draw>
HRESULT Run(IDirect3DDevice9* device,Draw draw) {
    const bool custom=LineEffects::HasLocalOverlay();
    if(!custom && !captureSlot && !deadline && !LiveOverlays::Busy() && LiveOverlays::effects.empty() && !LiveOverlays::WatchingVisibility())return draw();
    ComPtr<IDirect3DBaseTexture9> currentFeature, overlay, currentPalette;
    if(FAILED(device->GetTexture(1,currentPalette.GetAddressOf())) || !currentPalette)return draw();
    if(FAILED(device->GetTexture(2,currentFeature.GetAddressOf())) || !currentFeature ||
       FAILED(device->GetTexture(3,overlay.GetAddressOf())))return draw();
    const auto* live=LiveOverlays::Find(currentFeature.Get(),overlay.Get(),currentPalette.Get());
    if(!custom && !live && !LiveOverlays::Busy() && !LiveOverlays::WatchingVisibility() &&
        (captureSlot ? Pointer(currentFeature.Get())!=targetFeature : currentFeature.Get()!=feature.Get()))return draw();
    ComPtr<IDirect3DPixelShader9> shader;
    UINT size=0;
    if(FAILED(device->GetPixelShader(shader.GetAddressOf())) || !shader ||
       FAILED(shader->GetFunction(nullptr,&size)) || (size!=10812 && !(custom && size==7592)))return draw();
    auto target=targetShaders.find(shader.Get());
    if(target==targetShaders.end()) {
        std::vector<unsigned char> bytes(size);
        const bool matches=SUCCEEDED(shader->GetFunction(bytes.data(),&size)) && Identity(bytes)==(size==7592?"f2ea7116985d8e29":"4f2d54bdda78e7fd");
        target=targetShaders.emplace(shader.Get(),matches).first;
    }
    if(!target->second)return draw();
    const auto single=[&]() {
        if(!custom || !overlay || LiveOverlays::Busy())return draw();
        auto* image=LineEffects::LocalOverlay(device,currentPalette.Get(),false);
        if(!image || FAILED(device->SetTexture(3,image)))return draw();
        const auto result=draw();
        device->SetTexture(3,overlay.Get());
        return result;
    };
    if(size==7592)return single();
    LiveOverlays::RecordPalette(currentPalette.Get());
    LiveOverlays::Observe(currentFeature,overlay,currentPalette.Get());
    if(captureSlot && Pointer(currentFeature.Get())==targetFeature) {
        float paletteIndex[4]{};
        if(FAILED(device->GetPixelShaderConstantF(29,paletteIndex,1)))return draw();
        tint[captureSlot-1]=static_cast<unsigned>(std::clamp(paletteIndex[0],0.0f,1.0f)*255.0f+0.5f);
        if(captureSlot==1) {first=overlay;feature=currentFeature;second.Reset();}
        else if(currentFeature.Get()==feature.Get())second=overlay;
        captureSlot=0;
        return draw();
    }
    if(!live && (currentFeature.Get()!=feature.Get() || overlay.Get()!=first.Get() || GetTickCount64()>=deadline)) return single();
    auto* secondTexture=live?live->secondary.Get():second.Get();
    IDirect3DBaseTexture9* primary=live?live->primary.Get():nullptr;
    if(custom && live) {
        if(auto* image=LineEffects::LocalOverlay(device,currentPalette.Get(),false))primary=image;
        if(auto* image=LineEffects::LocalOverlay(device,currentPalette.Get(),true))secondTexture=image;
    }
    auto* selector=live?live->bands.Get():bandMap.Get();
    auto* shaderOverride=live?live->shader.Get():replacement.Get();
    // Save exactly what is set below: s3-s5 textures, s4 and s5 sampler states and the pixel shader.
    DrawStateSnapshot state(device);
    if(!state.Texture(3) || !state.Texture(4) || !state.Texture(5) || !state.Samplers(4) ||
       !state.Sampler(5,D3DSAMP_MINFILTER) || !state.Sampler(5,D3DSAMP_MAGFILTER) ||
       !state.Sampler(5,D3DSAMP_MIPFILTER) || !state.Sampler(5,D3DSAMP_SRGBTEXTURE) || !state.PixelShader())return draw();
    if(live && FAILED(device->SetTexture(3,primary))){state.Restore();return draw();}
    for(auto setting:{D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV,D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER,D3DSAMP_MIPFILTER,D3DSAMP_SRGBTEXTURE}) {
        DWORD value=0;
        if(FAILED(device->GetSamplerState(3,setting,&value)) || FAILED(device->SetSamplerState(4,setting,value))) {
            state.Restore();
            return draw();
        }
    }
    const bool bound=SUCCEEDED(device->SetTexture(4,secondTexture)) &&
        SUCCEEDED(device->SetTexture(5,selector)) &&
        SUCCEEDED(device->SetSamplerState(5,D3DSAMP_MINFILTER,D3DTEXF_POINT)) &&
        SUCCEEDED(device->SetSamplerState(5,D3DSAMP_MAGFILTER,D3DTEXF_POINT)) &&
        SUCCEEDED(device->SetSamplerState(5,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
        SUCCEEDED(device->SetSamplerState(5,D3DSAMP_SRGBTEXTURE,FALSE)) &&
        SUCCEEDED(device->SetPixelShader(shaderOverride));
    if(!bound){state.Restore();return draw();}
    const auto result=draw();
    state.Restore();
    if(!live && SUCCEEDED(result))++drawsReplaced;
    return result;
}
}
