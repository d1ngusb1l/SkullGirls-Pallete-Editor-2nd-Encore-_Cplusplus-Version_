// Rule editor model: condition catalog, search, When chips and the edits a pick makes.
// Portable: needs no game, no Windows headers.
#include "Data/RuleEditorModel.h"
#include <functional>
#include <iostream>
#include <map>

namespace {
int checks=0;
void Require(bool condition,const char* message) {++checks;if(!condition)throw std::runtime_error(message);}
using namespace RuleEditor;
// Same field names as the editor's TransformSettings.
struct Rule {
    std::map<int,int> links;std::string activationTag;std::string id="r",name="Rule";bool enabled=true;
    int hypeLevel=-1;std::string moveId,resourceId;int resourceValue=-1;
    std::vector<PaletteData::Condition> conditions;std::optional<PaletteData::Toggle> toggle;
    std::optional<PaletteData::StatCondition> stat;std::map<int,std::vector<uint32_t>> fills;bool trail=false;
    bool operator==(const Rule&) const=default;
};
const std::vector<TagName> tags={{"SUPER","Super move"},{"ATTACK","Any attack"},{"TAUNT","Taunt"},{"HITSTUN","Hitstun"},{"DASH","Dash"}};
const Option* Find(const std::vector<Option>& options,const std::string& label) {
    for(const auto& option:options)if(option.label==label)return &option;
    return nullptr;
}
Option Tag(const char* tag){return {"Common",TagLabel(tags,tag),"",PaletteData::TagCondition(tag)};}
Option Stat(){Option o{"Battle stats","Health"};o.stat=PaletteData::StatCondition{"hp","self","<=",30};return o;}
}
int main() {try {
    // Catalog: common tags first, the character's own states, moves, stats, then other tags.
    const auto beowulf=Catalog("Beowulf",tags,true,Slot::When);
    Require(beowulf.front().section=="Common" && beowulf.front().label=="Super move","Common tags lead the catalog");
    Require(Find(beowulf,"Hype level 3") && Find(beowulf,"Hype level 3")->section=="Beowulf","Hype sits in Beowulf's own section");
    Require(Find(beowulf,"Dash") && Find(beowulf,"Dash")->section=="Game states","Rare tags go under Game states");
    Require(Find(beowulf,"Health") && !Find(beowulf,"Health")->disabled,"Stats are offered in game");
    Require(!Find(Catalog("Annie",tags,true,Slot::When),"Hype level 0"),"Other characters get no Hype entries");
    Require(Find(Catalog("Beowulf",tags,false,Slot::When),"Health")->disabled,"Stats are greyed out in the standalone editor");
    for(auto slot:{Slot::ToggleStart,Slot::ToggleStop}) {
        for(const auto& name:{"Filia","Cerebella","Peacock","Parasoul","MsFortune","Painwheel","Valentine","Double",
            "Squigly","BigBand","Eliza","Fukua","Beowulf","RoboFortune","Annie","Umbrella","BlackDahlia","Marie"}) {
            const auto regular=Catalog(name,tags,true,Slot::When),options=Catalog(name,tags,true,slot);
            Require(regular.size()==options.size(),"Toggle catalog omitted conditions");
            for(size_t i=0;i<regular.size();++i) {
                std::vector<PaletteData::Condition> list;
                Require(regular[i].condition==options[i].condition && regular[i].stat==options[i].stat &&
                    AddToggleCondition(list,options[i]).empty(),"Toggle condition not selectable");
            }
        }
    }
    int contextual=0;
    for(const auto& move:PaletteData::CharacterMoves())if(move.contextual) {
        ++contextual;
        const auto when=Catalog(move.character,tags,false,Slot::When);
        const auto found=std::find_if(when.begin(),when.end(),[&](const Option& o){return o.condition.moveId==move.id;});
        Require(found!=when.end() && found->disabled && found->reason==kInGameOnly,"Shared-phase moves say they need the in-game editor");
        const auto toggle=Catalog(move.character,tags,true,Slot::ToggleStop);
        Require(std::any_of(toggle.begin(),toggle.end(),[&](const Option& o){return o.condition.moveId==move.id;}),"Toggles include shared-phase moves");
        break;
    }
    // Search: every word must match, case-insensitive, section names count.
    Require(Matches(*Find(beowulf,"Hype level 3"),"hype 3") && !Matches(*Find(beowulf,"Hype level 3"),"hype 2"),"Search matches all words");
    Require(Matches(*Find(beowulf,"Health"),"battle"),"Search includes the section");
    Require(Matches(*Find(beowulf,"Health"),"  "),"Blank search matches everything");
    for(const auto& option:beowulf)if(option.section=="Moves") {
        Require(Matches(option,"",option.category) && !Matches(option,"","NoSuchCategory"),"Move category filter");
        break;
    }

    // Chips: the primary trigger, then extra conditions.
    Rule rule;rule.activationTag="SUPER";
    Require(WhenChips(rule,tags).size()==1 && WhenChips(rule,tags)[0].label=="Super move","Tag chip uses the friendly label");
    Require(!CanRemoveChip(rule,WhenChips(rule,tags)[0]),"The last While chip cannot be removed");
    Require(AddChip(rule,Tag("SUPER"))!="","Duplicates are refused");
    Require(AddChip(rule,Tag("TAUNT")).empty() && rule.conditions.size()==1,"Second chip becomes a condition");
    Require(WhenSummary(rule,tags)=="Super move + Taunt","Summary joins chips");
    // A battle stat always lands in the primary slot; the old primary moves to conditions.
    Require(AddChip(rule,Stat()).empty() && rule.stat && rule.activationTag.empty(),"Stat takes the primary slot");
    Require(rule.conditions.size()==2 && rule.conditions[0].tag=="SUPER","Old primary kept as a condition");
    Require(AddChip(rule,Stat())!="","Only one stat per rule");
    // Removing the primary promotes the next condition.
    RemoveChip(rule,-1);
    Require(!rule.stat && rule.activationTag=="SUPER" && rule.conditions.size()==1,"Removing the primary promotes a condition");
    // Up to 5 chips in all.
    Rule full;full.activationTag="SUPER";
    for(auto tag:{"ATTACK","TAUNT","HITSTUN","DASH"})Require(AddChip(full,Tag(tag)).empty(),"Room for four conditions");
    Require(AddChip(full,Option{"Common","Other","",PaletteData::TagCondition("JUMP")})!="","Sixth chip refused");
    Require(AddChip(full,Stat())!="","A stat cannot push a full rule past five");
    // Replacing chips.
    Rule replace;replace.activationTag="SUPER";replace.conditions={PaletteData::TagCondition("TAUNT")};
    Require(ReplaceChip(replace,0,Stat()).empty() && replace.stat && replace.conditions.size()==1 && replace.conditions[0].tag=="SUPER","Replacing a condition with a stat swaps slots");
    Require(ReplaceChip(replace,-1,Tag("ATTACK")).empty() && !replace.stat && replace.activationTag=="ATTACK","Replacing the primary");
    Require(ReplaceChip(replace,0,Tag("ATTACK"))!="","Replacing into a duplicate is refused");
    // The legacy trigger stays a single chip until replaced.
    Rule legacy;
    Require(LegacyTrigger(legacy) && WhenChips(legacy,tags)[0].legacy,"Empty rule is the original trigger");
    Require(AddChip(legacy,Tag("TAUNT"))!="" && LegacyTrigger(legacy),"Adding to the original trigger is refused");
    Require(ReplaceChip(legacy,-1,Tag("TAUNT")).empty() && legacy.activationTag=="TAUNT","The original trigger can be replaced");
    // Disabled options never change a rule.
    Option off=Tag("ATTACK");off.disabled=true;off.reason="nope";
    Rule untouched;untouched.activationTag="SUPER";auto before=untouched;
    Require(AddChip(untouched,off)=="nope" && ReplaceChip(untouched,-1,off)=="nope" && untouched==before,"Disabled picks are ignored");

    // Toggles.
    Rule toggle;toggle.activationTag="SUPER";SetToggle(toggle,true);
    Require(toggle.toggle && CanRemoveChip(toggle,WhenChips(toggle,tags)[0]),"Toggle rows may be emptied");
    RemoveChip(toggle,-1);
    Require(!HasPrimary(toggle) && WhenChips(toggle,tags).empty(),"Toggle without a While row");
    const auto hype3=*Find(Catalog("Beowulf",tags,true,Slot::ToggleStart),"Hype level 3");
    Require(AddToggleCondition(toggle.toggle->start,hype3).empty() && AddToggleCondition(toggle.toggle->start,hype3)!="","Toggle start list refuses duplicates");
    Require(AddToggleCondition(toggle.toggle->stop,Tag("SUPER")).empty(),"Toggles accept tags");
    Require(WhenSummary(toggle,tags)=="On at Hype level 3, off at Super move","Toggle summary");
    SetToggle(toggle,false);
    Require(!toggle.toggle && toggle.hypeLevel==3 && !LegacyTrigger(toggle),"Leaving toggle mode keeps a trigger");
    Rule emptyToggle;emptyToggle.toggle=PaletteData::Toggle{};SetToggle(emptyToggle,false);
    Require(emptyToggle.activationTag=="SUPER","An empty toggle falls back to Super, not the old trigger");

    // Then summary and pending count.
    Rule then;Require(ThenSummary(then)=="Nothing yet","Empty Then");
    then.links={{1,2}};then.fills[3]={0xff000000};then.trail=true;
    Require(ThenSummary(then)=="2 groups + trail" && ChangedGroups(then)==std::set<int>{1,3},"Then summary");
    std::vector<Rule> applied(2);applied[0].id="a";applied[1].id="b";
    auto draft=applied;Require(PendingRules(draft,applied)==0,"No changes");
    draft[0].enabled=false;draft.push_back(Rule{});draft.back().id="c";
    Require(PendingRules(draft,applied)==2,"Edited and added rules count");
    draft=applied;draft.erase(draft.begin());Require(PendingRules(draft,applied)==1,"Removed rule counts");
    draft=applied;std::swap(draft[0],draft[1]);Require(PendingRules(draft,applied)==1,"Reordering counts as a change");

    // Starters: everyday triggers first, then the character's own states, one per state.
    const auto starters=Starters("Beowulf",tags,true);
    Require(starters.front().label=="During supers","Supers lead the starters");
    Require(std::count_if(starters.begin(),starters.end(),[](const Starter& s){return s.label.rfind("Hype level",0)==0;})==1,"One Hype starter");
    Require(std::any_of(starters.begin(),starters.end(),[](const Starter& s){return s.label=="Hype level 3";}),"Hype starter uses level 3");
    const auto annie=Starters("Annie",tags,false);
    const auto low=std::find_if(annie.begin(),annie.end(),[](const Starter& s){return s.label=="Low health";});
    Require(low!=annie.end() && low->option.disabled,"Low health needs the in-game editor");
    for(const auto& s:Starters("Umbrella",tags,true))Require(!s.option.disabled,"Starters only offer usable states");

    std::cout<<"RuleEditorModelTests passed "<<checks<<" checks\n";return 0;
} catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<"\n";return 1;}}
