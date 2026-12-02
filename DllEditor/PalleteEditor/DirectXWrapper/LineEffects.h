#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include "../../../PalleteEditor/Data/PaletteDocument.h"

// Line effects on the fighter's own draws. Implementation and draw hook: LineEffects.inl (D3D9 proxy only).
namespace LineEffects {
using ColorSet=std::set<uint32_t>;   // RGB of the slot's palette colors, in both red/blue byte orders
struct SlotInput {
    bool present=false;
    std::shared_ptr<const ColorSet> colors;   // replaced only when the slot's palette colors change
    std::optional<PaletteData::LineEffects> effect;
};
// Render thread: every slot's palette colors and applied line effect.
void Update(const std::array<SlotInput,6>& input);
void Clear();
void ReleaseDevice();
// Why line effects cannot be drawn (missing or rejected shader files), or empty.
std::string ShaderError();
std::string TextureError(const std::string& name);
}
