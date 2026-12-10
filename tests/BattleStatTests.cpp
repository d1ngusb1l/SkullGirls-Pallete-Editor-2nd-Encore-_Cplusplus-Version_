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
        auto plain=Base();Transformation tagged;tagged.links={{1,2}};tagged.activationTag="SUPER";plain.transformations={tagged};
        auto upgraded=Encode(plain);Require(upgraded["version"]==3,"A document without stats was upgraded.");upgraded["version"]=10;
        Reject([&]{Decode(upgraded);},"Schema 10 without a battle stat rule decoded.");

        // Memory reads with a substituted layout (the shipped layout is unlocated).
        Require(!BattleStatLocated(Stat("hp","self","<=",30)),"Shipped layout claims a located stat without evidence.");
        auto& layout=BattleStatLayout();const auto shipped=layout;
        layout.entries={{"hp",{BattleStatField::Base::Actor,true,0x100,0,true,0x104,1}},
                        {"meter",{BattleStatField::Base::Team,true,0x200,0x40,false,-1,100}},
                        {"undizzy",{BattleStatField::Base::Team,true,0x210,0x40,true,-1,1}},
                        {"combo",{BattleStatField::Base::Team,true,0x220,0x40,false,-1,1}}};
        layout.pointSlotOffset=-1;
        Memory memory;const uintptr_t root=0x10000;
        for(int slot=0;slot<6;++slot){memory.Word(root+0x5e8+4*slot,0x20000+0x1000*slot);memory.Real(0x20000+0x1000*slot+0x100,500);memory.Real(0x20000+0x1000*slot+0x104,1000);}
        memory.Real(0x20000+0x100,250);              // slot 0 at 25 %
        memory.Word(root+0x200,2500);memory.Word(root+0x240,4000);   // team meters, 100 raw per tenth
        memory.Real(root+0x210,60);memory.Real(root+0x250,120);
        memory.Word(root+0x220,7);memory.Word(root+0x260,0);
        auto read=[&](int slot,StatCondition condition){
            return ReadBattleStat(root,slot,condition,[&](uintptr_t a,uint32_t& o){return memory.ReadWord(a,o);},[&](uintptr_t a,float& o){return memory.ReadReal(a,o);});
        };
        Require(read(0,Stat("hp","self","<=",30))==25.0,"Own health percent wrong.");
        Require(read(4,Stat("hp","self","<=",30))==50.0,"Team two health percent wrong.");
        Require(!read(0,Stat("hp","opponent","<=",30)),"Opponent health read without a point-slot field.");
        layout.pointSlotOffset=0x300;memory.Word(root+0x304,2);memory.Real(0x20000+0x1000*5+0x100,100);
        Require(read(0,Stat("hp","opponent","<=",30))==10.0,"Opponent point health wrong.");
        memory.Word(root+0x304,3);Require(!read(0,Stat("hp","opponent","<=",30)),"Invalid point slot accepted.");
        Require(read(1,Stat("meter","self",">=",25))==25.0 && read(1,Stat("meter","opponent",">=",25))==40.0,"Team meter wrong.");
        Require(read(3,Stat("meter","self",">=",25))==40.0,"Team two meter wrong.");
        Require(read(0,Stat("combo","self",">=",5))==7.0 && read(0,Stat("combo","opponent",">=",5))==0.0,"Combo counts wrong.");
        Require(read(5,Stat("combo","opponent",">=",5))==7.0,"Team two incoming combo wrong.");
        memory.Real(0x20000+0x100,1500);Require(!read(0,Stat("hp","self","<=",30)),"Health above maximum accepted.");
        memory.Real(0x20000+0x100,std::numeric_limits<float>::quiet_NaN());Require(!read(0,Stat("hp","self","<=",30)),"NaN health accepted.");
        memory.Real(0x20000+0x100,250);
        memory.Word(root+0x200,6000);Require(!read(0,Stat("meter","self",">=",25)),"Meter above five bars accepted.");
        memory.Word(root+0x200,0xffffffff);Require(!read(0,Stat("meter","self",">=",25)),"Negative meter accepted.");
        memory.Word(root+0x200,2500);
        memory.words.erase(root+0x220);Require(!read(0,Stat("combo","self",">=",5)),"Unreadable combo reported a value.");
        memory.Word(root+0x220,7);
        Require(!read(6,Stat("combo","self",">=",5)) && !ReadBattleStat(0,0,Stat("combo","self",">=",5),[](uintptr_t,uint32_t&){return true;},[](uintptr_t,float&){return true;}),"Invalid slot or root read.");

        // DLL gates: written only on change, closed on invalid samples and other characters.
        ResourceGateService service;
        ResourceBinding binding;binding.actor=0x20000;binding.palette=0x9000;binding.headerAddress=0x9100;binding.slot=0;binding.paletteIndex=3;binding.character="Filia";
        ResourceGate low;low.address=0x5000;low.stat=Stat("hp","self","<=",30);
        ResourceGate combo;combo.address=0x5100;combo.stat=Stat("combo","self",">=",5);
        binding.gates={low,combo};
        service.Replace({binding});
        std::map<uintptr_t,float> gates;int writes=0;
        auto write=[&](uintptr_t a,float v){gates[a]=v;++writes;return true;};
        auto live=[](uintptr_t,const std::array<unsigned char,12>&){return true;};
        auto noVariable=[](uintptr_t,int)->std::optional<float>{return std::nullopt;};
        auto stat=[&](const ResourceFrame& frame,const StatCondition& condition){return read(frame.slot,condition);};
        ResourceFrame frame{0x20000,0x9000,0x30000,0,3,"Filia"};
        service.Observe(frame,noVariable,stat,live,write);
        Require(gates[0x5000]==1 && gates[0x5100]==1 && writes==2,"Stat gates did not open.");
        service.Observe(frame,noVariable,stat,live,write);Require(writes==2,"Unchanged stat gates were rewritten.");
        memory.Real(0x20000+0x100,800);memory.Word(root+0x220,0);
        service.Observe(frame,noVariable,stat,live,write);Require(gates[0x5000]==0 && gates[0x5100]==0 && writes==4,"Stat gates did not close.");
        memory.Real(0x20000+0x100,100);service.Observe(frame,noVariable,stat,live,write);Require(gates[0x5000]==1,"Stat gate did not reopen.");
        memory.Real(0x20000+0x100,std::numeric_limits<float>::infinity());service.Observe(frame,noVariable,stat,live,write);Require(gates[0x5000]==0,"Invalid sample left a stat gate open.");
        memory.Real(0x20000+0x100,100);service.Observe(frame,noVariable,stat,live,write);
        ResourceFrame other=frame;other.paletteIndex=4;service.Observe(other,noVariable,stat,live,write);Require(gates[0x5000]==0,"Palette change left a stat gate open.");
        auto mixedGate=binding;mixedGate.gates[0].resource="black-dahlia/next-round";
        Reject([&]{service.Replace({mixedGate});},"Gate with both a resource and a stat accepted.");
        // Shipped (unlocated) layout: gates are refused outright.
        layout=shipped;
        Reject([&]{service.Replace({binding});},"Gate for an unlocated stat accepted.");

        std::cout<<"Battle stat tests passed ("<<checks<<" checks)."<<std::endl;
        return 0;
    } catch(const std::exception& error) {
        std::cerr<<"FAILED: "<<error.what()<<" after "<<checks<<" checks."<<std::endl;
        return 1;
    }
}
