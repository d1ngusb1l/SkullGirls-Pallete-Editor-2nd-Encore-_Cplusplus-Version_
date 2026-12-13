// Included once, by the D3D9 proxy translation unit. Interface: StarOutline.h.
// Star Power-style outline (see docs/SUPER-SHADOW-TRAIL.md, "Native Star Power result").
// During Annie's Star Power the game draws each fighter frame twice: first with the native
// SuperOutline pixel shader (8c95b44c6347e0ca), whose colour is lerp(gPaletteFXColor1Pct,
// gPaletteFXColor3Pct, gSuperOutline.z) masked by the sprite's alpha, then normally. Same sprite,
// palette, feature texture and vertex shader. This module reproduces that pass for any fighter
// whose outline rule is active: before the fighter's main draw it draws the same geometry once with
// the game's SuperOutline shader, shifted behind and above the fighter, then restores every state it
// changed and draws the fighter. Native capture (Dec 13): the outline pass uses the fighter's own
// gModelToWorld with only the translation moved, by about (-14,+7) world units at Star Power timer 100
// shrinking to (-9,+4) at timer 42, i.e. ~4 + 10*timer/100 back and half that up. Rules have no
// timer, so the offset shrinks from 14 to 4 units over 12 s after the rule turns on (Star Power's
// timer falls ~8 units/s). On Annie during Star Power her real timer is used instead, and the
// outline blinks on alternate ~4-frame steps once the timer is below 15, as the native one flickers
// near the end. "No offset" draws a plain 4-unit ring in eight directions instead.
//
// The SuperOutline shader object is taken from the game when it creates it (OnPixelShaderCreated);
// nothing is read from disk. The colour cycle follows the captured native values: 7 pastel stops,
// gSuperOutline.z advancing about 0.024 per frame (~0.7 s per stop). Two stops were not sampled
// (yellow and blue) and are estimates.
//
// Ownership: the main draw's palette texture (s1) is matched to slots by their palette colours,
// like line effects. A texture that matches several slots is outlined only if all of them are active.
#include <map>
#include <vector>
#include "StarOutline.h"
#include "ColorFills.h"

namespace StarOutline {
using Microsoft::WRL::ComPtr;

namespace detail {
constexpr UINT kOutlineSize=3904;
constexpr const char* kOutlineShader="8c95b44c6347e0ca";
struct Main {UINT size;const char* identity;};
constexpr Main kMainShaders[]={{10812,"4f2d54bdda78e7fd"},{11556,"f50754ec8baa626f"},{7592,"f2ea7116985d8e29"}};
constexpr float kNear=4.0f,kFar=14.0f;   // world units behind the fighter
constexpr double kShrinkSeconds=12.0;
constexpr uint32_t kStops[]={0xFF6F7A,0xFFBC6F,0xFFF06F,0x6FFF85,0x63D3FF,0x8F8FFF,0xFF9BFF};
constexpr double kStopsPerSecond=1.44;

inline std::array<SlotInput,6> slots;
inline bool anyActive=false;
inline std::array<ULONGLONG,6> activeSince{};
inline ComPtr<IDirect3DPixelShader9> outline;
using Registers=std::map<std::string,int>;          // float4 constant name -> register
inline Registers outlineRegisters;
inline std::map<IDirect3DPixelShader9*,std::optional<Registers>> mainShaders;   // nullopt = not a fighter draw
inline std::map<IDirect3DVertexShader9*,int> modelRegister;                     // gModelToWorld, -1 = absent
struct Owner {ULONGLONG checked=0;std::vector<int> slots;};
inline std::map<IDirect3DBaseTexture9*,Owner> owners;
inline ULONGLONG epoch=0;

// Float4 constants (register set 2) from a D3D9 shader's CTAB comment block.
inline Registers ConstantTable(const std::vector<unsigned char>& bytes) {
    Registers result;
    for(size_t i=0;i+32<=bytes.size();i+=4) {
        if(memcmp(bytes.data()+i,"CTAB",4))continue;
        const auto* table=bytes.data()+i+4;
        const size_t size=bytes.size()-i-4;
        auto word=[&](size_t offset){DWORD v=0;if(offset+4<=size)memcpy(&v,table+offset,4);return v;};
        const auto count=word(12),start=word(16);
        if(start>size || count>(size-start)/20)return result;
        for(size_t n=0;n<count;++n) {
            const size_t entry=start+20*n;
            const auto name=word(entry),binding=word(entry+4);
            if(name>=size || (binding&0xffff)!=2)continue;
            const auto* text=reinterpret_cast<const char*>(table+name);
            const size_t length=strnlen(text,size-name);
            if(length==size-name)continue;
            result[std::string(text,length)]=int(binding>>16);
        }
        break;
    }
    return result;
}
template<class Shader>
inline std::vector<unsigned char> Function(Shader* shader) {
    UINT size=0;
    if(!shader || FAILED(shader->GetFunction(nullptr,&size)) || !size || size>65536)return {};
    std::vector<unsigned char> bytes(size);
    if(FAILED(shader->GetFunction(bytes.data(),&size)))return {};
    return bytes;
}

inline const Registers* MainRegisters(IDirect3DPixelShader9* shader) {
    auto found=mainShaders.find(shader);
    if(found==mainShaders.end()) {
        std::optional<Registers> value;
        UINT size=0;
        if(SUCCEEDED(shader->GetFunction(nullptr,&size)))
            for(const auto& main:kMainShaders) {
                if(size!=main.size)continue;
                const auto bytes=Function(shader);
                if(!bytes.empty() && RendererTrace::Identity(bytes)==main.identity)value=ConstantTable(bytes);
                break;
            }
        found=mainShaders.emplace(shader,std::move(value)).first;
    }
    return found->second?&*found->second:nullptr;
}

inline int ModelRegister(IDirect3DVertexShader9* shader) {
    auto found=modelRegister.find(shader);
    if(found!=modelRegister.end())return found->second;
    const auto table=ConstantTable(Function(shader));
    const auto model=table.find("gModelToWorld");
    const int value=model==table.end()?-1:model->second;
    modelRegister[shader]=value;
    return value;
}

inline const std::vector<int>& ResolveOwners(IDirect3DBaseTexture9* base) {
    auto& owner=owners[base];
    const auto now=GetTickCount64();
    if(owner.checked && now-owner.checked<500)return owner.slots;
    owner.checked=now;owner.slots.clear();
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return owner.slots;
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 ||
       desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return owner.slots;
    D3DLOCKED_RECT lock{};
    if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return owner.slots;
    std::vector<std::pair<uint32_t,uint32_t>> rows;
    for(int row=1;row<256 && lock.pBits;row++) {
        const auto* p=reinterpret_cast<const DWORD*>(static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch);
        if((!(p[0]&0xffffff) && !(p[15]&0xffffff)) || ColorFills::SpareRow(row))continue;
        rows.emplace_back(p[0]&0xffffff,p[15]&0xffffff);
    }
    texture->UnlockRect(0);
    if(rows.size()<4)return owner.slots;
    for(int i=0;i<static_cast<int>(slots.size());i++) {
        const auto& slot=slots[i];
        if(!slot.present || !slot.colors)continue;
        size_t hits=0;
        for(const auto& [a,b]:rows)if(slot.colors->count(a) && slot.colors->count(b))++hits;
        if(hits*10>=rows.size()*9)owner.slots.push_back(i);
    }
    return owner.slots;
}

inline void Color(uint32_t rgb,float* out) {
    out[0]=((rgb>>16)&255)/255.0f;out[1]=((rgb>>8)&255)/255.0f;out[2]=(rgb&255)/255.0f;out[3]=0;
}
}

void OnPixelShaderCreated(IDirect3DPixelShader9* shader) {
    using namespace detail;
    UINT size=0;
    if(!shader || FAILED(shader->GetFunction(nullptr,&size)) || size!=kOutlineSize)return;
    const auto bytes=Function(shader);
    if(bytes.empty() || RendererTrace::Identity(bytes)!=kOutlineShader)return;
    auto registers=ConstantTable(bytes);
    for(auto name:{"gNormalMirrorFlipParams","gSpriteAlpha","gPaletteFXColor1Pct","gPaletteFXColor3Pct","gShaderFeatureColumns","gSuperOutline"})
        if(!registers.count(name))return;
    outline=shader;outlineRegisters=std::move(registers);
}

void Update(const std::array<SlotInput,6>& input) {
    using namespace detail;
    bool changed=false;
    for(size_t i=0;i<input.size();i++)
        if(slots[i].present!=input[i].present || slots[i].colors!=input[i].colors)changed=true;
    const auto now=GetTickCount64();
    for(size_t i=0;i<input.size();i++) {
        const bool on=input[i].present && input[i].outline.active;
        if(!on)activeSince[i]=0;
        else if(!activeSince[i])activeSince[i]=now;
    }
    slots=input;
    if(changed)owners.clear();
    anyActive=false;
    for(const auto& slot:slots)if(slot.present && slot.outline.active)anyActive=true;
}

void Clear() {
    using namespace detail;
    slots={};anyActive=false;activeSince={};owners.clear();
}

void ReleaseDevice() {
    using namespace detail;
    owners.clear();
}

template<class Draw>
HRESULT Run(IDirect3DDevice9* device,Draw draw) {
    using namespace detail;
    if(!anyActive || !outline)return draw();
    ComPtr<IDirect3DPixelShader9> pixel;
    if(FAILED(device->GetPixelShader(pixel.GetAddressOf())) || !pixel)return draw();
    const auto* main=MainRegisters(pixel.Get());
    if(!main)return draw();
    ComPtr<IDirect3DBaseTexture9> palette;
    if(FAILED(device->GetTexture(1,palette.GetAddressOf())) || !palette)return draw();
    const auto& owned=ResolveOwners(palette.Get());
    if(owned.empty())return draw();
    for(int slot:owned)if(!slots[slot].outline.active)return draw();
    ComPtr<IDirect3DVertexShader9> vertex;
    if(FAILED(device->GetVertexShader(vertex.GetAddressOf())) || !vertex)return draw();
    const int model=ModelRegister(vertex.Get());
    if(model<0)return draw();

    // Save: the pixel shader, the outline shader's six constant registers, and gModelToWorld.
    int low=255,high=0;
    for(const auto& [name,reg]:outlineRegisters){low=(std::min)(low,reg);high=(std::max)(high,reg);}
    if(high-low>=8)return draw();
    float savedPixel[32]{},savedModel[16]{};
    if(FAILED(device->GetPixelShaderConstantF(low,savedPixel,high-low+1)) ||
       FAILED(device->GetVertexShaderConstantF(model,savedModel,4)))return draw();
    // Constants copied from the fighter's own draw.
    float values[32]{};
    std::copy(std::begin(savedPixel),std::end(savedPixel),values);
    for(auto name:{"gNormalMirrorFlipParams","gSpriteAlpha","gShaderFeatureColumns"}) {
        const auto from=main->find(name);
        float value[4]{};
        if(from==main->end() || FAILED(device->GetPixelShaderConstantF(from->second,value,1)))return draw();
        std::copy(value,value+4,values+4*(outlineRegisters.at(name)-low));
    }
    if(!epoch)epoch=GetTickCount64();
    const double position=(GetTickCount64()-epoch)/1000.0*kStopsPerSecond;
    const size_t stop=static_cast<size_t>(position)%std::size(kStops);
    Color(kStops[stop],values+4*(outlineRegisters.at("gPaletteFXColor1Pct")-low));
    Color(kStops[(stop+1)%std::size(kStops)],values+4*(outlineRegisters.at("gPaletteFXColor3Pct")-low));
    const float blend[4]={0,0,static_cast<float>(position-std::floor(position)),0};
    std::copy(blend,blend+4,values+4*(outlineRegisters.at("gSuperOutline")-low));

    // gModelToWorld is uploaded with its translation in register 3 (x = [12], y = [13]; captured).
    if(savedModel[15]!=1.0f || savedModel[3]!=0.0f || savedModel[7]!=0.0f || savedModel[11]!=0.0f)return draw();
    // Behind the fighter: native P1 (unmirrored) shifts -x. A mirrored fighter shifts +x.
    float mirrored[4]{};
    const auto mirror=main->find("gMirrored");
    if(mirror!=main->end())device->GetPixelShaderConstantF(mirror->second,mirrored,1);
    const auto& activity=slots[owned.front()].outline;
    std::vector<std::pair<float,float>> shifts;
    if(activity.still) {
        for(float dx:{-1.f,0.f,1.f})for(float dy:{-1.f,0.f,1.f})if(dx || dy)shifts.emplace_back(dx*kNear,dy*kNear);
    } else {
        float offset;
        if(activity.timer>=0) {
            const float timer=(std::min)(activity.timer,100.0f);
            if(timer<15 && (GetTickCount64()/67)%2)return draw();   // native flicker near the end (~4 frames)
            offset=kNear+(kFar-kNear)*timer/100.0f;
        } else {
            const double age=(GetTickCount64()-activeSince[owned.front()])/1000.0;
            offset=kNear+(kFar-kNear)*static_cast<float>((std::max)(0.0,1.0-age/kShrinkSeconds));
        }
        shifts.emplace_back(mirrored[0]>0.5f?offset:-offset,offset/2);
    }
    bool ok=SUCCEEDED(device->SetPixelShader(outline.Get())) &&
            SUCCEEDED(device->SetPixelShaderConstantF(low,values,high-low+1));
    for(const auto& [dx,dy]:shifts) {
        if(!ok)break;
        float shifted[16];std::copy(savedModel,savedModel+16,shifted);
        shifted[12]+=dx;shifted[13]+=dy;
        ok=SUCCEEDED(device->SetVertexShaderConstantF(model,shifted,4)) && SUCCEEDED(draw());
    }
    device->SetVertexShaderConstantF(model,savedModel,4);
    device->SetPixelShaderConstantF(low,savedPixel,high-low+1);
    device->SetPixelShader(pixel.Get());
    return draw();
}
}
