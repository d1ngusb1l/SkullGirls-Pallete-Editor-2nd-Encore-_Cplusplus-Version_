// Included once, by the D3D9 proxy translation unit. Interface: LocalTextures.h.
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include "LocalTextures.h"
#include "../Files/Config.h"

namespace LocalTextures {
using Microsoft::WRL::ComPtr;

namespace detail {
inline constexpr char SettingsKey[]="localTextures";

// Shared with worker threads. A worker stores its result only if its request is still wanted,
// so a cleared or superseded request never leaves decoded pixels behind.
struct Shared {
    std::mutex mutex;
    unsigned next=0;
    std::map<std::string,unsigned> wanted;   // texture name -> current request token
    struct Result {ComPtr<IDirect3DTexture9> texture;std::string error;};
    std::map<std::string,Result> done;
    unsigned scanToken=0;
    std::optional<LocalTextureFiles::Scan> scan;
    std::string scanError;
    bool scanDone=false;
};
inline std::shared_ptr<Shared> shared=std::make_shared<Shared>();

// Render thread only.
inline unsigned generation=0;
inline bool loaded=false;
inline LocalTextureFiles::Settings settings;
inline Catalog catalog;
inline bool scanRequested=false;
inline std::set<std::string> pending;                        // decode in flight
inline std::map<std::string,ComPtr<IDirect3DTexture9>> textures;
inline std::map<std::string,std::string> errors;

inline std::string Key(const std::string& name){return LocalTextureFiles::Lower(name);}

inline void EnsureLoaded() {
    if(loaded)return;
    loaded=true;
    const auto value=config::get_json(SettingsKey,nlohmann::json::object());
    settings=LocalTextureFiles::FromJson(value);
    if(value.contains("bindings"))config::set_local_textures(settings.enabled?nlohmann::json{{"enabled",true}}:nlohmann::json(nullptr));
}
inline void Save() {config::set_local_textures(settings.enabled?nlohmann::json{{"enabled",true}}:nlohmann::json(nullptr));}

inline void Forget(const std::string& name) {
    const auto key=Key(name);
    textures.erase(key);errors.erase(key);pending.erase(key);
    std::lock_guard lock(shared->mutex);
    shared->wanted.erase(key);shared->done.erase(key);
}
inline void ForgetAll() {
    textures.clear();errors.clear();pending.clear();
    std::lock_guard lock(shared->mutex);
    shared->wanted.clear();shared->done.clear();
}
inline bool InUse(const std::string& name) {
    for(const auto& [key,value]:settings.bindings)if(Key(value)==Key(name))return true;
    return false;
}

inline ComPtr<IDirect3DTexture9> Upload(IDirect3DDevice9*,const LocalTextureFiles::Image&);
inline void Request(IDirect3DDevice9* device,const std::string& name) {
    const auto key=Key(name);
    if(pending.count(key))return;
    pending.insert(key);
    unsigned token;
    {std::lock_guard lock(shared->mutex);token=++shared->next;shared->wanted[key]=token;}
    std::thread([state=shared,folder=Folder(),name,key,token,gpu=ComPtr<IDirect3DDevice9>(device)]() {
        Shared::Result result;
        try {
            auto image=LocalTextureFiles::Load(folder,name);
            {
                std::lock_guard lock(state->mutex);
                auto it=state->wanted.find(key);
                if(it==state->wanted.end() || it->second!=token)return;
            }
            result.texture=Upload(gpu.Get(),image);
        }
        catch(const std::exception& e) {result.error=e.what();}
        catch(...) {result.error="Could not load the texture.";}
        std::lock_guard lock(state->mutex);
        const auto wanted=state->wanted.find(key);
        if(wanted!=state->wanted.end() && wanted->second==token)state->done.insert_or_assign(key,std::move(result));
    }).detach();
}

inline ComPtr<IDirect3DTexture9> Upload(IDirect3DDevice9* device,const LocalTextureFiles::Image& image) {
    const auto format=image.format==LocalTextureFiles::Format::DXT5?D3DFMT_DXT5:D3DFMT_A8R8G8B8;
    ComPtr<IDirect3DTexture9> texture;
    if(FAILED(device->CreateTexture(image.width,image.height,1,0,format,D3DPOOL_MANAGED,texture.GetAddressOf(),nullptr)))
        throw std::runtime_error("The graphics device rejected the texture.");
    D3DLOCKED_RECT lock{};
    if(FAILED(texture->LockRect(0,&lock,nullptr,0)))throw std::runtime_error("Could not upload the texture.");
    const size_t rowBytes=image.RowBytes(),rows=image.Rows();
    if(lock.Pitch<0 || static_cast<size_t>(lock.Pitch)<rowBytes || !lock.pBits) {
        texture->UnlockRect(0);
        throw std::runtime_error("Could not upload the texture.");
    }
    for(size_t row=0;row<rows;row++)
        memcpy(static_cast<unsigned char*>(lock.pBits)+row*lock.Pitch,image.pixels.data()+row*rowBytes,rowBytes);
    if(FAILED(texture->UnlockRect(0)))throw std::runtime_error("Could not finish uploading the texture.");
    return texture;
}
}

std::filesystem::path Folder() {
    static const auto folder=[] {
        wchar_t path[32768]{};
        const auto size=GetModuleFileNameW(nullptr,path,32768);
        if(!size || size>=32768)throw std::runtime_error("Game directory unavailable.");
        return std::filesystem::path(path).parent_path()/LocalTextureFiles::FolderName;
    }();
    return folder;
}

bool Enabled() {detail::EnsureLoaded();return detail::settings.enabled;}

void SetEnabled(bool enabled) {
    using namespace detail;
    EnsureLoaded();
    if(settings.enabled==enabled)return;
    ++generation;
    settings.enabled=enabled;
    settings.bindings.clear();
    ForgetAll();
    if(!enabled) {
        catalog=Catalog{};scanRequested=false;
        std::lock_guard lock(shared->mutex);
        ++shared->scanToken;shared->scan.reset();shared->scanDone=false;shared->scanError.clear();
    }
    Save();
    if(enabled)Rescan();
}

bool HasBindings() {detail::EnsureLoaded();return detail::settings.enabled && !detail::settings.bindings.empty();}

std::string Binding(const std::string& character,int palette,Target target) {
    using namespace detail;
    EnsureLoaded();
    if(!settings.enabled)return {};
    const auto found=settings.bindings.find(LocalTextureFiles::Key{character,palette,target});
    return found==settings.bindings.end()?std::string():found->second;
}

void SetBinding(const std::string& character,int palette,Target target,const std::string& name) {
    using namespace detail;
    EnsureLoaded();
    if(!settings.enabled)throw std::runtime_error("Turn on custom textures first.");
    if(!name.empty() && !LocalTextureFiles::ValidName(name))throw std::runtime_error("Invalid custom texture name.");
    if(!LocalTextureFiles::ValidCharacter(character) || palette<0 || palette>255)throw std::runtime_error("Select a character first.");
    const LocalTextureFiles::Key key{character,palette,target};
    const auto previous=Binding(character,palette,target);
    if(name.empty())settings.bindings.erase(key);
    else {
        if(!settings.bindings.count(key) && settings.bindings.size()>=LocalTextureFiles::MaxBindings)
            throw std::runtime_error("Too many custom texture choices. Clear some first.");
        settings.bindings.insert_or_assign(key,name);
        errors.erase(Key(name));   // retry a texture that failed earlier
    }
    if(!previous.empty() && !InUse(previous))Forget(previous);
}

unsigned Generation(){return detail::generation;}

Choices Snapshot(const std::string& character,int palette) {
    Choices result;
    if(Enabled())for(const auto& [key,name]:detail::settings.bindings)
        if(key.character==character && key.palette==palette)result[key.target]=name;
    return result;
}

void Replace(const std::string& character,int palette,const Choices& choices,unsigned generation) {
    if(!Enabled() || generation!=Generation())return;
    const auto previous=Snapshot(character,palette);
    for(const auto& [target,name]:previous)
        if(!choices.count(target))SetBinding(character,palette,target,"");
    for(const auto& [target,name]:choices)SetBinding(character,palette,target,name);
}

void ClearAll() {
    using namespace detail;
    EnsureLoaded();
    ++generation;
    settings.bindings.clear();
    ForgetAll();
}

void Rescan() {
    using namespace detail;
    ForgetAll();
    unsigned token;
    {std::lock_guard lock(shared->mutex);token=++shared->scanToken;shared->scanDone=false;}
    scanRequested=true;catalog.scanning=true;
    try {std::thread([state=shared,folder=Folder(),token]() {
        std::optional<LocalTextureFiles::Scan> scan;std::string error;
        try {scan=LocalTextureFiles::ScanFolder(folder);}
        catch(const std::exception& e) {error=e.what();}
        catch(...) {error="Could not read the folder.";}
        std::lock_guard lock(state->mutex);
        if(state->scanToken!=token)return;
        state->scan=std::move(scan);state->scanError=std::move(error);state->scanDone=true;
    }).detach();}
    catch(const std::exception& e) {catalog.scanning=false;catalog.error=e.what();}
}

const Catalog& Available() {
    using namespace detail;
    if(Enabled() && !scanRequested)Rescan();
    if(catalog.scanning) {
        std::lock_guard lock(shared->mutex);
        if(shared->scanDone) {
            catalog.scanning=false;catalog.error=std::move(shared->scanError);
            if(shared->scan){catalog.names=std::move(shared->scan->names);catalog.skipped=std::move(shared->scan->skipped);}
            else {catalog.names.clear();catalog.skipped.clear();}
            shared->scan.reset();shared->scanDone=false;
        }
    }
    return catalog;
}

std::string Status(const std::string& name) {
    using namespace detail;
    const auto key=Key(name);
    if(textures.count(key))return "Ready";
    const auto error=errors.find(key);
    if(error!=errors.end())return error->second;
    return pending.count(key)?"Loading":"";
}

IDirect3DTexture9* Texture(IDirect3DDevice9* device,const std::string& name) {
    using namespace detail;
    if(name.empty() || !settings.enabled)return nullptr;
    // Callers pass lower-case names, so a ready texture is found without building a key.
    if(const auto ready=textures.find(name);ready!=textures.end())return ready->second.Get();
    const auto key=Key(name);
    const auto found=textures.find(key);
    if(found!=textures.end())return found->second.Get();
    if(errors.count(key))return nullptr;
    if(!pending.count(key)) {
        if(!InUse(name))return nullptr;
        try {Request(device,name);}
        catch(const std::exception& e) {
            Forget(name);
            errors[key]=e.what();
        }
        return nullptr;
    }
    std::optional<Shared::Result> result;
    {
        std::lock_guard lock(shared->mutex);
        const auto ready=shared->done.find(key);
        if(ready==shared->done.end())return nullptr;
        result=std::move(ready->second);
        shared->done.erase(ready);shared->wanted.erase(key);
    }
    pending.erase(key);
    try {
        if(!result->error.empty())throw std::runtime_error(result->error);
        auto texture=std::move(result->texture);
        return (textures[key]=std::move(texture)).Get();
    }catch(const std::exception& e) {errors[key]=e.what();return nullptr;}
}

void ReleaseDevice() {detail::ForgetAll();}
}
