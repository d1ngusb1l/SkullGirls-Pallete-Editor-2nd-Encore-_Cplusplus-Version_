#pragma once
#include <wrl/client.h>
#include <string_view>
#include <map>
#include "LiveOverlays.h"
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
inline void Reset() {
    if(deadline)AdvancedPalette::FinishOverlayPreview();
    deadline=0;
    captureSlot=0;
    first.Reset(); second.Reset(); feature.Reset(); replacement.Reset(); bandMap.Reset();
}

#endif

// Band selector rows: red selects the second texture, green holds the band's tint index.
inline bool FillBandMap(IDirect3DTexture9* bandMap,const std::set<int>& bands,unsigned primaryTint,unsigned secondaryTint) {
    D3DLOCKED_RECT lock{};
    if(FAILED(bandMap->LockRect(0,&lock,nullptr,0)))return false;
    for(int row=0;row<256;row++) {
        const bool alternate=bands.count(row)!=0;
        const DWORD value=0xff000000 | (alternate?0x00ff0000:0) | ((alternate?secondaryTint:primaryTint)<<8);
        memcpy(static_cast<unsigned char*>(lock.pBits)+row*lock.Pitch,&value,sizeof(value));
    }
    return SUCCEEDED(bandMap->UnlockRect(0));
}
inline void BuildResources(IDirect3DDevice9* device,const std::set<int>& bands,unsigned primaryTint,
    unsigned secondaryTint,ComPtr<IDirect3DPixelShader9>& shaderOut,ComPtr<IDirect3DTexture9>& bandMap) {
    std::ifstream shader("overlay-shader/prototype.bin",std::ios::binary|std::ios::ate);
    const auto size=shader.tellg();
    if(size<8 || size>65536 || static_cast<size_t>(size)%4)throw std::runtime_error("Invalid prototype file.");
    std::vector<DWORD> tokens(static_cast<size_t>(size)/4);
    shader.seekg(0);
    if(!shader.read(reinterpret_cast<char*>(tokens.data()),size) || tokens.front()!=D3DPS_VERSION(3,0) ||
       tokens.back()!=0xffff || FAILED(device->CreatePixelShader(tokens.data(),shaderOut.ReleaseAndGetAddressOf())))
        throw std::runtime_error("Could not create the prototype shader.");
    if(FAILED(device->CreateTexture(1,256,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,bandMap.ReleaseAndGetAddressOf(),nullptr)))
        throw std::runtime_error("Could not create the band selector.");
    if(!FillBandMap(bandMap.Get(),bands,primaryTint,secondaryTint))throw std::runtime_error("Could not write the band selector.");
}

#ifdef SGPE_DLL_VALIDATION
inline void Tick(IDirect3DDevice9* device) {
    if(deadline && GetTickCount64()>=deadline) {
        const auto count=drawsReplaced;
        Reset();
        PaletteData::AtomicWriteText("overlay-draw-result.json",Json{{"drawsReplaced",count},{"finished",true}}.dump(2));
    }
    const std::filesystem::path request="overlay-draw.request.json";
    if(!std::filesystem::exists(request))return;
    try {
        if(std::filesystem::file_size(request)>1024)throw std::runtime_error("Request too large.");
        Json data;
        {std::ifstream input(request);input>>data;}
        std::filesystem::remove(request);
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
        if(data.contains("paletteFile")) {
            const auto path=PaletteData::PathFromText(data.at("paletteFile").get<std::string>());
            if(path.extension()!=L".pal")throw std::runtime_error("Expected a .pal preview file.");
            const auto document=PaletteData::ReadFile(path);
            if(!document.secondOverlay)throw std::runtime_error("Preview file requires two overlays.");
            const auto& assignment=*document.secondOverlay;
            second=LoadOverlayTexture(device,assignment.texture);
            tint[1]=static_cast<unsigned>(assignment.tintBand);
            bands=assignment.bands;
        } else if(data.contains("secondTexture")) {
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
    if(!captureSlot && !deadline && !LiveOverlays::Busy() && LiveOverlays::effects.empty() && !LiveOverlays::WatchingVisibility())return draw();
    ComPtr<IDirect3DBaseTexture9> currentFeature, overlay, currentPalette;
    if(FAILED(device->GetTexture(1,currentPalette.GetAddressOf())) || !currentPalette)return draw();
    if(FAILED(device->GetTexture(2,currentFeature.GetAddressOf())) || !currentFeature ||
       FAILED(device->GetTexture(3,overlay.GetAddressOf())))return draw();
    const auto* live=LiveOverlays::Find(currentFeature.Get(),overlay.Get(),currentPalette.Get());
    if(!live && !LiveOverlays::Busy() && !LiveOverlays::WatchingVisibility() &&
        (captureSlot ? Pointer(currentFeature.Get())!=targetFeature : currentFeature.Get()!=feature.Get()))return draw();
    ComPtr<IDirect3DPixelShader9> shader;
    UINT size=0;
    if(FAILED(device->GetPixelShader(shader.GetAddressOf())) || !shader ||
       FAILED(shader->GetFunction(nullptr,&size)) || size!=10812)return draw();
    auto target=targetShaders.find(shader.Get());
    if(target==targetShaders.end()) {
        std::vector<unsigned char> bytes(size);
        const bool matches=SUCCEEDED(shader->GetFunction(bytes.data(),&size)) && Identity(bytes)=="4f2d54bdda78e7fd";
        target=targetShaders.emplace(shader.Get(),matches).first;
    }
    if(!target->second)return draw();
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
    if(!live && (currentFeature.Get()!=feature.Get() || overlay.Get()!=first.Get() || GetTickCount64()>=deadline))return draw();
    const bool alternate=live && !live->alternates.empty();
    if(alternate && !live->tintReady[live->current]) {
        // The game sets the enabled Hunger record's effective tint in c29 (veins read 39/255 in
        // Training, not the record's own field). Take it from the first native draw, once.
        float paletteIndex[4]{};
        if(SUCCEEDED(device->GetPixelShaderConstantF(29,paletteIndex,1))) {
            const auto tintIndex=static_cast<unsigned>(std::clamp(paletteIndex[0],0.0f,1.0f)*255.0f+0.5f);
            if(FillBandMap(live->selectors[live->current].Get(),live->alternateBands[live->current],live->primaryTint,tintIndex))
                live->tintReady[live->current]=true;
        }
    }
    auto* secondTexture=live?(alternate?live->alternates[live->current].Get():live->secondary.Get()):second.Get();
    auto* selector=live?(alternate?live->selectors[live->current].Get():live->bands.Get()):bandMap.Get();
    auto* shaderOverride=live?live->shader.Get():replacement.Get();
    // Save exactly what is set below: s3-s5 textures, s4 and s5 sampler states and the pixel shader.
    DrawStateSnapshot state(device);
    if(!state.Texture(3) || !state.Texture(4) || !state.Texture(5) || !state.Samplers(4) ||
       !state.Sampler(5,D3DSAMP_MINFILTER) || !state.Sampler(5,D3DSAMP_MAGFILTER) ||
       !state.Sampler(5,D3DSAMP_MIPFILTER) || !state.Sampler(5,D3DSAMP_SRGBTEXTURE) || !state.PixelShader())return draw();
    if(live && FAILED(device->SetTexture(3,live->primary.Get()))){state.Restore();return draw();}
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
