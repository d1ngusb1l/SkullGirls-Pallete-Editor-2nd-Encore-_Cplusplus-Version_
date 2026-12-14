#pragma once
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// Allowlisted character resources for build 26588330 (PE 0x6AF3723F, image 0x8BD000).
// Evidence: docs/CHARACTER-RESOURCE-INVESTIGATION.md. Every entry is read from the
// fighter's own entity (the evaluating entity of its palette); nothing else is reachable.
namespace PaletteData {
// How a resource value compiles:
// Flag: native operand kind 0x20 tests bit `variable` of the entity flag words; the value
//   selects bit variable+value-1. Compiles to "flag != 0" (0x15), the shape of the
//   live-validated Filia Color 30 trigger.
// Count: kind-1 float at entity+4*variable holds an integer; value v compiles to
//   ">= v*scale AND < v*scale+|scale|" (0x13 then 0x10, as Beowulf Hype). A scale of -1
//   reads a variable that counts down (Beowulf's chair: 0 held, -1 away) as value 0/1.
// ComputedDigit: kind-1 float holds C*1000000 + six chamber digits. "Next round" is the
//   last digit, which native comparisons cannot isolate; the DLL computes it at the
//   appearance evaluator entry and writes a 1/0 gate into a node it owns.
// ComputedHelperCount: a value read from helpers the fighter owns, computed by the DLL
//   (HelperCount.h; `variable` indexes HelperKinds()) and written into a gate like
//   ComputedDigit. Values are exact: a live helper count, or a held charge level.
enum class ResourceEncoding { Flag, Count, ComputedDigit, ComputedHelperCount };
struct ResourceValue { int value; const char* label; };
struct CharacterResource {
    const char* id;
    const char* character;
    const char* label;
    ResourceEncoding encoding;
    int variable;     // flag base bit, or kind-1 variable ID
    float scale;      // Count only; negative for a variable that counts down
    std::vector<ResourceValue> values;
    const char* note;
    // Misc: shown under the "Misc" trigger type instead of "Resources". Display grouping
    // only; it compiles and saves exactly like any other character resource.
    bool misc=false;
    int requiredFlag=-1;
    bool requiredFlagSet=true;
    // Count only: a 0 sample reads as "none" without 0 being a selectable value.
    bool zeroIsNone=false;
};
inline const std::vector<CharacterResource>& CharacterResources() {
    // Only fighters whose root dash scripts spend kind-1 slot 0x7D.
    // Initial values alone also match fighters without an air dash.
    static const auto airDash=[](const char* id,const char* character) {
        return CharacterResource{id,character,"Air dash remaining",ResourceEncoding::Count,0x7D,1,
            {{0,"Spent"},{1,"Unspent"}},
            "Tracks the stored dash until it refreshes, even after the dash animation ends. Ignores temporary lockouts."};
    };
    static const auto doubleJump=[](const char* id,const char* character) {
        return CharacterResource{id,character,"Double jump remaining",ResourceEncoding::Count,0x7C,1,
            {{0,"Spent"},{1,"Unspent"}},"Tracks the stored double jump until it refreshes, independently of air dash."};
    };
    static const std::vector<CharacterResource> resources={
        airDash("filia/air-dash","Filia"),
        airDash("peacock/air-dash","Peacock"),
        airDash("ms-fortune/air-dash","MsFortune"),
        airDash("valentine/air-dash","Valentine"),
        airDash("eliza/air-dash","Eliza"),
        {"robo-fortune/air-dash","RoboFortune","Air dash remaining (Det Mode)",ResourceEncoding::Count,0x7D,1,
            {{0,"Spent"},{1,"Unspent"}},"Both states require Det Mode. Tracks the stored dash after the animation ends.",false,29},
        airDash("annie/air-dash","Annie"),
        doubleJump("cerebella/double-jump","Cerebella"),
        doubleJump("peacock/double-jump","Peacock"),
        doubleJump("ms-fortune/double-jump","MsFortune"),
        doubleJump("valentine/double-jump","Valentine"),
        doubleJump("double/double-jump","Double"),
        doubleJump("squigly/double-jump","Squigly"),
        doubleJump("big-band/double-jump","BigBand"),
        doubleJump("fukua/double-jump","Fukua"),
        {"robo-fortune/double-jump","RoboFortune","Double jump remaining (outside Det Mode)",ResourceEncoding::Count,0x7C,1,
            {{0,"Spent"},{1,"Unspent"}},"Both states require Det Mode to be off.",false,29,false},
        doubleJump("marie/double-jump","Marie"),
        {"valentine/loaded-vial","Valentine","Loaded vial",ResourceEncoding::Flag,23,0,
            {{1,"Vial A (purple)"},{2,"Vial B (green)"},{3,"Vial C (orange)"}},
            "Most recently loaded vial type. Cleared when the syringe is thrown and by the poison counter super."},
        {"valentine/vial-count","Valentine","Loaded vials",ResourceEncoding::Count,0x63,1,
            {{0,"No vials"},{1,"1 vial"},{2,"2 vials"},{3,"3 vials"}},
            "Vials loaded (0-3). Kept through hits, tags and assists; reset in a new match."},
        {"squigly/punch-charge","Squigly","Punch (Dragon) charge",ResourceEncoding::Flag,15,0,
            {{1,"Stored"}},
            "Stored stance charge. Spent by the charged punch special; kept through tags and assists."},
        {"squigly/kick-charge","Squigly","Kick (Whip) charge",ResourceEncoding::Flag,16,0,
            {{1,"Stored"}},
            "Stored stance charge. Spent by the charged kick special; kept through tags and assists."},
        {"black-dahlia/rounds","BlackDahlia","Rounds left",ResourceEncoding::Count,0x63,1000000,
            {{0,"Empty"},{1,"1 round"},{2,"2 rounds"},{3,"3 rounds"},{4,"4 rounds"},{5,"5 rounds"},{6,"6 rounds"}},
            "Rounds left in the cylinder (0-6)."},
        {"black-dahlia/next-round","BlackDahlia","Next round in chamber",ResourceEncoding::ComputedDigit,0x63,0,
            {{1,"Regular"},{2,"Buckshot"},{3,"Laser"},{4,"Fire"},{5,"Ice"},{6,"Electric"}},
            "Type of the round fired next. Computed by the DLL each time the game evaluates this palette; false when empty."},
        // Live Training traces (2026-12-12): integer 1-4 on her own entity, raised by feeding
        // moves and drained one step at a time. HUD names per level are not matched yet.
        {"umbrella/hunger","Umbrella","Hunger state",ResourceEncoding::Count,0x68,1,
            {{1,"State 1 (emptiest)"},{2,"State 2"},{3,"State 3"},{4,"State 4 (fullest)"}},
            "Hungern's Hunger state (1-4), set by the Hunger meter. Rises when she feeds and drains over time."},
        // Install supers (docs/CHARACTER-RESOURCE-INVESTIGATION.md "Install supers").
        // Annie: StarPower_Manager ORs 64 into her 0x8F for the whole install and clears it when
        // the 0x63 timer ends. Flag 25 is not usable: s/j.StarCancel clear it mid-install.
        {"annie/star-power","Annie","Star Power",ResourceEncoding::Count,0x8F,64,
            {{1,"Active"}},
            "While the Star Power install is active. Ends with its timer or Star Power Deactivate.",false,-1,true,true},
        // Painwheel: the same flag 25 (flag 24 from the archive was never set in game).
        {"painwheel/hatred-install","Painwheel","Hatred Install",ResourceEncoding::Flag,25,0,
            {{1,"Active"}},
            "While the Hatred Install is active, including through a tag out."},
        // Robo-Fortune: Lvl 3 Det Mode is flag 29 (flag 30 marks the detonation for one tick).
        {"robofortune/det-mode","RoboFortune","Det Mode (Lvl 3)",ResourceEncoding::Flag,29,0,
            {{1,"Active"}},
            "While Det Mode is active. Ends when she detonates."},
        // Found by Training traces and checked in game (Dec 2026); see the investigation document.
        {"ms-fortune/headless","MsFortune","Head",ResourceEncoding::Count,0x8B,1,
            {{0,"Attached"},{1,"Off (headless)"}},
            "While the head is off: from the head throw until it reattaches. Kept through tag out and in; a tag-in can also start headless."},
        {"beowulf/chairless","Beowulf","Chair",ResourceEncoding::Count,0x8B,-1,
            {{0,"Held"},{1,"Away (chairless)"}},
            "While the chair is away: from the throw until the catch or the end of a recall."},
        {"robo-fortune/heads","RoboFortune","Heads available",ResourceEncoding::Count,0x6A,1,
            {{0,"No heads"},{1,"1 head"},{2,"2 heads"},{3,"3 heads"},{4,"4 heads"}},
            "Head drones ready to launch (0-4). Drops by one per Launch Headrone and refills over time."},
        {"black-dahlia/empowered","BlackDahlia","Empowered",ResourceEncoding::Flag,21,0,
            {{1,"Empowered"}},
            "Set by Empower."},
        {"parasoul/tears-on-screen","Parasoul","Tears on screen",ResourceEncoding::ComputedHelperCount,0,0,
            {{0,"No tears"},{1,"1 tear"},{2,"2 tears"},{3,"3 tears"},{4,"4 tears"},{5,"5 tears"}},
            "Set tears Parasoul has on screen, counted by the DLL each time the game evaluates this palette. A tossed tear counts once it lands.",true},
        {"peacock/item-drop-level","Peacock","Item Drop charge",ResourceEncoding::ComputedHelperCount,1,0,
            {{0,"Not holding"},{1,"Level 1"},{2,"Level 2"},{3,"Level 3"}},
            "Level of the Shadow of Impending Doom item while the punch button is held (level 2 at about 1.3 s, level 3 at about 3 s). Back to Not holding once the item drops. Read by the DLL each time the game evaluates this palette."},
        // Lingering taunt effects (docs/CHARACTER-RESOURCE-INVESTIGATION.md "Lingering taunt
        // effects"). s.Taunt writes 1/0 to her own 0x63 and s.ItemDrop_ForReal (the dropped
        // item) reads it. Checked in Training on 2026-12-12.
        {"peacock/taunt-tenrai-ha","Peacock","Taunt buff (Tenrai Ha)",ResourceEncoding::Count,0x63,1,
            {{0,"Not ready"},{1,"Ready"}},
            "After a completed taunt, until the next fully charged Shadow of Impending Doom drops a Tenrai Ha."},
        // Big Band: flag 25 (Training scan 2026-12-12; flag 68 from the archive never set). Set when
        // the completed taunt returns to stand, cleared when Horncrush_TubaTubaTuba (anim 207) starts. Rule checked in Training 2026-12-13.
        {"bigband/taunt-blockbuster","BigBand","Taunt buff (Lvl 1 Blockbusters)",ResourceEncoding::Flag,25,0,
            {{1,"Ready"}},
            "After a completed taunt, until the next Level 1 Blockbuster uses the extra hits."},
        // Robo-Fortune: flag 20 (Training scan 2026-12-12). Stays 0 when the taunt is hit out,
        // set after a completed taunt, cleared when Headrone Salvo (anim 175) starts. Rule checked in Training 2026-12-13.
        {"robofortune/taunt-salvo","RoboFortune","Taunt buff (Headrone Salvo)",ResourceEncoding::Flag,20,0,
            {{1,"Ready"}},
            "After a completed taunt, until the next Headrone Salvo fires the doubled missiles."},
        // Found from game data without a capture (2026-12-13, behavior catalog of the move
        // scripts: the taunt sets the flag and the buffed move tests and clears it; the same
        // method finds Big Band's flag 25 on Horncrush_EndBranch). All five checked in Training 2026-12-13.
        // Squigly: neutral states may enter s.RagingDragon only while flag 30 is set; it clears it.
        {"squigly/taunt-raging-dragon","Squigly","Taunt buff (Shun Goku Satsu)",ResourceEncoding::Flag,30,0,
            {{1,"Ready"}},
            "After a completed taunt, until Shun Goku Satsu (Raging Dragon) is used."},
        // Cerebella: flag 25, tested and cleared by RushPunch_Loop.
        {"cerebella/taunt-cat","Cerebella","Taunt buff (cat chance)",ResourceEncoding::Flag,25,0,
            {{1,"Ready"}},
            "After a completed taunt, until the next rush punch uses the raised cat chance."},
        // Parasoul: flag 30, read and cleared through the owner by a soldier helper; ends with Egret Call.
        {"parasoul/taunt-egret","Parasoul","Taunt buff (Egret line)",ResourceEncoding::Flag,30,0,
            {{1,"Ready"}},
            "After a completed taunt, until the next Egret Call ends."},
        // Eliza: flag 23 gates s.SekhVampireSuper_From_Eliza (the DHC into Bite), which clears it.
        {"eliza/taunt-buff","Eliza","Taunt buff (DHC into Bite)",ResourceEncoding::Flag,23,0,
            {{1,"Ready"}},
            "After a completed taunt, until she uses it to DHC into Bite."},
        // Marie: Taunt_End sets flag 16; DustBunnyToss_ForReal passes it to the bunny and clears it.
        {"marie/taunt-bunny","Marie","Taunt buff (Dust Bunny)",ResourceEncoding::Flag,16,0,
            {{1,"Ready"}},
            "After a completed taunt, until the next Dust Bunny Toss carries the buff."},
    };
    return resources;
}
// Resources whose value the DLL computes and writes into a gate it owns.
inline bool ComputedResource(const CharacterResource& resource) {
    return resource.encoding==ResourceEncoding::ComputedDigit || resource.encoding==ResourceEncoding::ComputedHelperCount;
}
inline const CharacterResource* FindCharacterResource(const std::string& id) {
    for(const auto& resource:CharacterResources())if(id==resource.id)return &resource;
    return nullptr;
}
inline const ResourceValue* FindResourceValue(const CharacterResource& resource,int value) {
    for(const auto& entry:resource.values)if(entry.value==value)return &entry;
    return nullptr;
}
// Throws unless the resource is allowlisted for this character and the value is in its domain.
inline const CharacterResource& RequireCharacterResource(const std::string& id,int value,const std::string& character) {
    const auto resource=FindCharacterResource(id);
    if(!resource)throw std::runtime_error("Unknown character resource.");
    if(character!=resource->character)throw std::runtime_error("Character resource is unsupported for this character.");
    if(!FindResourceValue(*resource,value))throw std::runtime_error("Character resource value is out of range.");
    return *resource;
}
inline std::string ResourceRuleLabel(const std::string& id,int value) {
    const auto resource=FindCharacterResource(id);if(!resource)return "Unknown resource";
    const auto entry=FindResourceValue(*resource,value);
    return std::string(resource->label)+": "+(entry?entry->label:"?");
}
// Validated reading of a sample. Nullopt means unavailable: non-finite, fractional,
// negative or outside the researched domain. Never reported as "inactive".
inline std::optional<int> ResourceCountValue(const CharacterResource& resource,float sample) {
    if(resource.encoding==ResourceEncoding::Flag || !std::isfinite(sample) || std::floor(sample)!=sample)return std::nullopt;
    if(resource.encoding==ResourceEncoding::ComputedHelperCount) {
        if(sample<0 || sample>64)return std::nullopt;
        const int count=static_cast<int>(sample);
        return FindResourceValue(resource,count)?std::optional<int>(count):std::nullopt;
    }
    if(resource.encoding==ResourceEncoding::ComputedDigit) {
        if(sample<0)return std::nullopt;
        if(sample>=7000000)return std::nullopt;
        const long whole=static_cast<long>(sample);const int count=static_cast<int>(whole/1000000),digit=static_cast<int>(whole%10);
        if(!count)return 0;                       // empty: no next round
        return digit>=1 && digit<=6?std::optional<int>(digit):std::nullopt;
    }
    const float level=sample/resource.scale+0.f;  // +0 turns -0 into 0
    if(level<0 || (std::floor(level)!=level && std::fabs(resource.scale)==1))return std::nullopt;
    const int value=static_cast<int>(std::floor(level));
    if(!value && resource.zeroIsNone)return 0;
    return FindResourceValue(resource,value)?std::optional<int>(value):std::nullopt;
}
// Gate value for a computed resource: true only for a valid sample whose value is `value`
// (next round for ComputedDigit, live count for ComputedHelperCount).
inline bool ComputedResourceActive(const CharacterResource& resource,int value,float sample) {
    if(!ComputedResource(resource))return false;
    const auto current=ResourceCountValue(resource,sample);
    return current && *current==value;
}
struct ResourceComparison { int opcode; float rhs; };
// Native comparisons for a Count resource value: lower bound then exclusive upper bound.
inline std::vector<ResourceComparison> ResourceComparisons(const CharacterResource& resource,int value) {
    if(resource.encoding!=ResourceEncoding::Count || !FindResourceValue(resource,value))throw std::runtime_error("Unsupported resource comparison.");
    return {{0x13,value*resource.scale},{0x10,value*resource.scale+std::fabs(resource.scale)}};
}
}
