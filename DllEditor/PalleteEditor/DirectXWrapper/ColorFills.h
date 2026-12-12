#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
#include "PaletteTextureMatch.h"

// Independent group colors ("Set colors" in a transformation rule). Implementation and draw
// hook: ColorFills.inl (D3D9 proxy only).
//
// A fill is installed natively as an ordinary redirect "band -> spare row", where the spare row
// is a palette-texture row past the palette's band count (PaletteData::AssignFillRows). The game
// keeps evaluating the rule's trigger. This module only keeps those spare rows painted with the
// fill's gradient in the owning fighter's palette texture (s1, 16 x 256).
namespace ColorFills {
struct Row {
    int band=0,row=0;                    // source band (alpha is copied from it) and spare row
    std::array<uint32_t,16> rgb{};       // gradient, same layout as PaletteTextureMatch::Build
    bool operator==(const Row&) const=default;
};
struct SlotInput {
    // Expected band rows of the slot's palette texture, used to find which texture is its own.
    std::shared_ptr<const PaletteTextureMatch::Rows> expected;
    std::vector<Row> rows;               // empty: nothing to paint for this slot
    bool operator==(const SlotInput&) const=default;
};
// Render thread. Update only when the input changes; Tick once per frame.
void Update(const std::array<SlotInput,6>& input);
void Tick();
void Clear();
void ReleaseDevice();
// True when some slot paints this palette-texture row. Palette ownership checks that scan every
// row (line effects) skip these, since their colors are not among the slot's palette colors.
bool SpareRow(int row);
}
