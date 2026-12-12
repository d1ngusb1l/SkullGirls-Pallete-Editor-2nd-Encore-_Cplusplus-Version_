#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

// Live helper counting for build 26588330 (evidence: docs/CHARACTER-RESOURCE-INVESTIGATION.md,
// Parasoul). Fighters and their helpers share one pool of fixed-size entity slots
// (stride 0x3EC); the six fighter entities are its first slots. A helper names its owner's
// fighter entity in the script context pointer +0x2D4. The game keeps no live count, so the
// DLL walks the pool and counts the owner's helpers of one kind, identified by variables its
// StartState writes. Reads only, a fixed number of slots, no allocation: safe for the
// evaluator hot path.
namespace PaletteData {
constexpr uintptr_t EntityStride=0x3EC;
constexpr int EntityPoolSlots=40;      // observed pool size; slots past it are not read
constexpr uintptr_t OwnerContext=0x2D4;
// A helper kind whose StartState records a spawn serial and ring slot:
//   owner.ownerSerial += 1; helper.serial = owner.ownerSerial + serialOffset;
//   helper.slot = (owner.ownerSerial - 1) mod ring.
// A pool slot counts only while these agree with the owner's current serial, which rejects
// reused or stale slots. The game retires the oldest helper as the serial moves on, so a
// helper more than `ring` spawns old cannot be live.
// A retired helper is not wiped: it stays in its slot, unchanged and owned, until the pool
// reuses the slot (about 20 s later for tears). So a slot also has to look active:
// activeFlag (dword offset) must be nonzero, and the animation at +0x9C must not be one of
// the endAnimations the helper freezes in once it has gone off.
struct HelperKind {
    int serialVariable,slotVariable,ownerSerialVariable,serialOffset,ring;
    uintptr_t activeFlag;
    std::array<int,2> endAnimations;
};
// Parasoul's set tears (child table #34): own 0x7C = owner 0x63 + 2, own 0x86 = ring slot 0-6.
// Training probe (Dec 2026): when a tear ignites, +0x9C goes 6 -> 8 (AirIgnite; 13 is
// GroundIgnite) and +0x298 goes 1 -> 0; 0.33 s later the tear stops updating and sits
// dormant with every ownership field intact.
constexpr HelperKind ParasoulTear{0x7C,0x86,0x63,2,7,0x298,{8,13}};
// Indexed by CharacterResource::variable of ComputedHelperCount resources.
struct CharacterHelperKind {const char* character;HelperKind kind;};
constexpr std::array<CharacterHelperKind,1> HelperKinds{{{"Parasoul",ParasoulTear}}};

inline std::optional<int> WholeFloat(float value,float low,float high) {
    if(!std::isfinite(value) || value<low || value>high || std::floor(value)!=value)return std::nullopt;
    return static_cast<int>(value);
}
// readWord(address, uint32_t&) and readFloat(address, float&) return false if unreadable.
// fighters: the six-slot fighter-entity table (0 = empty). Nullopt when the pool layout does
// not match the evidence (unavailable, never "zero").
template<class ReadWord,class ReadFloat>
std::optional<int> CountOwnedHelpers(const std::array<uintptr_t,6>& fighters,uintptr_t owner,const HelperKind& kind,ReadWord readWord,ReadFloat readFloat) {
    uintptr_t base=0;bool found=false;
    for(auto entity:fighters)if(entity){if(!base || entity<base)base=entity;found|=entity==owner;}
    if(!base || !found)return std::nullopt;
    for(auto entity:fighters)if(entity && ((entity-base)%EntityStride || (entity-base)/EntityStride>=EntityPoolSlots))return std::nullopt;
    float ownerSerialValue=0;
    if(!readFloat(owner+4*kind.ownerSerialVariable,ownerSerialValue))return std::nullopt;
    const auto ownerSerial=WholeFloat(ownerSerialValue,0,16777216.f);
    if(!ownerSerial)return std::nullopt;
    int count=0;
    for(int index=0;index<EntityPoolSlots;++index) {
        const uintptr_t slot=base+EntityStride*index;
        if(slot==owner)continue;
        uint32_t context=0;
        if(!readWord(slot+OwnerContext,context))return std::nullopt;
        if(context!=owner)continue;
        float serialValue=0,ringValue=0,animation=0;uint32_t active=0;
        if(!readFloat(slot+4*kind.serialVariable,serialValue) || !readFloat(slot+4*kind.slotVariable,ringValue) ||
           !readWord(slot+kind.activeFlag,active) || !readFloat(slot+0x9C,animation))return std::nullopt;
        const auto serial=WholeFloat(serialValue,static_cast<float>(kind.serialOffset+1),16777216.f),ring=WholeFloat(ringValue,0,static_cast<float>(kind.ring-1));
        if(!serial || !ring)continue;                       // another kind of helper
        const int spawn=*serial-kind.serialOffset;          // owner serial right after this spawn
        if(spawn>*ownerSerial || *ownerSerial-spawn>=kind.ring || (spawn-1)%kind.ring!=*ring)continue;
        if(!active || std::find(kind.endAnimations.begin(),kind.endAnimations.end(),static_cast<int>(animation))!=kind.endAnimations.end())continue; // gone off, dormant
        ++count;
    }
    return count;
}
}
