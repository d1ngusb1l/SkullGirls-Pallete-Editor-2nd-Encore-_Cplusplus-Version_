// Included once, by the D3D9 proxy translation unit. Interface: TrailShadowEffects.h.
// Super-shadow trail effects (production). The trail afterimages are drawn by the native
// SuperShadow pixel shader, which leaves its group-table (s2) and overlay (s3) samplers empty.
// For a trail whose owner has an applied effect, this binds a generated group table that marks
// every group, the chosen overlay texture and the effect constants around the draw, then restores
// the device state. The native shader and the fighter's own draws are never changed.
//
// Ownership: a trail palette texture (16x256) is a duotone of its fighter's Shadow 1/Shadow 2
// colors, so it is matched to the slot whose two shadow colors it contains. A trail matching
// several slots is only used when all of them request the same effect.
#include <map>
#include <vector>
#include "TrailShadowEffects.h"
#include "DrawStateSnapshot.h"

namespace TrailShadowEffects {
using Microsoft::WRL::ComPtr;

namespace detail {
constexpr UINT kTrailShaderSize=3256;
constexpr const char* kTrailShader="bd9652e9a6b70540";
inline std::array<SlotInput,6> slots;
inline bool anyEffect=false;
inline bool sharedConflict=false;
struct Owner {ULONGLONG checked=0;std::optional<PaletteData::SuperShadow> effect;std::string localTexture;};
inline std::map<IDirect3DBaseTexture9*,Owner> owners;       // identity only; rechecked every 250 ms
inline std::map<IDirect3DPixelShader9*,bool> trailShaders;  // cleared with device resources
inline std::map<std::string,ComPtr<IDirect3DTexture9>> textures;
inline std::map<DWORD,ComPtr<IDirect3DTexture9>> tables;
inline std::map<std::string,std::string> failures;
inline ULONGLONG epoch=0;

inline bool SameRgb(uint32_t texel,uint32_t color,bool swap) {
    for(int c=0;c<3;c++) {
        const int from=swap?(2-c):c;
        const int d=int((texel>>(c*8))&255)-int((color>>(from*8))&255);
        if(d<-3 || d>3)return false;
    }
    return true;
}

inline std::optional<std::vector<uint32_t>> ReadPalette(IDirect3DBaseTexture9* base) {
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return std::nullopt;
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 ||
       desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return std::nullopt;
    D3DLOCKED_RECT lock{};
    if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return std::nullopt;
    std::vector<uint32_t> texels;
    if(lock.pBits && lock.Pitch>=64) {
        texels.resize(16*256);
        for(int row=0;row<256;row++)
            memcpy(&texels[row*16],static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch,64);
    }
    texture->UnlockRect(0);
    if(texels.empty())return std::nullopt;
    return texels;
}

inline bool Contains(const std::vector<uint32_t>& texels,uint32_t color,bool swap) {
    for(auto t:texels)if(SameRgb(t,color,swap))return true;
    return false;
}

inline const Owner& ResolveOwner(IDirect3DBaseTexture9* palette) {
    auto& owner=owners[palette];
    const auto now=GetTickCount64();
    if(owner.checked && now-owner.checked<250)return owner;
    owner.checked=now;owner.effect.reset();owner.localTexture.clear();
    const auto texels=ReadPalette(palette);
    if(!texels)return owner;
    bool matched=false,conflict=false;
    std::optional<PaletteData::SuperShadow> effect;
    std::string localTexture;
    for(const auto& slot:slots) {
        if(!slot.present)continue;
        bool match=false;
        for(bool swap:{false,true})
            if(Contains(*texels,slot.shadow1,swap) && Contains(*texels,slot.shadow2,swap)){match=true;break;}
        if(!match)continue;
        if(!matched){effect=slot.effect;localTexture=slot.localTexture;matched=true;}
        else if(effect!=slot.effect || localTexture!=slot.localTexture)conflict=true;
    }
    if(!conflict){owner.effect=effect;owner.localTexture=localTexture;}
    return owner;
}

// Read gSpriteAlpha from the verified shader's D3D9 constant table once.
// Offsets in CTAB are relative to the header following its FourCC.
inline int alphaRegister=-1;
inline int SpriteAlphaRegister(const std::vector<unsigned char>& bytes) {
    for(size_t i=0;i+32<=bytes.size();i+=4) {
        if(memcmp(bytes.data()+i,"CTAB",4))continue;
        const auto* table=bytes.data()+i+4;
        const size_t size=bytes.size()-i-4;
        auto word=[&](size_t offset){DWORD v;memcpy(&v,table+offset,4);return v;};
        const auto count=word(12),start=word(16);
        if(start>size || count>(size-start)/20)return -1;
        for(size_t n=0;n<count;++n) {
            const size_t entry=start+20*n;
            const auto name=word(entry),binding=word(entry+4);
            if(name<=size-sizeof("gSpriteAlpha") && !memcmp(table+name,"gSpriteAlpha",sizeof("gSpriteAlpha"))
               && (binding&65535)==2 && (binding>>16)<224)return int(binding>>16);
        }
    }
    return -1;
}
inline bool IsTrailShader(IDirect3DDevice9* device) {
    ComPtr<IDirect3DPixelShader9> shader;UINT size=0;
    if(FAILED(device->GetPixelShader(shader.GetAddressOf())) || !shader ||
       FAILED(shader->GetFunction(nullptr,&size)) || size!=kTrailShaderSize)return false;
    const auto cached=trailShaders.find(shader.Get());
    if(cached!=trailShaders.end())return cached->second;
    std::vector<unsigned char> bytes(size);
    const bool trail=SUCCEEDED(shader->GetFunction(bytes.data(),&size)) && RendererTrace::Identity(bytes)==kTrailShader;
    if(trail)alphaRegister=SpriteAlphaRegister(bytes);
    trailShaders[shader.Get()]=trail;
    return trail;
}

inline IDirect3DTexture9* Texture(IDirect3DDevice9* device,const std::string& name) {
    if(name.empty() || failures.count(name))return nullptr;
    auto& texture=textures[name];
    if(!texture) {
        try {texture=RendererTrace::OverlayDrawValidation::LoadOverlayTexture(device,name);}
        catch(const std::exception& e) {failures[name]=e.what();textures.erase(name);return nullptr;}
    }
    return texture.Get();
}

// 2 x 256 group table. Column 0: band redirect (none). Column 1: g = hue mask, b = overlay mask,
// a = 0 (no lighting override). Every row is marked, so the whole trail takes the effect.
inline IDirect3DTexture9* Table(IDirect3DDevice9* device,bool texture,bool hue) {
    const DWORD info=(hue?0x0000ff00u:0u) | (texture?0x000000ffu:0u);
    auto& table=tables[info];
    if(table)return table.Get();
    if(FAILED(device->CreateTexture(2,256,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,table.ReleaseAndGetAddressOf(),nullptr))){tables.erase(info);return nullptr;}
    D3DLOCKED_RECT lock{};
    if(FAILED(table->LockRect(0,&lock,nullptr,0))){tables.erase(info);return nullptr;}
    for(int row=0;row<256;row++) {
        DWORD* line=reinterpret_cast<DWORD*>(static_cast<unsigned char*>(lock.pBits)+row*lock.Pitch);
        line[0]=0;line[1]=info;
    }
    table->UnlockRect(0);
    return table.Get();
}

// A local custom texture replaces the effect's built-in texture only when the effect has one; the
// built-in texture is drawn while the custom one loads or if it fails.
inline bool Bind(IDirect3DDevice9* device,const PaletteData::SuperShadow& effect,const std::string& localTexture) {
    IDirect3DTexture9* overlay=nullptr;
    if(!effect.texture.empty() && !localTexture.empty())overlay=LocalTextures::Texture(device,localTexture);
    if(!overlay)overlay=Texture(device,effect.texture);
    if(!effect.texture.empty() && !overlay)return false;
    double spread=0;
    if(effect.rainbowTrail && alphaRegister>=0) {
        float alpha[4]{};
        if(SUCCEEDED(device->GetPixelShaderConstantF(alphaRegister,alpha,1)) && alpha[0]>=0 && alpha[0]<=1)
            spread=(alpha[0]-0.14)*288.0/0.84;
    }
    const bool hue=effect.rainbowTrail || effect.hueDegrees!=0 || effect.hueSpeed!=0;
    IDirect3DTexture9* table=Table(device,overlay!=nullptr,hue);
    if(!table)return false;
    if(!epoch)epoch=GetTickCount64();
    const double seconds=(GetTickCount64()-epoch)/1000.0;
    const double radians=(spread+effect.hueDegrees+effect.hueSpeed*seconds)*3.14159265358979/180.0;
    // Trail registers: c4 feature columns, c5 anchor mode (world), c6 tint row, c7 blend, c8 anchor.
    const float constants[20]={0.25f,0.75f,0,0, 0,0,0,0, effect.tintBand/255.0f,0,0,0, float(effect.blend),0,0,0, 0,0,0,0};
    const float hueValues[8]={static_cast<float>(cos(radians)),0,0,0,static_cast<float>(sin(radians)),0,0,0};
    return SUCCEEDED(device->SetTexture(2,table)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_MINFILTER,D3DTEXF_POINT)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_MAGFILTER,D3DTEXF_POINT)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
        SUCCEEDED(device->SetSamplerState(2,D3DSAMP_SRGBTEXTURE,FALSE)) &&
        SUCCEEDED(device->SetTexture(3,overlay)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_MINFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_MIPFILTER,D3DTEXF_NONE)) &&
        SUCCEEDED(device->SetSamplerState(3,D3DSAMP_SRGBTEXTURE,FALSE)) &&
        SUCCEEDED(device->SetPixelShaderConstantF(4,constants,5)) &&
        SUCCEEDED(device->SetPixelShaderConstantF(9,hueValues,2));
}
}

// Called from the editor tick (render thread) with every slot's live shadow colors and effect.
void Update(const std::array<SlotInput,6>& input) {
    using namespace detail;
    bool changed=false;
    for(size_t i=0;i<input.size();i++) {
        const auto& a=slots[i];const auto& b=input[i];
        if(a.present!=b.present || a.shadow1!=b.shadow1 || a.shadow2!=b.shadow2 || a.effect!=b.effect || a.localTexture!=b.localTexture)changed=true;
    }
    if(!changed)return;
    slots=input;
    owners.clear();
    anyEffect=false;sharedConflict=false;
    for(const auto& slot:slots)if(slot.present && slot.effect)anyEffect=true;
    for(size_t i=0;i<slots.size();i++)for(size_t j=i+1;j<slots.size();j++) {
        const auto& a=slots[i];const auto& b=slots[j];
        if(a.present && b.present && a.shadow1==b.shadow1 && a.shadow2==b.shadow2 &&
           (a.effect!=b.effect || a.localTexture!=b.localTexture))sharedConflict=true;
    }
}
bool SharedShadowConflict(){return detail::sharedConflict;}

void Clear() {
    using namespace detail;
    slots={};anyEffect=false;sharedConflict=false;owners.clear();
}

// Device reset or loss: release every GPU resource this module created.
void ReleaseDevice() {
    using namespace detail;
    owners.clear();trailShaders.clear();textures.clear();tables.clear();
}

std::string TextureError(const std::string& name) {
    const auto found=detail::failures.find(name);
    return found==detail::failures.end()?std::string():found->second;
}

template<class Draw>
HRESULT Run(IDirect3DDevice9* device,Draw draw) {
    using namespace detail;
    if(!anyEffect || !IsTrailShader(device))return draw();
    ComPtr<IDirect3DBaseTexture9> palette;
    if(FAILED(device->GetTexture(1,palette.GetAddressOf())) || !palette)return draw();
    const auto& owner=ResolveOwner(palette.Get());
    if(!owner.effect)return draw();
    // Save exactly what Bind sets: s2/s3 textures and sampler states, c4-c8 and c9-c10.
    DrawStateSnapshot state(device);
    if(!state.Texture(2) || !state.Texture(3) || !state.Samplers(2) || !state.Samplers(3) ||
       !state.PixelConstants(4,5) || !state.PixelConstants(9,2))return draw();
    if(!Bind(device,*owner.effect,owner.localTexture)){state.Restore();return draw();}
    const auto result=draw();
    state.Restore();
    return result;
}
}
