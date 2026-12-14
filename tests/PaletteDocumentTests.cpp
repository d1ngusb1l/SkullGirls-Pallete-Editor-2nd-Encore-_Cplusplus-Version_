#include "Data/PaletteDocument.h"
#include "Data/AtomicFile.h"
#include "Data/NativeRedirectPlan.h"
#include "Data/BeowulfHype.h"
#include <unordered_map>
#include "Data/ResourceGateService.h"
#include "Data/HelperCount.h"
#include "Data/MiscConditions.h"
#include <limits>
#include <iostream>
#include <functional>

namespace {
int checks=0;
void Require(bool condition,const char* message) { ++checks; if(!condition) throw std::runtime_error(message); }
void Reject(const std::function<void()>& action,const char* message) {
    bool rejected=false; try { action(); } catch(const std::exception&) { rejected=true; } Require(rejected,message);
}
PaletteData::Document Example() {
    PaletteData::Document d; d.character="Annie"; d.groupSizes={1,2,3};
    d.colors={0,0xffffffff,0x80ff0080,0x010000ff,0xff123456,0x7fabcdef};
    d.lineColor=0xff000001; d.shadow1=0x11223344; d.shadow2=0xffabcdef;
    d.overlay=PaletteData::Overlay{"Fire",{1},1,2};
    d.rainbow=PaletteData::Rainbow{{1,2},4,8};
    d.colorLinks=PaletteData::ColorLinks{{{1,2}},0xa5};
    d.transformations={PaletteData::Transformation{{{2,1}},0x81,0,"SUPER",""}};
    return d;
}
}
int main() {
    try {
        using namespace PaletteData;
        auto d=Example(); auto json=Encode(d); auto extended=EncodePal(d);
        auto dual=d;
        dual.secondOverlay=Overlay{"Water",{2},0,1};
        const auto dualBytes=EncodePal(dual);
        Require(Encode(DecodePal(dualBytes))==Encode(dual),"Two overlays did not round-trip.");
        Require(DecodeLegacyPrefix(dualBytes).colors==d.colors,"Two overlays changed the legacy prefix.");
        auto overlap=dual;
        overlap.secondOverlay->bands={1};
        Reject([&]{EncodePal(overlap);},"Overlapping overlay groups accepted.");
        auto missing=dual;
        missing.overlay.reset();
        Reject([&]{EncodePal(missing);},"Second overlay without a primary accepted.");
        Require(Encode(DecodePal(extended))==json,"Extended .pal did not round-trip all colors and effects.");
        auto oldReader=DecodeLegacyPrefix(extended);
        Require(oldReader.colors==d.colors && oldReader.lineColor==d.lineColor && oldReader.shadow1==d.shadow1 && oldReader.shadow2==d.shadow2,
            "Legacy reader could not read colors from extended .pal.");
        Require(oldReader.legacyHueSpeed==4 && oldReader.legacyHueInterval==8,"Legacy hue bytes were discarded.");
        auto plain=EncodePal(d,true); auto legacy=DecodePal(plain);
        Require(legacy.legacy && legacy.colors==d.colors && !legacy.overlay && legacy.transformations.empty(),"Plain legacy palette was not supported.");
        Require(plain.size()==22+4*(d.colors.size()-1)+12,"Legacy binary layout changed.");
        // Transparent non-zero color 0 (Black Dahlia uses 0x00FFFFFF): exact in the effect block.
        auto whiteZero=d; whiteZero.colors[0]=0x00ffffff;
        Require(Encode(DecodePal(EncodePal(whiteZero)))==Encode(whiteZero),"Transparent white color zero did not round-trip.");
        Require(DecodePal(EncodePal(whiteZero,true)).colors[0]==0,"Legacy export carried color zero.");
        auto opaqueZero=d; opaqueZero.colors[0]=0xff000000; Reject([&]{EncodePal(opaqueZero);},"Opaque color zero accepted.");
        {
            auto bytes=EncodePal(whiteZero); const std::string from="16777215",to="4278190080"; // block color 0 -> opaque
            auto at=std::search(bytes.begin(),bytes.end(),from.begin(),from.end());Require(at!=bytes.end(),"Color zero missing from effect block.");
            bytes.erase(at,at+from.size());bytes.insert(at,to.begin(),to.end());
            const uint32_t length=LittleEndian(bytes,22+4*(d.colors.size()-1)+12+8)+2;
            for(int i=0;i<4;i++)bytes[22+4*(d.colors.size()-1)+12+8+i]=(unsigned char)(length>>(8*i));
            Reject([&]{DecodePal(bytes);},"Opaque color zero in the effect block accepted.");
        }
        auto corrupt=extended; corrupt.pop_back(); Reject([&]{DecodePal(corrupt);},"Truncated extension accepted.");
        corrupt=extended; corrupt[22]^=1; Reject([&]{DecodePal(corrupt);},"Disagreeing color prefix accepted.");
        corrupt=extended; corrupt[plain.size()+6]='2'; Reject([&]{DecodePal(corrupt);},"Unknown extension version accepted.");
        corrupt=extended; for(size_t i=plain.size()+8;i<plain.size()+12;i++) corrupt[i]=255;
        Reject([&]{DecodePal(corrupt);},"Oversized extension accepted.");
        corrupt=plain; corrupt.resize(20); Reject([&]{DecodePal(corrupt);},"Truncated legacy file accepted.");
        corrupt=plain; corrupt[16]=0; corrupt[17]=corrupt[18]=corrupt[19]=0;
        Reject([&]{DecodePal(corrupt);},"Zero color-count legacy file accepted.");
        corrupt=plain; corrupt.push_back(1); Reject([&]{DecodePal(corrupt);},"Unknown legacy suffix silently ignored.");
        {
            // Early community files end after the colors: no line or super-shadow trailer.
            // Shaped like a real 121-color Filia file (unused hue interval byte 0xFE, 502 bytes).
            std::vector<unsigned char> early(16,0); const std::string name="Filia"; std::copy(name.begin(),name.end(),early.begin());
            AppendWord(early,121); early.push_back(0); early.push_back(0xFE);
            for(uint32_t i=1;i<121;i++) AppendWord(early,0xFF000000u|i*0x010203u);
            Require(early.size()==502,"Early colors-only fixture has the wrong size.");
            auto loaded=DecodePal(early);
            Require(loaded.legacy && loaded.legacyKeepsLineAndShadows && loaded.character=="Filia" && loaded.colors.size()==121 &&
                    loaded.colors[0]==0 && loaded.colors[120]==(0xFF000000u|120*0x010203u) && !loaded.rainbow,"Colors-only legacy palette was not loaded.");
            Require(!DecodePal(plain).legacyKeepsLineAndShadows,"Complete legacy palette lost its line and shadow colors.");
            auto partial=early; for(int i=0;i<8;i++) partial.push_back(0);
            Reject([&]{DecodePal(partial);},"Partial line and shadow trailer accepted.");
            partial=early; partial.pop_back(); Reject([&]{DecodePal(partial);},"Truncated colors-only palette accepted.");
            // The same file written by a December 2025 build in Windows text mode.
            auto withNewlines=early; withNewlines[22]=0x0A; withNewlines[23]=0x0D; withNewlines[24]=0x0A;
            std::vector<unsigned char> textMode;
            for(auto byte:withNewlines){ if(byte==0x0A) textMode.push_back(0x0D); textMode.push_back(byte); }
            Require(textMode.size()==withNewlines.size()+(size_t)std::count(withNewlines.begin(),withNewlines.end(),0x0A) && textMode.size()>withNewlines.size()+1,
                    "Text-mode fixture has the wrong size.");
            auto restored=DecodePal(textMode);
            Require(restored.legacyKeepsLineAndShadows && restored.colors==DecodePal(withNewlines).colors && restored.colors[1]==(0xFF000000u|0x0A0D0Au),
                    "Text-mode colors-only palette was not restored.");
            auto fullTextMode=plain; fullTextMode.insert(fullTextMode.begin()+30,{0x0D,0x0A});
            Reject([&]{DecodePal(fullTextMode);},"Line-ending repair applied to a full legacy palette.");
        }
        {
            // Older color counts: Annie files from before "star" and "star vfx4" hold 225 of 239 colors.
            const std::vector<int> live={3,5,5,6,8};
            Document old; old.legacy=true; old.colors.assign(13,0);
            Require(CheckColorLayout(old,live),"Older legacy color count was rejected.");
            old.colors.assign(27,0); Require(!CheckColorLayout(old,live),"Current legacy color count was flagged as older.");
            old.colors.assign(15,0); Reject([&]{CheckColorLayout(old,live);},"Legacy count inside a group accepted.");
            old.colors.assign(28,0); Reject([&]{CheckColorLayout(old,live);},"Larger color count accepted.");
            Document extended; extended.colors.assign(19,0); extended.groupSizes={3,5,5,6};
            Require(CheckColorLayout(extended,live),"Older extended layout was rejected.");
            extended.groupSizes={3,5,11}; Reject([&]{CheckColorLayout(extended,live);},"Mismatched older layout accepted.");
        }
        auto bad=json; bad["version"]=8; Reject([&]{Decode(bad);},"Unknown schema version accepted.");
        bad=json; bad["colors"][1]=-1; Reject([&]{Decode(bad);},"Negative packed color accepted.");
        bad=json; bad["colors"][1]=4294967296ULL; Reject([&]{Decode(bad);},"Overflowing packed color accepted.");
        bad=json; bad["effects"]["rainbow"]["speed"]=1.5; Reject([&]{Decode(bad);},"Fractional timing accepted.");
        bad=json; bad["effects"]["rainbow"]["bands"]={1,1}; Reject([&]{Decode(bad);},"Duplicate effect groups accepted.");
        bad=json; bad["effects"]["overlay"]["bands"]={3}; Reject([&]{Decode(bad);},"Absent group accepted.");
        bad=json; bad["groupSizes"]={1,2,4}; Reject([&]{Decode(bad);},"Incorrect group layout accepted.");
        bad=json; bad["effects"]["colorLinks"]["links"]={{1,2},{1,2}}; Reject([&]{Decode(bad);},"Duplicate link sources accepted.");
        bad=json; bad["effects"]["transformations"][0]["activationTag"]="AIR"; Reject([&]{Decode(bad);},"Unsupported tag accepted.");
        bad=json; bad["effects"]["transformations"][0]["activationTag"]=""; Reject([&]{Decode(bad);},"Automatic transformation without a trigger accepted.");
        bad=json; bad["effects"]["transformations"][0]["legacyTrigger"]="annie-supers"; Reject([&]{Decode(bad);},"Ambiguous trigger accepted.");
        auto native=d; native.overlay.reset(); native.rainbow.reset(); native.colorLinks.reset(); native.transformations.clear();
        Require(Encode(DecodePal(EncodePal(native)))==Encode(native),"Native effect inheritance did not round-trip.");
        // V1/V2 migrate to exactly one stable rule, retaining forced live modes.
        for(int version:{1,2}) for(int mode:{0,1,2}) {
            auto old=version==1?json:Encode(dual);old["version"]=version;
            auto rule=old["effects"]["transformations"][0];rule["previewMode"]=mode;
            rule.erase("id");rule.erase("name");rule.erase("enabled");
            old["effects"].erase("transformations");old["effects"]["transformation"]=rule;
            auto migrated=Decode(old);
            Require(migrated.transformations.size()==1 && migrated.transformations[0].id=="legacy" && migrated.transformations[0].enabled && migrated.transformations[0].previewMode==mode,"Old transformation mode changed during migration.");
            Require(Encode(DecodePal(EncodePal(migrated)))==Encode(migrated),"Migration did not round-trip as V3.");
        }
        auto multiple=d;multiple.groupSizes={1,2,3,2,2};multiple.colors.resize(10,0xff123456);
        Transformation a{{{1,2}},255,0,"ATTACK","","a","Attack hair",true};
        Transformation b{{{3,4}},255,0,"JUMPING","","b","Jump clothes",true};
        multiple.transformations={a,b};
        const auto both=Encode(multiple);
        Require(both["version"]==3 && Encode(DecodePal(EncodePal(multiple)))==both,"Multiple independent rules did not round-trip.");
        auto modified=multiple;modified.transformations[0].enabled=false;
        Require(Encode(modified)["effects"]["transformations"][1]==both["effects"]["transformations"][1],"Disabling A changed B.");
        modified.transformations[0].activationTag="SUPER";modified.transformations[0].links={{2,1}};
        Require(Encode(modified)["effects"]["transformations"][1]==both["effects"]["transformations"][1],"Editing A changed B.");
        modified.transformations.erase(modified.transformations.begin());
        Require(Encode(modified)["effects"]["transformations"][0]==both["effects"]["transformations"][1],"Removing A changed B.");
        auto invalidRules=both;invalidRules["effects"]["transformations"][1]["id"]="a";
        Reject([&]{Decode(invalidRules);},"Duplicate stable rule ID accepted.");
        invalidRules=both;invalidRules["effects"]["transformations"][1]["enabled"]=1;
        Reject([&]{Decode(invalidRules);},"Numeric enabled accepted.");
        invalidRules=both;invalidRules["effects"]["transformations"][1]["name"]="";
        Reject([&]{Decode(invalidRules);},"Empty name accepted.");
        invalidRules=both;invalidRules["effects"]["transformations"][1]["activationTag"]="HYPE";
        Reject([&]{Decode(invalidRules);},"Unverified resource trigger accepted.");
        invalidRules=both;invalidRules["version"]=2;
        Reject([&]{Decode(invalidRules);},"Lossy collection downgrade accepted.");
        invalidRules=both;invalidRules["effects"]["transformation"]=nullptr;
        Reject([&]{Decode(invalidRules);},"Ambiguous V3 single-rule field accepted.");
        auto conflicting=multiple;conflicting.transformations[1].links={{1,4}};
        Reject([&]{Encode(conflicting);},"Overlapping rule shades accepted.");
        conflicting.transformations[1].enabled=false;
        Reject([&]{Encode(conflicting);},"Disabled rule lost its shade reservation.");
        conflicting.transformations[0].shadeMask=15;conflicting.transformations[1].shadeMask=240;
        Require(Decode(Encode(conflicting)).transformations.size()==2,"Disjoint shades on one source rejected.");
        auto plan=BuildRedirectPlan({},{{1,4}},255,multiple.transformations);
        Require(plan.size()==3 && plan[0].conditionRule==-1 && plan[1].conditionRule==0 && plan[2].conditionRule==1,"Native composition lost conditions or static baseline.");
        // Emulate the observed native forward overwrites for neither/A/B/both.
        for(int active=0;active<4;++active) {
            int destinations[5]={0,1,2,3,4};
            for(const auto& record:plan)if(record.conditionRule<0 || (active&(1<<record.conditionRule)))destinations[RedirectWord(record.bytes.data())]=RedirectWord(record.bytes.data()+4);
            Require(destinations[1]==((active&1)?2:4) && destinations[3]==((active&2)?4:3),"Independent activation truth table failed.");
        }
        auto disabled=multiple.transformations;disabled[0].enabled=false;
        auto disabledPlan=BuildRedirectPlan({}, {},255,disabled);
        Require(disabledPlan.size()==1 && disabledPlan[0].conditionRule==1,"Disabling A removed B's native record.");
        std::vector<unsigned char> nativeRecord(44);RedirectPut(nativeRecord.data(),1);RedirectPut(nativeRecord.data()+4,3);nativeRecord[8]=255;nativeRecord[9]=7;nativeRecord[16]=1;
        auto masked=BuildRedirectPlan(nativeRecord,{{1,2}},15,{});
        Require(masked.size()==2 && masked[0].bytes[8]==240 && masked[0].bytes[9]==7 && masked[0].bytes[16]==1 && masked[1].bytes[8]==15,"Static mask destroyed unrelated native shades or fields.");
        Require(BuildRedirectPlan(nativeRecord,{},255,{})[0].bytes[8]==255,"No rules changed native data.");
        Reject([&]{BuildRedirectPlan({1,2,3},{},255,{});},"Partial native record accepted.");
        Require(DecodePal(EncodePal(multiple,true)).transformations.empty(),"Explicit color-only export retained rules.");
        auto hype=multiple;hype.character="Beowulf";hype.transformations.clear();
        for(int level=0;level<4;++level) {
            Transformation rule{{{1,2}},255,0,"","","hype-"+std::to_string(level),"Hype "+std::to_string(level),true,level};
            hype.transformations.push_back(rule);
        }
        auto invalidInternal=hype;invalidInternal.transformations[0].hypeLevel=-2;
        Reject([&]{Encode(invalidInternal);},"Invalid internal predicate was silently discarded.");
        const auto hypeJson=Encode(hype);
        Require(hypeJson["version"]==4 && Encode(DecodePal(EncodePal(hype)))==hypeJson,"Four Hype predicates did not round-trip.");
        auto badHype=hypeJson;badHype["version"]=3;
        Reject([&]{Decode(badHype);},"Resource predicates silently downgraded to V3.");
        badHype=hypeJson;badHype["character"]="Annie";
        Reject([&]{Decode(badHype);},"Hype resource applied to another character.");
        badHype=hypeJson;badHype["effects"]["transformations"][0]["predicate"]["provider"]="unknown";
        Reject([&]{Decode(badHype);},"Unknown resource provider accepted.");
        badHype=hypeJson;badHype["effects"]["transformations"][0]["predicate"]["offset"]=0x190;
        Reject([&]{Decode(badHype);},"Arbitrary resource offset accepted.");
        badHype=hypeJson;badHype["effects"]["transformations"][1]["predicate"]["level"]=0;
        Reject([&]{Decode(badHype);},"Duplicate overlapping Hype levels accepted.");
        badHype=hypeJson;badHype["effects"]["transformations"][0]["previewMode"]=2;
        Reject([&]{Decode(badHype);},"Forced resource mode destroyed exclusivity.");
        badHype=hypeJson;badHype["effects"]["transformations"][0]["activationTag"]="ATTACK";
        Reject([&]{Decode(badHype);},"Mixed tag/resource predicate accepted.");
        badHype=hypeJson;badHype["effects"]["transformations"][0]["predicate"]["level"]=4;
        Reject([&]{Decode(badHype);},"Out-of-range Hype level accepted.");
        for(float amount:{0.f,0.999f,1.f,1.25f,1.999f,2.f,2.34f,2.999f,3.f}) {
            const int expected=static_cast<int>(amount);Require(BeowulfHypeLevel(amount)==expected,"Completed Hype level boundary failed.");
            int matches=0;
            for(int level=0;level<4;++level) {
                const auto comparisons=HypeComparisons(level);
                const bool active=amount>=comparisons[0].rhs && (comparisons[1].opcode==0x10?amount<comparisons[1].rhs:amount<=comparisons[1].rhs);
                if(active){++matches;Require(level==expected,"Native Hype plan selected the wrong level.");}
            }
            Require(matches==1,"Hype levels are not mutually exclusive and exhaustive.");
        }
        for(float invalid:{-1.f,3.001f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()})Require(BeowulfHypeLevel(invalid)==-1,"Invalid Hype sample reported an inactive/success state.");
        // Schema 8: allowlisted character resources.
        auto resourceRule=[](const char* id,const char* resource,int value,Links links){Transformation rule{links,255,0,"","",id,id,true};rule.resourceId=resource;rule.resourceValue=value;return rule;};
        auto dahlia=multiple;dahlia.character="BlackDahlia";dahlia.transformations.clear();
        for(int value=1;value<=6;++value)dahlia.transformations.push_back(resourceRule(("next-"+std::to_string(value)).c_str(),"black-dahlia/next-round",value,{{1,2}}));
        const auto dahliaJson=Encode(dahlia);
        Require(dahliaJson["version"]==8 && Encode(DecodePal(EncodePal(dahlia)))==dahliaJson,"Six next-round predicates did not round-trip as V8.");
        Require(dahliaJson["effects"]["transformations"][0]["predicate"]==Json{{"provider","character-resource"},{"resource","black-dahlia/next-round"},{"value",1}},"V8 predicate shape changed.");
        Require(DecodePal(EncodePal(dahlia)).transformations[5].resourceValue==6,"V8 resource value was lost.");
        auto badResource=dahliaJson;badResource["version"]=7;
        Reject([&]{Decode(badResource);},"Character resources silently downgraded to V7.");
        badResource=dahliaJson;badResource["character"]="Valentine";
        Reject([&]{Decode(badResource);},"Black Dahlia resource applied to another character.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["predicate"]["resource"]="black-dahlia/other";
        Reject([&]{Decode(badResource);},"Unknown character resource accepted.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["predicate"]["value"]=7;
        Reject([&]{Decode(badResource);},"Out-of-domain resource value accepted.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["predicate"]["value"]=0;
        Reject([&]{Decode(badResource);},"Empty-cylinder next round accepted as a type.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["predicate"]["value"]=1.5;
        Reject([&]{Decode(badResource);},"Fractional resource value accepted.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["predicate"]["variable"]=0x63;
        Reject([&]{Decode(badResource);},"Arbitrary resource variable accepted.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["predicate"].erase("value");
        Reject([&]{Decode(badResource);},"Resource predicate without a value accepted.");
        badResource=dahliaJson;badResource["effects"]["transformations"][1]["predicate"]["value"]=1;
        Reject([&]{Decode(badResource);},"Duplicate overlapping resource values accepted.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["activationTag"]="ATTACK";
        Reject([&]{Decode(badResource);},"Mixed tag/resource predicate accepted.");
        badResource=dahliaJson;badResource["effects"]["transformations"][0]["previewMode"]=2;
        Reject([&]{Decode(badResource);},"Forced resource mode destroyed exclusivity.");
        auto noResource=dahlia;noResource.transformations={Transformation{{{1,2}},255,0,"SUPER",""}};
        auto upgraded=Encode(noResource);Require(upgraded["version"]==3,"A file without resources was written as V8.");upgraded["version"]=8;
        Reject([&]{Decode(upgraded);},"V8 without a character resource accepted.");
        auto mixedResources=dahlia;mixedResources.transformations.resize(1);mixedResources.transformations.push_back(resourceRule("rounds","black-dahlia/rounds",6,{{1,2}}));
        Reject([&]{Encode(mixedResources);},"Different resources overlapped on one band.");
        mixedResources.transformations[1].links={{2,1}};Require(Encode(mixedResources)["version"]==8,"Disjoint resource rules were rejected.");
        auto internalMixed=dahlia;internalMixed.transformations[0].hypeLevel=1;
        Reject([&]{Encode(internalMixed);},"Hype/resource mixture accepted.");
        auto incomplete=dahlia;incomplete.transformations[0].resourceValue=-1;
        Reject([&]{Encode(incomplete);},"Incomplete resource predicate accepted.");
        auto valentine=multiple;valentine.character="Valentine";valentine.transformations.clear();
        for(int value=1;value<=3;++value)valentine.transformations.push_back(resourceRule(("vial-"+std::to_string(value)).c_str(),"valentine/loaded-vial",value,{{1,2}}));
        valentine.transformations.push_back(resourceRule("count","valentine/vial-count",0,{{2,1}}));
        Require(Encode(DecodePal(EncodePal(valentine)))==Encode(valentine) && Encode(valentine)["version"]==8,"Valentine resources did not round-trip.");
        auto squigly=multiple;squigly.character="Squigly";squigly.transformations={resourceRule("punch","squigly/punch-charge",1,{{1,2}}),resourceRule("kick","squigly/kick-charge",1,{{1,2}})};
        Reject([&]{Encode(squigly);},"Independent Squigly charges overlapped on one band.");
        squigly.transformations[1].links={{2,1}};Require(Encode(DecodePal(EncodePal(squigly)))==Encode(squigly),"Squigly charges did not round-trip.");
        // Misc section: Parasoul tear detonation is a move-backed entry (no misc resource yet).
        Require(HasMiscConditions("Parasoul") && !HasMiscConditions("Marie"),"Misc availability is wrong.");
        for(const auto& resource:CharacterResources())Require(!resource.misc || HasMiscConditions(resource.character),"Misc resource not listed.");
        for(const auto& condition:MiscMoveConditions()) {
            const auto target=FindCharacterMove(condition.moveId);
            Require(target && target->character==condition.character,"Misc move condition names a missing or foreign move.");
        }
        auto parasoul=multiple;parasoul.character="Parasoul";
        Transformation detonate{{{1,2}},255,0,"","","detonate","Detonate",true,-1,FindMiscMoveCondition("parasoul/quake")->moveId};
        parasoul.transformations={detonate};
        const auto parasoulJson=Encode(parasoul);
        Require(parasoulJson["version"]==5 && Encode(DecodePal(EncodePal(parasoul)))==parasoulJson,"Tear detonation did not round-trip.");
        auto badDetonation=parasoulJson;badDetonation["character"]="Valentine";
        Reject([&]{Decode(badDetonation);},"Tear detonation applied to another fighter.");
        // Tears on screen: misc, DLL-computed helper count.
        const auto& tears=*FindCharacterResource("parasoul/tears-on-screen");
        Require(tears.misc && ComputedResource(tears) && tears.variable>=0 && tears.variable<(int)HelperKinds.size() && std::string(HelperKinds[tears.variable].character)=="Parasoul","Tear count is not a misc helper count.");
        for(const auto& resource:CharacterResources())if(resource.encoding==ResourceEncoding::ComputedHelperCount)
            Require(resource.variable>=0 && resource.variable<(int)HelperKinds.size() && std::string(HelperKinds[resource.variable].character)==resource.character,"Helper count names a missing or foreign helper kind.");
        auto tearRules=parasoul;tearRules.transformations={resourceRule("tears-0","parasoul/tears-on-screen",0,{{1,2}}),resourceRule("tears-3","parasoul/tears-on-screen",3,{{1,2}}),detonate};
        tearRules.transformations[2].links={{2,1}};
        const auto tearJson=Encode(tearRules);
        Require(tearJson["version"]==8 && Encode(DecodePal(EncodePal(tearRules)))==tearJson,"Tear count rules did not round-trip.");
        auto badTears=tearJson;badTears["effects"]["transformations"][0]["predicate"]["value"]=6;
        Reject([&]{Decode(badTears);},"Tear count outside its domain accepted.");
        badTears=tearJson;badTears["character"]="Peacock";
        Reject([&]{Decode(badTears);},"Tear count applied to another fighter.");
        auto overlapTears=tearRules;overlapTears.transformations[2].links={{1,2}};
        Reject([&]{Encode(overlapTears);},"Tear count and detonation overlapped on one band.");
        Require(ResourceCountValue(tears,0)==0 && ResourceCountValue(tears,3)==3 && !ResourceCountValue(tears,6) && !ResourceCountValue(tears,1.5f) && !ResourceCountValue(tears,-1),"Tear count sample domain failed.");
        Require(ComputedResourceActive(tears,2,2) && !ComputedResourceActive(tears,2,3) && !ComputedResourceActive(tears,0,std::numeric_limits<float>::quiet_NaN()),"Tear count gate failed.");
        {   // Pool walk over fake memory: fighters in slots 0-5, Parasoul at pool slot 4.
            std::unordered_map<uintptr_t,uint32_t> memory;
            const uintptr_t base=0x09AAAFA0,parasoulEntity=base+4*EntityStride;
            auto setFloat=[&](uintptr_t address,float value){uint32_t word;memcpy(&word,&value,4);memory[address]=word;};
            auto readWord=[&](uintptr_t address,uint32_t& value){auto found=memory.find(address);value=found==memory.end()?0:found->second;return true;};
            auto readFloat=[&](uintptr_t address,float& value){uint32_t word=0;readWord(address,word);memcpy(&value,&word,4);return true;};
            std::array<uintptr_t,6> fighters{base+5*EntityStride,base,base+EntityStride,base+2*EntityStride,base+3*EntityStride,parasoulEntity};
            auto tear=[&](int index,int spawn){const uintptr_t slot=base+index*EntityStride;memory[slot+OwnerContext]=(uint32_t)parasoulEntity;
                setFloat(slot+4*0x7C,(float)(spawn+2));setFloat(slot+4*0x86,(float)((spawn-1)%7));memory[slot+0x298]=1;setFloat(slot+0x9C,6);};
            setFloat(parasoulEntity+4*0x63,0);
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==0,"Empty pool counted tears.");
            setFloat(parasoulEntity+4*0x63,12);tear(14,10);tear(20,11);tear(21,12);
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==3,"Three live tears were not counted.");
            tear(22,4);   // too old for the ring: stale
            const uintptr_t other=base+23*EntityStride;memory[other+OwnerContext]=(uint32_t)parasoulEntity;setFloat(other+4*0x7C,13);setFloat(other+4*0x86,2); // slot disagrees
            const uintptr_t foreign=base+24*EntityStride;memory[foreign+OwnerContext]=(uint32_t)fighters[0];setFloat(foreign+4*0x7C,14);setFloat(foreign+4*0x86,4);
            const uintptr_t future=base+25*EntityStride;memory[future+OwnerContext]=(uint32_t)parasoulEntity;setFloat(future+4*0x7C,15);setFloat(future+4*0x86,5); // spawn 13 > serial
            const uintptr_t outside=base+EntityPoolSlots*EntityStride;memory[outside+OwnerContext]=(uint32_t)parasoulEntity;setFloat(outside+4*0x7C,14);setFloat(outside+4*0x86,4);
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==3,"Stale, mismatched, foreign, future or out-of-pool slots were counted.");
            // A tear that has gone off stays in its slot, owned and unchanged, until the slot is reused.
            setFloat(base+20*EntityStride+0x9C,8);
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==2,"An ignited (dormant) air tear was counted.");
            setFloat(base+20*EntityStride+0x9C,13);
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==2,"An ignited ground tear was counted.");
            setFloat(base+20*EntityStride+0x9C,7);
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==2,"A tear that vanished when Parasoul was hit was counted.");
            setFloat(base+20*EntityStride+0x9C,40);
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==2,"An unknown tear animation was counted.");
            setFloat(base+20*EntityStride+0x9C,std::numeric_limits<float>::quiet_NaN());
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==2,"A NaN tear animation was counted.");
            setFloat(base+20*EntityStride+0x9C,9);memory[base+20*EntityStride+0x298]=0;
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==2,"An inactive tear was counted.");
            memory[base+20*EntityStride+0x298]=1;
            Require(CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat)==3,"A set ground tear was not counted.");
            auto misaligned=fighters;misaligned[2]+=4;
            Require(!CountOwnedHelpers(misaligned,parasoulEntity,ParasoulTear,readWord,readFloat),"Unknown pool layout was trusted.");
            auto missing=fighters;missing[5]=0;
            Require(!CountOwnedHelpers(missing,parasoulEntity,ParasoulTear,readWord,readFloat),"Owner outside the fighter table was trusted.");
            setFloat(parasoulEntity+4*0x63,std::numeric_limits<float>::quiet_NaN());
            Require(!CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,readWord,readFloat),"Invalid owner serial produced a count.");
            auto unreadable=[&](uintptr_t,uint32_t&){return false;};
            setFloat(parasoulEntity+4*0x63,12);
            Require(!CountOwnedHelpers(fighters,parasoulEntity,ParasoulTear,unreadable,readFloat),"Unreadable pool produced a count.");
        }
        // Peacock Item Drop charge: DLL-read held level from her charge helper.
        const auto& charge=*FindCharacterResource("peacock/item-drop-level");
        Require(!charge.misc && ComputedResource(charge) && charge.encoding==ResourceEncoding::ComputedHelperCount && std::string(HelperKinds[charge.variable].character)=="Peacock" &&
            HelperKinds[charge.variable].measure==HelperMeasure::HeldCharge,"Item Drop charge is not a held-charge helper value.");
        Require(ResourceCountValue(charge,0)==0 && ResourceCountValue(charge,3)==3 && !ResourceCountValue(charge,4) && ComputedResourceActive(charge,2,2) && !ComputedResourceActive(charge,1,2),"Item Drop charge domain failed.");
        {
            auto peacock=multiple;peacock.character="Peacock";
            peacock.transformations={resourceRule("drop-1","peacock/item-drop-level",1,{{1,2}}),resourceRule("drop-3","peacock/item-drop-level",3,{{2,1}})};
            const auto json=Encode(peacock);
            Require(Encode(DecodePal(EncodePal(peacock)))==json,"Item Drop charge rules did not round-trip.");
            auto bad=json;bad["effects"]["transformations"][0]["predicate"]["value"]=4;
            Reject([&]{Decode(bad);},"Item Drop level outside its domain accepted.");
            bad=json;bad["character"]="Parasoul";
            Reject([&]{Decode(bad);},"Item Drop charge applied to another fighter.");
        }
        {   // Pool walk over fake memory: Peacock at pool slot 2; slots are never cleared after use.
            std::unordered_map<uintptr_t,uint32_t> memory;
            const uintptr_t base=0x09AAAFA0,peacockEntity=base+2*EntityStride;
            auto setFloat=[&](uintptr_t address,float value){uint32_t word;memcpy(&word,&value,4);memory[address]=word;};
            auto readWord=[&](uintptr_t address,uint32_t& value){auto found=memory.find(address);value=found==memory.end()?0:found->second;return true;};
            auto readFloat=[&](uintptr_t address,float& value){uint32_t word=0;readWord(address,word);memcpy(&value,&word,4);return true;};
            std::array<uintptr_t,6> fighters{base,base+EntityStride,peacockEntity,base+3*EntityStride,base+4*EntityStride,base+5*EntityStride};
            const auto& kind=PeacockItemCharge;
            auto object=[&](int index,uintptr_t owner,float animation,float holding,float level,float ramp){const uintptr_t slot=base+index*EntityStride;memory[slot+OwnerContext]=(uint32_t)owner;
                setFloat(slot+0x9C,animation);setFloat(slot+4*0x96,holding);setFloat(slot+4*0xAC,level);setFloat(slot+4*0xB0,ramp);};
            Require(HeldChargeLevel(fighters,peacockEntity,kind,readWord,readFloat)==0,"Empty pool reported a held item.");
            object(12,peacockEntity,4,0,2,1.004f);   // an earlier item, released at full charge: stale
            object(11,peacockEntity,0,0,0,1);        // the summon marker
            object(10,peacockEntity,2,0,0,0);        // a dropped item
            Require(HeldChargeLevel(fighters,peacockEntity,kind,readWord,readFloat)==0,"Released or unrelated helpers reported a held item.");
            object(19,peacockEntity,1,1,0,0.05f);
            Require(HeldChargeLevel(fighters,peacockEntity,kind,readWord,readFloat)==1,"Fresh hold was not level 1.");
            setFloat(base+19*EntityStride+4*0xAC,1);
            Require(HeldChargeLevel(fighters,peacockEntity,kind,readWord,readFloat)==2,"Stored level 1 was not level 2.");
            setFloat(base+19*EntityStride+4*0xAC,2);
            Require(HeldChargeLevel(fighters,peacockEntity,kind,readWord,readFloat)==3,"Stored level 2 was not level 3.");
            object(20,fighters[0],1,1,1,0.5f);       // another fighter's charge object
            object(EntityPoolSlots,peacockEntity,1,1,1,0.5f); // outside the pool
            object(21,peacockEntity,1,1,7,0.5f);     // anim 1 helper with a foreign value
            setFloat(base+19*EntityStride+4*0xAC,0);
            Require(HeldChargeLevel(fighters,peacockEntity,kind,readWord,readFloat)==1,"Foreign, out-of-pool or out-of-domain slots changed the level.");
            setFloat(base+19*EntityStride+0x9C,4);setFloat(base+19*EntityStride+4*0x96,0);
            Require(HeldChargeLevel(fighters,peacockEntity,kind,readWord,readFloat)==0,"Released item kept its level.");
            Require(ReadHelperValue(fighters,peacockEntity,HelperKinds[charge.variable],readWord,readFloat)==0,"Helper value dispatch did not read the held charge.");
            auto misaligned=fighters;misaligned[1]+=4;
            Require(!HeldChargeLevel(misaligned,peacockEntity,kind,readWord,readFloat),"Unknown pool layout was trusted.");
            auto unreadable=[&](uintptr_t,uint32_t&){return false;};
            Require(!HeldChargeLevel(fighters,peacockEntity,kind,unreadable,readFloat),"Unreadable pool produced a level.");
        }
        {   // Gate service: helper counts come from the host's frame, never from an entity variable.
            ResourceGateService service;std::map<uintptr_t,float> gates;
            ResourceBinding binding;binding.actor=0x1000;binding.palette=0x2000;binding.headerAddress=0x3000;binding.slot=4;binding.paletteIndex=0;binding.character="Parasoul";
            binding.gates={{0x5000,"parasoul/tears-on-screen",0},{0x5004,"parasoul/tears-on-screen",2}};
            service.Replace({binding});
            auto badBinding=binding;badBinding.character="Peacock";
            Reject([&]{ResourceGateService other;other.Replace({badBinding});},"Helper count gate bound to another character.");
            auto sample=[](uintptr_t,int)->std::optional<float>{return 2.f;}; // must be ignored
            auto live=[](uintptr_t,const std::array<unsigned char,12>&){return true;};
            auto write=[&](uintptr_t address,float value){gates[address]=value;return true;};
            ResourceFrame frame{0x1000,0x2000,0x4000,4,0,"Parasoul"};
            service.Observe(frame,sample,live,write);
            Require(gates[0x5000]==0 && gates[0x5004]==0,"Missing helper count opened a gate.");
            frame.helperCounts[0]=0;service.Observe(frame,sample,live,write);
            Require(gates[0x5000]==1 && gates[0x5004]==0,"Zero tears did not open only the zero gate.");
            frame.helperCounts[0]=2;service.Observe(frame,sample,live,write);
            Require(gates[0x5000]==0 && gates[0x5004]==1,"Two tears did not move the gate.");
            frame.helperCounts[0]=9;service.Observe(frame,sample,live,write);
            Require(gates[0x5000]==0 && gates[0x5004]==0,"Out-of-domain count left a gate open.");
            // A toggle on a helper count reads the same host value, never entity variable 0.
            ResourceGateService toggles;std::map<uintptr_t,float> latch;
            ResourceBinding toggleBinding=binding;ResourceGate toggleGate;toggleGate.address=0x6000;
            toggleGate.toggle=Toggle{{ResourceCondition("parasoul/tears-on-screen",3)},{ResourceCondition("parasoul/tears-on-screen",0)}};
            toggleBinding.gates={toggleGate};toggles.Replace({toggleBinding});
            auto writeLatch=[&](uintptr_t address,float value){latch[address]=value;return true;};
            auto flagBit=[](uintptr_t,int)->std::optional<bool>{return false;};
            auto observe=[&](std::optional<int> count){frame.helperCounts[0]=count;toggles.Observe(frame,sample,flagBit,live,writeLatch);};
            observe(1);Require(latch[0x6000]==0,"Helper toggle opened before its start count.");
            observe(3);Require(latch[0x6000]==1,"Helper toggle did not start at three tears.");
            observe(1);Require(latch[0x6000]==1,"Helper toggle dropped its latch before the stop count.");
            observe(std::nullopt);Require(latch[0x6000]==0,"Unreadable helper count left the toggle gate open.");
            observe(0);Require(latch[0x6000]==0,"Helper toggle did not stop at zero tears.");
        }
        // Install supers: single-value resources owned by their own fighter. Annie's Star Power
        // reads the 0x8F install bit (64), because Star Cancel clears her flag 25 mid-install.
        {
            const auto star=FindCharacterResource("annie/star-power");
            Require(star && star->encoding==ResourceEncoding::Count && star->variable==0x8F && ResourceCountValue(*star,64)==1 && ResourceCountValue(*star,0)==0 && !ResourceCountValue(*star,128) && !FindResourceValue(*star,0),"Star Power is not the 0x8F install bit.");
        }
        for(const auto& [character,id]:std::vector<std::pair<std::string,std::string>>{{"Annie","annie/star-power"},{"Painwheel","painwheel/hatred-install"},{"RoboFortune","robofortune/det-mode"}}) {
            const auto install=FindCharacterResource(id);
            Require(install && (install->encoding==ResourceEncoding::Flag || id=="annie/star-power") && install->values.size()==1 && install->values[0].value==1,"Install super is not a single flag value.");
            auto active=multiple;active.character=character;active.transformations={resourceRule("install",id.c_str(),1,{{1,2}})};
            Require(Encode(DecodePal(EncodePal(active)))==Encode(active) && Encode(active)["version"]==8,"Install super did not round-trip.");
            auto wrongCharacter=Encode(active);wrongCharacter["character"]="Squigly";
            Reject([&]{Decode(wrongCharacter);},"Install super applied to another fighter.");
            auto outOfRange=active;outOfRange.transformations[0].resourceValue=2;
            Reject([&]{Encode(outOfRange);},"Install super value outside its domain accepted.");
        }
        // Candidate flag states: single-value flags owned by their own fighter.
        for(const auto& [character,id]:std::vector<std::pair<std::string,std::string>>{{"BlackDahlia","black-dahlia/empowered"},{"BigBand","bigband/taunt-blockbuster"},{"RoboFortune","robofortune/taunt-salvo"},{"Squigly","squigly/taunt-raging-dragon"},{"Cerebella","cerebella/taunt-cat"},{"Parasoul","parasoul/taunt-egret"},{"Eliza","eliza/taunt-buff"},{"Marie","marie/taunt-bunny"}}) {
            const auto state=FindCharacterResource(id);
            Require(state && state->encoding==ResourceEncoding::Flag && state->values.size()==1 && state->values[0].value==1,"Candidate state is not a single flag value.");
            auto active=multiple;active.character=character;active.transformations={resourceRule("state",id.c_str(),1,{{1,2}})};
            Require(Encode(DecodePal(EncodePal(active)))==Encode(active) && Encode(active)["version"]==8,"Candidate state did not round-trip.");
            auto wrongCharacter=Encode(active);wrongCharacter["character"]=character=="Squigly"?"Valentine":"Squigly";
            Reject([&]{Decode(wrongCharacter);},"Candidate state applied to another fighter.");
            auto outOfRange=active;outOfRange.transformations[0].resourceValue=2;
            Reject([&]{Encode(outOfRange);},"Candidate state value outside its domain accepted.");
        }
        // Lingering taunt buff: a 0/1 count on Peacock's own entity.
        {
            const auto buff=FindCharacterResource("peacock/taunt-tenrai-ha");
            Require(buff && buff->encoding==ResourceEncoding::Count && buff->variable==0x63 && ResourceCountValue(*buff,1)==1 && ResourceCountValue(*buff,0)==0 && !ResourceCountValue(*buff,2) && !ResourceCountValue(*buff,0.5f),"Peacock taunt buff domain failed.");
            const auto comparisons=ResourceComparisons(*buff,1);
            Require(comparisons.size()==2 && comparisons[0].opcode==0x13 && comparisons[0].rhs==1 && comparisons[1].opcode==0x10 && comparisons[1].rhs==2,"Peacock taunt buff comparisons failed.");
            auto ready=multiple;ready.character="Peacock";ready.transformations={resourceRule("taunt","peacock/taunt-tenrai-ha",1,{{1,2}})};
            Require(Encode(DecodePal(EncodePal(ready)))==Encode(ready),"Peacock taunt buff did not round-trip.");
            auto wrongCharacter=Encode(ready);wrongCharacter["character"]="Valentine";
            Reject([&]{Decode(wrongCharacter);},"Peacock taunt buff applied to another fighter.");
        }
        // Schema 9: combined (AND) conditions and toggle rules.
        {
            auto combined=valentine;combined.transformations={Transformation{{{1,2}},255,0,"ATTACK","","attack-vial","Attack with vial",true}};
            combined.transformations[0].conditions={ResourceCondition("valentine/vial-count",3)};
            auto toggled=Transformation{{{2,1}},255,0,"","","stance","Stance",true};
            toggled.toggle=Toggle{{ResourceCondition("valentine/vial-count",3)},{ResourceCondition("valentine/vial-count",0)}};
            toggled.conditions={TagCondition("JUMPING")};
            combined.transformations.push_back(toggled);
            const auto combinedJson=Encode(combined);
            Require(combinedJson["version"]==9 && Encode(DecodePal(EncodePal(combined)))==combinedJson,"Combined and toggle rules did not round-trip as V9.");
            const auto decoded=Decode(combinedJson);
            Require(decoded.transformations[0].conditions==combined.transformations[0].conditions && decoded.transformations[1].toggle==combined.transformations[1].toggle,"V9 conditions changed in a round trip.");
            Require(combinedJson["effects"]["transformations"][0]["conditions"]==Json::array({Json{{"provider","character-resource"},{"resource","valentine/vial-count"},{"value",3}}}),"V9 condition shape changed.");
            Require(combinedJson["effects"]["transformations"][1]["toggle"]["stop"][0]["value"]==0 && !combinedJson["effects"]["transformations"][1].contains("predicate"),"V9 toggle shape changed.");
            Require(Encode(valentine)["version"]==8,"A file without combined rules was written as V9.");
            auto bad=combinedJson;bad["version"]=8;Reject([&]{Decode(bad);},"Combined conditions silently downgraded to V8.");
            auto noCombined=Encode(valentine);noCombined["version"]=9;Reject([&]{Decode(noCombined);},"V9 without a combined rule accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"]=Json::array();Reject([&]{Decode(bad);},"Empty condition list accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"][0]["variable"]=0x63;Reject([&]{Decode(bad);},"Extra condition field accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"][0]={{"provider","animation-tag"},{"tag","FLYING"}};Reject([&]{Decode(bad);},"Unknown condition tag accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"][0]={{"provider","animation-tag"},{"tag","ATTACK"}};Reject([&]{Decode(bad);},"Repeated condition accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"][0]={{"provider","animation-tag"},{"tag","SUPER"}};Reject([&]{Decode(bad);},"Two tags in one chain accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"][0]={{"provider","beowulf-hype"},{"level",1}};Reject([&]{Decode(bad);},"Another character's condition accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"][0]={{"provider","character-resource"},{"resource","black-dahlia/rounds"},{"value",1}};Reject([&]{Decode(bad);},"Another character's resource accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["conditions"]=Json::array({combinedJson["effects"]["transformations"][0]["conditions"][0],Json{{"provider","character-resource"},{"resource","valentine/vial-count"},{"value",2}}});
            Reject([&]{Decode(bad);},"Contradictory values of one resource accepted.");
            bad=combinedJson;for(int i=0;i<4;++i)bad["effects"]["transformations"][0]["conditions"].push_back(Json{{"provider","character-resource"},{"resource","valentine/loaded-vial"},{"value",1+i%3}});
            Reject([&]{Decode(bad);},"More than four conditions accepted.");
            bad=combinedJson;bad["effects"]["transformations"][0]["previewMode"]=2;Reject([&]{Decode(bad);},"Combined rule with a live override accepted.");
            bad=combinedJson;bad["effects"]["transformations"][1]["toggle"]["start"][0]={{"provider","animation-tag"},{"tag","SUPER"}};Reject([&]{Decode(bad);},"Extended toggle start accepted as V9.");
            bad=combinedJson;bad["effects"]["transformations"][1]["toggle"].erase("stop");Reject([&]{Decode(bad);},"Toggle without stop accepted.");
            bad=combinedJson;bad["effects"]["transformations"][1]["toggle"]["stop"]=bad["effects"]["transformations"][1]["toggle"]["start"];Reject([&]{Decode(bad);},"Identical toggle start and stop accepted.");
            bad=combinedJson;bad["effects"]["transformations"][1]["toggle"]["extra"]=1;Reject([&]{Decode(bad);},"Extra toggle field accepted.");
            bad=combinedJson;bad["effects"]["transformations"][1].erase("toggle");bad["effects"]["transformations"][1].erase("conditions");Reject([&]{Decode(bad);},"Rule without any trigger accepted.");
            // Overlap: one exclusive pair in the AND sets keeps two rules apart; otherwise reject.
            auto overlap=combined;overlap.transformations[1].links={{1,2}};overlap.transformations[1].toggle.reset();
            overlap.transformations[1].conditions={ResourceCondition("valentine/vial-count",2)};overlap.transformations[1].activationTag="JUMPING";
            Require(Encode(overlap)["version"]==9,"Rules with exclusive extra conditions could not share a source.");
            overlap.transformations[1].conditions={ResourceCondition("valentine/loaded-vial",1)};
            Reject([&]{Encode(overlap);},"Overlapping rules without an exclusive condition accepted.");
            overlap=combined;overlap.transformations[1].links={{1,2}};Reject([&]{Encode(overlap);},"Toggle state was treated as exclusive.");
            // Plan: a move in the extra conditions still multiplies records by its ranges.
            const CharacterMove* multiRange=nullptr;
            for(const auto& move:CharacterMoves())if(move.ranges.size()>1 && !move.contextual){multiRange=&move;break;}
            Require(multiRange!=nullptr,"No multi-range move to test.");
            Transformation moveRule{{{1,2}},255,0,"ATTACK","","move","Move",true};moveRule.conditions={MoveCondition(multiRange->id)};
            Require(BuildRedirectPlan({},{},255,{moveRule}).size()==multiRange->ranges.size(),"Move ranges in extra conditions lost their records.");
            auto extended=combined;
            extended.character="Filia";
            auto filia=toggled;filia.conditions.clear();
            filia.toggle=Toggle{{MoveCondition("filia/fenrir")},{TagCondition("AIRDASH")}};
            extended.transformations={filia};
            Require(Encode(extended)["version"]==15 && Encode(DecodePal(EncodePal(extended)))==Encode(extended),
                    "Context move / air dash V15 toggle did not round trip.");
            auto reordered=Toggle{{TagCondition("SUPER"),ResourceCondition("filia/air-dash",0)},
                                  {ResourceCondition("filia/air-dash",0),TagCondition("SUPER")}};
            Reject([&]{ValidateToggle(reordered);},"Reordering identical toggle lists bypassed validation.");
            // DLL toggle evaluation matches the native encodings.
            std::map<int,float> vars;std::set<int> flags;
            auto variable=[&](int id)->std::optional<float>{auto found=vars.find(id);if(found==vars.end())return std::nullopt;return found->second;};
            auto flag=[&](int bit)->std::optional<bool>{return flags.count(bit)>0;};
            std::set<std::string> dashRoster;
            std::set<std::string> jumpRoster;
            for(const auto& r:CharacterResources())if(std::string(r.id).ends_with("/double-jump")) {
                jumpRoster.insert(r.character);
                auto doc=multiple;doc.character=r.character;
                doc.transformations={resourceRule("jump",r.id,0,{{1,2}})};
                Require(Encode(DecodePal(EncodePal(doc)))==Encode(doc),"Double jump lost on reload.");
                doc.character="Filia";Reject([&]{Encode(doc);},"Double jump accepted for Filia.");
                const auto spent=ResourceCondition(r.id,0),fresh=ResourceCondition(r.id,1);
                vars.clear();flags.clear();
                Require(!EvaluateCondition(spent,variable,flag).has_value(),"Missing jump count matched.");
                for(int remaining:{1,0,0,1}) {
                    vars[0x7C]=float(remaining);vars[0x7D]=float(1-remaining);
                    Require(EvaluateCondition(spent,variable,flag)==(remaining==0) &&
                            EvaluateCondition(fresh,variable,flag)==(remaining==1),"Double jump spend or refresh failed.");
                    if(std::string(r.character)=="RoboFortune") {
                        flags.insert(29);
                        Require(EvaluateCondition(spent,variable,flag)==false && EvaluateCondition(fresh,variable,flag)==false,"Jump during Det Mode.");
                        flags.clear();
                    }
                }
            }
            Require(jumpRoster==std::set<std::string>{"Cerebella","Peacock","MsFortune","Valentine","Double","Squigly","BigBand","Fukua","RoboFortune","Marie"},"Double jump roster changed.");
            for(const auto& r:CharacterResources())if(std::string(r.id).find("/air-dash")!=std::string::npos) {
                dashRoster.insert(r.character);
                auto doc=multiple;doc.character=r.character;
                doc.transformations={resourceRule("dash",r.id,0,{{1,2}})};
                const auto saved=Decode(Encode(doc));
                Require(saved.transformations.at(0).resourceId==r.id && saved.transformations.at(0).resourceValue==0,"Spent dash lost on reload.");
                doc.character="Parasoul";Reject([&]{Encode(doc);},"Dash accepted for Parasoul.");
                const auto spent=ResourceCondition(r.id,0),fresh=ResourceCondition(r.id,1);
                flags.clear();vars.clear();
                if(doc.transformations.front().resourceId=="robo-fortune/air-dash") {
                    for(int count:{0,1}) {
                        vars[0x7D]=float(count);
                        Require(EvaluateCondition(spent,variable,flag)==false && EvaluateCondition(fresh,variable,flag)==false,"Dash outside Det Mode.");
                    }
                    vars.clear();flags.insert(29);
                }
                Require(!EvaluateCondition(spent,variable,flag).has_value(),"Missing dash data treated as spent.");
                for(int remaining:{1,0,0,1}) {
                    vars[0x7D]=float(remaining);
                    Require(EvaluateCondition(spent,variable,flag)==(remaining==0) &&
                            EvaluateCondition(fresh,variable,flag)==(remaining==1),"Dash spend or refresh failed.");
                }
            }
            Require(dashRoster==std::set<std::string>{"Filia","Peacock","MsFortune","Valentine","Eliza","RoboFortune","Annie"},"Air dash roster changed.");
            vars.clear();
            vars[0x63]=3;Require(*EvaluateCondition(ResourceCondition("valentine/vial-count",3),variable,flag),"Count condition missed its value.");
            vars[0x63]=2.5f;Require(!*EvaluateCondition(ResourceCondition("valentine/vial-count",3),variable,flag) && *EvaluateCondition(ResourceCondition("valentine/vial-count",2),variable,flag),"Count condition bounds differ from native.");
            vars[0x63]=std::numeric_limits<float>::quiet_NaN();Require(!*EvaluateCondition(ResourceCondition("valentine/vial-count",0),variable,flag),"NaN matched a count.");
            flags={24};Require(*EvaluateCondition(ResourceCondition("valentine/loaded-vial",2),variable,flag) && !*EvaluateCondition(ResourceCondition("valentine/loaded-vial",1),variable,flag),"Flag condition read the wrong bit.");
            vars[0x64]=3;Require(*EvaluateCondition(HypeCondition(3),variable,flag) && !*EvaluateCondition(HypeCondition(2),variable,flag),"Hype 3 condition failed.");
            vars[0x64]=1.5f;Require(*EvaluateCondition(HypeCondition(1),variable,flag),"Fractional Hype left its level.");
            vars[0x27]=(float)multiRange->ranges.back().first;Require(*EvaluateCondition(MoveCondition(multiRange->id),variable,flag),"Move condition missed a range.");
            vars[0x27]=-1;Require(!*EvaluateCondition(MoveCondition(multiRange->id),variable,flag),"Move condition matched outside its ranges.");
            vars.erase(0x63);Require(!EvaluateCondition(ResourceCondition("valentine/vial-count",0),variable,flag),"Unreadable sample reported a value.");
            Require(!EvaluateCondition(TagCondition("ATTACK"),variable,flag),"DLL claimed to evaluate a tag.");
            Require(NextLatch(false,true,false) && NextLatch(true,false,false) && !NextLatch(true,false,true) && !NextLatch(false,true,true) && !NextLatch(false,false,false),"Latch transitions changed.");
        }
        // Resource sample domains: values outside the evidence are unavailable, not inactive.
        const auto& rounds=*FindCharacterResource("black-dahlia/rounds");const auto& next=*FindCharacterResource("black-dahlia/next-round");const auto& vials=*FindCharacterResource("valentine/vial-count");
        Require(ResourceCountValue(rounds,6654321)==6 && ResourceCountValue(rounds,654321)==0 && !ResourceCountValue(rounds,7000000),"Rounds-left sample domain failed.");
        Require(ResourceCountValue(next,6654321)==1 && ResourceCountValue(next,5165432)==2 && ResourceCountValue(next,1543216)==6 && ResourceCountValue(next,654321)==0,"Next-round digit failed.");
        for(float invalid:{-1.f,1543210.f,1543217.f,7111111.f,6654321.5f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()})
            Require(!ResourceCountValue(next,invalid) && !ComputedResourceActive(next,1,invalid),"Invalid next-round sample reported a value.");
        Require(!ComputedResourceActive(next,1,654321) && ComputedResourceActive(next,1,6111111),"Empty cylinder kept a next round.");
        for(float invalid:{4.f,2.5f,-1.f})Require(!ResourceCountValue(vials,invalid),"Invalid vial count reported a value.");
        const auto& hunger=*FindCharacterResource("umbrella/hunger");
        Require(ResourceCountValue(hunger,1)==1 && ResourceCountValue(hunger,4)==4,"Hunger levels failed.");
        for(float invalid:{0.f,5.f,2.5f,-1.f,std::numeric_limits<float>::quiet_NaN()})Require(!ResourceCountValue(hunger,invalid),"Invalid Hunger sample reported a value.");
        Require(ResourceComparisons(hunger,3)[0].rhs==3 && ResourceComparisons(hunger,3)[1].rhs==4,"Hunger comparisons failed.");
        auto umbrella=multiple;umbrella.character="Umbrella";umbrella.transformations={resourceRule("low","umbrella/hunger",1,{{1,2}}),resourceRule("high","umbrella/hunger",4,{{1,2}})};
        Require(Encode(DecodePal(EncodePal(umbrella)))==Encode(umbrella),"Umbrella Hunger rules did not round-trip.");
        umbrella.transformations[1].resourceValue=5;Reject([&]{Encode(umbrella);},"Out-of-range Hunger level accepted.");
        const auto& headless=*FindCharacterResource("ms-fortune/headless");
        Require(headless.encoding==ResourceEncoding::Count && ResourceCountValue(headless,1)==1 && ResourceCountValue(headless,0)==0 && !ResourceCountValue(headless,2),"Headless domain failed.");
        {
            auto off=multiple;off.character="MsFortune";off.transformations={resourceRule("headless","ms-fortune/headless",1,{{1,2}})};
            Require(Encode(DecodePal(EncodePal(off)))==Encode(off),"Headless rule did not round-trip.");
            auto wrongCharacter=Encode(off);wrongCharacter["character"]="Beowulf";
            Reject([&]{Decode(wrongCharacter);},"Headless rule applied to another fighter.");
        }
        // Beowulf's chair counts down: 0 held, -1 away. Value 1 must match exactly -1.
        const auto& chair=*FindCharacterResource("beowulf/chairless");
        Require(ResourceCountValue(chair,-1)==1 && ResourceCountValue(chair,0)==0 && ResourceCountValue(chair,-0.f)==0,"Chair domain failed.");
        for(float invalid:{1.f,-2.f,-0.5f})Require(!ResourceCountValue(chair,invalid),"Invalid chair sample reported a value.");
        Require(ResourceComparisons(chair,1)[0].rhs==-1 && ResourceComparisons(chair,1)[1].rhs==0 && ResourceComparisons(chair,0)[0].rhs==0 && ResourceComparisons(chair,0)[1].rhs==1,"Chair comparison bounds failed.");
        {
            float chairSample=-1;
            auto variable=[&](int)->std::optional<float>{return chairSample;};
            auto flag=[](int)->std::optional<bool>{return std::nullopt;};
            const auto away=ResourceCondition("beowulf/chairless",1),held=ResourceCondition("beowulf/chairless",0);
            Require(*EvaluateCondition(away,variable,flag) && !*EvaluateCondition(held,variable,flag),"Toggle evaluator missed the negative-scale chair-away value.");
            chairSample=0;
            Require(!*EvaluateCondition(away,variable,flag) && *EvaluateCondition(held,variable,flag),"Toggle evaluator missed the held-chair value.");
        }
        {
            auto away=hype;away.transformations={resourceRule("chair","beowulf/chairless",1,{{1,2}})};
            Require(Encode(DecodePal(EncodePal(away)))==Encode(away),"Chair rule did not round-trip.");
        }
        Require(ResourceComparisons(vials,2)[0].rhs==2 && ResourceComparisons(vials,2)[1].rhs==3 && ResourceComparisons(rounds,3)[1].rhs==4000000,"Positive comparison bounds changed.");
        const auto& heads=*FindCharacterResource("robo-fortune/heads");
        Require(heads.encoding==ResourceEncoding::Count && ResourceCountValue(heads,4)==4 && ResourceCountValue(heads,0)==0,"Head-drone count domain failed.");
        for(float invalid:{5.f,1.5f,-1.f})Require(!ResourceCountValue(heads,invalid),"Invalid head-drone count reported a value.");
        Require(ResourceComparisons(heads,2).size()==2 && ResourceComparisons(heads,2)[0].rhs==2 && ResourceComparisons(heads,2)[1].rhs==3,"Head-drone comparison bounds failed.");
        auto moves=hype;moves.transformations.clear();
        for(const auto& entry:CharacterMoves())if(entry.id=="beowulf/chair-toss" || entry.id=="beowulf/organic-arm") {
            Transformation rule{{{1,2}},255,0,"","","move-"+std::to_string(moves.transformations.size()),entry.label,true,-1,entry.id};
            moves.transformations.push_back(rule);
        }
        const auto movesJson=Encode(moves);
        Require(movesJson["version"]==5 && Encode(DecodePal(EncodePal(moves)))==movesJson,"Whole-move predicates did not round-trip.");
        auto badMove=movesJson;badMove["version"]=4;
        Reject([&]{Decode(badMove);},"Move predicate silently downgraded to V4.");
        badMove=movesJson;badMove["character"]="Annie";
        Reject([&]{Decode(badMove);},"Character move applied to another fighter.");
        badMove=movesJson;badMove["effects"]["transformations"][0]["predicate"]["move"]="not-a-move";
        Reject([&]{Decode(badMove);},"Unknown move accepted.");
        badMove=movesJson;badMove["effects"]["transformations"][0]["predicate"]["states"]={191,192};
        Reject([&]{Decode(badMove);},"Arbitrary move states accepted.");
        badMove=movesJson;badMove["effects"]["transformations"][1]["predicate"]=badMove["effects"]["transformations"][0]["predicate"];
        Reject([&]{Decode(badMove);},"Duplicate overlapping moves accepted.");
        badMove=movesJson;badMove["effects"]["transformations"][0]["activationTag"]="SPECIAL";
        Reject([&]{Decode(badMove);},"Mixed tag/move accepted.");
        badMove=movesJson;badMove["effects"]["transformations"][0]["previewMode"]=2;
        Reject([&]{Decode(badMove);},"Forced move mode broke exclusivity.");
        auto mixedMove=moves;mixedMove.transformations[0].hypeLevel=1;
        Reject([&]{Encode(mixedMove);},"Internal mixed Hype/move accepted.");
        auto movePlan=BuildRedirectPlan({}, {},255,moves.transformations);
        Require(movePlan.size()==2 && movePlan[0].conditionRule==0 && movePlan[1].conditionRule==1,"Move composition lost independent conditions.");
        auto moveAndHype=moves;moveAndHype.transformations.push_back(hype.transformations[0]);
        Reject([&]{Encode(moveAndHype);},"Move/Hype overlap was treated as exclusive.");
        Require(DecodePal(EncodePal(moves,true)).transformations.empty(),"Explicit colors-only move export retained predicates.");
        std::set<std::string> roster,moveIds;
        for(const auto& entry:CharacterMoves()) {
            roster.insert(entry.character);Require(moveIds.insert(entry.id).second,"Duplicate roster move ID.");
            Require(entry.animationCount>0 && entry.foitSha256.size()==64 && !entry.ranges.empty(),"Missing roster build bounds.");
            int previous=-1;for(const auto& range:entry.ranges){Require(range.first>=0 && range.second>=range.first && range.second<entry.animationCount && range.first>previous,"Roster move range exceeds character table or overlaps.");previous=range.second;}
            auto single=moves;single.character=entry.character;single.transformations.resize(1);single.transformations[0].moveId=entry.id;
            Require(DecodePal(EncodePal(single)).transformations[0].moveId==entry.id,"Roster move did not round-trip through .pal.");
        }
        Require(roster.size()==18,"Move catalogue does not cover all 18 characters.");
        // V6 super-shadow trail effect.
        auto trail=d; trail.superShadow=SuperShadow{"Space",0,2,90,-180};
        const auto trailJson=Encode(trail);
        Require(trailJson["version"]==6 && Encode(DecodePal(EncodePal(trail)))==trailJson,"Super-shadow effect did not round-trip.");
        Require(DecodePal(EncodePal(trail)).superShadow==trail.superShadow,"Super-shadow settings changed on round trip.");
        Require(DecodeLegacyPrefix(EncodePal(trail)).colors==d.colors,"Super-shadow effect changed the legacy prefix.");
        Require(!DecodePal(EncodePal(trail,true)).superShadow,"Colors-only export retained the super-shadow effect.");
        auto hueOnly=d; hueOnly.superShadow=SuperShadow{"",1,0,0,120};
        Require(Encode(DecodePal(EncodePal(hueOnly)))["effects"]["superShadow"]["texture"].is_null(),"Hue-only super shadow did not save a null texture.");
        Require(Encode(d)["version"]==3,"Documents without a super-shadow effect changed schema version.");
        auto badTrail=trailJson; badTrail["version"]=5; Reject([&]{Decode(badTrail);},"Super-shadow effect silently downgraded to V5.");
        badTrail=trailJson; badTrail["effects"].erase("superShadow"); Reject([&]{Decode(badTrail);},"V6 without a super-shadow effect accepted.");
        badTrail=trailJson; badTrail["effects"]["superShadow"]["texture"]="NotATexture"; Reject([&]{Decode(badTrail);},"Unknown super-shadow texture accepted.");
        badTrail=trailJson; badTrail["effects"]["superShadow"]["texture"]=""; Reject([&]{Decode(badTrail);},"Empty super-shadow texture string accepted.");
        badTrail=trailJson; badTrail["effects"]["superShadow"]["blend"]=2; Reject([&]{Decode(badTrail);},"Super-shadow blend out of range accepted.");
        badTrail=trailJson; badTrail["effects"]["superShadow"]["tintBand"]=3; Reject([&]{Decode(badTrail);},"Super-shadow tint on an absent group accepted.");
        badTrail=trailJson; badTrail["effects"]["superShadow"]["hueDegrees"]=360; Reject([&]{Decode(badTrail);},"Super-shadow hue out of range accepted.");
        badTrail=trailJson; badTrail["effects"]["superShadow"]["hueSpeed"]=721; Reject([&]{Decode(badTrail);},"Super-shadow hue speed out of range accepted.");
        badTrail=trailJson; badTrail["effects"]["superShadow"]["offset"]=1; Reject([&]{Decode(badTrail);},"Unknown super-shadow field accepted.");
        auto emptyTrail=d; emptyTrail.superShadow=SuperShadow{"",1,0,0,0}; Reject([&]{Encode(emptyTrail);},"Empty super-shadow effect accepted.");
        auto tintNoTexture=d; tintNoTexture.superShadow=SuperShadow{"",1,1,30,0}; Reject([&]{Encode(tintNoTexture);},"Super-shadow tint without texture accepted.");
        // V7 line effects.
        auto lines=d; lines.lineEffects=LineEffects{"Space",80,50,-90,100,60,30,15};
        const auto linesJson=Encode(lines);
        Require(linesJson["version"]==7 && Encode(DecodePal(EncodePal(lines)))==linesJson,"Line effects did not round-trip.");
        Require(DecodePal(EncodePal(lines)).lineEffects==lines.lineEffects,"Line effect settings changed on round trip.");
        Require(DecodeLegacyPrefix(EncodePal(lines)).lineColor==d.lineColor,"Line effects changed the legacy line color.");
        Require(!DecodePal(EncodePal(lines,true)).lineEffects,"Colors-only export retained line effects.");
        auto trailAndLines=trail; trailAndLines.lineEffects=LineEffects{"",0,100,180,50,100,0,10};
        const auto trailAndLinesDecoded=DecodePal(EncodePal(trailAndLines));
        Require(Encode(trailAndLines)["version"]==7 && trailAndLinesDecoded.superShadow==trailAndLines.superShadow && trailAndLinesDecoded.lineEffects==trailAndLines.lineEffects,"Line and trail effects did not coexist.");
        Require(Encode(DecodePal(EncodePal(trail)))["version"]==6,"Trail-only documents changed schema version.");
        auto fadeOnly=d; fadeOnly.lineEffects=LineEffects{"",0,0,0,0,0,0,10};
        Require(DecodePal(EncodePal(fadeOnly)).lineEffects->opacity==0,"Line opacity 0 did not round-trip.");
        auto badLines=linesJson; badLines["version"]=6; Reject([&]{Decode(badLines);},"Line effects silently downgraded to V6.");
        badLines=linesJson; badLines["effects"].erase("lineEffects"); Reject([&]{Decode(badLines);},"V7 without line effects accepted.");
        badLines=linesJson; badLines["effects"]["lineEffects"]["texture"]="NotATexture"; Reject([&]{Decode(badLines);},"Unknown line texture accepted.");
        badLines=linesJson; badLines["effects"]["lineEffects"]["textureStrength"]=0; Reject([&]{Decode(badLines);},"Line texture with zero strength accepted.");
        badLines=linesJson; badLines["effects"]["lineEffects"]["texture"]=nullptr; Reject([&]{Decode(badLines);},"Line texture strength without texture accepted.");
        badLines=linesJson; badLines["effects"]["lineEffects"]["opacity"]=101; Reject([&]{Decode(badLines);},"Line opacity out of range accepted.");
        badLines=linesJson; badLines["effects"]["lineEffects"]["rainbowSpread"]=201; Reject([&]{Decode(badLines);},"Line rainbow spread out of range accepted.");
        badLines=linesJson; badLines["effects"]["lineEffects"]["pulseRate"]=0; Reject([&]{Decode(badLines);},"Line pulse rate out of range accepted.");
        badLines=linesJson; badLines["effects"]["lineEffects"]["offset"]=1; Reject([&]{Decode(badLines);},"Unknown line effect field accepted.");
        auto noOp=d; noOp.lineEffects=LineEffects{}; Reject([&]{Encode(noOp);},"Line effect that changes nothing accepted.");
        // V7 rule-linked line effects.
        auto ruleLines=d; ruleLines.transformations[0].lineEffects=LineEffects{"",0,100,240,80,100,40,20};
        const auto ruleLinesJson=Encode(ruleLines);
        Require(ruleLinesJson["version"]==7 && !ruleLinesJson["effects"].contains("lineEffects"),"Rule-only line effects did not select V7 without a base effect.");
        Require(DecodePal(EncodePal(ruleLines)).transformations[0].lineEffects==ruleLines.transformations[0].lineEffects,"Rule line effects did not round-trip.");
        Require(!DecodePal(EncodePal(ruleLines,true)).transformations.size(),"Colors-only export retained rules with line effects.");
        auto ruleAndBase=ruleLines; ruleAndBase.lineEffects=LineEffects{"",0,0,0,0,50,0,10};
        const auto ruleAndBaseDecoded=DecodePal(EncodePal(ruleAndBase));
        Require(ruleAndBaseDecoded.lineEffects==ruleAndBase.lineEffects && ruleAndBaseDecoded.transformations[0].lineEffects==ruleAndBase.transformations[0].lineEffects,"Base and rule line effects did not coexist.");
        Require(!DecodePal(EncodePal(d)).transformations[0].lineEffects,"Rule without line effects gained one.");
        auto badRule=ruleLinesJson; badRule["version"]=6; Reject([&]{Decode(badRule);},"Rule line effects silently downgraded to V6.");
        badRule=ruleLinesJson; badRule["version"]=3; Reject([&]{Decode(badRule);},"Rule line effects silently downgraded to V3.");
        badRule=ruleLinesJson; badRule["effects"]["transformations"][0]["lineEffects"]["opacity"]=101; Reject([&]{Decode(badRule);},"Invalid rule line effect accepted.");
        badRule=ruleLinesJson; badRule["effects"]["transformations"][0]["lineEffects"]["rainbow"]=0; badRule["effects"]["transformations"][0]["lineEffects"]["pulse"]=0;
        Reject([&]{Decode(badRule);},"Rule line effect that changes nothing accepted.");
        badRule=ruleLinesJson; badRule["effects"]["transformations"][0].erase("lineEffects"); Reject([&]{Decode(badRule);},"V7 without any line effects accepted.");
        {
            auto trails=d;
            auto& rule=trails.transformations[0];
            rule.links.clear();rule.trail=true;rule.previewMode=0;
            const auto saved=Encode(trails);
            Require(saved["version"]==13 && DecodePal(EncodePal(trails)).transformations[0].trail,"Trail-only round trip failed.");
            auto bad=saved;bad["version"]=11;
            Reject([&]{Decode(bad);},"Old schema accepted a trail.");
            bad=saved;bad["effects"]["transformations"][0]["trail"]=1;
            Reject([&]{Decode(bad);},"Numeric trail accepted.");
            auto plan=BuildRedirectPlan({}, {},255,trails.transformations);
            Require(plan.size()==1 && plan[0].trail && !plan[0].bytes[8] && plan[0].conditionRule==0,"Expected a predicate without color writes.");
            rule.enabled=false;
            Require(BuildRedirectPlan({}, {},255,trails.transformations).empty(),"Disabled trail emitted.");
            rule.enabled=true;rule.previewMode=1;
            Require(BuildRedirectPlan({}, {},255,trails.transformations).empty(),"Normal preview emitted a trail.");
            rule.previewMode=2;
            Require(BuildRedirectPlan({}, {},255,trails.transformations).at(0).conditionRule==-1,"Forced trail still conditional.");
            {
                auto outlines=d;
                auto& o=outlines.transformations[0];
                o.links.clear();o.outline=true;o.previewMode=0;
                const auto savedOutline=Encode(outlines);
                Require(savedOutline["version"]==14 && DecodePal(EncodePal(outlines)).transformations[0].outline,"Outline-only round trip failed.");
                auto old=savedOutline;old["version"]=13;
                Reject([&]{Decode(old);},"Old schema accepted an outline.");
                old=savedOutline;old["effects"]["transformations"][0]["outline"]="yes";
                Reject([&]{Decode(old);},"Non-boolean outline accepted.");
                auto outlinePlan=BuildRedirectPlan({}, {},255,outlines.transformations);
                Require(outlinePlan.size()==1 && outlinePlan[0].outline && !outlinePlan[0].trail && !outlinePlan[0].bytes[8],"Expected one zero-shade outline record.");
                o.trail=true;
                outlinePlan=BuildRedirectPlan({}, {},255,outlines.transformations);
                Require(outlinePlan.size()==1 && outlinePlan[0].outline && outlinePlan[0].trail,"Trail and outline should share one record.");
                o.trail=false;o.outlineStatic=true;
                const auto still=Encode(outlines);
                Require(still["effects"]["transformations"][0]["outlineStatic"]==true && DecodePal(EncodePal(outlines)).transformations[0].outlineStatic,"Static outline round trip failed.");
                Require(BuildRedirectPlan({}, {},255,outlines.transformations).at(0).outlineStatic,"Static style not planned.");
                auto stray=still;stray["effects"]["transformations"][0].erase("outline");stray["effects"]["transformations"][0]["links"]=Json::array({Json::array({1,2})});
                Reject([&]{Decode(stray);},"Static outline without an outline accepted.");
                o.outlineStatic=false;
                o.outline=false;o.trail=false;
                Reject([&]{Encode(outlines);},"Rule with nothing to do accepted.");
            }
            auto rainbow=d;rainbow.superShadow=SuperShadow{};rainbow.superShadow->rainbowTrail=true;
            Require(DecodePal(EncodePal(rainbow)).superShadow->rainbowTrail,"Rainbow trail round trip failed.");
        }
        // V11 color fills: a rule sets a group's own colors instead of borrowing another group.
        {
            auto fills=d; fills.transformations[0].fills={{1,{0xff112233,0xff445566}}};
            const auto fillsJson=Encode(fills);
            auto shaded=fills;
            shaded.secondOverlay=dual.secondOverlay;
            shaded.transformations[0].fillShaders[1]=2;
            Require(Encode(shaded)["version"]==12,"Fill shaders need V12.");
            auto decoded=DecodePal(EncodePal(shaded));
            Require(RenderOverlay(decoded,2).bands==std::set<int>{2,255} && RenderOverlay(decoded,1).bands==std::set<int>{1},"Secondary fill shader lost.");
            Require(decoded.secondOverlay->bands==std::set<int>{2},"Synthetic rows leaked into base assignments.");
            shaded.secondOverlay.reset();
            Reject([&]{Encode(shaded);},"Missing secondary accepted.");
            shaded.transformations[0].fillShaders[1]=1;
            Require(RenderOverlay(DecodePal(EncodePal(shaded)),1).bands==std::set<int>{1,255},"Primary fill shader lost.");
            shaded.transformations[0].fillShaders[1]=3;
            Reject([&]{Encode(shaded);},"Third shader slot accepted.");
            Require(fillsJson["version"]==11 && fillsJson["effects"]["transformations"][0]["fills"][0]["band"]==1,"Color fills did not select V11.");
            Require(DecodePal(EncodePal(fills)).transformations[0].fills==fills.transformations[0].fills,"Color fills did not round-trip.");
            Require(DecodeLegacyPrefix(EncodePal(fills)).colors==d.colors,"Color fills changed the legacy prefix.");
            Require(!DecodePal(EncodePal(fills,true)).transformations.size(),"Colors-only export retained color fills.");
            Require(Encode(d)["version"]==3 && !Encode(d)["effects"]["transformations"][0].contains("fills"),"A palette without fills changed format.");
            // Fill-only rule: an empty link list is valid only with fills.
            auto only=d; only.transformations[0].links.clear(); only.transformations[0].fills={{2,{1,2,3}}};
            const auto onlyJson=Encode(only);
            Require(onlyJson["effects"]["transformations"][0]["links"].is_array() && onlyJson["effects"]["transformations"][0]["links"].empty(),"Fill-only rule did not save an empty link list.");
            Require(Decode(onlyJson).transformations[0].fills==only.transformations[0].fills && Decode(onlyJson).transformations[0].links.empty(),"Fill-only rule did not round-trip.");
            auto bad=onlyJson; bad["effects"]["transformations"][0].erase("fills"); Reject([&]{Decode(bad);},"Rule without links or fills accepted.");
            bad=fillsJson; bad["version"]=10; Reject([&]{Decode(bad);},"Color fills silently downgraded to V10.");
            bad=fillsJson; bad["effects"]["transformations"][0].erase("fills"); Reject([&]{Decode(bad);},"V11 without a color fill accepted.");
            bad=fillsJson; bad["effects"]["transformations"][0]["fills"][0]["colors"]={1}; Reject([&]{Decode(bad);},"Fill with the wrong color count accepted.");
            bad=fillsJson; bad["effects"]["transformations"][0]["fills"][0]["band"]=9; Reject([&]{Decode(bad);},"Fill on an absent group accepted.");
            bad=fillsJson; bad["effects"]["transformations"][0]["fills"][0]["band"]=0; Reject([&]{Decode(bad);},"Fill on the transparent group accepted.");
            bad=fillsJson; bad["effects"]["transformations"][0]["fills"][0]["colors"][0]=-1; Reject([&]{Decode(bad);},"Negative fill color accepted.");
            bad=fillsJson; bad["effects"]["transformations"][0]["fills"][0]["extra"]=1; Reject([&]{Decode(bad);},"Unknown fill field accepted.");
            bad=fillsJson; bad["effects"]["transformations"][0]["fills"].push_back(bad["effects"]["transformations"][0]["fills"][0]); Reject([&]{Decode(bad);},"Duplicate fill group accepted.");
            auto both=d; both.transformations[0].fills={{2,{1,2,3}}}; Reject([&]{Encode(both);},"A group that both borrows and sets colors accepted.");
            // Fills reserve their source shades like links.
            auto two=multiple; two.transformations[0].fills={{2,{1,2,3}}}; two.transformations[1].links.clear(); two.transformations[1].fills={{2,{4,5,6}}};
            Reject([&]{Encode(two);},"Overlapping fills accepted.");
            two.transformations[0].shadeMask=15; two.transformations[1].shadeMask=240;
            Require(Decode(Encode(two)).transformations.size()==2,"Fills on disjoint shades rejected.");
            auto linkThenFill=multiple; linkThenFill.transformations[1].links.clear(); linkThenFill.transformations[1].fills={{linkThenFill.transformations[0].links.begin()->first,{1,2}}};
            if(linkThenFill.transformations[0].shadeMask&linkThenFill.transformations[1].shadeMask) Reject([&]{Encode(linkThenFill);},"A fill overlapping another rule's link accepted.");
            // Spare rows count down from 255 in rule order, disabled rules included.
            std::vector<Transformation> rules(3);
            rules[0].fills={{1,{1}},{3,{1}}}; rules[1].fills={{2,{1}}}; rules[1].enabled=false; rules[2].fills={{4,{1}}};
            const auto rows=AssignFillRows(rules,5);
            Require(rows.size()==4 && rows[0].row==255 && rows[0].band==1 && rows[1].row==254 && rows[1].band==3 && rows[2].rule==1 && rows[2].row==253 && rows[3].row==252,"Spare rows were not assigned in rule order.");
            Reject([&]{AssignFillRows(rules,253);},"More fills than spare rows accepted.");
            Require(AssignFillRows(rules,252).size()==4,"Exactly enough spare rows rejected.");
            // Native plan: a fill is a redirect from its group to its spare row, with the rule's shades and condition.
            std::vector<Transformation> planRules{Transformation{{{1,2}},0x0f,0,"ATTACK",""}};
            planRules[0].id="a";planRules[0].name="A";planRules[0].fills={{3,{1,2,3}}};
            const auto fillPlan=BuildRedirectPlan({}, {},255,planRules,5);
            Require(fillPlan.size()==2 && RedirectWord(fillPlan[1].bytes.data())==3 && RedirectWord(fillPlan[1].bytes.data()+4)==255 && fillPlan[1].bytes[8]==0x0f && fillPlan[1].conditionRule==0,"Fill redirect record is wrong.");
            Require(BuildRedirectPlan({}, {},255,planRules,5,false).size()==1,"Standalone plan installed a fill redirect.");
            Reject([&]{BuildRedirectPlan({}, {},255,planRules,256);},"Fill installed without a spare row.");
            planRules[0].enabled=false; Require(BuildRedirectPlan({}, {},255,planRules,5).empty(),"Disabled fill installed.");
        }
        auto folder=std::filesystem::current_path()/"document-test-files";
        std::filesystem::create_directories(folder);
        auto path=folder/L"palette-unicode-\u03A9.pal";
        AtomicWrite(path,extended); Require(Encode(ReadFile(path))==json,"Unicode-path palette read/write failed.");
        AtomicWrite(path,plain); Require(ReadFile(path).legacy,"Atomic replacement failed.");
        Reject([&]{AtomicWrite(folder,extended);},"Replacing a directory should fail.");
        Require(ReadFile(path).legacy,"Failed save damaged a previously saved palette.");
        std::cout<<"Passed "<<checks<<" palette format, legacy compatibility, validation and atomic I/O checks.\n";
        return 0;
    } catch(const std::exception& error) { std::cerr<<error.what()<<"\n"; return 1; }
}
