#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "../../../PalleteEditor/Data/PaletteDocument.h"

// Line effects on the fighter's own draws. Implementation and draw hook: LineEffects.inl (D3D9 proxy only).
namespace LineEffects {
using ColorSet=std::set<uint32_t>;   // RGB of the slot's palette colors, in both red/blue byte orders
// A transformation rule with its own line effect. The rule is active for a fighter when the game's
// group-data texture redirects `source` to `destination` at one of the rule's shades.
struct RuleInput {
    int source=0,destination=0,shadeMask=0;
    PaletteData::LineEffects effect;
    bool operator==(const RuleInput&) const=default;
};
using RuleList=std::vector<RuleInput>;
struct SlotInput {
    bool present=false;
    std::shared_ptr<const ColorSet> colors;   // replaced only when the slot's palette colors change
    std::optional<PaletteData::LineEffects> effect;   // base effect
    std::shared_ptr<const RuleList> rules;                     // first active rule wins over the base
    std::string primary,secondary;
    std::string localTexture;                         // custom texture drawn instead of any built-in line texture (this PC only)
};
// Render thread: every slot's palette colors and applied line effect.
void Update(const std::array<SlotInput,6>& input);
void Clear();
void ReleaseDevice();
// Why line effects cannot be drawn (missing or rejected shader files), or empty.
std::string ShaderError();
std::string TextureError(const std::string& name);
}
