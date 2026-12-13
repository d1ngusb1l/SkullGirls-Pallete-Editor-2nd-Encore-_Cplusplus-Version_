// Included once, by the D3D9 proxy translation unit. Interface: ColorFills.h.
// Keeps each fighter's color-fill rows painted in its palette texture (s1, 16 x 256, managed).
//
// A fixed cache bounds draw work. Managed textures can be rewritten directly by the
// game every frame. Throttle ownership scans, never the painted-row check.
#include <algorithm>
#include "ColorFills.h"

namespace ColorFills {
using Microsoft::WRL::ComPtr;

namespace detail {
inline std::array<SlotInput,6> slots;
inline bool anyRows=false;
inline std::array<bool,256> spareRows{};
struct TextureState {IDirect3DBaseTexture9* key=nullptr;ULONGLONG nextCheck=0,frame=0;int slot=-1;};
inline std::array<TextureState,64> textures{};
inline size_t replaceIndex=0;
inline ULONGLONG frame=1;
inline IDirect3DTexture9* PaletteTexture(IDirect3DBaseTexture9* base) {
    if(!base || base->GetType()!=D3DRTYPE_TEXTURE)return nullptr;
    auto* texture=static_cast<IDirect3DTexture9*>(base);D3DSURFACE_DESC desc{};
    if(FAILED(texture->GetLevelDesc(0,&desc)) || desc.Width!=16 || desc.Height!=256 ||
       desc.Format!=D3DFMT_A8R8G8B8 || desc.Pool!=D3DPOOL_MANAGED)return nullptr;
    return texture;
}
inline const DWORD* Line(const D3DLOCKED_RECT& lock,int row) {
    return reinterpret_cast<const DWORD*>(static_cast<const unsigned char*>(lock.pBits)+row*lock.Pitch);
}
// At least 90% of the slot's nonempty band rows match (as line effects), so a rainbow band or a
// live edit in progress does not lose ownership. Spare rows are past the expected rows.
inline bool Owns(const D3DLOCKED_RECT& lock,std::span<const std::array<uint32_t,16>> expected) {
    size_t rows=0,hits=0;
    for(size_t row=1;row<expected.size() && row<256;++row) {
        const auto& e=expected[row];
        if(std::all_of(e.begin(),e.end(),[](uint32_t v){return v==0;}))continue;
        ++rows;const DWORD* p=Line(lock,(int)row);bool same=true;
        for(int x=0;x<16 && same;++x)same=PaletteTextureMatch::Close(p[x],e[x]);
        if(same)++hits;
    }
    return rows>=4 && hits*10>=rows*9;
}
inline int Resolve(const D3DLOCKED_RECT& lock) {
    int match=-1;
    for(int i=0;i<static_cast<int>(slots.size());++i) {
        const auto& slot=slots[i];
        if(slot.rows.empty() || slot.expected.empty() || !Owns(lock,slot.expected))continue;
        if(match<0){match=i;continue;}
        if(!std::equal(slots[match].rows.begin(),slots[match].rows.end(),slot.rows.begin(),slot.rows.end()))return -1;   // identical palettes with different fills
    }
    return match;
}
// A spare row takes the fill's colors and its source row's alpha (opacity and lighting flag).
inline DWORD Expected(const DWORD* source,const Row& row,int x) {return (source[x]&0xff000000u)|(row.rgb[x]&0x00ffffffu);}
inline bool Painted(const D3DLOCKED_RECT& lock,std::span<const Row> rows) {
    for(const auto& row:rows) {
        const DWORD* source=Line(lock,row.band);const DWORD* target=Line(lock,row.row);
        for(int x=0;x<16;++x)if(target[x]!=Expected(source,row,x))return false;
    }
    return true;
}
inline void Paint(const D3DLOCKED_RECT& lock,std::span<const Row> rows) {
    for(const auto& row:rows) {
        const DWORD* source=Line(lock,row.band);
        auto* target=const_cast<DWORD*>(Line(lock,row.row));
        for(int x=0;x<16;++x)target[x]=Expected(source,row,x);
    }
}
}

void Update(const std::array<SlotInput,6>& input) {
    using namespace detail;
    slots=input;textures={};   // spareRows only grows until Clear: painted rows outlive their rule
    anyRows=std::any_of(slots.begin(),slots.end(),[](const SlotInput& slot){return !slot.rows.empty() && !slot.expected.empty();});
    for(const auto& slot:slots)for(const auto& row:slot.rows)if(row.row>=0 && row.row<256)spareRows[row.row]=true;
}

void Clear() {
    using namespace detail;
    slots={};anyRows=false;textures={};spareRows={};
}

bool SpareRow(int row) {return row>=0 && row<256 && detail::spareRows[row];}

inline void EndFrame(){++detail::frame;}

void ReleaseDevice() {detail::textures={};}

// Before each draw: make sure the bound palette texture's spare rows hold its slot's fills.
inline void Prepare(IDirect3DDevice9* device) {
    using namespace detail;
    if(!anyRows)return;
    ComPtr<IDirect3DBaseTexture9> base;
    if(FAILED(device->GetTexture(1,base.GetAddressOf())) || !base)return;
    TextureState* state=nullptr;
    for(auto& entry:textures)if(entry.key==base.Get()){state=&entry;break;}
    if(state && state->frame==frame)return;
    if(!state){
        state=&textures[replaceIndex++%textures.size()];
        *state={base.Get()};
    }
    state->frame=frame;
    const auto now=GetTickCount64();
    const bool recheck=now>=state->nextCheck;
    if(!recheck && state->slot<0)return;
    IDirect3DTexture9* texture=PaletteTexture(base.Get());
    if(!texture){state->slot=-1;state->nextCheck=now+100;return;}
    int slot=state->slot;
    D3DLOCKED_RECT lock{};
    if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return;
    bool paint=false;
    if(lock.pBits && lock.Pitch>=64) {
        if(recheck){state->slot=slot=Resolve(lock);state->nextCheck=now+100;}
        paint=slot>=0 && !Painted(lock,slots[slot].rows);
    }
    texture->UnlockRect(0);
    if(!paint)return;
    if(FAILED(texture->LockRect(0,&lock,nullptr,0)))return;
    if(lock.pBits && lock.Pitch>=64)Paint(lock,slots[slot].rows);
    texture->UnlockRect(0);
}
}
