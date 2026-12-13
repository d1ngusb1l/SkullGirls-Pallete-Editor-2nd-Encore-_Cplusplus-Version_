// Included once, by the D3D9 proxy translation unit. Interface: LineEffects.h.
// Line effects (production). The character shaders blend lines last with one flat gLineColor.
// For a fighter whose palette has an applied line effect, the draw's pixel shader is swapped for
// a variant built by scripts/build-line-shader.ps1 that keeps the native register layout and adds
// c35-c36 and s6:
//   native lit PaletteGradient       4f2d54bdda78e7fd -> line-shader/lines.bin
//   two-texture overlay prototype    f50754ec8baa626f -> line-shader/lines-dual.bin
//   native unlit PaletteGradientNoLight f2ea7116985d8e29 -> line-shader/lines-nolight.bin
// This wraps the innermost draw, after the two-texture overlay swap, and restores device state.
//
// Ownership: a palette texture (16x256) belongs to the slot whose colors contain both endpoint
// colors of at least 90% of its non-empty rows. A texture matching several slots is only used
// when all of them request the same effects.
//
// Rule-linked effects: the game evaluates transformation triggers itself and writes the result
// into the fighter's group-data texture (s2): while a rule is active, its source group's row holds
// red=255 and green=destination in column 2*shade for each selected shade (observed live). The
// first listed rule found active replaces the base effect; rows are read once per frame.
#include <map>
#include <vector>
#include "LineEffects.h"
#include "ColorFills.h"
#include "DrawStateSnapshot.h"

namespace LineEffects {
using Microsoft::WRL::ComPtr;

namespace detail {
struct Variant {UINT size;const char* native;const char* file;};
constexpr Variant kVariants[]={
    {10812,"4f2d54bdda78e7fd","line-shader/lines.bin"},
    {11556,"f50754ec8baa626f","line-shader/lines-dual.bin"},
    {7592,"f2ea7116985d8e29","line-shader/lines-nolight.bin"},
};
inline std::array<SlotInput,6> slots;
inline bool anyEffect=false;
struct Owner {ULONGLONG checked=0;int slot=-1;};
inline std::map<IDirect3DBaseTexture9*,Owner> owners;             // identity only; rechecked every 500 ms
struct FeatureRows {uint64_t frame=0;std::vector<uint32_t> texels;};
inline std::map<IDirect3DBaseTexture9*,FeatureRows> featureRows;  // identity only; read once per frame
inline uint64_t frame=0;
inline std::map<IDirect3DPixelShader9*,int> variantOf;            // -1 = not a line target
inline std::map<int,ComPtr<IDirect3DPixelShader9>> replacements;
inline std::string shaderError;
inline std::map<std::string,ComPtr<IDirect3DTexture9>> textures;
inline std::map<std::string,std::string> textureFailures;
inline ULONGLONG epoch=0;

inline int VariantOf(IDirect3DPixelShader9* shader) {
    const auto cached=variantOf.find(shader);
    if(cached!=variantOf.end())return cached->second;
    UINT size=0;int result=-1;
    if(SUCCEEDED(shader->GetFunction(nullptr,&size))) {
        for(int i=0;i<static_cast<int>(std::size(kVariants));i++) {
            if(size!=kVariants[i].size)continue;
            std::vector<unsigned char> bytes(size);
            if(SUCCEEDED(shader->GetFunction(bytes.data(),&size)) && RendererTrace::Identity(bytes)==kVariants[i].native)result=i;
            break;
        }
    }
    variantOf[shader]=result;
    return result;
}

inline IDirect3DPixelShader9* Replacement(IDirect3DDevice9* device,int variant) {
    auto& shader=replacements[variant];
    if(shader)return shader.Get();
    if(!shaderError.empty())return nullptr;
    try {
        const char* path=kVariants[variant].file;
        std::ifstream file(path,std::ios::binary|std::ios::ate);
        const auto size=file.tellg();
        if(size<8 || size>65536 || static_cast<size_t>(size)%4)throw std::runtime_error(std::string("Missing ")+path+". Install the line-shader folder included with the DLL.");
        std::vector<DWORD> tokens(static_cast<size_t>(size)/4);
        file.seekg(0);
        if(!file.read(reinterpret_cast<char*>(tokens.data()),size) || tokens.front()!=D3DPS_VERSION(3,0) || tokens.back()!=0xffff)
            throw std::runtime_error(std::string("Invalid shader file ")+path+".");
        if(FAILED(device->CreatePixelShader(tokens.data(),shader.ReleaseAndGetAddressOf())))
            throw std::runtime_error(std::string("The graphics device rejected ")+path+".");
    }catch(const std::exception& e){shaderError=e.what();replacements.erase(variant);return nullptr;}
    return shader.Get();
}

inline IDirect3DTexture9* Texture(IDirect3DDevice9* device,const std::string& name) {
    if(name.empty() || textureFailures.count(name))return nullptr;
    auto& texture=textures[name];
    if(!texture) {
        try {texture=RendererTrace::OverlayDrawValidation::LoadOverlayTexture(device,name);}
        catch(const std::exception& e){textureFailures[name]=e.what();textures.erase(name);return nullptr;}
    }
    return texture.Get();
}

inline int ResolveOwner(IDirect3DBaseTexture9* base) {
    auto& owner=owners[base];
    const auto now=GetTickCount64();
    if(owner.checked && now-owner.checked<500)return owner.slot;
    owner.checked=now;owner.slot=-1;
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return -1;
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 ||
       desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return -1;
    D3DLOCKED_RECT lock{};
    if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return -1;
    std::vector<std::pair<uint32_t,uint32_t>> rows;
    for(int row=1;row<256 && lock.pBits;row++) {
        const auto* p=reinterpret_cast<const DWORD*>(static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch);
        if((!(p[0]&0xffffff) && !(p[15]&0xffffff)) || ColorFills::SpareRow(row))continue;
        rows.emplace_back(p[0]&0xffffff,p[15]&0xffffff);
    }
    texture->UnlockRect(0);
    if(rows.size()<4)return -1;
    int match=-1;
    for(int i=0;i<static_cast<int>(slots.size());i++) {
        const auto& slot=slots[i];
        if(!slot.present || !slot.colors)continue;
        size_t hits=0;
        for(const auto& [a,b]:rows)if(slot.colors->count(a) && slot.colors->count(b))++hits;
        if(hits*10<rows.size()*9)continue;
        if(match<0){match=i;continue;}
        const auto& first=slots[match];
        if(first.effect!=slot.effect || first.rules!=slot.rules || first.localTexture!=slot.localTexture || first.primary!=slot.primary || first.secondary!=slot.secondary)return -1;   // ambiguous with different effects
    }
    owner.slot=match;
    return match;
}

inline const std::vector<uint32_t>* ReadFeatureRows(IDirect3DBaseTexture9* base) {
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return nullptr;
    auto& entry=featureRows[base];
    if(entry.frame==frame && !entry.texels.empty())return &entry.texels;
    entry.frame=frame;entry.texels.clear();
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 ||
       desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return nullptr;
    D3DLOCKED_RECT lock{};
    if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return nullptr;
    if(lock.pBits && lock.Pitch>=64) {
        entry.texels.resize(16*256);
        for(int row=0;row<256;row++)
            memcpy(&entry.texels[row*16],static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch,64);
    }
    texture->UnlockRect(0);
    return entry.texels.empty()?nullptr:&entry.texels;
}

inline bool RuleActive(const std::vector<uint32_t>& texels,const RuleInput& rule) {
    if(rule.source<1 || rule.source>255)return false;
    for(int shade=0;shade<8;shade++) {
        if(!(rule.shadeMask&(1<<shade)))continue;
        const uint32_t texel=texels[rule.source*16+2*shade];
        if(((texel>>16)&0xff)>=0x80 && static_cast<int>((texel>>8)&0xff)==rule.destination)return true;
    }
    return false;
}

inline std::optional<PaletteData::LineEffects> EffectFor(IDirect3DDevice9* device,int slot) {
    const auto& input=slots[slot];
    if(!input.rules.empty()) {
        ComPtr<IDirect3DBaseTexture9> feature;
        if(SUCCEEDED(device->GetTexture(2,feature.GetAddressOf())) && feature)
            if(const auto* texels=ReadFeatureRows(feature.Get()))
                for(const auto& rule:input.rules)if(RuleActive(*texels,rule))return rule.effect;
    }
    return input.effect;
}

// A local custom texture replaces the effect's built-in texture only when the effect has one; the
// built-in texture is drawn while the custom one loads or if it fails.
inline bool Bind(IDirect3DDevice9* device,IDirect3DPixelShader9* shader,const PaletteData::LineEffects& effect,const std::string& localTexture) {
    IDirect3DTexture9* texture=nullptr;
    if(!effect.texture.empty() && !localTexture.empty())texture=LocalTextures::Texture(device,localTexture);
    if(!texture)texture=Texture(device,effect.texture);
    if(!epoch)epoch=GetTickCount64();
    const double seconds=(GetTickCount64()-epoch)/1000.0, pi=3.14159265358979;
    const float strength=texture?effect.textureStrength/100.0f:0.0f;
    const float fx[8]={
        strength,effect.rainbow/100.0f,effect.opacity/100.0f,static_cast<float>(fmod(effect.rainbowSpeed*seconds,360.0)*pi/180.0),
        static_cast<float>(effect.rainbowSpread/100.0*pi/180.0),effect.pulse/100.0f,
        static_cast<float>(fmod(effect.pulseRate/10.0*seconds,1.0)*2*pi),256.0f};
    return SUCCEEDED(device->SetPixelShader(shader)) &&
        SUCCEEDED(device->SetPixelShaderConstantF(35,fx,2)) &&
        SUCCEEDED(device->SetTexture(6,texture)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_MINFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
        SUCCEEDED(device->SetSamplerState(6,D3DSAMP_SRGBTEXTURE,FALSE));
}
}

static bool hasLocalOverlay=false;
bool HasLocalOverlay() {return hasLocalOverlay;}

IDirect3DTexture9* LocalOverlay(IDirect3DDevice9* device,IDirect3DBaseTexture9* palette,bool secondary) {
    const int owner=detail::ResolveOwner(palette);
    if(owner<0)return nullptr;
    const auto& slot=detail::slots[owner];
    return LocalTextures::Texture(device,secondary?slot.secondary:slot.primary);
}

void Update(const std::array<SlotInput,6>& input) {
    using namespace detail;
    bool changed=false;
    for(size_t i=0;i<input.size();i++) {
        const auto& a=slots[i];const auto& b=input[i];
        if(a.present!=b.present || a.colors!=b.colors || a.effect!=b.effect || a.rules!=b.rules || a.localTexture!=b.localTexture || a.primary!=b.primary || a.secondary!=b.secondary)changed=true;
    }
    slots=input;
    hasLocalOverlay=false;
    for(const auto& slot:slots)
        if(!slot.primary.empty() || !slot.secondary.empty())hasLocalOverlay=true;
    ++frame;
    if(changed)owners.clear();
    anyEffect=false;
    for(const auto& slot:slots)if(slot.present && (slot.effect || !slot.rules.empty()))anyEffect=true;
}

void Clear() {
    using namespace detail;
    slots={};hasLocalOverlay=false;anyEffect=false;owners.clear();featureRows.clear();
}

void ReleaseDevice() {
    using namespace detail;
    owners.clear();featureRows.clear();variantOf.clear();replacements.clear();textures.clear();
}

std::string ShaderError() {return detail::shaderError;}

std::string TextureError(const std::string& name) {
    const auto found=detail::textureFailures.find(name);
    return found==detail::textureFailures.end()?std::string():found->second;
}

template<class Draw>
HRESULT Run(IDirect3DDevice9* device,Draw draw) {
    using namespace detail;
    if(!anyEffect)return draw();
    ComPtr<IDirect3DPixelShader9> shader;
    if(FAILED(device->GetPixelShader(shader.GetAddressOf())) || !shader)return draw();
    const int variant=VariantOf(shader.Get());
    if(variant<0)return draw();
    ComPtr<IDirect3DBaseTexture9> palette;
    if(FAILED(device->GetTexture(1,palette.GetAddressOf())) || !palette)return draw();
    const int slot=ResolveOwner(palette.Get());
    if(slot<0)return draw();
    const auto effect=EffectFor(device,slot);
    if(!effect)return draw();
    IDirect3DPixelShader9* replacement=Replacement(device,variant);
    if(!replacement)return draw();
    // Save exactly what Bind sets: the pixel shader, c35-c36, and the s6 texture and sampler states.
    DrawStateSnapshot state(device);
    if(!state.PixelShader() || !state.PixelConstants(35,2) || !state.Texture(6) || !state.Samplers(6))return draw();
    if(!Bind(device,replacement,*effect,slots[slot].localTexture)){state.Restore();return draw();}
    const auto result=draw();
    state.Restore();
    return result;
}
}
