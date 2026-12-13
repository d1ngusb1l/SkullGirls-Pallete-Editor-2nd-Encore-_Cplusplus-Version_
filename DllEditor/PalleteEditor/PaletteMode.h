#pragma once
#include "../../PalleteEditor/Data/PaletteDocument.h"
#include <utility>

namespace PaletteMode {
// Preserve exactly the color fields. Do not activate even a legacy hue cycle.
inline PaletteData::Document ColorsOnly(PaletteData::Document source) {
    PaletteData::Document colors;
    colors.character=std::move(source.character);
    colors.colors=std::move(source.colors);
    colors.lineColor=source.lineColor;
    colors.shadow1=source.shadow1;
    colors.shadow2=source.shadow2;
    colors.legacy=true;
    return colors;
}
}
