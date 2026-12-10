#pragma once
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// Numeric battle-stat conditions (schema 10): health, meter, undizzy and combo count compared
// with a number the author enters. Portable values only; where the game keeps each stat is in
// BattleStatLayout below and is never written to a palette file.
//
// Units (what `value` means in the file and in the editor):
//   hp      percent of the fighter's maximum health, 0-100
//   meter   tenths of a super-meter bar, 0-50 (25 = 2.5 bars); team meter
//   undizzy undizzy points as the game counts them, 0-999
//   combo   hits in the current combo, 0-999
// Subject: "self" is the palette's own fighter (its team, for meter); "opponent" is the other
// team's point fighter (its team, for meter). Combo is counted on the fighter being hit, so
// "self" is the combo this fighter's team is landing on the opposing point and "opponent" is
// the combo landing on this fighter.
namespace PaletteData {
struct StatCondition {
    std::string stat;
    std::string subject="self";
    std::string compare=">=";
    int value=0;
    bool operator==(const StatCondition&) const=default;
};
struct BattleStatDefinition {
    const char* id;
    const char* label;
    const char* unit;      // shown after the number in the editor
    int minimum,maximum;   // domain of `value`
    int scale;             // file units per displayed unit (10 for meter tenths)
    bool capped;           // the game never exceeds `maximum`
    const char* selfLabel;
    const char* opponentLabel;
    const char* note;
};
inline const std::vector<BattleStatDefinition>& BattleStats() {
    static const std::vector<BattleStatDefinition> stats={
        {"hp","Health","%",0,100,1,true,"Own health","Opponent's health",
            "Percent of maximum health. The opponent is the other team's point fighter."},
        {"meter","Meter","bars",0,50,10,true,"Own team meter","Opponent team meter",
            "Super meter, in bars (0-5). Meter is shared by a team."},
        {"undizzy","Undizzy","points",0,999,1,false,"Undizzy on own fighter","Undizzy on opponent",
            "Undizzy built up by combos on that fighter (+15/+20/+30 per light/medium/heavy hit). It decays once the combo ends; a counter hit lowers it."},
        {"combo","Combo count","hits",0,999,1,false,"Combo landed on opponent","Combo landed on own fighter",
            "Hits in the current combo, counted on the fighter being hit. The opponent is the other team's point fighter."},
    };
    return stats;
}
inline const BattleStatDefinition* FindBattleStat(const std::string& id) {
    for(const auto& stat:BattleStats())if(id==stat.id)return &stat;
    return nullptr;
}
inline const std::vector<std::string>& StatComparisons() {
    static const std::vector<std::string> values={">=","<=",">","<","==","!="};
    return values;
}
inline bool KnownStatComparison(const std::string& compare) {
    for(const auto& value:StatComparisons())if(value==compare)return true;
    return false;
}
inline void ValidateStatCondition(const StatCondition& condition) {
    const auto stat=FindBattleStat(condition.stat);
    if(!stat)throw std::runtime_error("Unknown battle stat.");
    if(condition.subject!="self" && condition.subject!="opponent")throw std::runtime_error("Battle stat subject must be self or opponent.");
    if(!KnownStatComparison(condition.compare))throw std::runtime_error("Unsupported battle stat comparison.");
    if(condition.value<stat->minimum || condition.value>stat->maximum)throw std::runtime_error(std::string(stat->label)+" value is out of range.");
    // A comparison that can never hold, or always holds, is a mistake rather than a trigger.
    if((condition.compare=="<" && condition.value<=stat->minimum) || (condition.compare==">" && stat->capped && condition.value>=stat->maximum))
        throw std::runtime_error("This comparison can never be true.");
    if((condition.compare==">=" && condition.value<=stat->minimum) || (condition.compare=="<=" && stat->capped && condition.value>=stat->maximum))
        throw std::runtime_error("This comparison is always true; use an always-on link instead.");
}
// `sample` is in file units (percent, meter tenths, points, hits). Non-finite samples never hold.
inline bool StatConditionHolds(const StatCondition& condition,double sample) {
    if(!std::isfinite(sample))return false;
    const double v=condition.value;
    if(condition.compare==">=")return sample>=v;
    if(condition.compare=="<=")return sample<=v;
    if(condition.compare==">")return sample>v;
    if(condition.compare=="<")return sample<v;
    if(condition.compare=="==")return sample==v;
    if(condition.compare=="!=")return sample!=v;
    return false;
}
// True when no sample can satisfy both conditions, so their rules may share bands and shades.
// Conditions on different stats or subjects are never exclusive. Truth only changes at whole
// numbers, so testing every whole number and every midpoint in (and just past) the domain is exact.
inline bool StatConditionsExclusive(const StatCondition& a,const StatCondition& b) {
    if(a.stat!=b.stat || a.subject!=b.subject)return false;
    const auto stat=FindBattleStat(a.stat);if(!stat)return false;
    for(int whole=stat->minimum;whole<=stat->maximum+1;++whole)
        for(double point:{double(whole),whole-0.5})
            if(point>=stat->minimum && StatConditionHolds(a,point) && StatConditionHolds(b,point))return false;
    return true;
}
inline std::string StatConditionLabel(const StatCondition& condition) {
    const auto stat=FindBattleStat(condition.stat);if(!stat)return "Unknown battle stat";
    std::string number=std::to_string(condition.value/stat->scale);
    if(stat->scale!=1 && condition.value%stat->scale)number+="."+std::to_string(condition.value%stat->scale);
    return std::string(condition.subject=="self"?stat->selfLabel:stat->opponentLabel)+" "+condition.compare+" "+number+" "+stat->unit;
}

// Where build 26588330 keeps each stat. Evidence: docs/BATTLE-STAT-INVESTIGATION.md (the
// same reads the ReplayLab mod makes every tick in its CombatCapture::ReadFrame). Every stat
// lives on the fighter entity (match root +0x1D4 + 4*slot, the same slot as the actor table at
// +0x5E8). A stat whose `located` is false is not offered for live rules: the editor says so
// and Apply refuses it, so nothing reads an unverified address.
struct BattleStatField {
    bool located=false;
    int offset=0;           // field of the fighter entity
    bool isFloat=true;
    bool teamMaximum=false; // team stat: the highest value among the subject team's fighters
    bool received=false;    // counted on the fighter being hit: "self" reads the opposing point
    int maxPointer=-1;      // maximum at *(entity+maxPointer)+maxOffset (health), or -1
    int maxOffset=0;
    double rawPerUnit=1;    // raw value per file unit (meter: 10 raw = a tenth of a bar)
    double rawCap=-1;       // raw values above this (up to 1.25x) read as the cap; -1 none
    bool negativeIsZero=false; // a negative raw value reads as 0 (undizzy after a counter hit)
};
struct BattleStatLayoutEntry { const char* stat; BattleStatField field; };
struct BattleStatLayoutTable {
    std::vector<BattleStatLayoutEntry> entries;
    int fighterTable=0x1d4;   // match root: six fighter entity pointers
    int pointSlotOffset=-1;   // match root: per team (12 bytes apart) the point fighter's slot, or -1
};
// The table is const in production; tests substitute a layout through this reference.
inline BattleStatLayoutTable& BattleStatLayout() {
    static BattleStatLayoutTable layout{{
        // health float +0x100; maximum float at definition(+0x2E8)+0x100. Below zero after a KO.
        {"hp",{true,0x100,true,false,false,0x2e8,0x100,1,-1,true}},
        // super meter float +0x108, 100 per bar, capped at 500 (briefly overshoots to ~507).
        // Shared per team: the HUD shows the fighter with the highest bar level.
        {"meter",{true,0x108,true,true,false,-1,0,10,500,false}},
        // undizzy float +0x98; copied to the incoming fighter; a counter hit pushes it negative.
        {"undizzy",{true,0x98,true,false,false,-1,0,1,-1,true}},
        // hits received in the current chain, int +0x36C on the fighter being hit.
        {"combo",{true,0x36c,false,false,true,-1,0,1,-1,false}},
    },0x1d4,0x19c};
    return layout;
}
inline const BattleStatField* FindBattleStatField(const std::string& stat) {
    for(const auto& entry:BattleStatLayout().entries)if(stat==entry.stat)return &entry.field;
    return nullptr;
}
// Whether the read needs the opposing point fighter (opponent stats, and own-team combos).
inline bool BattleStatNeedsPoint(const BattleStatField& field,const StatCondition& condition) {
    return !field.teamMaximum && ((condition.subject=="opponent")!=field.received);
}
inline bool BattleStatLocated(const StatCondition& condition) {
    const auto field=FindBattleStatField(condition.stat);
    if(!field || !field->located)return false;
    return !(BattleStatNeedsPoint(*field,condition) && BattleStatLayout().pointSlotOffset<0);
}
// Converts a raw read to file units. Nullopt for unreadable, non-finite or impossible values.
inline std::optional<double> BattleStatUnits(const BattleStatField& field,double raw,std::optional<double> maximum) {
    if(!std::isfinite(raw) || field.rawPerUnit<=0)return std::nullopt;
    if(raw<0) {if(!field.negativeIsZero)return std::nullopt;raw=0;}
    if(field.rawCap>=0 && raw>field.rawCap) {if(raw>field.rawCap*1.25)return std::nullopt;raw=field.rawCap;}
    if(field.maxPointer>=0) {
        if(!maximum || !std::isfinite(*maximum) || *maximum<=0 || raw>*maximum)return std::nullopt;
        return 100.0*raw / *maximum;
    }
    return raw/field.rawPerUnit;
}
// Reads one condition's stat for the fighter in `slot` (0-2 team one, 3-5 team two) of the
// match at `root`. word(address,out) and real(address,out) read a uint32/float and return false
// when unreadable. Never writes. Nullopt when the stat is unlocated, unreadable or out of domain.
template<class Word,class Real>
std::optional<double> ReadBattleStat(uintptr_t root,int slot,const StatCondition& condition,Word word,Real real) {
    const auto field=FindBattleStatField(condition.stat);
    const auto stat=FindBattleStat(condition.stat);
    if(!root || slot<0 || slot>=6 || !field || !stat || !BattleStatLocated(condition))return std::nullopt;
    const auto& layout=BattleStatLayout();
    const int team=slot<3?0:1,subjectTeam=condition.subject=="self"?team:1-team;
    auto entity=[&](int index)->uintptr_t {uint32_t value=0;return word(root+layout.fighterTable+4*index,value)?value:0;};
    auto raw=[&](uintptr_t address)->std::optional<double> {
        if(field->isFloat){float value=0;if(!real(address,value))return std::nullopt;return value;}
        uint32_t value=0;if(!word(address,value))return std::nullopt;return static_cast<double>(static_cast<int32_t>(value));
    };
    auto units=[&](uintptr_t fighter)->std::optional<double> {
        const auto value=raw(fighter+field->offset);if(!value)return std::nullopt;
        std::optional<double> maximum;
        if(field->maxPointer>=0) {
            uint32_t definition=0;
            if(!word(fighter+field->maxPointer,definition) || !definition)return std::nullopt;
            float top=0;if(!real(definition+field->maxOffset,top))return std::nullopt;maximum=top;
        }
        return BattleStatUnits(*field,*value,maximum);
    };
    std::optional<double> result;
    if(field->teamMaximum) {
        // Highest value among the subject team's present fighters; any bad sample fails closed.
        for(int index=subjectTeam*3;index<subjectTeam*3+3;++index) {
            const uintptr_t fighter=entity(index);if(!fighter)continue;
            const auto value=units(fighter);if(!value)return std::nullopt;
            if(!result || *value>*result)result=value;
        }
    } else {
        int index=slot;
        if(BattleStatNeedsPoint(*field,condition)) {
            const int pointTeam=1-team;uint32_t point=0;
            if(!word(root+layout.pointSlotOffset+12*pointTeam,point) || point<uint32_t(pointTeam*3) || point>=uint32_t(pointTeam*3+3))return std::nullopt;
            index=static_cast<int>(point);
        }
        const uintptr_t fighter=entity(index);
        if(!fighter)return std::nullopt;
        result=units(fighter);
    }
    if(!result || (stat->capped && *result>stat->maximum+1e-6))return std::nullopt;
    return result;
}
}
