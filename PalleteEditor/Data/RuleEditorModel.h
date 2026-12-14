#pragma once
#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "RuleConditions.h"
#include "BattleStats.h"
#include "MiscConditions.h"

// What the rule editor shows and how a pick changes a rule. No ImGui, no process memory:
// the editor draws these values, and tests drive them directly.
//
// A rule's "When" row is its primary trigger followed by its extra conditions. The order of
// chips never changes what a rule does (all must hold), so the model is free to keep a
// battle stat in the primary slot, which is the only place the file format allows one.
// Templates take any rule type with the TransformSettings / PaletteData::Transformation
// field names: activationTag, hypeLevel, moveId, resourceId, resourceValue, stat,
// conditions and toggle.
namespace RuleEditor {
struct TagName {std::string tag,label;};
// Where a picked condition goes. Toggle start/stop only take what the DLL evaluates itself.
enum class Slot {When,ToggleStart,ToggleStop};
struct Option {
    std::string section,label,category; // category: move category for the move filter
    PaletteData::Condition condition;
    std::optional<PaletteData::StatCondition> stat;
    bool disabled=false;
    std::string reason; // why it is disabled
};
inline const char* kInGameOnly="Needs the in-game (DLL) editor.";
inline bool CommonTag(const std::string& tag) {
    for(auto value:{"SUPER","ATTACK","SPECIAL","NORMAL","TAUNT","THROW","HITSTUN","BLOCKING"})if(tag==value)return true;
    return false;
}
inline std::string TagLabel(const std::vector<TagName>& tags,const std::string& tag) {
    for(const auto& entry:tags)if(entry.tag==tag)return entry.label;
    return tag;
}
// A sensible starting comparison when a stat is first picked; the chip then edits it.
inline PaletteData::StatCondition DefaultStat(const PaletteData::BattleStatDefinition& stat) {
    PaletteData::StatCondition result{stat.id,"self",">=",0};
    if(std::string(stat.id)=="hp"){result.compare="<=";result.value=30;}
    else if(std::string(stat.id)=="meter")result.value=30;
    else if(std::string(stat.id)=="combo")result.value=10;
    else result.value=100;
    return result;
}
// Every condition offered for this character, grouped in display order.
inline std::vector<Option> Catalog(const std::string& character,const std::vector<TagName>& tags,bool context,Slot slot) {
    std::vector<Option> out;
    const bool when=slot==Slot::When;
    auto add=[&](Option option) {
        if(!when && !context){option.disabled=true;option.reason=kInGameOnly;}
        out.push_back(std::move(option));
    };
    for(const auto& entry:tags)if(CommonTag(entry.tag))add({"Common",entry.label,"",PaletteData::TagCondition(entry.tag)});
    if(character=="Beowulf")for(int level=0;level<4;++level)add({character,"Hype level "+std::to_string(level),"",PaletteData::HypeCondition(level)});
    for(const auto& resource:PaletteData::CharacterResources())if(character==resource.character) {
        const bool off=PaletteData::ComputedResource(resource) && !context;
        for(const auto& value:resource.values)
            add({character,std::string(resource.label)+": "+value.label,"",PaletteData::ResourceCondition(resource.id,value.value),std::nullopt,off,off?kInGameOnly:""});
    }
    for(const auto& misc:PaletteData::MiscMoveConditions())if(character==misc.character) {
        const auto move=PaletteData::FindCharacterMove(misc.moveId);if(!move)continue;

        const bool off=move->contextual && !context;
        add({character,misc.label,"",PaletteData::MoveCondition(misc.moveId),std::nullopt,off,off?kInGameOnly:""});
    }
    for(const auto& move:PaletteData::CharacterMoves())if(move.character==character) {

        const bool off=move.contextual && !context;
        add({"Moves",move.label,move.category,PaletteData::MoveCondition(move.id),std::nullopt,off,off?kInGameOnly:""});
    }
    {
        for(const auto& stat:PaletteData::BattleStats()) {
            Option option{"Battle stats",stat.label};option.stat=DefaultStat(stat);
            option.disabled=!context;option.reason=context?"":"Battle stats need the in-game (DLL) editor.";
            out.push_back(option);
        }
        for(const auto& entry:tags)if(!CommonTag(entry.tag))add({"Game states",entry.label,"",PaletteData::TagCondition(entry.tag)});
    }
    return out;
}
inline std::string Lower(std::string text) {
    for(auto& ch:text)ch=(char)std::tolower((unsigned char)ch);
    return text;
}
// Every space-separated word of the query must appear in the label or section.
inline bool Matches(const Option& option,const std::string& query,const std::string& moveCategory="") {
    if(!moveCategory.empty() && option.section=="Moves" && option.category!=moveCategory)return false;
    const auto haystack=Lower(option.label+" "+option.section);
    std::string word;
    for(size_t i=0;i<=query.size();++i) {
        if(i==query.size() || query[i]==' ') {
            if(!word.empty() && haystack.find(Lower(word))==std::string::npos)return false;
            word.clear();
        } else word+=query[i];
    }
    return true;
}

template<class R> bool HasPrimary(const R& r) {
    return r.stat.has_value() || !r.moveId.empty() || r.hypeLevel>=0 || !r.resourceId.empty() || !r.activationTag.empty();
}
// An empty trigger with nothing combined is the version-1 per-character trigger.
template<class R> bool LegacyTrigger(const R& r) {return !HasPrimary(r) && r.conditions.empty() && !r.toggle.has_value();}
template<class R> void ClearPrimary(R& r) {
    r.activationTag.clear();r.hypeLevel=-1;r.moveId.clear();r.resourceId.clear();r.resourceValue=-1;r.stat.reset();
}
template<class R> std::optional<PaletteData::Condition> PrimaryAsCondition(const R& r) {
    if(!HasPrimary(r) || r.stat)return std::nullopt;
    PaletteData::Condition c;c.tag=r.activationTag;c.hypeLevel=r.hypeLevel;c.moveId=r.moveId;c.resourceId=r.resourceId;c.resourceValue=r.resourceValue;
    return c;
}
template<class R> void SetPrimary(R& r,const PaletteData::Condition& c) {
    ClearPrimary(r);r.stat=c.stat;r.activationTag=c.tag;r.hypeLevel=c.hypeLevel;r.moveId=c.moveId;r.resourceId=c.resourceId;r.resourceValue=c.resourceValue;
}
inline std::string ConditionText(const PaletteData::Condition& c,const std::vector<TagName>& tags) {
    if(!c.tag.empty())return TagLabel(tags,c.tag);
    if(const auto misc=PaletteData::FindMiscMoveCondition(c.moveId))return misc->label;
    return PaletteData::ConditionLabel(c);
}
struct Chip {
    std::string label;
    int index=-1;      // -1: the primary trigger; otherwise an index into conditions
    bool stat=false,legacy=false;
};
template<class R> std::vector<Chip> WhenChips(const R& r,const std::vector<TagName>& tags) {
    std::vector<Chip> chips;
    if(LegacyTrigger(r))chips.push_back({"Original character trigger",-1,false,true});
    else if(r.stat)chips.push_back({PaletteData::StatConditionLabel(*r.stat),-1,true});
    else if(const auto primary=PrimaryAsCondition(r))chips.push_back({ConditionText(*primary,tags),-1});
    for(int i=0;i<(int)r.conditions.size();++i)chips.push_back({ConditionText(r.conditions[i],tags),i});
    return chips;
}
template<class R> int ChipCount(const R& r) {return (HasPrimary(r)?1:0)+(int)r.conditions.size();}
// A While rule keeps at least one chip: an empty one would fall back to the old trigger.
template<class R> bool CanRemoveChip(const R& r,const Chip& chip) {
    if(chip.legacy)return false;
    return r.toggle.has_value() || ChipCount(r)>1;
}
template<class R> void RemoveChip(R& r,int index) {
    if(index>=0){if(index<(int)r.conditions.size())r.conditions.erase(r.conditions.begin()+index);return;}
    ClearPrimary(r);
    if(!r.conditions.empty()){SetPrimary(r,r.conditions.front());r.conditions.erase(r.conditions.begin());}
}
template<class R> bool Contains(const R& r,const PaletteData::Condition& c) {
    const auto primary=PrimaryAsCondition(r);
    return (primary && *primary==c) || std::find(r.conditions.begin(),r.conditions.end(),c)!=r.conditions.end();
}
// Adds one chip ("+ and..."). Returns an empty string on success, otherwise why not.
template<class R> std::string AddChip(R& r,const Option& option) {
    if(option.disabled)return option.reason;
    if(LegacyTrigger(r))return "Replace the original character trigger first.";
    if(option.stat) {
        if(r.stat)return "A rule can use one battle stat. Click it to change it.";
        if(const auto primary=PrimaryAsCondition(r)) {
            if(r.conditions.size()>=PaletteData::MaxRuleConditions)return "A rule can combine up to 5 conditions.";
            r.conditions.insert(r.conditions.begin(),*primary);
        }
        ClearPrimary(r);r.stat=option.stat;return "";
    }
    if(Contains(r,option.condition))return "This condition is already in the rule.";
    if(!HasPrimary(r)){SetPrimary(r,option.condition);return "";}
    if(r.conditions.size()>=PaletteData::MaxRuleConditions)return "A rule can combine up to 5 conditions.";
    r.conditions.push_back(option.condition);return "";
}
// Clicking a chip and picking a replacement for it.
template<class R> std::string ReplaceChip(R& r,int index,const Option& option) {
    if(option.disabled)return option.reason;
    auto copy=r;
    if(index<0 || !option.stat) {
        if(index<0) {
            if(option.stat){ClearPrimary(copy);copy.stat=option.stat;}
            else if(std::find(copy.conditions.begin(),copy.conditions.end(),option.condition)!=copy.conditions.end())return "This condition is already in the rule.";
            else SetPrimary(copy,option.condition);
        } else {
            if(index>=(int)copy.conditions.size())return "";
            if(Contains(copy,option.condition) && copy.conditions[index]!=option.condition)return "This condition is already in the rule.";
            copy.conditions[index]=option.condition;
        }
    } else {
        if(copy.stat)return "A rule can use one battle stat. Click it to change it.";
        copy.conditions.erase(copy.conditions.begin()+index);
        if(const auto primary=PrimaryAsCondition(copy))copy.conditions.insert(copy.conditions.begin(),*primary);
        ClearPrimary(copy);copy.stat=option.stat;
    }
    r=copy;return "";
}
inline std::string AddToggleCondition(std::vector<PaletteData::Condition>& list,const Option& option) {
    if(option.disabled)return option.reason;
    if(list.size()>=PaletteData::MaxRuleConditions)return "Up to 4 conditions each.";
    auto next=list;
    next.push_back(option.stat?PaletteData::StatTrigger(*option.stat):option.condition);
    try {
        PaletteData::ValidateCondition(next.back());
        PaletteData::ValidateConditionSet(next,"This list");
    } catch(const std::exception& error){return error.what();}
    list=std::move(next);return "";
}
// Switches between "while these hold" and a latched toggle without leaving a rule empty.
template<class R> void SetToggle(R& r,bool on) {
    if(on){if(!r.toggle)r.toggle=PaletteData::Toggle{};return;}
    if(!r.toggle)return;
    auto start=r.toggle->start;
    if(HasPrimary(r) || !r.conditions.empty()) {
        r.toggle.reset();
        if(!HasPrimary(r)){SetPrimary(r,r.conditions.front());r.conditions.erase(r.conditions.begin());}
        return;
    }
    // A regular rule has one primary stat slot. Preserve it when leaving toggle mode.
    auto stat=std::find_if(start.begin(),start.end(),[](const auto& c){return c.stat.has_value();});
    if(stat!=start.end()) {
        std::rotate(start.begin(),stat,stat+1);
        if(std::any_of(start.begin()+1,start.end(),[](const auto& c){return c.stat.has_value();}))return;
    }
    r.toggle.reset();
    if(!start.empty()){SetPrimary(r,start.front());start.erase(start.begin());r.conditions=start;}
    else r.activationTag="SUPER";
}
inline std::string JoinConditions(const std::vector<PaletteData::Condition>& list,const std::vector<TagName>& tags) {
    std::string text;
    for(const auto& c:list)text+=(text.empty()?"":" + ")+ConditionText(c,tags);
    return text.empty()?"?":text;
}
template<class R> std::string WhenSummary(const R& r,const std::vector<TagName>& tags) {
    std::string row;
    for(const auto& chip:WhenChips(r,tags))row+=(row.empty()?"":" + ")+chip.label;
    if(!r.toggle)return row;
    std::string text="On at "+JoinConditions(r.toggle->start,tags)+", off at "+JoinConditions(r.toggle->stop,tags);
    return row.empty()?text:text+", while "+row;
}
template<class R> std::set<int> ChangedGroups(const R& r) {
    std::set<int> groups;
    for(const auto& link:r.links)groups.insert(link.first);
    for(const auto& fill:r.fills)groups.insert(fill.first);
    return groups;
}
template<class R> std::string ThenSummary(const R& r) {
    const auto count=ChangedGroups(r).size();
    std::string text=count?std::to_string(count)+(count==1?" group":" groups"):"";
    if(r.trail)text+=text.empty()?"Trail":" + trail";
    return text.empty()?"Nothing yet":text;
}
// Rules added, removed or edited since the last Apply, matched by id.
template<class R> int PendingRules(const std::vector<R>& draft,const std::vector<R>& applied) {
    int count=0;
    for(const auto& rule:draft) {
        auto match=std::find_if(applied.begin(),applied.end(),[&](const R& a){return a.id==rule.id;});
        if(match==applied.end() || !(*match==rule))++count;
    }
    for(const auto& rule:applied)
        if(std::none_of(draft.begin(),draft.end(),[&](const R& d){return d.id==rule.id;}))++count;
    if(!count && draft!=applied)count=1; // same rules, new order
    return count;
}
struct Starter {std::string label;Option option;};
// "New rule" menu: a few everyday triggers, then this character's own states.
inline std::vector<Starter> Starters(const std::string& character,const std::vector<TagName>& tags,bool context) {
    std::vector<Starter> out;
    static const TagName everyday[]={{"SUPER","During supers"},{"ATTACK","While attacking"},{"TAUNT","While taunting"},{"HITSTUN","While getting hit"}};
    for(const auto& entry:everyday)
        if(std::any_of(tags.begin(),tags.end(),[&](const TagName& t){return t.tag==entry.tag;}))
            out.push_back({entry.label,{"Common",entry.label,"",PaletteData::TagCondition(entry.tag)}});
    if(const auto hp=PaletteData::FindBattleStat("hp")) {
        Option option{"Battle stats","Low health"};option.stat=DefaultStat(*hp);
        option.disabled=!context;option.reason=context?"":"Battle stats need the in-game (DLL) editor.";
        out.push_back({"Low health",option});
    }
    for(const auto& option:Catalog(character,tags,context,Slot::When))
        if(option.section==character && !option.disabled) {
            // One starter per state, using its last value: usually the "full" one (Hype 3, top level).
            const auto colon=option.label.find(':');
            const std::string key=option.label.rfind("Hype level",0)==0?"Hype level":colon==std::string::npos?option.label:option.label.substr(0,colon+1);
            auto same=std::find_if(out.begin(),out.end(),[&](const Starter& s){return s.option.section==character && s.label.rfind(key,0)==0;});
            if(same==out.end())out.push_back({option.label,option});else *same={option.label,option};
        }
    return out;
}
}
