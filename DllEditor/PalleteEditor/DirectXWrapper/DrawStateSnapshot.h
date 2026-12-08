#pragma once
// Saves and restores only the device states an effect changes around one draw.
// The effects used to capture and apply a D3DSBT_ALL state block for every affected draw, which
// copies the whole device state (every sampler, texture stage, render state and shader constant)
// twice per draw. Each effect only touches a handful of textures, samplers, pixel-shader constants
// and the pixel shader, so saving those is equivalent and far cheaper.
//
// Usage: save every state the effect will set; if any save fails, do not change the device and
// draw normally. After the draw, call Restore().
#include <array>
#include <cstddef>
#include <d3d9.h>
#include <wrl/client.h>

class DrawStateSnapshot {
public:
    explicit DrawStateSnapshot(IDirect3DDevice9* device):device(device) {}
    DrawStateSnapshot(const DrawStateSnapshot&)=delete;
    DrawStateSnapshot& operator=(const DrawStateSnapshot&)=delete;

    bool Texture(DWORD stage) {
        if(textureCount>=textures.size())return false;
        auto& saved=textures[textureCount];
        saved.stage=stage;saved.value.Reset();
        if(FAILED(device->GetTexture(stage,saved.value.GetAddressOf())))return false;
        ++textureCount;return true;
    }
    bool Sampler(DWORD stage,D3DSAMPLERSTATETYPE type) {
        if(samplerCount>=samplers.size())return false;
        auto& saved=samplers[samplerCount];
        saved.stage=stage;saved.type=type;saved.value=0;
        if(FAILED(device->GetSamplerState(stage,type,&saved.value)))return false;
        ++samplerCount;return true;
    }
    // The six sampler states the effects set: address U/V, min/mag/mip filter and sRGB.
    bool Samplers(DWORD stage) {
        for(auto type:{D3DSAMP_ADDRESSU,D3DSAMP_ADDRESSV,D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER,D3DSAMP_MIPFILTER,D3DSAMP_SRGBTEXTURE})
            if(!Sampler(stage,type))return false;
        return true;
    }
    bool PixelConstants(UINT start,UINT count) {
        if(constantCount>=constants.size() || count==0 || count>kMaxConstantRegisters)return false;
        auto& saved=constants[constantCount];
        saved.start=start;saved.count=count;
        if(FAILED(device->GetPixelShaderConstantF(start,saved.values.data(),count)))return false;
        ++constantCount;return true;
    }
    bool PixelShader() {
        shader.Reset();
        if(FAILED(device->GetPixelShader(shader.GetAddressOf())))return false;
        shaderSaved=true;return true;
    }
    void Restore() {
        if(shaderSaved)device->SetPixelShader(shader.Get());
        for(std::size_t i=constantCount;i-->0;)device->SetPixelShaderConstantF(constants[i].start,constants[i].values.data(),constants[i].count);
        for(std::size_t i=samplerCount;i-->0;)device->SetSamplerState(samplers[i].stage,samplers[i].type,samplers[i].value);
        for(std::size_t i=textureCount;i-->0;)device->SetTexture(textures[i].stage,textures[i].value.Get());
    }

private:
    static constexpr UINT kMaxConstantRegisters=8;
    struct SavedTexture {DWORD stage=0;Microsoft::WRL::ComPtr<IDirect3DBaseTexture9> value;};
    struct SavedSampler {DWORD stage=0;D3DSAMPLERSTATETYPE type=D3DSAMP_ADDRESSU;DWORD value=0;};
    struct SavedConstants {UINT start=0,count=0;std::array<float,4*kMaxConstantRegisters> values{};};
    IDirect3DDevice9* device;
    std::array<SavedTexture,4> textures;std::size_t textureCount=0;
    std::array<SavedSampler,16> samplers;std::size_t samplerCount=0;
    std::array<SavedConstants,2> constants;std::size_t constantCount=0;
    Microsoft::WRL::ComPtr<IDirect3DPixelShader9> shader;bool shaderSaved=false;
};
