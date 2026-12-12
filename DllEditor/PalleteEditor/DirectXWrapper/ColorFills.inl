// Included once, by the D3D9 proxy translation unit. Interface: ColorFills.h.
// Keeps each fighter's color-fill rows painted in its palette texture (s1, 16 x 256, managed).
//
// Cost: nothing while no applied palette has a fill. Otherwise, per draw: one GetTexture and a
// map lookup; per palette texture and frame: one read-only lock of a few rows, and a write lock
// only when a painted row is missing or stale (first use, game rebuild, color or opacity edit).
// Ownership (which slot a texture belongs to) is rechecked every 250 ms, like line effects.
#include <map>
#include "ColorFills.h"

namespace ColorFills {
using Microsoft::WRL::ComPtr;

namespace detail {
inline std::array<SlotInput,6> slots;
inline bool anyRows=false;
inline std::array<bool,256> spareRows{};
inline uint64_t frame=0;
struct TextureState {uint64_t frame=0;ULONGLONG checked=0,seen=0;int slot=-1;};
inline std::map<IDirect3DBaseTexture9*,TextureState> textures;  // identity only, pruned when unused
inline ULONGLONG nextPrune=0;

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
inline bool Owns(const D3DLOCKED_RECT& lock,const PaletteTextureMatch::Rows& expected) {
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
        if(slot.rows.empty() || !slot.expected || !Owns(lock,*slot.expected))continue;
        if(match<0){match=i;continue;}
        if(slots[match].rows!=slot.rows)return -1;   // identical palettes with different fills
    }
    return match;
}
// A spare row takes the fill's colors and its source row's alpha (opacity and lighting flag).
inline DWORD Expected(const DWORD* source,const Row& row,int x) {return (source[x]&0xff000000u)|(row.rgb[x]&0x00ffffffu);}
inline bool Painted(const D3DLOCKED_RECT& lock,const std::vector<Row>& rows) {
    for(const auto& row:rows) {
        const DWORD* source=Line(lock,row.band);const DWORD* target=Line(lock,row.row);
        for(int x=0;x<16;++x)if(target[x]!=Expected(source,row,x))return false;
    }
    return true;
}
inline void Paint(const D3DLOCKED_RECT& lock,const std::vector<Row>& rows) {
    for(const auto& row:rows) {
        const DWORD* source=Line(lock,row.band);
        auto* target=const_cast<DWORD*>(Line(lock,row.row));
        for(int x=0;x<16;++x)target[x]=Expected(source,row,x);
    }
}
}

void Update(const std::array<SlotInput,6>& input) {
    using namespace detail;
    if(input==slots)return;
    slots=input;textures.clear();   // spareRows only grows until Clear: painted rows outlive their rule
    anyRows=std::any_of(slots.begin(),slots.end(),[](const SlotInput& slot){return !slot.rows.empty() && slot.expected;});
    for(const auto& slot:slots)for(const auto& row:slot.rows)if(row.row>=0 && row.row<256)spareRows[row.row]=true;
}

void Tick() {
    using namespace detail;
    ++frame;
    const auto now=GetTickCount64();
    if(now<nextPrune)return;
    nextPrune=now+1000;
    for(auto it=textures.begin();it!=textures.end();)it=now-it->second.seen>2000?textures.erase(it):std::next(it);
}

void Clear() {
    using namespace detail;
    slots={};anyRows=false;textures.clear();spareRows={};
}

bool SpareRow(int row) {return row>=0 && row<256 && detail::spareRows[row];}

void ReleaseDevice() {detail::textures.clear();}

// Before each draw: make sure the bound palette texture's spare rows hold its slot's fills.
inline void Prepare(IDirect3DDevice9* device) {
    using namespace detail;
    if(!anyRows)return;
    ComPtr<IDirect3DBaseTexture9> base;
    if(FAILED(device->GetTexture(1,base.GetAddressOf())) || !base)return;
    auto& state=textures[base.Get()];
    if(state.frame==frame)return;
    const auto now=GetTickCount64();
    state.frame=frame;state.seen=now;
    const bool recheck=!state.checked || now-state.checked>=250;
    if(!recheck && state.slot<0)return;
    IDirect3DTexture9* texture=PaletteTexture(base.Get());
    if(!texture){state.checked=now;state.slot=-1;return;}
    D3DLOCKED_RECT lock{};
    if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY)))return;
    bool paint=false;
    if(lock.pBits && lock.Pitch>=64) {
        if(recheck){state.checked=now;state.slot=Resolve(lock);}
        paint=state.slot>=0 && !Painted(lock,slots[state.slot].rows);
    }
    texture->UnlockRect(0);
    if(!paint)return;
    if(FAILED(texture->LockRect(0,&lock,nullptr,0)))return;
    if(lock.pBits && lock.Pitch>=64)Paint(lock,slots[state.slot].rows);
    texture->UnlockRect(0);
}
}
