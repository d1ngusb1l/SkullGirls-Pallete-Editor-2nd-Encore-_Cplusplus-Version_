#pragma once
#include "CharacterResources.h"
#include "RuleConditions.h"
#include "ToggleTags.h"
#include "HelperCount.h"
#include "BattleStats.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace PaletteData {
// One DLL-owned float gate per computed resource or battle-stat rule record. The native
// predicate compares the gate with 1.0, so 0.0 keeps the rule inactive. A gate carries a
// computed character resource (resource/value), a battle-stat condition (stat, schema 10), or
// a toggle (schema 9): no resource, it holds a rule's start/stop latch.
struct ResourceGate {
    uintptr_t address=0;
    std::string resource;
    int value=-1;
    bool state=false,known=false;
    std::optional<Toggle> toggle;
    bool latched=false;
    std::optional<StatCondition> stat;
};
struct ResourceBinding {
    uintptr_t actor=0,palette=0,headerAddress=0;
    int slot=-1,paletteIndex=-1;
    std::string character;
    std::array<unsigned char,12> header{};
    std::vector<ResourceGate> gates;
};
struct ResourceFrame {
    uintptr_t actor=0,palette=0,entity=0;
    int slot=-1,paletteIndex=-1;
    const char* character=nullptr;
    // Live helper counts by HelperKinds() index, filled by the host for this fighter.
    // Nullopt (or not filled) closes ComputedHelperCount gates.
    std::array<std::optional<int>,4> helperCounts{};
    int animation=-1;
    std::optional<std::string_view> activeMove;
};
// Computes gates at the appearance evaluator entry, immediately before the native
// predicates read them. Reads only the evaluating fighter's own entity; writes only
// caller-owned gates, and only when a value changes. Invalid samples close the gates.
class ResourceGateService {
    std::vector<ResourceBinding> bindings;
    template<class Writer>static bool Gate(ResourceGate& gate,bool value,Writer& write) {
        if(gate.known && gate.state==value)return true;
        if(!write(gate.address,value?1.f:0.f)){gate.known=false;return false;}
        gate.state=value;gate.known=true;return true;
    }
public:
    // Teardown may already have released the native graph. Do not touch its gates.
    void Suspend(int slot=-1) noexcept {
        for(auto& binding:bindings)if(slot<0 || binding.slot==slot)for(auto& gate:binding.gates)gate.known=false;
    }
    void Abandon() noexcept {bindings.clear();}
    // A gate kept at the same address (its palette was not re-applied) keeps its latch.
    void Replace(std::vector<ResourceBinding> next) {
        for(auto& binding:next) {
            if(!binding.actor || !binding.palette || !binding.headerAddress || binding.slot<0 || binding.slot>=6 || binding.paletteIndex<0 || binding.character.empty())throw std::runtime_error("Invalid resource gate binding.");
            for(auto& gate:binding.gates) {
                if(gate.toggle) {
                    if(!gate.address || !gate.resource.empty() || gate.stat)throw std::runtime_error("Invalid toggle gate.");
                    ValidateToggle(*gate.toggle);
                    for(const auto* list:{&gate.toggle->start,&gate.toggle->stop})for(const auto& condition:*list) {
                        ValidateCondition(condition,binding.character);
                        if(condition.stat && !BattleStatLocated(*condition.stat))throw std::runtime_error("Unavailable toggle stat.");
                        if(!condition.tag.empty() && (!TagsFor(binding.character).count || !ToggleTagBit(condition.tag)))
                            throw std::runtime_error("Unavailable toggle animation tag.");
                    }
                    gate.known=false;gate.latched=false;
                    for(const auto& old:bindings)for(const auto& previous:old.gates)
                        if(previous.toggle && previous.address==gate.address && previous.toggle==gate.toggle && old.actor==binding.actor &&
                           old.slot==binding.slot && old.palette==binding.palette && old.paletteIndex==binding.paletteIndex &&
                           old.character==binding.character && old.headerAddress==binding.headerAddress && old.header==binding.header)gate.latched=previous.latched;
                    continue;
                }
                if(gate.stat) {
                    ValidateStatCondition(*gate.stat);
                    if(!gate.address || !gate.resource.empty() || !BattleStatLocated(*gate.stat))throw std::runtime_error("Invalid battle stat gate.");
                    gate.known=false;continue;
                }
                const auto resource=FindCharacterResource(gate.resource);
                if(!gate.address || !resource || !ComputedResource(*resource) || resource->character!=binding.character ||
                   (resource->encoding==ResourceEncoding::ComputedHelperCount && (resource->variable<0 || resource->variable>=(int)HelperKinds.size() || binding.character!=HelperKinds[resource->variable].character)) || !FindResourceValue(*resource,gate.value))throw std::runtime_error("Invalid resource gate.");
                gate.known=false;
            }
        }
        bindings=std::move(next);
    }
    bool HasActor(uintptr_t actor,uintptr_t palette) const {
        return std::any_of(bindings.begin(),bindings.end(),[&](const auto& binding){return binding.actor==actor && binding.palette==palette;});
    }
    const std::vector<ResourceBinding>& Bindings() const {return bindings;}
    // sample(entity,variable) returns the float at entity+4*variable, or nullopt if unreadable.
    template<class Sample,class HeaderLive,class Writer>void Observe(const ResourceFrame& frame,Sample sample,HeaderLive live,Writer write) {
        Observe(frame,sample,[](uintptr_t,int)->std::optional<bool>{return std::nullopt;},live,write);
    }
    // flag(entity,bit) returns that bit of the entity flag words at +0x2C4, or nullopt if unreadable.
    template<class Sample,class Flag,class HeaderLive,class Writer>void Observe(const ResourceFrame& frame,Sample sample,Flag flag,HeaderLive live,Writer write) {
        Observe(frame,sample,flag,[](const ResourceFrame&,const StatCondition&)->std::optional<double>{return std::nullopt;},live,write);
    }
    // stat(frame,condition) returns the stat in file units (see BattleStats.h), or nullopt.
    template<class Sample,class Flag,class StatSample,class HeaderLive,class Writer>void Observe(const ResourceFrame& frame,Sample sample,Flag flag,StatSample stat,HeaderLive live,Writer write) {
        if(!frame.actor || !frame.palette || !frame.entity || frame.slot<0 || frame.slot>=6 || !frame.character || frame.paletteIndex<0){Suspend();return;}
        bool ok=true;
        for(auto& binding:bindings)if(binding.slot==frame.slot && binding.actor==frame.actor && binding.palette==frame.palette) {
            if(!live(binding.headerAddress,binding.header)){for(auto& gate:binding.gates)gate.known=false;continue;}
            const bool valid=binding.character==frame.character && binding.paletteIndex==frame.paletteIndex;
            for(auto& gate:binding.gates) {
                bool active=false;
                if(valid && gate.toggle) {
                    auto variable=[&](int id){return sample(frame.entity,id);};
                    auto bit=[&](int id){return flag(frame.entity,id);};
                    auto helper=[&](int kind)->std::optional<float>{
                        if(kind<0 || kind>=(int)frame.helperCounts.size() || !frame.helperCounts[kind])return std::nullopt;
                        return static_cast<float>(*frame.helperCounts[kind]);};
                    auto evaluate=[&](const Condition& condition)->std::optional<bool> {
                        if(condition.stat) {
                            const auto value=stat(frame,*condition.stat);
                            if(!value)return std::nullopt;
                            return StatConditionHolds(*condition.stat,*value);
                        }
                        if(!condition.tag.empty()) {
                            const auto tags=TagsFor(binding.character);
                            if(frame.animation<0 || frame.animation>=tags.count)return std::nullopt;
                            return (tags.masks[frame.animation]&ToggleTagBit(condition.tag))!=0;
                        }
                        if(const auto move=FindCharacterMove(condition.moveId);move && move->contextual) {
                            if(!frame.activeMove)return std::nullopt;
                            return *frame.activeMove==move->id;
                        }
                        return EvaluateCondition(condition,variable,bit,helper);
                    };
                    auto matches=[&](const auto& list)->std::optional<bool>{
                        bool all=true;
                        for(const auto& condition:list) {
                            const auto value=evaluate(condition);
                            if(!value)return std::nullopt;
                            all=all && *value;
                        }
                        return all;
                    };
                    const auto start=matches(gate.toggle->start),stop=matches(gate.toggle->stop);
                    // Unreadable: close the gate this evaluation but keep the latch.
                    if(start && stop){gate.latched=NextLatch(gate.latched,*start,*stop);active=gate.latched;}
                } else if(valid && gate.stat) {
                    const std::optional<double> value=stat(frame,*gate.stat);
                    active=value && StatConditionHolds(*gate.stat,*value);
                } else if(valid) {
                    const auto& resource=*FindCharacterResource(gate.resource);
                    std::optional<float> value;
                    if(resource.encoding==ResourceEncoding::ComputedHelperCount) {
                        if(resource.variable>=0 && resource.variable<(int)frame.helperCounts.size() && frame.helperCounts[resource.variable])
                            value=static_cast<float>(*frame.helperCounts[resource.variable]);
                    } else value=sample(frame.entity,resource.variable);
                    active=value && ComputedResourceActive(resource,gate.value,*value);
                }
                ok=Gate(gate,active,write) && ok;
            }
        }
        if(!ok)for(auto& binding:bindings)if(binding.slot==frame.slot && binding.actor==frame.actor && binding.palette==frame.palette)
            for(auto& gate:binding.gates)if(live(binding.headerAddress,binding.header))Gate(gate,false,write);else gate.known=false;
    }
};
}
