#pragma once
#include <functional>
#include <optional>
#include "PaletteTextureMatch.h"
#include "../../../PalleteEditor/Data/PaletteDocument.h"

struct IDirect3DBaseTexture9;

namespace LiveOverlays {
struct Request {
    int slot;
    int palette;
    PaletteData::Overlay primary, secondary;
    PaletteTextureMatch::Rows originalColors,finalColors;
    bool uniqueOriginalColors=true;
    std::function<bool()> current;
    std::function<void()> stagePrimary;
    std::function<void()> stageMarker;
    std::function<void(const std::string&)> finish;
    std::function<bool()> active;
    std::function<PaletteTextureMatch::Rows()> currentColors;
    // Game-driven second textures (Umbrella's Hunger shaders). When set, `secondary` is
    // unused: each frame `alternate` returns the index of the enabled one, or -1 for none,
    // and the draw keeps `primary` on its own bands and the enabled one on its bands.
    std::vector<PaletteData::Overlay> alternates;
    std::function<int()> alternate;
};
inline constexpr char WaitingForDraw[]="Waiting for fighter to be visible (tag in).";
bool WatchingVisibility();
bool VisiblePalette(const PaletteTextureMatch::Rows& colors);
void RecordPalette(IDirect3DBaseTexture9* texture);
bool Busy();
bool HasActiveEffect(int slot,int palette);
void Start(Request request);
void Clear();
void Cancel();
}
