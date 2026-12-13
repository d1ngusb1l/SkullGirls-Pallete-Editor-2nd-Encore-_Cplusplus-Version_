#pragma once
#include <string>
#include <vector>
#include "CharacterMoves.h"
#include "CharacterResources.h"

// "Misc" trigger section: conditions that are neither a general tag, a plain move pick
// nor a meter-like resource. Each entry is a named shortcut onto an existing, validated
// predicate provider, so it adds no schema, native code or per-frame work:
//   - misc character resources (CharacterResource::misc) list their values here;
//   - move-backed entries below select a catalogued character move.
// To add a condition, add a misc resource or a row here; the UI picks it up.
namespace PaletteData {
struct MiscMoveCondition {
    const char* character;
    const char* label;
    const char* moveId;   // must name a catalogued move of `character`
    const char* note;
};
inline const std::vector<MiscMoveCondition>& MiscMoveConditions() {
    static const std::vector<MiscMoveCondition> conditions={
        // Replay-log lead: Napalm Pillar (Quake, anims 183-185) is when tear helpers flip
        // their own 0xFD/0xFE 0 -> 1 -> 0. Helper state is outside the fighter's entity,
        // so the trigger follows Parasoul's detonating move instead.
        {"Parasoul","Tear detonation (Napalm Pillar)","parasoul/quake",
            "Active while Parasoul performs Napalm Pillar, which detonates her tears. Tears set off another way (for example by a Tear Shot) are not covered."},
    };
    return conditions;
}
inline const MiscMoveCondition* FindMiscMoveCondition(const std::string& moveId) {
    for(const auto& condition:MiscMoveConditions())if(moveId==condition.moveId)return &condition;
    return nullptr;
}
inline bool HasMiscConditions(const std::string& character) {
    for(const auto& resource:CharacterResources())if(resource.misc && character==resource.character)return true;
    for(const auto& condition:MiscMoveConditions())if(character==condition.character)return true;
    return false;
}
}
