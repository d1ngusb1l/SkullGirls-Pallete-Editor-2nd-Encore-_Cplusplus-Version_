#pragma once
#include <array>
#include <memory>
#include "LineEffects.h"

// Star Power-style outline: while a fighter's outline rule is active, the DLL draws the game's own
// SuperOutline pass (the colour-cycling outline Annie gets during Star Power) behind that fighter.
// Implementation and draw hook: StarOutline.inl (D3D9 proxy only).
namespace StarOutline {
struct Activity {
    bool active=false;   // an outline rule holds for this fighter
    bool still=false;    // "No offset": a plain ring around the fighter
    float timer=-1;      // Annie's Star Power timer (100 to 0) while her install is on, else -1
};
struct SlotInput {
    bool present=false;
    std::shared_ptr<const LineEffects::ColorSet> colors;   // the slot's palette colours, for draw ownership
    Activity outline;
};
// Render thread, every frame.
void Update(const std::array<SlotInput,6>& input);
void Clear();
void ReleaseDevice();
}
