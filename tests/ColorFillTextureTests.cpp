// Portable D3D9 test double. Compile with C++20.
#include <cassert>
#include <cstdint>
#include <array>
using DWORD=uint32_t;
using ULONGLONG=uint64_t;
static ULONGLONG ticks=1;
ULONGLONG GetTickCount64(){return ticks;}
constexpr int D3DRTYPE_TEXTURE=1,D3DFMT_A8R8G8B8=2,D3DPOOL_MANAGED=3,D3DLOCK_READONLY=4;
bool FAILED(int result){return result<0;}
struct D3DSURFACE_DESC {int Width=16,Height=256,Format=D3DFMT_A8R8G8B8,Pool=D3DPOOL_MANAGED;};
struct D3DLOCKED_RECT {int Pitch;void* pBits;};
struct IDirect3DBaseTexture9 {int GetType(){return D3DRTYPE_TEXTURE;}};
struct IDirect3DTexture9:IDirect3DBaseTexture9 {
    std::array<DWORD,20> pixels[256]{}; // padded pitch
    int reads=0,writes=0;
    int GetLevelDesc(int,D3DSURFACE_DESC*){return 0;}
    int LockRect(int,D3DLOCKED_RECT* lock,void*,int flags){
        if(flags==D3DLOCK_READONLY)++reads;else ++writes;
        *lock={sizeof(pixels[0]),pixels};return 0;
    }
    void UnlockRect(int){}
};
struct IDirect3DDevice9 {
    IDirect3DTexture9 texture;
    int GetTexture(int stage,IDirect3DBaseTexture9** result){
        assert(stage==1);*result=&texture;return 0;
    }
};
namespace Microsoft::WRL {
template<class T> struct ComPtr {
    T* pointer=nullptr;
    T** GetAddressOf(){return &pointer;}
    T* Get(){return pointer;}
    explicit operator bool()const{return pointer!=nullptr;}
};
}
#include "../DllEditor/PalleteEditor/DirectXWrapper/ColorFills.inl"

int main(){
    using namespace ColorFills;
    IDirect3DDevice9 device;
    auto& t=device.texture;
    PaletteTextureMatch::Rows expected(5);
    for(int i=1;i<=4;++i){
        expected[i].fill(0x123456);
        t.pixels[i].fill(0x7f123456);
    }
    Row fill{2,255};fill.rgb.fill(0xff00ff00);
    std::array<SlotInput,6> input{};
    input[0]={expected,{&fill,1}};
    Update(input);
    Prepare(&device);
    assert(t.writes==1 && t.pixels[255][0]==0x7f00ff00);
    assert(t.pixels[255][16]==0 && t.pixels[2][0]==0x7f123456);
    for(int i=0;i<90;++i){++ticks;Prepare(&device);}
    assert(t.reads==1 && t.writes==1);
    ticks+=100;EndFrame();Prepare(&device);
    assert(t.reads==2 && t.writes==1);
    // Training rewrites the spare row one frame later, before the ownership timeout.
    t.pixels[255].fill(0xff000000);
    ticks+=16;EndFrame();Prepare(&device);
    assert(t.writes==2 && t.pixels[255][15]==0x7f00ff00);
    t.pixels[2][0]=0xff123456;
    ReleaseDevice();Prepare(&device);
    assert(t.writes==3 && t.pixels[255][0]==0xff00ff00);
    t.pixels[1].fill(0);t.pixels[255].fill(0);
    ticks+=100;EndFrame();Prepare(&device);
    assert(t.writes==3);
    t.pixels[1].fill(0x7f123456);
    ticks+=100;
    for(int i=0;i<60;++i){
        ticks+=16;EndFrame();
        if(i%2==0)t.pixels[255].fill(0xff000000);
        const int before=t.reads;
        for(int draw=0;draw<5;++draw)Prepare(&device);
        assert(t.reads==before+1 && t.writes==4+i/2);
        assert(t.pixels[255][0]==0xff00ff00);
    }
    Clear();Prepare(&device);
    assert(!SpareRow(255) && t.writes==33);
}

