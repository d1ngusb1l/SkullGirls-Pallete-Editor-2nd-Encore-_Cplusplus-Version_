#pragma once
#include <array>
#include <memory>
#include "LineEffects.h"

// Star Power-style outline: while a fighter's outline rule is active, the DLL draws the game's own
// SuperOutline pass (the colour-cycling outline Annie gets during Star Power) behind that fighter.
// Implementation and draw hook: StarOutline.inl (D3D9 proxy only).
namespace StarOutline {
struct SlotInput {
    bool present=false;
    std::shared_ptr<const LineEffects::ColorSet> colors;   // the slot's palette colours, for draw ownership
    bool active=false;                                     // an outline rule holds for this fighter
};
// Render thread, every frame.
void Update(const std::array<SlotInput,6>& input);
void Clear();
void ReleaseDevice();
}
