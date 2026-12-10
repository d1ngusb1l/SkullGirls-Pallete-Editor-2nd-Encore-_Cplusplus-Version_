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
// Subject: "self" is the palette's own fighter (or its team, for team stats); "opponent" is the
// other team (its point fighter, for health). For combo, "self" counts the combo this fighter's
// team is landing; "opponent" counts the combo landing on this team. For undizzy, "self" is the
// undizzy built up on this team; "opponent" is the undizzy this team has built on the other.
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
        {"undizzy","Undizzy","points",0,999,1,false,"Undizzy on own team","Undizzy on opponent",
            "Undizzy built up by the combo landing on that team. It decays once the combo ends."},
        {"combo","Combo count","hits",0,999,1,false,"Combo landed by own team","Combo landed on own team",
            "Hits in the current combo, as the on-screen counter shows; 0 when no combo is running."},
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

// Where build 26588330 keeps each stat. A stat whose `located` is false is not offered for
// live rules: the editor says so and Apply refuses it, so nothing reads an unverified address.
// Fill these from scripts/capture-battle-stats.ps1 + scripts/analyze-battle-stats.py evidence.
//   Actor: field of the fighter actor (match root +0x5E8 + 4*slot)
//   Team:  field of the match root, team 0 at `offset`, team 1 at `offset + teamStride`
struct BattleStatField {
    enum class Base { Actor, Team } base=Base::Actor;
    bool located=false;
    int offset=0,teamStride=0;
    bool isFloat=true;
    int maxOffset=-1;      // Actor only: field holding the maximum (health), or -1
    double rawPerUnit=1;   // raw value per file unit (e.g. raw meter per tenth of a bar)
};
struct BattleStatLayoutEntry { const char* stat; BattleStatField field; };
struct BattleStatLayoutTable {
    std::vector<BattleStatLayoutEntry> entries;
    int pointSlotOffset=-1;   // match root field (per team, 4 bytes apart) holding the point slot 0-2, or -1
};
// The table is const in production; tests substitute a layout through this reference.
inline BattleStatLayoutTable& BattleStatLayout() {
    static BattleStatLayoutTable layout{{
        {"hp",{BattleStatField::Base::Actor,false}},
        {"meter",{BattleStatField::Base::Team,false}},
        {"undizzy",{BattleStatField::Base::Team,false}},
        {"combo",{BattleStatField::Base::Team,false}},
    },-1};
    return layout;
}
inline const BattleStatField* FindBattleStatField(const std::string& stat) {
    for(const auto& entry:BattleStatLayout().entries)if(stat==entry.stat)return &entry.field;
    return nullptr;
}
inline bool BattleStatLocated(const StatCondition& condition) {
    const auto field=FindBattleStatField(condition.stat);
    if(!field || !field->located)return false;
    // Opponent health needs the other team's point fighter.
    return !(field->base==BattleStatField::Base::Actor && condition.subject=="opponent" && BattleStatLayout().pointSlotOffset<0);
}
// Converts a raw read to file units. Nullopt for unreadable, non-finite or impossible values.
inline std::optional<double> BattleStatUnits(const BattleStatField& field,double raw,std::optional<double> maximum) {
    if(!std::isfinite(raw) || raw<0 || field.rawPerUnit<=0)return std::nullopt;
    if(field.maxOffset>=0) {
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
    const int team=slot<3?0:1,subjectTeam=condition.subject=="self"?team:1-team;
    auto raw=[&](uintptr_t address)->std::optional<double> {
        if(field->isFloat){float value=0;if(!real(address,value))return std::nullopt;return value;}
        uint32_t value=0;if(!word(address,value))return std::nullopt;return static_cast<double>(static_cast<int32_t>(value));
    };
    std::optional<double> value,maximum;
    if(field->base==BattleStatField::Base::Team) {
        value=raw(root+field->offset+field->teamStride*subjectTeam);
    } else {
        int actorSlot=slot;
        if(condition.subject=="opponent") {
            uint32_t point=0;
            const int pointOffset=BattleStatLayout().pointSlotOffset;
            if(pointOffset<0 || !word(root+pointOffset+4*subjectTeam,point) || point>2)return std::nullopt;
            actorSlot=subjectTeam*3+static_cast<int>(point);
        }
        uint32_t actor=0;
        if(!word(root+0x5e8+4*actorSlot,actor) || !actor)return std::nullopt;
        value=raw(actor+field->offset);
        if(field->maxOffset>=0)maximum=raw(actor+field->maxOffset);
    }
    if(!value)return std::nullopt;
    const auto units=BattleStatUnits(*field,*value,maximum);
    if(!units || (stat->capped && *units>stat->maximum+1e-6))return std::nullopt;
    return units;
}
}
