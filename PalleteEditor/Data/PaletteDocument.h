#pragma once
#include <json.hpp>
#include <algorithm>
#include <cstdint>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include "CharacterMoves.h"
#include "CharacterResources.h"
#include "RuleConditions.h"
#include "BattleStats.h"

// Portable, versioned values only. No native pointers, handles or cache bytes.
namespace PaletteData {
using Json=nlohmann::json;
using Links=std::map<int,int>;
struct Overlay { std::string texture; std::set<int> bands; int lighting=0,tintBand=0; };
struct Rainbow { std::set<int> bands; int speed=4,interval=8; };
struct ColorLinks { Links links; int shadeMask=255; };
// Effect on the fighter's line art (drawn by the editor's line shaders). Percentages are 0-100.
// texture: built-in overlay resource or empty, blended into the line color by textureStrength;
// rainbow: hue-wheel line color strength, cycling at rainbowSpeed (deg/s) and varying across the
// sprite by rainbowSpread (hundredths of a degree per world unit); opacity: 100 = native lines,
// 0 = no lines or outline; pulse: brightness pulse amount at pulseRate (tenths of a hertz).
struct LineEffects { std::string texture; int textureStrength=0,rainbow=0,rainbowSpeed=0,rainbowSpread=0,opacity=100,pulse=0,pulseRate=10;
    bool operator==(const LineEffects&) const=default; };
// lineEffects (schema 7): line effect drawn while this rule is active, replacing the palette's base one.
// resourceId/resourceValue (schema 8): allowlisted character resource, see CharacterResources.h.
// conditions/toggle (schema 9): see RuleConditions.h. The fields above are the primary condition.
// stat (schema 10): numeric health/meter/undizzy/combo comparison, see BattleStats.h. A stat
// rule stands alone for now: it cannot be combined or toggled.
// fills (schema 11): group -> its own colors while the rule is active, one color per palette entry of
// that group, in palette order and format. Each fill is a native redirect to an unused palette-texture
// row that the DLL paints (see NativeRedirectPlan.h AssignFillRows); no other group is borrowed.
using Fills=std::map<int,std::vector<uint32_t>>;
struct Transformation { Links links; int shadeMask=255,previewMode=0; std::string activationTag,legacyTrigger; std::string id="legacy",name="Imported transformation"; bool enabled=true; int hypeLevel=-1; std::string moveId;
    std::optional<LineEffects> lineEffects; std::string resourceId; int resourceValue=-1;
    std::vector<Condition> conditions; std::optional<Toggle> toggle; std::optional<StatCondition> stat; Fills fills; std::map<int,int> fillShaders; bool trail=false,outline=false,outlineStatic=false; };
inline bool Combined(const Transformation& rule){return !rule.conditions.empty() || rule.toggle.has_value();}
// The primary trigger as a condition, when it is a typed predicate or a tag.
inline std::optional<Condition> PrimaryCondition(const Transformation& rule) {
    if(rule.stat)return StatTrigger(*rule.stat);
    if(!rule.resourceId.empty())return ResourceCondition(rule.resourceId,rule.resourceValue);
    if(!rule.moveId.empty())return MoveCondition(rule.moveId);
    if(rule.hypeLevel>=0)return HypeCondition(rule.hypeLevel);
    if(!rule.activationTag.empty())return TagCondition(rule.activationTag);
    return std::nullopt;
}
// Every condition that must hold at once: the primary trigger plus `conditions`.
inline std::vector<Condition> RuleConditionSet(const Transformation& rule) {
    std::vector<Condition> result;if(auto primary=PrimaryCondition(rule))result.push_back(*primary);
    result.insert(result.end(),rule.conditions.begin(),rule.conditions.end());return result;
}
// The single move whose ranges the rule's native records follow, if any.
inline std::string RuleMoveId(const Transformation& rule) {
    for(const auto& c:RuleConditionSet(rule))if(!c.moveId.empty())return c.moveId;
    return {};
}
inline bool ExtendedConditions(const Transformation& rule) {
    if(rule.stat && Combined(rule))return true;
    if(rule.toggle)for(const auto* list:{&rule.toggle->start,&rule.toggle->stop})for(const auto& c:*list) {
        if(c.stat || !c.tag.empty())return true;
        if(const auto move=FindCharacterMove(c.moveId);move && move->contextual)return true;
    }
    return false;
}
inline void ValidateCombinedRule(const Transformation& rule) {
    if(!Combined(rule))return;
    for(const auto& extra:rule.conditions)if(extra.stat)throw std::runtime_error("Use the primary slot for a battle stat.");
    if(rule.previewMode!=0 || !rule.legacyTrigger.empty())throw std::runtime_error("Combined and toggle conditions cannot use a legacy trigger or live override.");
    if(rule.conditions.size()>MaxRuleConditions)throw std::runtime_error("A rule can have at most 4 extra conditions.");
    for(const auto& c:rule.conditions)ValidateCondition(c);
    const auto set=RuleConditionSet(rule);ValidateConditionSet(set,"A rule");
    if(rule.toggle)ValidateToggle(*rule.toggle);
    std::string character;
    auto all=set;if(rule.toggle){all.insert(all.end(),rule.toggle->start.begin(),rule.toggle->start.end());all.insert(all.end(),rule.toggle->stop.begin(),rule.toggle->stop.end());}
    for(const auto& c:all) {
        const auto owner=ConditionCharacter(c);
        if(!owner.empty() && !character.empty() && owner!=character)throw std::runtime_error("Rule conditions belong to different characters.");
        if(!owner.empty())character=owner;
    }
}
// Effect drawn on the super-shadow afterimages only (never on the fighter itself).
// texture: built-in overlay resource or empty; blend: 1 texture colors, 0 multiplied by the
// shadow-color shading; tintBand: 0 off, else recolor the texture through that trail palette row;
// hueDegrees/hueSpeed: whole-trail hue shift, optionally animated (degrees per second).
struct SuperShadow { std::string texture; int blend=1,tintBand=0,hueDegrees=0,hueSpeed=0; bool rainbowTrail=false;
    bool operator==(const SuperShadow&) const=default; };
inline bool SuperShadowTexture(const std::string& name) {
    for(auto value:{"BlueSpace","bunny_fishnet","Fire","Fire_large","krainbow","Space","Space_large",
        "umbrellawater","umbrella_crack","umbrella_veins","Water","Water_large"}) if(name==value) return true;
    return false;
}
inline void ValidateLineEffects(const LineEffects& value) {
    if(!value.texture.empty() && !SuperShadowTexture(value.texture)) throw std::runtime_error("Unsupported line texture.");
    if(value.texture.empty()!=(value.textureStrength==0)) throw std::runtime_error("A line texture needs a nonzero strength, and a strength needs a texture.");
    for(int percent:{value.textureStrength,value.rainbow,value.opacity,value.pulse})
        if(percent<0 || percent>100) throw std::runtime_error("Line effect percentages must be 0-100.");
    if(value.rainbowSpeed<-720 || value.rainbowSpeed>720 || value.rainbowSpread<0 || value.rainbowSpread>200 || value.pulseRate<1 || value.pulseRate>100)
        throw std::runtime_error("Line effect speed, spread or rate is out of range.");
    if(value.texture.empty() && !value.rainbow && value.opacity==100 && !value.pulse) throw std::runtime_error("Line effect changes nothing.");
}
inline void ValidateSuperShadow(const SuperShadow& value) {
    if(!value.texture.empty() && !SuperShadowTexture(value.texture)) throw std::runtime_error("Unsupported super-shadow texture.");
    if(value.blend<0 || value.blend>1) throw std::runtime_error("Super-shadow blend is out of range.");
    if(value.tintBand<0 || value.tintBand>255 || (value.tintBand && value.texture.empty())) throw std::runtime_error("Super-shadow tint requires a texture and a valid group.");
    if(value.hueDegrees<0 || value.hueDegrees>359 || value.hueSpeed<-720 || value.hueSpeed>720) throw std::runtime_error("Super-shadow hue is out of range.");
    if(value.texture.empty() && !value.hueDegrees && !value.hueSpeed && !value.rainbowTrail) throw std::runtime_error("Super-shadow effect needs a texture or a hue shift.");
}
struct Document {
    std::string character;
    std::vector<uint32_t> colors;
    uint32_t lineColor=0,shadow1=0,shadow2=0;
    std::vector<int> groupSizes;
    std::optional<Overlay> overlay;
    std::optional<Overlay> secondOverlay;
    std::optional<Rainbow> rainbow;
    std::optional<ColorLinks> colorLinks;
    std::vector<Transformation> transformations;
    std::optional<SuperShadow> superShadow;
    std::optional<LineEffects> lineEffects;
    bool legacy=false;
    // Early community .pal files stop after the colors, without the line and
    // super-shadow trailer. Loading them keeps the live line and shadow colors.
    bool legacyKeepsLineAndShadows=false;
    int legacyHueSpeed=0,legacyHueInterval=0;
};
inline int Integer(const Json& j,int low,int high,const char* name) {
    if(!j.is_number_integer() || (j.is_number_unsigned() && j.get<uint64_t>()>(uint64_t)high))
        throw std::runtime_error(std::string("Invalid ")+name+".");
    auto value=j.get<int64_t>();
    if(value<low || value>high) throw std::runtime_error(std::string(name)+" is out of range.");
    return (int)value;
}
inline uint32_t Color(const Json& j) {
    if(!j.is_number_integer() || (!j.is_number_unsigned() && j.get<int64_t>()<0) || j.get<uint64_t>()>UINT32_MAX)
        throw std::runtime_error("Colors must be unsigned 32-bit integers.");
    return j.get<uint32_t>();
}
inline std::set<int> Bands(const Json& j) {
    if(!j.is_array() || j.empty() || j.size()>255) throw std::runtime_error("Select valid effect groups.");
    std::set<int> result;
    for(auto& value:j) if(!result.insert(Integer(value,1,255,"group")).second) throw std::runtime_error("Duplicate group in palette file.");
    return result;
}
inline Links ReadLinks(const Json& j) {
    if(!j.is_array() || j.empty() || j.size()>255) throw std::runtime_error("Invalid color-link list.");
    Links result;
    for(auto& pair:j) {
        if(!pair.is_array() || pair.size()!=2) throw std::runtime_error("Color links must contain source/destination pairs.");
        int source=Integer(pair[0],1,255,"source group"),destination=Integer(pair[1],1,255,"destination group");
        if(source==destination || !result.emplace(source,destination).second) throw std::runtime_error("Duplicate source group or self-link.");
    }
    return result;
}
inline Fills ReadFills(const Json& j) {
    if(!j.is_array() || j.empty() || j.size()>255) throw std::runtime_error("Invalid color fill list.");
    Fills result;
    for(auto& fill:j) {
        if(!fill.is_object() || fill.size()!=(fill.contains("shader")?3:2) || !fill.at("colors").is_array()) throw std::runtime_error("Color fills need a group and its colors.");
        const int band=Integer(fill.at("band"),1,255,"color fill group");
        const auto& colors=fill.at("colors");
        if(colors.empty() || colors.size()>255) throw std::runtime_error("Invalid color fill size.");
        std::vector<uint32_t> values; for(auto& value:colors) values.push_back(Color(value));
        if(!result.emplace(band,std::move(values)).second) throw std::runtime_error("Duplicate color fill group.");
    }
    return result;
}
inline Json WriteFills(const Fills& fills) {
    Json result=Json::array();
    for(const auto& [band,colors]:fills) result.push_back({{"band",band},{"colors",colors}});
    return result;
}
// Disabled rules reserve their shades too: enabling cannot silently mask another rule.
inline void ValidateRuleConflicts(const std::vector<Transformation>& rules) {
    if(rules.size()>32)throw std::runtime_error("Expected at most 32 transformation rules.");
    std::set<std::string> ids;
    for(size_t index=0;index<rules.size();++index) {
        const auto& rule=rules[index];
        if(rule.id.empty() || rule.id.size()>64 || !std::all_of(rule.id.begin(),rule.id.end(),[](unsigned char c){return (c>='a'&&c<='z') || (c>='A'&&c<='Z') || (c>='0'&&c<='9') || c=='-' || c=='_';}) || !ids.insert(rule.id).second)throw std::runtime_error("Rule IDs must be unique ASCII identifiers (64 bytes maximum).");
        if(rule.name.empty() || rule.name.size()>96 || std::any_of(rule.name.begin(),rule.name.end(),[](unsigned char c){return c<32 || c==127;}))throw std::runtime_error("Rule names require 1 to 96 bytes of printable text.");
        if((rule.links.empty() && rule.fills.empty() && !rule.trail && !rule.outline) || rule.shadeMask<1 || rule.shadeMask>255)throw std::runtime_error("Each rule needs links, color fills, a trail or an outline and at least one shader shade.");
        for(const auto& [band,colors]:rule.fills) {
            if(band<1 || band>255 || colors.empty() || colors.size()>255)throw std::runtime_error("Invalid color fill.");
            if(rule.links.count(band))throw std::runtime_error("Group "+std::to_string(band)+" both borrows and sets colors in one rule.");
        }
        if(rule.hypeLevel < -1 || rule.hypeLevel>3)throw std::runtime_error("Unsupported Beowulf Hype level.");
        ValidateCombinedRule(rule);
        if(rule.hypeLevel>=0 && (rule.previewMode!=0 || !rule.activationTag.empty() || !rule.legacyTrigger.empty() || !rule.moveId.empty() || !rule.resourceId.empty()))throw std::runtime_error("Hype predicates cannot combine with other triggers or live overrides.");
        if(rule.resourceId.empty()!=(rule.resourceValue<0))throw std::runtime_error("Incomplete character resource predicate.");
        if(!rule.resourceId.empty()) {
            const auto resource=FindCharacterResource(rule.resourceId);
            if(!resource || !FindResourceValue(*resource,rule.resourceValue))throw std::runtime_error("Unknown character resource or value.");
            if(rule.previewMode!=0 || !rule.activationTag.empty() || !rule.legacyTrigger.empty() || !rule.moveId.empty())throw std::runtime_error("Character resources cannot combine with other triggers or live overrides.");
        }
        if(rule.stat) {
            ValidateStatCondition(*rule.stat);
            if(rule.previewMode!=0 || !rule.activationTag.empty() || !rule.legacyTrigger.empty() || !rule.moveId.empty() || rule.hypeLevel!=-1 || !rule.resourceId.empty())
                throw std::runtime_error("Battle stat conditions cannot combine with other triggers or live overrides.");
        }
        if(!rule.moveId.empty() && (!FindCharacterMove(rule.moveId) || rule.previewMode!=0 || rule.hypeLevel!=-1 || !rule.activationTag.empty() || !rule.legacyTrigger.empty()))throw std::runtime_error("Unknown or mixed character move predicate.");
        for(size_t other=0;other<index;++other) {
            const auto& previous=rules[other];
            // Different values of one discrete resource never hold at once. A rule needs every
            // condition in its set, so one exclusive pair keeps the two rules apart. Toggle
            // state is not considered: two toggles may be on together.
            bool exclusive=rule.stat && previous.stat && StatConditionsExclusive(*rule.stat,*previous.stat);
            for(const auto& a:RuleConditionSet(rule))for(const auto& b:RuleConditionSet(previous))exclusive=exclusive || ConditionsExclusive(a,b);
            if(exclusive || !(rule.shadeMask&previous.shadeMask))continue;
            // Links and fills both redirect their source band, so they reserve its shades alike.
            auto owns=[](const Transformation& r,int band){return r.links.count(band)>0 || r.fills.count(band)>0;};
            std::vector<int> sources;for(const auto& link:rule.links)sources.push_back(link.first);for(const auto& fill:rule.fills)sources.push_back(fill.first);
            for(int source:sources)if(owns(previous,source))throw std::runtime_error("Rules overlap on native band "+std::to_string(source)+". Use disjoint shades or mutually exclusive triggers.");
        }
    }
}
inline LineEffects ReadLineEffects(const Json& e) {
    if(!e.is_object() || e.size()!=8) throw std::runtime_error("Invalid line effects.");
    LineEffects value;
    if(!e.at("texture").is_null()) { value.texture=e.at("texture").get<std::string>(); if(value.texture.empty()) throw std::runtime_error("Invalid line texture."); }
    value.textureStrength=Integer(e.at("textureStrength"),0,100,"line texture strength");
    value.rainbow=Integer(e.at("rainbow"),0,100,"line rainbow strength");
    value.rainbowSpeed=Integer(e.at("rainbowSpeed"),-720,720,"line rainbow speed");
    value.rainbowSpread=Integer(e.at("rainbowSpread"),0,200,"line rainbow spread");
    value.opacity=Integer(e.at("opacity"),0,100,"line opacity");
    value.pulse=Integer(e.at("pulse"),0,100,"line pulse");
    value.pulseRate=Integer(e.at("pulseRate"),1,100,"line pulse rate");
    ValidateLineEffects(value); return value;
}
inline Json WriteLineEffects(const LineEffects& l) {
    return Json{{"texture",l.texture.empty()?Json(nullptr):Json(l.texture)},{"textureStrength",l.textureStrength},
        {"rainbow",l.rainbow},{"rainbowSpeed",l.rainbowSpeed},{"rainbowSpread",l.rainbowSpread},{"opacity",l.opacity},
        {"pulse",l.pulse},{"pulseRate",l.pulseRate}};
}
inline Document Decode(const Json& j) {
    if(!j.is_object() || j.at("format")!="skullgirls-palette")
        throw std::runtime_error("Unsupported palette file format or version.");
    const int version=Integer(j.at("version"),1,15,"palette version");
    Document d; d.character=j.at("character").get<std::string>();
    if(d.character.empty() || d.character.size()>32 || !std::all_of(d.character.begin(),d.character.end(),[](unsigned char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9');}))
        throw std::runtime_error("Invalid character identifier.");
    auto& colors=j.at("colors");
    if(!colors.is_array() || colors.empty() || colors.size()>4096) throw std::runtime_error("Invalid palette color count.");
    for(auto& value:colors) d.colors.push_back(Color(value));
    auto& sizes=j.at("groupSizes");
    if(!sizes.is_array() || sizes.empty() || sizes.size()>256) throw std::runtime_error("Invalid palette group layout.");
    size_t count=0;
    for(auto& value:sizes) { int size=Integer(value,0,255,"group size"); d.groupSizes.push_back(size); count+=size; }
    if(d.groupSizes[0]!=1 || count!=d.colors.size()) throw std::runtime_error("Group layout does not match color count.");
    d.lineColor=Color(j.at("lineColor")); auto& shadows=j.at("superShadowColors");
    if(!shadows.is_array() || shadows.size()!=2) throw std::runtime_error("Expected two super-shadow colors.");
    d.shadow1=Color(shadows[0]); d.shadow2=Color(shadows[1]);
    const auto& effects=j.at("effects"); if(!effects.is_object()) throw std::runtime_error("Invalid effect settings.");
    auto readOverlay=[](const Json& e) {
        Overlay value; value.texture=e.at("texture").get<std::string>();
        if(value.texture.empty() || value.texture.size()>15 || !std::all_of(value.texture.begin(),value.texture.end(),[](unsigned char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_';}))
            throw std::runtime_error("Invalid overlay texture name.");
        value.bands=Bands(e.at("bands")); value.lighting=Integer(e.at("lighting"),0,2,"overlay lighting");
        value.tintBand=Integer(e.at("tintBand"),0,255,"overlay tint group"); return value;
    };
    if(!effects.at("overlay").is_null()) d.overlay=readOverlay(effects.at("overlay"));
    if(version==2 || (version>=3 && effects.contains("secondOverlay"))) {
        if(!d.overlay)throw std::runtime_error("Two-texture palettes require a primary overlay.");
        d.secondOverlay=readOverlay(effects.at("secondOverlay"));
        for(int target:d.secondOverlay->bands)
            if(d.overlay->bands.count(target))throw std::runtime_error("Overlay assignments cannot target the same group.");
    } else if(effects.contains("secondOverlay")) {
        throw std::runtime_error("Second overlay requires palette schema version 2.");
    }
    if(!effects.at("rainbow").is_null()) {
        auto& e=effects.at("rainbow"); Rainbow value; value.bands=Bands(e.at("bands"));
        value.speed=Integer(e.at("speed"),1,255,"rainbow speed"); value.interval=Integer(e.at("interval"),1,255,"rainbow interval"); d.rainbow=value;
    }
    if(!effects.at("colorLinks").is_null()) {
        auto& e=effects.at("colorLinks"); d.colorLinks=ColorLinks{ReadLinks(e.at("links")),Integer(e.at("shadeMask"),1,255,"color-link shade mask")};
    }
    auto readTransformation=[&](const Json& e) {
        Transformation value;
        // Schema 11 rules may set colors without borrowing any group: their link list can be empty.
        if(e.contains("fills")) {
            if(version<11) throw std::runtime_error("Color fills require palette schema version 11.");
            value.fills=ReadFills(e.at("fills"));
            for(const auto& fill:e.at("fills"))if(fill.contains("shader")) {
                if(version<12)throw std::runtime_error("Fill shaders require palette version 12.");
                const int slot=Integer(fill.at("shader"),1,2,"fill shader");
                if(!(slot==1?d.overlay:d.secondOverlay))throw std::runtime_error("Apply the selected overlay slot before using it on a fill.");
                value.fillShaders[fill.at("band").get<int>()]=slot;
            }
        }
        if(e.contains("trail")) {
            if(version<13 || !e.at("trail").is_boolean())throw std::runtime_error("Trail rules require schema 13 and a boolean.");
            value.trail=e.at("trail").get<bool>();
        }
        if(e.contains("outline")) {
            if(version<14 || !e.at("outline").is_boolean())throw std::runtime_error("Outline rules require schema 14 and a boolean.");
            value.outline=e.at("outline").get<bool>();
        }
        if(e.contains("outlineStatic")) {
            if(!value.outline || !e.at("outlineStatic").is_boolean())throw std::runtime_error("A static outline requires an outline rule and a boolean.");
            value.outlineStatic=e.at("outlineStatic").get<bool>();
        }
        if((value.fills.empty() && !value.trail && !value.outline) || !e.at("links").is_array() || !e.at("links").empty()) value.links=ReadLinks(e.at("links"));
        value.shadeMask=Integer(e.at("shadeMask"),1,255,"transformation shade mask");
        value.previewMode=Integer(e.at("previewMode"),0,2,"transformation preview mode");
        value.activationTag=e.at("activationTag").get<std::string>(); value.legacyTrigger=e.at("legacyTrigger").get<std::string>();
        if((!value.activationTag.empty() && !SupportedTag(value.activationTag)) ||
           (value.legacyTrigger!="" && value.legacyTrigger!="annie-supers" && value.legacyTrigger!="filia-color30-flag20" && value.legacyTrigger!="preview-only"))
            throw std::runtime_error("Unsupported transformation trigger.");
        if(!value.activationTag.empty() && !value.legacyTrigger.empty()) throw std::runtime_error("Ambiguous transformation trigger.");
        if(e.contains("predicate")) {
            if(version<4)throw std::runtime_error("Resource predicates require palette schema version 4.");
            const auto& predicate=e.at("predicate");
            if(!predicate.is_object() || !predicate.contains("provider"))throw std::runtime_error("Unsupported predicate provider.");
            if(predicate.at("provider")=="character-resource") {
                if(version<8)throw std::runtime_error("Character resources require palette schema version 8.");
                if(predicate.size()!=3 || !predicate.at("resource").is_string())throw std::runtime_error("Invalid character resource predicate.");
                value.resourceId=predicate.at("resource").get<std::string>();
                const auto resource=FindCharacterResource(value.resourceId);
                if(!resource)throw std::runtime_error("Unknown character resource.");
                if(resource->character!=d.character)throw std::runtime_error("Character resource is unsupported for this character.");
                value.resourceValue=Integer(predicate.at("value"),0,64,"character resource value");
                if(!FindResourceValue(*resource,value.resourceValue))throw std::runtime_error("Character resource value is out of range.");
            } else if(predicate.at("provider")=="battle-stat") {
                if(version<10)throw std::runtime_error("Battle stat conditions require palette schema version 10.");
                if(predicate.size()!=5 || !predicate.at("stat").is_string() || !predicate.at("subject").is_string() || !predicate.at("compare").is_string())
                    throw std::runtime_error("Invalid battle stat predicate.");
                StatCondition condition;
                condition.stat=predicate.at("stat").get<std::string>();condition.subject=predicate.at("subject").get<std::string>();
                condition.compare=predicate.at("compare").get<std::string>();condition.value=Integer(predicate.at("value"),0,999,"battle stat value");
                ValidateStatCondition(condition);value.stat=condition;
            } else if(predicate.size()!=2)throw std::runtime_error("Unsupported predicate provider.");
            else if(predicate.at("provider")=="character-move") {
                if(version<5)throw std::runtime_error("Character moves require palette schema version 5.");
                value.moveId=predicate.at("move").get<std::string>();
                const auto move=FindCharacterMove(value.moveId);
                if(!move || move->character!=d.character)throw std::runtime_error("Unsupported move for this character.");
            } else if(predicate.at("provider")=="beowulf-hype") {
                if(d.character!="Beowulf")throw std::runtime_error("Beowulf Hype predicates are unsupported for this character.");
                value.hypeLevel=Integer(predicate.at("level"),0,3,"Beowulf Hype level");
            } else throw std::runtime_error("Unsupported predicate provider.");
        }
        if(e.contains("conditions") || e.contains("toggle")) {
            if(version<9)throw std::runtime_error("Combined and toggle conditions require palette schema version 9.");
            if(e.contains("conditions"))value.conditions=ReadConditionList(e.at("conditions"),d.character,"Rule conditions");
            if(e.contains("toggle")) {
                const auto& toggle=e.at("toggle");
                if(!toggle.is_object() || toggle.size()!=2)throw std::runtime_error("Invalid rule toggle.");
                value.toggle=Toggle{ReadConditionList(toggle.at("start"),d.character,"Toggle start"),ReadConditionList(toggle.at("stop"),d.character,"Toggle stop")};
            }
            ValidateCombinedRule(value);
        }
        if(!Combined(value) && value.moveId.empty() && !value.stat && value.hypeLevel<0 && value.resourceId.empty() && value.previewMode==0 && value.activationTag.empty() && (value.legacyTrigger.empty() || value.legacyTrigger=="preview-only"))
            throw std::runtime_error("Automatic transformation has no trigger.");
        if(e.contains("lineEffects")) {
            if(version<7) throw std::runtime_error("Rule line effects require palette schema version 7.");
            value.lineEffects=ReadLineEffects(e.at("lineEffects"));
        }
        return value;
    };
    if(version<3) {
        if(effects.contains("transformations")) throw std::runtime_error("Rule collections require schema version 3.");
        if(!effects.at("transformation").is_null()) d.transformations.push_back(readTransformation(effects.at("transformation")));
    } else {
        if(effects.contains("transformation")) throw std::runtime_error("Version 3 requires a rule collection, not a single transformation.");
        const auto& rules=effects.at("transformations");
        if(!rules.is_array() || rules.size()>32) throw std::runtime_error("Expected at most 32 transformation rules.");
        for(const auto& e:rules) {
            auto value=readTransformation(e);
            value.id=e.at("id").get<std::string>(); value.name=e.at("name").get<std::string>();
            if(!e.at("enabled").is_boolean()) throw std::runtime_error("Rule enabled must be boolean.");
            value.enabled=e.at("enabled").get<bool>(); d.transformations.push_back(value);
        }
    }
    if(effects.contains("superShadow")) {
        if(version<6) throw std::runtime_error("Super-shadow effects require palette schema version 6.");
        const auto& e=effects.at("superShadow");
        if(!e.is_object() || e.size()!=(e.contains("rainbowTrail")?6:5)) throw std::runtime_error("Invalid super-shadow effect.");
        SuperShadow value;
        if(e.contains("rainbowTrail")) {
            if(version<13 || !e.at("rainbowTrail").is_boolean())throw std::runtime_error("Rainbow trails require schema 13 and a boolean.");
            value.rainbowTrail=e.at("rainbowTrail").get<bool>();
        }
        if(!e.at("texture").is_null()) { value.texture=e.at("texture").get<std::string>(); if(value.texture.empty()) throw std::runtime_error("Invalid super-shadow texture."); }
        value.blend=Integer(e.at("blend"),0,1,"super-shadow blend"); value.tintBand=Integer(e.at("tintBand"),0,255,"super-shadow tint group");
        value.hueDegrees=Integer(e.at("hueDegrees"),0,359,"super-shadow hue"); value.hueSpeed=Integer(e.at("hueSpeed"),-720,720,"super-shadow hue speed");
        ValidateSuperShadow(value); d.superShadow=value;
    } else if(version==6) throw std::runtime_error("Palette schema version 6 requires a super-shadow effect.");
    if(effects.contains("lineEffects")) {
        if(version<7) throw std::runtime_error("Line effects require palette schema version 7.");
        d.lineEffects=ReadLineEffects(effects.at("lineEffects"));
    }
    if(version==7 && !d.lineEffects && std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return rule.lineEffects.has_value();}))
        throw std::runtime_error("Palette schema version 7 requires line effects.");
    if(version==8 && std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return !rule.resourceId.empty();}))
        throw std::runtime_error("Palette schema version 8 requires a character resource rule.");
    if(version==9 && std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return Combined(rule);}))
        throw std::runtime_error("Palette schema version 9 requires a combined or toggle rule.");
    if(version==10 && std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return rule.stat.has_value();}))
        throw std::runtime_error("Palette schema version 10 requires a battle stat rule.");
    if((version==15)!=std::any_of(d.transformations.begin(),d.transformations.end(),ExtendedConditions))
        throw std::runtime_error("Extended toggle conditions and combined battle stats require palette version 15.");
    if(version==14 && std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return rule.outline;}))
        throw std::runtime_error("Palette schema version 14 requires an outline rule.");
    if(version==13 && !(d.superShadow && d.superShadow->rainbowTrail) &&
       std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return rule.trail;}))
        throw std::runtime_error("Palette schema version 13 requires a trail rule or rainbow trail.");
    if(version==12 && std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return !rule.fillShaders.empty();}))
        throw std::runtime_error("Palette version 12 requires a fill shader.");
    if(version==11 && std::none_of(d.transformations.begin(),d.transformations.end(),[](const auto& rule){return !rule.fills.empty();}))
        throw std::runtime_error("Palette schema version 11 requires a color fill.");
    auto band=[&](int value) { if(value<1 || value>=(int)d.groupSizes.size() || !d.groupSizes[value]) throw std::runtime_error("Effect refers to an absent group."); };
    if(d.superShadow && d.superShadow->tintBand) band(d.superShadow->tintBand);
    if(d.overlay) { for(int value:d.overlay->bands) band(value); if(d.overlay->tintBand) band(d.overlay->tintBand); }
    if(d.secondOverlay) { for(int value:d.secondOverlay->bands) band(value); if(d.secondOverlay->tintBand) band(d.secondOverlay->tintBand); }
    if(d.rainbow) for(int value:d.rainbow->bands) band(value);
    if(d.colorLinks) for(auto& rule:d.colorLinks->links) { band(rule.first); band(rule.second); }
    for(const auto& transformation:d.transformations) for(auto& rule:transformation.links) { band(rule.first); band(rule.second); }
    for(const auto& transformation:d.transformations) for(const auto& [value,colors]:transformation.fills) {
        band(value);
        if(colors.size()!=(size_t)d.groupSizes[value]) throw std::runtime_error("Color fill for group "+std::to_string(value)+" needs one color per palette entry.");
    }
    ValidateRuleConflicts(d.transformations);
    return d;
}
inline Json Encode(const Document& d) {
    ValidateRuleConflicts(d.transformations);
    Json effects={{"overlay",nullptr},{"rainbow",nullptr},{"colorLinks",nullptr},{"transformation",nullptr}};
    if(d.overlay) effects["overlay"]={{"texture",d.overlay->texture},{"bands",d.overlay->bands},{"lighting",d.overlay->lighting},{"tintBand",d.overlay->tintBand}};
    if(d.secondOverlay) {
        const auto& second=*d.secondOverlay;
        effects["secondOverlay"]={{"texture",second.texture},{"bands",second.bands},{"lighting",second.lighting},{"tintBand",second.tintBand}};
    }
    if(d.rainbow) effects["rainbow"]={{"bands",d.rainbow->bands},{"speed",d.rainbow->speed},{"interval",d.rainbow->interval}};
    if(d.colorLinks) effects["colorLinks"]={{"links",d.colorLinks->links},{"shadeMask",d.colorLinks->shadeMask}};
    effects.erase("transformation"); effects["transformations"]=Json::array();
    bool resources=false,moves=false,lineRules=false,characterResources=false,combined=false,stats=false,fills=false,fillShaders=false,trails=false,outlines=false;
    for(const auto& rule:d.transformations) { effects["transformations"].push_back({{"id",rule.id},{"name",rule.name},{"enabled",rule.enabled},
        {"links",rule.links.empty()?Json::array():Json(rule.links)},{"shadeMask",rule.shadeMask},{"previewMode",rule.previewMode},{"activationTag",rule.activationTag},{"legacyTrigger",rule.legacyTrigger}});
        if(rule.hypeLevel>=0){resources=true;effects["transformations"].back()["predicate"]={{"provider","beowulf-hype"},{"level",rule.hypeLevel}};}
        if(!rule.moveId.empty()){moves=true;effects["transformations"].back()["predicate"]={{"provider","character-move"},{"move",rule.moveId}};}
        if(!rule.resourceId.empty()){characterResources=true;effects["transformations"].back()["predicate"]={{"provider","character-resource"},{"resource",rule.resourceId},{"value",rule.resourceValue}};}
        if(rule.stat){stats=true;effects["transformations"].back()["predicate"]={{"provider","battle-stat"},{"stat",rule.stat->stat},{"subject",rule.stat->subject},{"compare",rule.stat->compare},{"value",rule.stat->value}};}
        if(rule.lineEffects){lineRules=true;effects["transformations"].back()["lineEffects"]=WriteLineEffects(*rule.lineEffects);}
        if(!rule.conditions.empty()){combined=true;effects["transformations"].back()["conditions"]=WriteConditionList(rule.conditions);}
        if(rule.toggle){combined=true;effects["transformations"].back()["toggle"]={{"start",WriteConditionList(rule.toggle->start)},{"stop",WriteConditionList(rule.toggle->stop)}};}
        if(rule.trail){trails=true;effects["transformations"].back()["trail"]=true;}
        if(rule.outlineStatic && !rule.outline)throw std::runtime_error("A static outline requires an outline rule.");
        if(rule.outline){outlines=true;effects["transformations"].back()["outline"]=true;}
        if(rule.outlineStatic)effects["transformations"].back()["outlineStatic"]=true;
        for(const auto& [band,slot]:rule.fillShaders)
            if(!rule.fills.count(band))throw std::runtime_error("Shader requires a matching fill.");
        if(!rule.fills.empty()){
            fills=true;
            auto entries=WriteFills(rule.fills);
            for(auto& entry:entries) {
                auto it=rule.fillShaders.find(entry.at("band").get<int>());
                if(it!=rule.fillShaders.end()){entry["shader"]=it->second;fillShaders=true;}
            }
            effects["transformations"].back()["fills"]=std::move(entries);
        }
    }
    if(d.superShadow) {
        const auto& s=*d.superShadow;
        effects["superShadow"]={{"texture",s.texture.empty()?Json(nullptr):Json(s.texture)},{"blend",s.blend},{"tintBand",s.tintBand},
            {"hueDegrees",s.hueDegrees},{"hueSpeed",s.hueSpeed}};
        if(s.rainbowTrail){trails=true;effects["superShadow"]["rainbowTrail"]=true;}
    }
    if(d.lineEffects) effects["lineEffects"]=WriteLineEffects(*d.lineEffects);
    Json j={{"format","skullgirls-palette"},{"version",std::any_of(d.transformations.begin(),d.transformations.end(),ExtendedConditions)?15:outlines?14:trails?13:fillShaders?12:fills?11:stats?10:combined?9:characterResources?8:d.lineEffects || lineRules?7:d.superShadow?6:moves?5:resources?4:3},{"character",d.character},{"groupSizes",d.groupSizes},
        {"colors",d.colors},{"lineColor",d.lineColor},{"superShadowColors",{d.shadow1,d.shadow2}},{"effects",effects}};
    Decode(j); return j;
}
inline uint32_t LittleEndian(const std::vector<unsigned char>& bytes,size_t offset) {
    if(offset+4>bytes.size()) throw std::runtime_error("Truncated legacy palette.");
    return (uint32_t)bytes[offset]|((uint32_t)bytes[offset+1]<<8)|((uint32_t)bytes[offset+2]<<16)|((uint32_t)bytes[offset+3]<<24);
}
inline Document DecodeLegacyPrefix(const std::vector<unsigned char>& bytes) {
    if(bytes.size()<34) throw std::runtime_error("Truncated legacy palette.");
    auto end=std::find(bytes.begin(),bytes.begin()+16,0);
    if(end==bytes.begin()+16 || end==bytes.begin()) throw std::runtime_error("Invalid legacy character identifier.");
    Document d; d.legacy=true; d.character=std::string(bytes.begin(),end);
    uint32_t count=LittleEndian(bytes,16);
    const size_t colorsEnd=count<1 || count>4096?0:22+4*(size_t)(count-1);
    const bool colorsOnly=colorsEnd && bytes.size()==colorsEnd;
    if(!colorsEnd || (!colorsOnly && bytes.size()<colorsEnd+12)) throw std::runtime_error("Legacy palette size or color count is invalid.");
    d.legacyHueSpeed=bytes[20]; d.legacyHueInterval=bytes[21];
    if(d.legacyHueSpeed && !d.legacyHueInterval) throw std::runtime_error("Legacy rainbow has an invalid interval.");
    d.colors.push_back(0); size_t offset=22;
    for(uint32_t color=1;color<count;color++,offset+=4) d.colors.push_back(LittleEndian(bytes,offset));
    if(colorsOnly) { d.legacyKeepsLineAndShadows=true; return d; }
    d.lineColor=LittleEndian(bytes,offset); d.shadow1=LittleEndian(bytes,offset+4); d.shadow2=LittleEndian(bytes,offset+8);
    return d;
}
inline void AppendWord(std::vector<unsigned char>& bytes,uint32_t value) {
    for(int shift=0;shift<32;shift+=8) bytes.push_back((unsigned char)(value>>shift));
}
inline std::vector<unsigned char> EncodePal(const Document& d,bool colorsOnly=false) {
    auto json=Encode(d); // validate before producing either file representation
    // The legacy prefix omits color 0 (always transparent). Some characters, such as Black Dahlia,
    // use transparent white rather than zero; the effect block keeps the exact value.
    if(d.character.size()>15 || d.colors[0]>>24) throw std::runtime_error("Legacy .pal compatibility requires a short character identifier and transparent color zero.");
    std::vector<unsigned char> bytes(16);
    std::copy(d.character.begin(),d.character.end(),bytes.begin()); AppendWord(bytes,(uint32_t)d.colors.size());
    bytes.push_back(d.rainbow?(unsigned char)d.rainbow->speed:0);
    bytes.push_back(d.rainbow?(unsigned char)d.rainbow->interval:0);
    for(size_t color=1;color<d.colors.size();color++) AppendWord(bytes,d.colors[color]);
    AppendWord(bytes,d.lineColor); AppendWord(bytes,d.shadow1); AppendWord(bytes,d.shadow2);
    if(!colorsOnly) {
        const unsigned char marker[]={'S','G','P','E','F','X','1',0}; bytes.insert(bytes.end(),std::begin(marker),std::end(marker));
        auto payload=json.dump(); AppendWord(bytes,(uint32_t)payload.size()); bytes.insert(bytes.end(),payload.begin(),payload.end());
    }
    return bytes;
}
// Checks a document's colors against the live group sizes (color 0 included).
// Files saved before a game update gave a character more colors hold fewer.
// The game appended the new colors after the existing groups (Annie went from
// 225 to 239 when "star" and "star vfx4" were added), so such a file is
// accepted when it ends on a group boundary. Returns true for an older count.
inline bool CheckColorLayout(const Document& d,const std::vector<int>& live) {
    size_t total=0; for(int size:live) total+=size;
    const size_t count=d.colors.size();
    if(count==total) {
        if(!d.legacy && d.groupSizes!=live) throw std::runtime_error("Palette file group layout does not match this game build.");
        return false;
    }
    if(count>total || count<2) throw std::runtime_error("Palette file color count does not match this character.");
    if(!d.legacy) {
        if(d.groupSizes.size()>=live.size() || !std::equal(d.groupSizes.begin(),d.groupSizes.end(),live.begin()))
            throw std::runtime_error("Palette file group layout does not match this game build.");
        return true;
    }
    size_t end=0;
    for(int size:live) { end+=size; if(end==count) return true; if(end>count) break; }
    throw std::runtime_error("Palette file color count does not match this character.");
}
inline Document DecodePalExact(const std::vector<unsigned char>& bytes);
// Editor builds from early December 2025 wrote colors-only .pal files in text mode, so on
// Windows every 0x0A byte gained a 0x0D in front. Undo that only when the result is an
// exact colors-only file; every other format was always written in binary mode.
inline Document DecodePal(const std::vector<unsigned char>& bytes) {
    try { return DecodePalExact(bytes); }
    catch(const std::exception&) {
        std::vector<unsigned char> binary; binary.reserve(bytes.size());
        for(size_t i=0;i<bytes.size();i++) if(!(bytes[i]=='\r' && i+1<bytes.size() && bytes[i+1]=='\n')) binary.push_back(bytes[i]);
        if(binary.size()!=bytes.size()) {
            try { auto d=DecodeLegacyPrefix(binary); if(d.legacyKeepsLineAndShadows) return d; } catch(const std::exception&) {}
        }
        throw;
    }
}
inline Document DecodePalExact(const std::vector<unsigned char>& bytes) {
    auto legacy=DecodeLegacyPrefix(bytes); size_t prefix=22+4*(legacy.colors.size()-1)+12;
    if(legacy.legacyKeepsLineAndShadows || bytes.size()==prefix) return legacy;
    const unsigned char marker[]={'S','G','P','E','F','X','1',0};
    if(bytes.size()<prefix+12 || !std::equal(std::begin(marker),std::end(marker),bytes.begin()+prefix))
        throw std::runtime_error("Unsupported or damaged .pal extension.");
    uint32_t length=LittleEndian(bytes,prefix+8);
    if(length>4*1024*1024 || bytes.size()!=prefix+12+(size_t)length) throw std::runtime_error("Truncated or oversized .pal effect block.");
    auto full=Decode(Json::parse(bytes.begin()+prefix+12,bytes.end()));
    if(full.character!=legacy.character || full.colors.size()!=legacy.colors.size() || full.colors[0]>>24 ||
       !std::equal(full.colors.begin()+1,full.colors.end(),legacy.colors.begin()+1) || full.lineColor!=legacy.lineColor || full.shadow1!=legacy.shadow1 || full.shadow2!=legacy.shadow2 ||
       (full.rainbow?full.rainbow->speed:0)!=legacy.legacyHueSpeed || (full.rainbow?full.rainbow->interval:0)!=legacy.legacyHueInterval)
        throw std::runtime_error("The .pal color prefix and effect block disagree.");
    return full;
}
inline Document ReadFile(const std::filesystem::path& path) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    if(!in) throw std::runtime_error("Could not open palette file.");
    auto size=in.tellg();
    if(size<=0 || size>4*1024*1024) throw std::runtime_error("Palette file is empty or too large.");
    std::vector<unsigned char> bytes((size_t)size); in.seekg(0); in.read((char*)bytes.data(),bytes.size());
    if(!in) throw std::runtime_error("Could not read complete palette file.");
    auto extension=path.extension().string(); std::transform(extension.begin(),extension.end(),extension.begin(),[](unsigned char c){return (char)std::tolower(c);});
    if(extension==".pal") return DecodePal(bytes);
    return Decode(Json::parse(bytes.begin(),bytes.end()));
}
}
