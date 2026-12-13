#pragma once
#include <string>
#include <utility>
#include <vector>
#include "LocalTextureFiles.h"

struct IDirect3DDevice9;
struct IDirect3DTexture9;

// Custom textures from the local custom-textures folder: an explicit, off-by-default advanced
// option. A choice is stored per character, palette number and target (overlay, line effects or the
// super-shadow trail) in memory and optional companion files, never in a palette file. It replaces the
// palette's built-in texture on this PC only; the built-in texture stays what is saved and shared.
//
// Every function runs on the render thread. Files are listed, decoded and uploaded on a worker thread; the
// draw path only looks up textures that are ready.
// Implementation: LocalTextures.inl (D3D9 proxy translation unit).
namespace LocalTextures {
using LocalTextureFiles::Target;

bool Enabled();
unsigned Generation();
using Choices=std::map<Target,std::string>;
Choices Snapshot(const std::string& character,int palette);
void Replace(const std::string& character,int palette,const Choices& choices,unsigned generation);
// Turning the option off removes every choice and releases every loaded texture.
void SetEnabled(bool enabled);
bool HasBindings();
// Texture name chosen for a character's palette number (0-based), or empty.
std::string Binding(const std::string& character,int palette,Target target);
// An empty name clears the choice and releases its texture when nothing else uses it.
void SetBinding(const std::string& character,int palette,Target target,const std::string& name);
// Removes every choice and releases every loaded texture; the option stays on.
void ClearAll();

// Folder listing, refreshed on a worker thread.
void Rescan();
struct Catalog {
    bool scanning=false;
    std::string error;
    std::vector<std::string> names;
    std::vector<std::pair<std::string,std::string>> skipped;
};
const Catalog& Available();
std::filesystem::path Folder();
// "Ready", "Loading", an error message, or empty when the texture has not been requested yet.
std::string Status(const std::string& name);

// Draw path: the texture if it is ready, else nullptr (the caller keeps its built-in texture).
// Starts loading on first use; never reads files on this thread.
IDirect3DTexture9* Texture(IDirect3DDevice9* device,const std::string& name);
// Device reset or loss: release GPU textures (they reload from the folder when next drawn).
void ReleaseDevice();
}
