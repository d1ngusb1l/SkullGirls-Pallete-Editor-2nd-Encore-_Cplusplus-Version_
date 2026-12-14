#pragma once
#include <json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include "BattleStats.h"
#include "BeowulfHype.h"
#include "CharacterMoves.h"
#include "CharacterResources.h"

// Combined and toggle rule conditions (palette schema 9).
//
// A rule's existing trigger (tag, Hype level, move or character resource) is its
// primary condition. `conditions` adds more that must all hold at the same time.
// Natively they are one linked comparison chain, which the game evaluates as AND.
//
// A toggle latches: it switches on when every start condition holds and off when
// every stop condition holds; stop wins when both hold. The game's predicates
// cannot keep state, so the DLL evaluates start/stop at the appearance evaluator
// entry and writes the latched 1/0 into a gate node it owns, as for Black Dahlia's
// next round. The rule is active while the latch is on and its other conditions hold.
namespace PaletteData {
inline bool SupportedTag(const std::string& tag) {
    // The V1 file schema explicitly pins the currently supported native tags.
    for(auto value:{"SUPER","ATTACK","NORMAL","SPECIAL","HITSTUN","BLOCKSTUN","BLOCKING","PUSHBLOCK","KNOCKDOWN",
        "TAUNT","THROW","STANDING","CROUCHING","IDLE","DASH","AIRDASH","JUMP","JUMPING","DOUBLEJUMP","SUPERJUMP",
        "ASSIST","BURST","OTG","WALLBOUNCE","DEAD"}) if(tag==value) return true;
    return false;
}
// Exactly one field is set. New providers add a field here, a case to each function
// below, and (if the DLL computes them) a case to EvaluateCondition.
struct Condition {
    std::string tag;
    int hypeLevel=-1;
    std::string moveId;
    std::string resourceId;
    int resourceValue=-1;
    std::optional<StatCondition> stat;
    bool operator==(const Condition&) const=default;
};
struct Toggle {
    std::vector<Condition> start,stop;
    bool operator==(const Toggle&) const=default;
};
constexpr size_t MaxRuleConditions=4;
inline Condition TagCondition(const std::string& tag){Condition c;c.tag=tag;return c;}
inline Condition HypeCondition(int level){Condition c;c.hypeLevel=level;return c;}
inline Condition MoveCondition(const std::string& id){Condition c;c.moveId=id;return c;}
inline Condition ResourceCondition(const std::string& id,int value){Condition c;c.resourceId=id;c.resourceValue=value;return c;}
inline Condition StatTrigger(const StatCondition& stat){Condition c;c.stat=stat;return c;}
inline int ConditionFields(const Condition& c) {
    return int(c.stat.has_value())+int(!c.tag.empty())+int(c.hypeLevel!=-1)+int(!c.moveId.empty())+int(!c.resourceId.empty() || c.resourceValue!=-1);
}
// Character the condition is restricted to, or empty when any character may use it.
inline std::string ConditionCharacter(const Condition& c) {
    if(c.hypeLevel!=-1)return "Beowulf";
    if(const auto move=FindCharacterMove(c.moveId))return move->character;
    if(const auto resource=FindCharacterResource(c.resourceId))return resource->character;
    return {};
}
// Throws unless the condition is well formed and allowed for `character` (empty: skip that check).
inline void ValidateCondition(const Condition& c,const std::string& character={}) {
    if(ConditionFields(c)!=1)throw std::runtime_error("Each rule condition needs exactly one trigger.");
    if(c.stat)ValidateStatCondition(*c.stat);
    if(!c.tag.empty() && !SupportedTag(c.tag))throw std::runtime_error("Unsupported condition tag.");
    if(c.hypeLevel!=-1 && (c.hypeLevel<0 || c.hypeLevel>3))throw std::runtime_error("Unsupported Beowulf Hype level.");
    if(!c.moveId.empty() && !FindCharacterMove(c.moveId))throw std::runtime_error("Unknown character move condition.");
    if(!c.resourceId.empty() || c.resourceValue!=-1) {
        const auto resource=FindCharacterResource(c.resourceId);
        if(!resource || !FindResourceValue(*resource,c.resourceValue))throw std::runtime_error("Unknown character resource or value.");
    }
    const auto owner=ConditionCharacter(c);
    if(!character.empty() && !owner.empty() && owner!=character)throw std::runtime_error("Rule condition is unsupported for this character.");
}
// Never true together, so rules guarded by them may share a source and shades.
inline bool ConditionsExclusive(const Condition& a,const Condition& b) {
    if(a.stat && b.stat)return StatConditionsExclusive(*a.stat,*b.stat);
    if(a.hypeLevel>=0 && b.hypeLevel>=0)return a.hypeLevel!=b.hypeLevel;
    if(!a.moveId.empty() && !b.moveId.empty())return ExclusiveCharacterMoves(a.moveId,b.moveId);
    if(!a.resourceId.empty() && a.resourceId==b.resourceId)return a.resourceValue!=b.resourceValue;
    return false;
}
// Toggle inputs are sampled by the synchronized DLL host.
inline bool DllEvaluable(const Condition& c) {
    if(c.stat || !c.tag.empty() || c.hypeLevel>=0 || !c.resourceId.empty())return true;
    if(FindCharacterMove(c.moveId))return true;
    return false;
}
inline bool NeedsDllHost(const Condition& c) {
    const auto resource=FindCharacterResource(c.resourceId);
    if(resource && ComputedResource(*resource))return true;
    const auto move=FindCharacterMove(c.moveId);
    return move && move->contextual;
}
// A set that must all hold at once: at most one move (its ranges multiply records),
// one tag (the tag node is placed last in the native chain) and one value per
// resource; no duplicates and no two exclusive members (the rule could never fire).
inline void ValidateConditionSet(const std::vector<Condition>& set,const char* what) {
    int moves=0,tags=0;
    for(size_t i=0;i<set.size();++i) {
        moves+=!set[i].moveId.empty();tags+=!set[i].tag.empty();
        for(size_t j=0;j<i;++j) {
            if(set[i]==set[j])throw std::runtime_error(std::string(what)+" repeats a condition.");
            if(ConditionsExclusive(set[i],set[j]) || (set[i].hypeLevel>=0 && set[j].hypeLevel>=0) || (!set[i].resourceId.empty() && set[i].resourceId==set[j].resourceId))
                throw std::runtime_error(std::string(what)+" combines values that can never hold together.");
        }
    }
    if(moves>1)throw std::runtime_error(std::string(what)+" can contain at most one move.");
    if(tags>1)throw std::runtime_error(std::string(what)+" can contain at most one animation tag.");
}
inline void ValidateToggle(const Toggle& toggle) {
    for(const auto* list:{&toggle.start,&toggle.stop}) {
        const char* what=list==&toggle.start?"Toggle start":"Toggle stop";
        if(list->empty() || list->size()>MaxRuleConditions)throw std::runtime_error(std::string(what)+" needs 1 to 4 conditions.");
        for(const auto& c:*list) {
            ValidateCondition(c);
            if(!DllEvaluable(c))throw std::runtime_error(std::string(what)+" contains an unsupported condition.");
        }
        ValidateConditionSet(*list,what);
    }
    if(std::is_permutation(toggle.start.begin(),toggle.start.end(),toggle.stop.begin(),toggle.stop.end()))throw std::runtime_error("Toggle start and stop are identical.");
}

using ConditionJson=nlohmann::json;
inline int ConditionInteger(const ConditionJson& j,int low,int high,const char* name) {
    if(!j.is_number_integer() || (j.is_number_unsigned() && j.get<uint64_t>()>(uint64_t)high))throw std::runtime_error(std::string("Invalid ")+name+".");
    const auto value=j.get<int64_t>();
    if(value<low || value>high)throw std::runtime_error(std::string(name)+" is out of range.");
    return (int)value;
}
// Same object shape as a rule's "predicate", plus the "animation-tag" provider.
inline Condition ReadCondition(const ConditionJson& j,const std::string& character) {
    if(!j.is_object() || !j.contains("provider") || !j.at("provider").is_string())throw std::runtime_error("Invalid rule condition.");
    const auto provider=j.at("provider").get<std::string>();Condition c;
    auto text=[&](const char* key){if(!j.at(key).is_string())throw std::runtime_error("Invalid rule condition.");return j.at(key).get<std::string>();};
    if(provider=="animation-tag" && j.size()==2)c.tag=text("tag");
    else if(provider=="beowulf-hype" && j.size()==2)c.hypeLevel=ConditionInteger(j.at("level"),0,3,"Beowulf Hype level");
    else if(provider=="character-move" && j.size()==2)c.moveId=text("move");
    else if(provider=="character-resource" && j.size()==3){c.resourceId=text("resource");c.resourceValue=ConditionInteger(j.at("value"),0,64,"character resource value");}
    else if(provider=="battle-stat" && j.size()==5)
        c.stat=StatCondition{text("stat"),text("subject"),text("compare"),ConditionInteger(j.at("value"),0,999,"battle stat value")};
    else throw std::runtime_error("Unsupported rule condition provider.");
    ValidateCondition(c,character);
    return c;
}
inline ConditionJson WriteCondition(const Condition& c) {
    if(c.stat)return {{"provider","battle-stat"},{"stat",c.stat->stat},{"subject",c.stat->subject},{"compare",c.stat->compare},{"value",c.stat->value}};
    if(!c.tag.empty())return {{"provider","animation-tag"},{"tag",c.tag}};
    if(c.hypeLevel>=0)return {{"provider","beowulf-hype"},{"level",c.hypeLevel}};
    if(!c.moveId.empty())return {{"provider","character-move"},{"move",c.moveId}};
    return {{"provider","character-resource"},{"resource",c.resourceId},{"value",c.resourceValue}};
}
inline std::vector<Condition> ReadConditionList(const ConditionJson& j,const std::string& character,const char* what) {
    if(!j.is_array() || j.empty() || j.size()>MaxRuleConditions)throw std::runtime_error(std::string(what)+" needs 1 to 4 conditions.");
    std::vector<Condition> result;for(const auto& entry:j)result.push_back(ReadCondition(entry,character));
    return result;
}
inline ConditionJson WriteConditionList(const std::vector<Condition>& list) {
    auto result=ConditionJson::array();for(const auto& c:list)result.push_back(WriteCondition(c));return result;
}
inline std::string ConditionLabel(const Condition& c) {
    if(c.stat)return StatConditionLabel(*c.stat);
    if(!c.tag.empty())return "Tag "+c.tag;
    if(c.hypeLevel>=0)return "Hype level "+std::to_string(c.hypeLevel);
    if(const auto move=FindCharacterMove(c.moveId))return move->label;
    if(!c.resourceId.empty())return ResourceRuleLabel(c.resourceId,c.resourceValue);
    return "Unknown condition";
}

// DLL-side reads of the evaluating fighter's own entity, for toggle start/stop. Runs inside
// the game's palette evaluator: no allocation, I/O or waiting.
// variable(id): float at entity+4*id. flag(bit): bit of the entity flag words at +0x2C4.
// Each returns nullopt when unreadable. The results match the native encodings: the
// same >=/< bounds (NaN matches nothing), the same flag bit and the same move ranges.
// helper(kind): the host's ComputedHelperCount value for HelperKinds()[kind], or nullopt.
template<class Variable,class Flag,class Helper>
std::optional<bool> EvaluateCondition(const Condition& c,Variable variable,Flag flag,Helper helper) {
    if(c.hypeLevel>=0) {
        const auto amount=variable(0x64);if(!amount)return std::nullopt;
        const auto bounds=HypeComparisons(c.hypeLevel);
        return *amount>=bounds[0].rhs && (bounds[1].opcode==0x10?*amount<bounds[1].rhs:*amount<=bounds[1].rhs);
    }
    if(!c.resourceId.empty()) {
        const auto resource=FindCharacterResource(c.resourceId);if(!resource)return std::nullopt;
        if(resource->requiredFlag>=0) {
            const auto enabled=flag(resource->requiredFlag);
            if(!enabled)return std::nullopt;
            if(*enabled!=resource->requiredFlagSet)return false;
        }
        if(resource->encoding==ResourceEncoding::Flag)return flag(resource->variable+c.resourceValue-1);
        if(resource->encoding==ResourceEncoding::ComputedHelperCount) {
            const std::optional<float> count=helper(resource->variable);if(!count)return std::nullopt;
            return ComputedResourceActive(*resource,c.resourceValue,*count);
        }
        const auto sample=variable(resource->variable);if(!sample)return std::nullopt;
        if(resource->encoding==ResourceEncoding::ComputedDigit)return ComputedResourceActive(*resource,c.resourceValue,*sample);
        // The bounds ResourceComparisons emits natively, without allocating on the evaluator path.
        const float lower=c.resourceValue*resource->scale;
        return *sample>=lower && *sample<lower+std::fabs(resource->scale);
    }
    if(const auto move=FindCharacterMove(c.moveId)) {
        if(move->contextual)return std::nullopt;
        const auto animation=variable(0x27);if(!animation)return std::nullopt;
        for(const auto& range:move->ranges)if(*animation>=(float)range.first && *animation<=(float)range.second)return true;
        return false;
    }
    return std::nullopt;
}
template<class Variable,class Flag>
std::optional<bool> EvaluateCondition(const Condition& c,Variable variable,Flag flag) {
    return EvaluateCondition(c,variable,flag,[](int)->std::optional<float>{return std::nullopt;});
}
// All hold: true; any false: false; otherwise unreadable.
template<class Variable,class Flag,class Helper>
std::optional<bool> EvaluateAll(const std::vector<Condition>& list,Variable variable,Flag flag,Helper helper) {
    bool all=true;
    for(const auto& c:list){const auto value=EvaluateCondition(c,variable,flag,helper);if(!value)return std::nullopt;all=all && *value;}
    return all;
}
template<class Variable,class Flag>
std::optional<bool> EvaluateAll(const std::vector<Condition>& list,Variable variable,Flag flag) {
    return EvaluateAll(list,variable,flag,[](int)->std::optional<float>{return std::nullopt;});
}
// Stop wins. Unreadable samples leave the latch unchanged and the caller closes its gate.
inline bool NextLatch(bool latched,bool start,bool stop){return !stop && (latched || start);}
}
