#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include "../../../PalleteEditor/Data/PaletteDocument.h"

// Super-shadow trail effects. Implementation and draw hook: TrailShadowEffects.inl (D3D9 proxy only).
namespace TrailShadowEffects {
struct SlotInput {
    bool present=false;
    uint32_t shadow1=0,shadow2=0;
    std::optional<PaletteData::SuperShadow> effect;
    std::string localTexture;   // custom texture drawn instead of the effect's built-in texture (this PC only)
};
// Render thread: every slot's live shadow colors and applied trail effect.
void Update(const std::array<SlotInput,6>& input);
void Clear();
void ReleaseDevice();
// True while two fighters share both shadow colors but want different trail effects.
// Trails are matched by shadow color, so neither of those trails is styled.
bool SharedShadowConflict();
// Last texture load error for a resource name, or empty.
std::string TextureError(const std::string& name);
}
