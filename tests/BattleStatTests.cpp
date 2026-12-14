// Battle-stat conditions: validation, exclusivity, file format (schema 10), memory reads and
// DLL gates. Portable: needs no game, no Windows headers.
#include "Data/PaletteDocument.h"
#include "Data/ResourceGateService.h"
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <map>

namespace {
int checks=0;
void Require(bool condition,const char* message) { ++checks; if(!condition) throw std::runtime_error(message); }
void Reject(const std::function<void()>& action,const char* message) {
    bool rejected=false; try { action(); } catch(const std::exception&) { rejected=true; } Require(rejected,message);
}
using namespace PaletteData;
StatCondition Stat(const char* stat,const char* subject,const char* compare,int value){return {stat,subject,compare,value};}
Transformation StatRule(const char* id,StatCondition condition,Links links) {
    Transformation rule;rule.links=links;rule.id=id;rule.name=id;rule.stat=condition;return rule;
}
Document Base() {
    Document d; d.character="Filia"; d.groupSizes={1,2,3};
    d.colors={0,0xffffffff,0x80ff0080,0x010000ff,0xff123456,0x7fabcdef};
    d.lineColor=0xff000001; d.shadow1=0x11223344; d.shadow2=0xffabcdef;
    return d;
}
// Fake process memory: little-endian words and floats by address.
struct Memory {
    std::map<uintptr_t,uint32_t> words;
    void Word(uintptr_t a,uint32_t v){words[a]=v;}
    void Real(uintptr_t a,float v){uint32_t w;memcpy(&w,&v,4);words[a]=w;}
    bool ReadWord(uintptr_t a,uint32_t& out) const {auto f=words.find(a);if(f==words.end())return false;out=f->second;return true;}
    bool ReadReal(uintptr_t a,float& out) const {uint32_t w;if(!ReadWord(a,w))return false;memcpy(&out,&w,4);return true;}
};
}
int main() {
    try {
        // Domain and validation.
        Require(BattleStats().size()==4,"Expected four battle stats.");
        for(const char* id:{"hp","meter","undizzy","combo"})Require(FindBattleStat(id)!=nullptr,"Missing battle stat.");
        ValidateStatCondition(Stat("hp","self","<=",30));
        ValidateStatCondition(Stat("meter","opponent",">=",25));
        ValidateStatCondition(Stat("combo","self",">",999));      // uncapped: can exceed 999
        Reject([]{ValidateStatCondition(Stat("hype","self",">=",1));},"Unknown stat accepted.");
        Reject([]{ValidateStatCondition(Stat("hp","partner",">=",1));},"Unknown subject accepted.");
        Reject([]{ValidateStatCondition(Stat("hp","self","=>",1));},"Unknown comparison accepted.");
        Reject([]{ValidateStatCondition(Stat("hp","self","<=",101));},"Health above 100 percent accepted.");
        Reject([]{ValidateStatCondition(Stat("meter","self",">=",51));},"Meter above five bars accepted.");
        Reject([]{ValidateStatCondition(Stat("combo","self",">=",-1));},"Negative combo accepted.");
        Reject([]{ValidateStatCondition(Stat("hp","self","<",0));},"Never-true comparison accepted.");
        Reject([]{ValidateStatCondition(Stat("hp","self",">",100));},"Never-true capped comparison accepted.");
        Reject([]{ValidateStatCondition(Stat("combo","self",">=",0));},"Always-true comparison accepted.");
        Reject([]{ValidateStatCondition(Stat("meter","self","<=",50));},"Always-true capped comparison accepted.");

        // Evaluation, in file units.
        Require(StatConditionHolds(Stat("hp","self","<=",30),30) && !StatConditionHolds(Stat("hp","self","<=",30),30.5),"<= failed.");
        Require(StatConditionHolds(Stat("hp","self","<",30),29.9) && !StatConditionHolds(Stat("hp","self","<",30),30),"< failed.");
        Require(StatConditionHolds(Stat("combo","self",">",10),11) && !StatConditionHolds(Stat("combo","self",">",10),10),"> failed.");
        Require(StatConditionHolds(Stat("combo","self","==",3),3) && !StatConditionHolds(Stat("combo","self","==",3),4),"== failed.");
        Require(StatConditionHolds(Stat("combo","self","!=",0),5) && !StatConditionHolds(Stat("combo","self","!=",0),0),"!= failed.");
        for(const auto& compare:StatComparisons())
            Require(!StatConditionHolds(Stat("hp","self",compare.c_str(),50),std::numeric_limits<double>::quiet_NaN()),"NaN sample held a condition.");

        // Exclusivity: only the same stat and subject, and only when no value satisfies both.
        Require(StatConditionsExclusive(Stat("hp","self",">=",50),Stat("hp","self","<",50)),"Complementary ranges not exclusive.");
        Require(StatConditionsExclusive(Stat("hp","self",">",50),Stat("hp","self","<=",50)),"Complementary ranges not exclusive.");
        Require(StatConditionsExclusive(Stat("combo","self","==",3),Stat("combo","self","==",4)),"Distinct equalities not exclusive.");
        Require(!StatConditionsExclusive(Stat("hp","self",">=",50),Stat("hp","self","<=",50)),"Touching ranges reported exclusive.");
        Require(!StatConditionsExclusive(Stat("hp","self",">",49),Stat("hp","self","<",50)),"Fractional overlap (49.5) missed.");
        Require(!StatConditionsExclusive(Stat("hp","self",">=",50),Stat("hp","opponent","<",50)),"Different subjects reported exclusive.");
        Require(!StatConditionsExclusive(Stat("hp","self",">=",50),Stat("meter","self","<",5)),"Different stats reported exclusive.");
        Require(!StatConditionsExclusive(Stat("combo","self","!=",3),Stat("combo","self",">",900)),"!= overlap missed.");
        Require(StatConditionsExclusive(Stat("combo","self","==",0),Stat("combo","self","!=",0)),"== / != not exclusive.");

        Require(StatConditionLabel(Stat("meter","self",">=",25))=="Own team meter >= 2.5 bars","Meter label changed.");
        Require(StatConditionLabel(Stat("hp","opponent","<=",30))=="Opponent's health <= 30 %","Health label changed.");

        // File format: schema 10 round trip and predicate shape.
        auto d=Base();
        d.transformations={StatRule("low",Stat("hp","self","<=",30),{{1,2}}),StatRule("high",Stat("hp","self",">",30),{{1,2}}),
            StatRule("meter",Stat("meter","self",">=",30),{{2,1}})};
        const auto json=Encode(d);
        Require(json["version"]==10,"Battle stat document not written as schema 10.");
        Require(json["effects"]["transformations"][0]["predicate"]==Json{{"provider","battle-stat"},{"stat","hp"},{"subject","self"},{"compare","<="},{"value",30}},"Predicate shape changed.");
        Require(Encode(DecodePal(EncodePal(d)))==json,"Battle stat rules did not round-trip through .pal.");
        Require(DecodePal(EncodePal(d)).transformations[2].stat==Stat("meter","self",">=",30),"Stat condition lost in round trip.");
        auto bad=json;bad["version"]=8;Reject([&]{Decode(bad);},"Battle stat accepted in schema 8.");
        bad=json;bad["version"]=9;Reject([&]{Decode(bad);},"Reserved schema 9 accepted.");
        bad=json;bad["effects"]["transformations"][0]["predicate"]["stat"]="hype";Reject([&]{Decode(bad);},"Unknown stat decoded.");
        bad=json;bad["effects"]["transformations"][0]["predicate"]["value"]=30.5;Reject([&]{Decode(bad);},"Fractional value decoded.");
        bad=json;bad["effects"]["transformations"][0]["predicate"]["value"]=101;Reject([&]{Decode(bad);},"Out-of-range value decoded.");
        bad=json;bad["effects"]["transformations"][0]["predicate"]["offset"]=0x100;Reject([&]{Decode(bad);},"Extra predicate field (an address) decoded.");
        bad=json;bad["effects"]["transformations"][0]["predicate"].erase("subject");Reject([&]{Decode(bad);},"Predicate without subject decoded.");
        bad=json;bad["effects"]["transformations"][0]["activationTag"]="SUPER";Reject([&]{Decode(bad);},"Mixed tag/stat rule decoded.");
        bad=json;bad["effects"]["transformations"][0]["previewMode"]=2;Reject([&]{Decode(bad);},"Forced stat rule decoded.");
        bad=json;bad["effects"]["transformations"][1]["predicate"]["compare"]=">=";bad["effects"]["transformations"][1]["predicate"]["value"]=30;
        Reject([&]{Decode(bad);},"Overlapping stat ranges on one band decoded.");
        auto overlapping=d;overlapping.transformations[2].links={{1,2}};Reject([&]{Encode(overlapping);},"Different stats overlapped on one band.");
        auto mixed=d;mixed.transformations[0].hypeLevel=1;Reject([&]{Encode(mixed);},"Hype/stat mixture accepted.");
        auto combinedStats=d;
        for(auto& rule:combinedStats.transformations)rule.shadeMask=1;
        Transformation combined;combined.id="combined";combined.links={{1,2}};combined.shadeMask=2;
        // A separate toggle and numeric rule may coexist in a schema 10 document.
        combined.toggle=Toggle{{ResourceCondition("ms-fortune/headless",1)},{ResourceCondition("ms-fortune/headless",0)}};
        combinedStats.character="MsFortune";combinedStats.transformations.push_back(combined);
        Require(Encode(DecodePal(EncodePal(combinedStats)))==Encode(combinedStats),"Stat and toggle rules in one document did not round-trip.");
        mixed=d;mixed.transformations[0].conditions={TagCondition("ATTACK")};
        Require(Encode(mixed)["version"]==15 && Encode(DecodePal(EncodePal(mixed)))==Encode(mixed),"Combined stat round trip");
        mixed=d;mixed.character="MsFortune";mixed.transformations[0].toggle=combined.toggle;
        Require(Encode(DecodePal(EncodePal(mixed)))==Encode(mixed),"Stat while toggled round trip");
        mixed.transformations[0].toggle=Toggle{{TagCondition("AIRDASH")},{StatTrigger(*mixed.transformations[0].stat)}};
        auto extended=Encode(mixed);
        Require(extended["version"]==15 && Encode(DecodePal(EncodePal(mixed)))==extended,"Tag and stat toggle round trip");
        extended["version"]=14;Reject([&]{Decode(extended);},"Downgraded extended toggle accepted");
        auto plain=Base();Transformation tagged;tagged.links={{1,2}};tagged.activationTag="SUPER";plain.transformations={tagged};
        auto upgraded=Encode(plain);Require(upgraded["version"]==3,"A document without stats was upgraded.");upgraded["version"]=10;
        Reject([&]{Decode(upgraded);},"Schema 10 without a battle stat rule decoded.");

        // Memory reads with the shipped layout (build 26588330), on a fake match.
        // Fighter entity n at 0x20000+0x1000*n (root+0x1D4 table); its definition at 0x40000+0x1000*n.
        for(const char* id:{"hp","meter","undizzy","combo"})Require(BattleStatLocated(Stat(id,"self",">=",1)) && BattleStatLocated(Stat(id,"opponent",">=",1)),"Shipped stat not located.");
        auto& layout=BattleStatLayout();const auto shipped=layout;
        Memory memory;const uintptr_t root=0x10000;
        auto fighter=[](int n){return uintptr_t(0x20000+0x1000*n);};
        for(int n=0;n<6;++n) {
            memory.Word(root+0x1d4+4*n,(uint32_t)fighter(n));memory.Word(fighter(n)+0x2e8,0x40000+0x1000*n);memory.Real(0x40000+0x1000*n+0x100,1000);
            memory.Real(fighter(n)+0x100,1000);memory.Real(fighter(n)+0x108,0);memory.Real(fighter(n)+0x98,0);memory.Word(fighter(n)+0x36c,0);
        }
        memory.Word(root+0x19c,0);memory.Word(root+0x19c+12,4);  // points: slot 0 and slot 4
        auto read=[&](int slot,StatCondition condition){
            return ReadBattleStat(root,slot,condition,[&](uintptr_t a,uint32_t& o){return memory.ReadWord(a,o);},[&](uintptr_t a,float& o){return memory.ReadReal(a,o);});
        };
        memory.Real(fighter(0)+0x100,250);memory.Real(fighter(4)+0x100,100);
        Require(read(0,Stat("hp","self","<=",30))==25.0,"Own health percent wrong.");
        Require(read(0,Stat("hp","opponent","<=",30))==10.0,"Opponent point health wrong.");
        Require(read(4,Stat("hp","opponent","<=",30))==25.0 && read(5,Stat("hp","self","<=",30))==100.0,"Team two health wrong.");
        memory.Word(root+0x19c+12,1);Require(!read(0,Stat("hp","opponent","<=",30)),"Point slot from the wrong team accepted.");
        memory.Word(root+0x19c+12,5);memory.Word(root+0x1d4+20,0);Require(!read(0,Stat("hp","opponent","<=",30)),"Absent point fighter read.");
        memory.Word(root+0x1d4+20,(uint32_t)fighter(5));memory.Word(root+0x19c+12,4);
        memory.Real(fighter(0)+0x100,-40);Require(read(0,Stat("hp","self","<=",30))==0.0,"KO health below zero not read as 0 %.");
        memory.Real(fighter(0)+0x100,1500);Require(!read(0,Stat("hp","self","<=",30)),"Health above maximum accepted.");
        memory.Real(fighter(0)+0x100,std::numeric_limits<float>::quiet_NaN());Require(!read(0,Stat("hp","self","<=",30)),"NaN health accepted.");
        memory.Real(fighter(0)+0x100,250);memory.Real(0x40000+0x100,0);Require(!read(0,Stat("hp","self","<=",30)),"Zero maximum accepted.");
        memory.Real(0x40000+0x100,1000);
        // Meter: per fighter 0-500 (100 per bar); the team shows its highest.
        memory.Real(fighter(1)+0x108,250);memory.Real(fighter(2)+0x108,120);memory.Real(fighter(3)+0x108,400);
        Require(read(0,Stat("meter","self",">=",25))==25.0 && read(2,Stat("meter","opponent",">=",25))==40.0,"Team meter wrong.");
        Require(read(5,Stat("meter","self",">=",25))==40.0,"Team two meter wrong.");
        memory.Real(fighter(3)+0x108,506.7f);Require(read(3,Stat("meter","self",">=",50))==50.0,"Five-bar overshoot not capped.");
        memory.Real(fighter(3)+0x108,700);Require(!read(3,Stat("meter","self",">=",25)),"Impossible meter accepted.");
        memory.Real(fighter(3)+0x108,-1);Require(!read(3,Stat("meter","self",">=",25)),"Negative meter accepted.");
        memory.Real(fighter(3)+0x108,400);
        // Undizzy: own fighter or opposing point; negative after a counter hit reads as 0.
        memory.Real(fighter(0)+0x98,120);memory.Real(fighter(4)+0x98,60);
        Require(read(0,Stat("undizzy","self",">=",100))==120.0 && read(0,Stat("undizzy","opponent",">=",100))==60.0,"Undizzy wrong.");
        memory.Real(fighter(0)+0x98,-50);Require(read(0,Stat("undizzy","self",">=",100))==0.0,"Negative undizzy not read as 0.");
        // Combo: counted on the fighter being hit.
        memory.Word(fighter(4)+0x36c,7);memory.Word(fighter(0)+0x36c,3);
        Require(read(0,Stat("combo","self",">=",5))==7.0 && read(0,Stat("combo","opponent",">=",5))==3.0,"Combo counts wrong.");
        Require(read(4,Stat("combo","self",">=",5))==3.0 && read(4,Stat("combo","opponent",">=",5))==7.0,"Team two combo counts wrong.");
        memory.words.erase(fighter(4)+0x36c);Require(!read(0,Stat("combo","self",">=",5)),"Unreadable combo reported a value.");
        memory.Word(fighter(4)+0x36c,7);
        Require(!read(6,Stat("combo","self",">=",5)) && !ReadBattleStat(0,0,Stat("combo","self",">=",5),[](uintptr_t,uint32_t&){return true;},[](uintptr_t,float&){return true;}),"Invalid slot or root read.");
        layout.pointSlotOffset=-1;Require(!BattleStatLocated(Stat("hp","opponent","<=",30)) && !BattleStatLocated(Stat("combo","self",">=",5)) && BattleStatLocated(Stat("meter","opponent",">=",5)),"Point dependency wrong.");
        layout=shipped;

        // DLL gates: written only on change, closed on invalid samples and other palettes.
        ResourceGateService service;
        ResourceBinding binding;binding.actor=0x50000;binding.palette=0x9000;binding.headerAddress=0x9100;binding.slot=0;binding.paletteIndex=3;binding.character="Filia";
        ResourceGate low;low.address=0x5000;low.stat=Stat("hp","self","<=",30);
        ResourceGate combo;combo.address=0x5100;combo.stat=Stat("combo","self",">=",5);
        binding.gates={low,combo};
        service.Replace({binding});
        std::map<uintptr_t,float> gates;int writes=0;
        auto write=[&](uintptr_t a,float v){gates[a]=v;++writes;return true;};
        auto live=[](uintptr_t,const std::array<unsigned char,12>&){return true;};
        auto noVariable=[](uintptr_t,int)->std::optional<float>{return std::nullopt;};
        auto noFlag=[](uintptr_t,int)->std::optional<bool>{return std::nullopt;};
        auto stat=[&](const ResourceFrame& frame,const StatCondition& condition){return read(frame.slot,condition);};
        ResourceFrame frame{0x50000,0x9000,fighter(0),0,3,"Filia"};
        {
            ResourceGateService toggleService;
            auto b=binding;ResourceGate gate;gate.address=0x5600;
            gate.toggle=Toggle{{TagCondition("AIRDASH")},{StatTrigger({"hp","self","<=",30})}};
            b.gates={gate};toggleService.Replace({b});
            float state=-1;double hp=50;
            auto step=[&](int animation,double health,float expected) {
                frame.animation=animation;hp=health;
                toggleService.Observe(frame,noVariable,noFlag,[&](const auto&,const auto&){return std::optional<double>(hp);},
                    live,[&](uintptr_t,float value){state=value;return true;});
                Require(state==expected,"Filia air dash / health toggle transition");
            };
            step(36,90,0);step(88,90,1);step(61,90,1);step(-1,90,0);step(61,90,1);
            step(61,30,0);step(88,30,0);step(89,31,1);
            frame.animation=-1;
        }
        service.Observe(frame,noVariable,noFlag,stat,live,write);
        Require(gates[0x5000]==1 && gates[0x5100]==1 && writes==2,"Stat gates did not open.");
        service.Observe(frame,noVariable,noFlag,stat,live,write);Require(writes==2,"Unchanged stat gates were rewritten.");
        memory.Real(fighter(0)+0x100,800);memory.Word(fighter(4)+0x36c,0);
        service.Observe(frame,noVariable,noFlag,stat,live,write);Require(gates[0x5000]==0 && gates[0x5100]==0 && writes==4,"Stat gates did not close.");
        memory.Real(fighter(0)+0x100,100);service.Observe(frame,noVariable,noFlag,stat,live,write);Require(gates[0x5000]==1,"Stat gate did not reopen.");
        memory.Real(fighter(0)+0x100,std::numeric_limits<float>::infinity());service.Observe(frame,noVariable,noFlag,stat,live,write);Require(gates[0x5000]==0,"Invalid sample left a stat gate open.");
        memory.Real(fighter(0)+0x100,100);service.Observe(frame,noVariable,noFlag,stat,live,write);
        ResourceFrame other=frame;other.paletteIndex=4;service.Observe(other,noVariable,noFlag,stat,live,write);Require(gates[0x5000]==0,"Palette change left a stat gate open.");
        auto mixedGate=binding;mixedGate.gates[0].resource="black-dahlia/next-round";
        Reject([&]{service.Replace({mixedGate});},"Gate with both a resource and a stat accepted.");
        layout.entries[0].field.located=false;
        Reject([&]{service.Replace({binding});},"Gate for an unlocated stat accepted.");
        layout=shipped;

        std::cout<<"Battle stat tests passed ("<<checks<<" checks)."<<std::endl;
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAILED: "<<error.what()<<" after "<<checks<<" checks."<<std::endl;
        return 1;
    }
}
