// Exercises the actual native table owner with a bounded fake process memory.
#include "Data/PaletteDocument.h"
#include "Data/NativeRedirectPlan.h"
#include "Data/BeowulfHype.h"
#include "Data/MoveContextService.h"
#include "Data/ResourceGateService.h"
#include "Data/CharacterMoveRoutes.h"
#include <array>
#include <cstring>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <tuple>
using DWORD=uint32_t;
using Bytes=std::vector<unsigned char>;
struct Character {std::string Char_Name="Annie";int ID=0,Current_Pallete_Num=0;};
struct Original {DWORD actor,palette,address;int slot;Bytes header;};
struct AppearanceGroup {int band,start,count;std::string label;};
// Bands 0-8, two colors each, as CheckAppearanceBand below accepts.
struct AppearanceContext {DWORD actor=0x1000,palette=0x2000;std::vector<AppearanceGroup> groups=[]{std::vector<AppearanceGroup> g;for(int b=0;b<9;++b)g.push_back({b,2*b,2,""});return g;}();};
std::map<DWORD,unsigned char> memory;
std::map<DWORD,Original> originals;
std::map<int,int> colorLinks;
int linkShadeMask=255;
std::string appearanceStatus;
bool valid=true,failWrite=false,failRefresh=false;
DWORD base=0x400000;
DWORD nextAllocation=0x10000;
int allocations=0,writes=0;
Bytes Read(DWORD address,size_t size) {Bytes result;for(size_t i=0;i<size;++i)result.push_back(memory.at(address+(DWORD)i));return result;}
void Write(DWORD address,const Bytes& bytes) {
    ++writes;
    if(address==0x3000 && failWrite){failWrite=false;memory[address]=0xff;throw std::runtime_error("Injected partial header write");}
    for(size_t i=0;i<bytes.size();++i)memory[address+(DWORD)i]=bytes[i];
}
DWORD Word(DWORD address){return PaletteData::RedirectWord(Read(address,4).data());}
void Put(Bytes& bytes,size_t offset,DWORD value){PaletteData::RedirectPut(bytes.data()+offset,value);}
DWORD Allocate(size_t size){++allocations;auto address=nextAllocation;nextAllocation+=(DWORD)size+16;Write(address,Bytes(size));return address;}
bool Valid(const Original&){return valid;}
void Refresh(){if(failRefresh){failRefresh=false;throw std::runtime_error("Injected refresh failure");}}
void AppearanceTransaction(const Original& original,const std::function<void()>& update){if(!Valid(original))throw std::runtime_error("Stale actor");update();}
AppearanceContext AppearanceData(const Character&){if(!valid)throw std::runtime_error("Stale actor");return {};}
DWORD ColorLinkAddress(const Character&,const AppearanceContext&){return 0x3000;}
void CheckAppearanceBand(const AppearanceContext&,int band){if(band<1 || band>8)throw std::runtime_error("Absent band");}
#include "NativeColorLinks.inl"
void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void Reject(const std::function<void()>& action){bool rejected=false;try{action();}catch(...){rejected=true;}Check(rejected,"Expected failure");}
int main(){try {
    {
        Character robo{"RoboFortune"};ColorAssignment owner;
        TransformSettings dash;dash.resourceId="robo-fortune/air-dash";dash.resourceValue=0;
        for(DWORD node:{TransformCondition(robo,dash),CombinedCondition(robo,dash,0,owner)}) {
            Check(memory.at(node)==0x20 && Word(node+4)==0x41e80000 && memory.at(node+32)==0x15,"Missing Det Mode flag 29");
            const DWORD lower=Word(node+28),upper=Word(lower+28);
            Check(Word(lower+4)==0x7D && Word(upper+4)==0x7D && Word(lower+20)==0 && Word(upper+20)==0x3f800000,"Wrong spent dash bounds");
        }
        dash.resourceId="robo-fortune/double-jump";
        for(DWORD node:{TransformCondition(robo,dash),CombinedCondition(robo,dash,0,owner)}) {
            Check(memory.at(node)==0x20 && Word(node+4)==0x41e80000 && memory.at(node+32)==0x12,"Double jump must require Det Mode off");
            const DWORD lower=Word(node+28),upper=Word(lower+28);
            Check(Word(lower+4)==0x7C && Word(upper+4)==0x7C && Word(lower+20)==0 && Word(upper+20)==0x3f800000,"Wrong spent jump bounds");
        }
    }
    Character c;AppearanceContext context;Write(0x3000,Bytes(12));Bytes palette(4);Put(palette,0,context.palette);Write(context.actor+0x328,palette);Write(context.actor+0x330,{0});
    const auto original=Read(0x3000,12);
    TransformSettings a;a.id="a";a.name="Attack";a.links={{1,2}};a.activationTag="ATTACK";a.mode=TransformMode::Automatic;
    auto b=a;b.id="b";b.name="Jump";b.links={{3,4}};b.activationTag="JUMPING";
    ApplyTransformation(c,a);ApplyTransformation(c,b);
    auto address=DWORD(0x3000);Check(Word(address+4)-Word(address)==88,"Two rules did not coexist");
    auto assigned=colorAssignments.at(address);Check(assigned.transformations[0]==a && assigned.transformations[1]==b,"Rule values changed");
    const int beforeRepeat=allocations;ApplyTransformation(c,b);Check(allocations==beforeRepeat,"Identical Apply allocated memory");
    const auto before=Read(address,12);a.links={{1,4}};failWrite=true;
    Reject([&]{ApplyTransformation(c,a);});Check(Read(address,12)==before && colorAssignments.at(address).transformations==assigned.transformations,"Partial write rollback lost header or rules");
    failRefresh=true;Reject([&]{ApplyTransformation(c,a);});Check(Read(address,12)==before && colorAssignments.at(address).transformations==assigned.transformations,"Refresh rollback lost header or rules");
    auto overlap=b;overlap.links={{1,4}};const int beforeConflict=allocations;Reject([&]{ApplyTransformation(c,overlap);});Check(allocations==beforeConflict && Read(address,12)==before,"Conflict mutated or allocated before rejection");
    a=assigned.transformations[0];a.enabled=false;ApplyTransformation(c,a);
    Check(Word(address+4)-Word(address)==44 && colorAssignments.at(address).transformations[1]==b,"Disabling A changed B");
    auto record=Read(Word(address),44);Check(PaletteData::RedirectWord(record.data())==3 && Word(PaletteData::RedirectWord(record.data()+12)+20)==NativeTagHash("JUMPING"),"B condition changed when A disabled");
    ResetTransformation(c,"a");Check(colorAssignments.at(address).transformations.size()==1 && colorAssignments.at(address).transformations[0]==b,"Removing A changed B");
    colorLinks={{5,6}};ApplyColorLinks(c);ResetTransformation(c,"b");Check(colorAssignments.at(address).staticLinks==colorLinks,"Removing B lost static links");
    const auto beforeReset=Read(address,12);failWrite=true;Reject([&]{ResetColorLinks(c);});Check(Read(address,12)==beforeReset && colorAssignments.count(address),"Reset rollback lost assignment");
    ResetColorLinks(c);Check(Read(address,12)==original && !colorAssignments.count(address) && !originals.count(address),"Reset did not restore original header");
    ApplyTransformation(c,b);auto stale=CurrentColorAssignment(c,context);valid=false;const auto staleAllocations=allocations;Reject([&]{CommitColorAssignment(c,context,stale);});Check(allocations==staleAllocations,"Stale actor allocated resources");valid=true;
    ResetTransformation(c,"b");
    {
        // Color fills: validated and kept with the rule; the standalone build leaves them out of the
        // native table (kPaintsColorFills), so a fill-only rule installs no record there.
        auto fill=a;fill.id="fill";fill.name="Fill";fill.enabled=true;fill.links.clear();fill.fills={{5,{0xff102030,0xff405060}}};
        auto wrongSize=fill;wrongSize.fills={{5,{1}}};Reject([&]{ApplyTransformation(c,wrongSize);});
        auto absent=fill;absent.fills={{9,{1,2}}};Reject([&]{ApplyTransformation(c,absent);});
        auto mixed=fill;mixed.links={{5,6}};Reject([&]{ApplyTransformation(c,mixed);});
        auto empty=fill;empty.fills.clear();Reject([&]{ApplyTransformation(c,empty);});
        const auto revision=colorAssignmentRevision;ApplyTransformation(c,fill);
        Check(colorAssignmentRevision!=revision && colorAssignments.at(address).transformations.at(0)==fill,"Fill rule was not kept with its colors");
        const DWORD records=Word(address+4)-Word(address);
        Check(records==(kPaintsColorFills?44u:0u),"Fill redirect presence does not match the build");
        if(kPaintsColorFills){auto entry=Read(Word(address),44);Check(PaletteData::RedirectWord(entry.data())==5 && PaletteData::RedirectWord(entry.data()+4)==255,"Fill did not redirect to the top spare row");}
        auto overlapping=b;overlapping.links={{5,6}};Reject([&]{ApplyTransformation(c,overlapping);});
        ResetTransformation(c,"fill");Check(Read(address,12)==original && !colorAssignments.count(address),"Removing the fill rule did not restore the header");
    }
    c.Char_Name="Beowulf";
    auto writeWord=[](DWORD address,DWORD value){Bytes bytes(4);Put(bytes,0,value);Write(address,bytes);};
    writeWord(base+0x3c,0x80);writeWord(base+0x80+8,0x6af3723f);writeWord(base+0x80+24+56,0x8bd000);
    const DWORD root=0x5000,entity=0x6000;writeWord(base+0x85ea4c,root);writeWord(root+0x168,4);
    for(int slot=0;slot<6;++slot){writeWord(root+0x5e8+4*slot,slot==0?context.actor:0);writeWord(root+0x1d4+4*slot,slot==0?entity:0);}
    writeWord(entity+0x330,context.actor);
    auto writeAmount=[&](float value){Bytes bytes(4);memcpy(bytes.data(),&value,4);Write(entity+0x190,bytes);};writeAmount(2.34f);
    auto snapshot=ReadHypeProvider(c,context);Check(snapshot.availability==HypeAvailability::Available && snapshot.level==2,"Hype ownership/boundary check failed");
    const DWORD otherActor=0x1800,otherEntity=0x6800;writeWord(root+0x5e8+4*3,otherActor);writeWord(root+0x1d4+4*3,otherEntity);writeWord(otherEntity+0x330,otherActor);writeWord(otherActor+0x328,0x2800);
    Bytes mirrorAmount(4);float three=3;memcpy(mirrorAmount.data(),&three,4);Write(otherEntity+0x190,mirrorAmount);
    Character mirror=c;mirror.ID=3;AppearanceContext mirrorContext;mirrorContext.actor=otherActor;mirrorContext.palette=0x2800;
    Check(ReadHypeProvider(mirror,mirrorContext).level==3 && ReadHypeProvider(c,context).level==2,"Mirror resources shared an owner");
    auto resource=b;resource.id="hype-2";resource.name="Hype 2";resource.activationTag.clear();resource.hypeLevel=2;
    ApplyTransformation(c,resource);auto condition=Word(Word(address)+12);
    Check(Word(condition+4)==0x64 && Read(condition+32,1)[0]==0x13,"Hype lower comparison uses the wrong operand/opcode");
    auto upper=Word(condition+28);float threshold=0;auto rhs=Read(upper+20,4);memcpy(&threshold,rhs.data(),4);
    Check(Word(upper+4)==0x64 && Read(upper+32,1)[0]==0x10 && threshold==3.f && !Word(upper+28),"Hype upper comparison is not bounded/exclusive");
    auto another=resource;another.id="hype-3";another.hypeLevel=3;ApplyTransformation(c,another);
    Check(colorAssignments.at(address).transformations.size()==2,"Exclusive Hype levels could not share a source");
    const int stableHypeAllocations=allocations;ApplyTransformation(c,another);Check(allocations==stableHypeAllocations,"Repeated Hype Apply allocated memory");
    auto zero=resource;zero.id="hype-0";zero.hypeLevel=0;ApplyTransformation(c,zero);auto one=resource;one.id="hype-1";one.hypeLevel=1;ApplyTransformation(c,one);
    auto evaluate=[&](DWORD node,float value) {
        int count=0;bool active=true;
        while(node){Check(++count<=2,"Unbounded Hype graph");Check(Word(node+4)==0x64 && Read(node,1)[0]==1 && Read(node+16,1)[0]==0 && Read(node+24,1)[0]==1,"Hype operand shape changed");
            float rhs=0;auto raw=Read(node+20,4);memcpy(&rhs,raw.data(),4);const auto opcode=Read(node+32,1)[0];
            active=active && (opcode==0x13?value>=rhs:opcode==0x10?value<rhs:opcode==0x14?value<=rhs:false);node=Word(node+28);
        }
        Check(count==2,"Hype graph lost a bound");return active;
    };
    for(float amount:{-1.f,0.f,0.999f,1.f,1.5f,2.f,2.34f,3.f,3.01f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        int matches=0;for(DWORD record=Word(address);record<Word(address+4);record+=44)if(evaluate(Word(record+12),amount))++matches;
        Check(matches==(PaletteData::BeowulfHypeLevel(amount)>=0?1:0),"Native Hype graphs overlap or activate on invalid input");
    }
    const auto beforeHypeFailure=Read(address,12);const auto beforeHypeAllocations=allocations;
    writeAmount(-1);Reject([&]{ApplyTransformation(c,resource);});Check(ReadHypeProvider(c,context).availability==HypeAvailability::Unavailable && allocations==beforeHypeAllocations && Read(address,12)==beforeHypeFailure,"Invalid resource sample mutated appearance");writeAmount(2);
    writeWord(entity+0x330,0x1111);Check(ReadHypeProvider(c,context).availability==HypeAvailability::Unavailable,"Wrong actor resource was accepted");writeWord(entity+0x330,context.actor);
    writeWord(base+0x80+8,0);Check(ReadHypeProvider(c,context).availability==HypeAvailability::Unsupported,"Unsupported build accepted");writeWord(base+0x80+8,0x6af3723f);
    c.Char_Name="Annie";Check(ReadHypeProvider(c,context).availability==HypeAvailability::Unsupported,"Hype leaked to another character");Reject([&]{ApplyTransformation(c,resource);});c.Char_Name="Beowulf";
    auto clean=CurrentColorAssignment(c,context);clean.transformations.clear();CommitColorAssignment(c,context,clean);
    auto writeAnimation=[&](DWORD target,float value){Bytes bytes(4);memcpy(bytes.data(),&value,4);Write(target+4*0x27,bytes);};
    writeAnimation(entity,21);writeAnimation(otherEntity,234);
    auto chair=b;chair.id="chair";chair.name="Chair Toss";chair.activationTag.clear();chair.links={{1,2}};chair.moveId="beowulf/chair-toss";
    auto arm=chair;arm.id="arm";arm.name="Gigantic Arm";arm.moveId="beowulf/organic-arm";arm.links={{1,4}};
    ApplyTransformation(c,chair);ApplyTransformation(c,arm);
    Check(Word(address+4)-Word(address)==88,"Exclusive mapped moves could not share a source");
    const int stableMoveAllocations=allocations;ApplyTransformation(c,arm);Check(allocations==stableMoveAllocations,"Repeated move Apply allocated memory");
    auto evaluateMove=[&](DWORD node,float animation) {
        bool active=true;int nodes=0;
        while(node){Check(++nodes<=2,"Unbounded move predicate");Check(Word(node+4)==0x27 && Read(node,1)[0]==1 && Read(node+16,1)[0]==0 && Read(node+24,1)[0]==1,"Move condition operand shape changed");
            float rhs=0;auto raw=Read(node+20,4);memcpy(&rhs,raw.data(),4);const auto opcode=Read(node+32,1)[0];
            Check(opcode==(nodes==1?0x13:0x14),"Move bounds use the wrong native comparisons");
            active=active && (opcode==0x13?animation>=rhs:animation<=rhs);node=Word(node+28);
        }
        Check(nodes==2,"Move graph lost a bound");return active;
    };
    for(int animation=0;animation<688;++animation) {
        const auto start=Word(address);const bool chairActive=evaluateMove(Word(start+12),(float)animation),armActive=evaluateMove(Word(start+44+12),(float)animation);
        Check(chairActive==(animation>=191 && animation<=198),"Chair startup/recovery or interruption boundary failed");
        Check(armActive==(animation>=234 && animation<=236),"Arm startup/loop/end or interruption boundary failed");
        Check(!(chairActive && armActive),"Mapped moves overlap");
    }
    for(float invalid:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),-1.f})Check(!evaluateMove(Word(Word(address)+12),invalid),"Move condition accepts invalid animation");
    ValidateCharacterMoveSupport(mirror,mirrorContext,chair.moveId);
    const auto moveHeader=Read(address,12);const int moveAllocations=allocations;
    auto unknown=chair;unknown.moveId="other/move";Reject([&]{ApplyTransformation(c,unknown);});
    auto mixed=chair;mixed.hypeLevel=1;Reject([&]{ApplyTransformation(c,mixed);});
    c.Char_Name="Annie";Reject([&]{ApplyTransformation(c,chair);});c.Char_Name="Beowulf";
    writeWord(entity+0x330,otherActor);Reject([&]{ApplyTransformation(c,chair);});writeWord(entity+0x330,context.actor);
    writeWord(base+0x80+8,0);Reject([&]{ApplyTransformation(c,chair);});writeWord(base+0x80+8,0x6af3723f);
    for(float invalid:{-1.f,688.f,1.5f,std::numeric_limits<float>::quiet_NaN()}){writeAnimation(entity,invalid);Reject([&]{ApplyTransformation(c,chair);});}writeAnimation(entity,21);
    Check(allocations==moveAllocations && Read(address,12)==moveHeader,"Invalid move provider mutated appearance");
    auto changedArm=arm;changedArm.links={{1,3}};failWrite=true;Reject([&]{ApplyTransformation(c,changedArm);});
    Check(Read(address,12)==moveHeader && colorAssignments.at(address).transformations[1]==arm,"Move rollback lost header or independent rules");
    chair.enabled=false;ApplyTransformation(c,chair);Check(Word(address+4)-Word(address)==44 && colorAssignments.at(address).transformations[1]==arm,"Disabling Chair Toss changed Arm");
    ResetTransformation(c,"chair");ResetTransformation(c,"arm");Check(Read(address,12)==original,"Removing moves failed to restore native header");
    std::set<std::string> rosterChecked;bool checkedGapOwner=false;
    for(const auto& move:PaletteData::CharacterMoves()) {
        if(move.contextual)continue; // Shared phases require the coordinator tested below.
        c.Char_Name=move.character;ValidateCharacterMoveSupport(c,context,move.id);
        auto setting=chair;setting.id="roster";setting.enabled=true;setting.moveId=move.id;
        std::vector<DWORD> nodes;for(int range=0;range<(int)move.ranges.size();++range)nodes.push_back(TransformCondition(c,setting,range));
        for(int animation=0;animation<move.animationCount;++animation) {
            bool actual=false,expected=false;
            for(auto node:nodes)actual=actual || evaluateMove(node,(float)animation);
            for(auto range:move.ranges)expected=expected || (animation>=range.first && animation<=range.second);
            Check(actual==expected,"Roster native range union gained a gap or lost a move phase");
        }
        if(rosterChecked.insert(move.character).second) {
            auto rosterMirror=c;rosterMirror.ID=3;ValidateCharacterMoveSupport(rosterMirror,mirrorContext,move.id);
            writeAnimation(entity,(float)move.animationCount);Reject([&]{ValidateCharacterMoveSupport(c,context,move.id);});writeAnimation(entity,21);
        }
        if(!checkedGapOwner && move.ranges.size()>1) {
            ApplyTransformation(c,setting);const auto begin=Word(address),end=Word(address+4);
            Check(end-begin==44*move.ranges.size(),"Composed move owner lost disjoint ranges");
            for(int animation=0;animation<move.animationCount;++animation) {
                int active=0;for(DWORD record=begin;record<end;record+=44)if(evaluateMove(Word(record+12),(float)animation))++active;
                bool expected=false;for(auto range:move.ranges)expected=expected || (animation>=range.first && animation<=range.second);
                Check(active==(expected?1:0),"Composed move table activates a gap or overlaps its own ranges");
            }
            ResetTransformation(c,"roster");Check(Read(address,12)==original,"Multi-range owner did not restore original header");checkedGapOwner=true;
        }
    }
    Check(rosterChecked.size()==18 && checkedGapOwner,"Roster predicates did not exercise every character and disjoint ranges");
    c.Char_Name="Filia";writeAnimation(entity,20);
    auto large=CurrentColorAssignment(c,context);large.transformations.clear();
    for(const auto& move:PaletteData::CharacterMoves())if(move.character=="Filia" && !move.contextual && large.transformations.size()<16) {
        auto rule=chair;rule.id="large-"+std::to_string(large.transformations.size());rule.moveId=move.id;rule.enabled=true;rule.links.clear();
        for(int source=1;source<8;++source)rule.links[source]=8;
        large.transformations.push_back(rule);
    }
    CommitColorAssignment(c,context,large);
    const auto largeData=Word(address),largeSize=Word(address+8)-largeData;
    Check(largeSize>=4096 && largeData%32==0,"Large native vector does not satisfy teardown alignment");
    const auto largeOwner=Word(largeData-4);
    Check(largeData>=largeOwner+4 && largeData-largeOwner-4<=31,"Native teardown cannot recover the original large allocation");
    large.transformations.clear();CommitColorAssignment(c,context,large);Check(Read(address,12)==original,"Large redirect table failed to restore the native header");
    c.Char_Name="Filia";writeAnimation(entity,20);
    auto updo=chair;updo.id="updo";updo.enabled=true;updo.moveId="filia/trap-jaw";
    const int beforeUnsupported=allocations;Reject([&]{ApplyTransformation(c,updo);});Check(allocations==beforeUnsupported,"Unsupported context allocated native nodes");
    static auto filiaRoutes=PaletteData::BuildCharacterMoveRoutes("Filia");
    static PaletteData::MoveContextService service;
    static bool observerInstalled=false,failInstall=false;
    moveContextHooks={[](){return true;},[](){return observerInstalled;},[](){if(failInstall){failInstall=false;throw std::runtime_error("Injected install failure");}observerInstalled=true;},[](){observerInstalled=false;},
        [](){service.Replace(ContextBindings());},[](){service.Abandon();},[](const std::string&)->const PaletteData::MoveRouteTable*{return &filiaRoutes;},nullptr};
    failInstall=true;Reject([&]{ApplyTransformation(c,updo);});Check(Read(address,12)==original && colorAssignments.empty() && !observerInstalled,"Observer install rollback lost original header");
    ApplyTransformation(c,updo);Check(observerInstalled,"Context observer was not installed");
    const auto& binding=colorAssignments.at(address);Check(binding.contextGates.size()==1,"Context did not allocate exactly one route gate");
    auto contextLower=Word(Word(address)+12),contextUpper=Word(contextLower+28),gateNode=Word(contextUpper+28);
    Check(contextLower && contextUpper && gateNode && !Word(gateNode+28) && Read(gateNode,1)[0]==0 && gateNode+4==binding.contextGates[0].address,"Native context chain lost its owned constant gate");
    auto fenrir=updo;fenrir.id="fenrir";fenrir.moveId="filia/fenrir";fenrir.links={{1,4}};ApplyTransformation(c,fenrir);
    auto live=[](uintptr_t a,const std::array<unsigned char,12>& expected){return Read((DWORD)a,12)==Bytes(expected.begin(),expected.end());};
    auto writeGate=[](uintptr_t a,float value){Bytes bytes(4);memcpy(bytes.data(),&value,4);Write((DWORD)a,bytes);return true;};
    PaletteData::MoveContextFrame frame{{root,context.actor,entity,context.palette,ruleGeneration,0},"Filia",0,182,20};
    for(auto [current,previous]:std::vector<std::pair<int,int>>{{182,20},{183,182},{184,183},{185,184},{167,185},{167,167},{168,167}}) {
        frame.animation=current;frame.previous=previous;service.Observe(frame,live,writeGate);
        const auto& gates=colorAssignments.at(address).contextGates;Check(gates.size()==3,"Each redirect range must own its own gate");
        for(size_t i=0;i<gates.size();++i){float value=0;auto raw=Read((DWORD)gates[i].address,4);memcpy(&value,raw.data(),4);Check(value==(i?1.f:0.f),"Shared Fenrir loop activated Updo or lost its route");}
    }
    const int stableContext=allocations;ApplyTransformation(c,fenrir);Check(allocations==stableContext,"Repeated context Apply allocated native nodes");
    frame.animation=20;frame.previous=168;service.Observe(frame,live,writeGate);
    for(const auto& g:colorAssignments.at(address).contextGates)Check(Word((DWORD)g.address)==0,"Idle retained active move gate");
    ResetTransformation(c,"updo");Check(observerInstalled,"Removing one route removed observer needed by another");
    ResetTransformation(c,"fenrir");Check(!observerInstalled && Read(address,12)==original,"Last context removal failed to restore palette/observer");
    // Character resources (schema 8): flag, count and DLL-computed encodings.
    {
        static PaletteData::ResourceGateService resourceGates;
        moveContextHooks.syncResources=[](){resourceGates.Replace(ResourceBindings());};
        auto writeFloat=[&](DWORD target,float value){Bytes bytes(4);memcpy(bytes.data(),&value,4);Write(target,bytes);};
        auto writeFlags=[&](DWORD target,std::initializer_list<int> bits){Bytes bytes(16);for(int bit:bits)bytes[bit/8]|=1<<(bit%8);Write(target+0x2c4,bytes);};
        auto floatAt=[&](DWORD target){float value=0;auto raw=Read(target,4);memcpy(&value,raw.data(),4);return value;};
        // Emulates native 0x48CE00 for the shapes this provider emits.
        auto evaluate=[&](DWORD node,DWORD fighter) {
            bool active=true;int nodes=0;
            while(node){
                Check(++nodes<=3,"Unbounded resource predicate");
                const auto kind=Read(node,1)[0],opcode=Read(node+32,1)[0];float left=0;
                Check(Read(node+24,1)[0]==1 && Read(node+16,1)[0]==0,"Resource comparison flag or right operand changed");
                if(kind==0x20){const int bit=(int)floatAt(node+4);left=(Word(fighter+0x2c4+4*(bit/32))>>(bit%32))&1?1.f:0.f;}
                else if(kind==1)left=floatAt(fighter+4*Word(node+4));
                else if(kind==0)left=floatAt(node+4);
                else Check(false,"Unexpected resource operand kind");
                const float rhs=floatAt(node+20);
                if(opcode==0x12)active=active && left==rhs;else if(opcode==0x15)active=active && left!=rhs;else if(opcode==0x13)active=active && left>=rhs;else if(opcode==0x10)active=active && left<rhs;else Check(false,"Unverified resource opcode");
                node=Word(node+28);
            }
            return active;
        };
        auto rule=[&](const char* id,const char* resource,int value,std::map<int,int> links){auto r=chair;r.id=id;r.name=id;r.moveId.clear();r.enabled=true;r.resourceId=resource;r.resourceValue=value;r.links=links;return r;};
        // Both predicates must install before either Det Mode transition.
        c.Char_Name="RoboFortune";
        writeFloat(entity+4*0x7C,1);writeFloat(entity+4*0x7D,1);
        for(bool installedInDet:{false,true}) {
            writeFlags(entity,{});if(installedInDet)writeFlags(entity,{29});
            ApplyTransformation(c,rule("jump","robo-fortune/double-jump",1,{{1,2}}));
            ApplyTransformation(c,rule("dash","robo-fortune/air-dash",1,{{3,4}}));
            const DWORD jump=Word(Word(address)+12),dash=Word(Word(address)+44+12);
            writeFlags(entity,{});Check(evaluate(jump,entity) && !evaluate(dash,entity),"Normal Robo air options failed");
            writeFlags(entity,{29});Check(!evaluate(jump,entity) && evaluate(dash,entity),"Det Mode air options failed");
            ResetTransformation(c,"jump");ResetTransformation(c,"dash");
        }
        // Valentine: loaded vial flags 23-25 and vial count 0x63, both on her own entity.
        c.Char_Name="Valentine";auto mirrorValentine=mirror;mirrorValentine.Char_Name="Valentine";writeFlags(entity,{});writeFloat(entity+4*0x63,2);
        Check(ReadResourceProvider(c,context,"valentine/loaded-vial").value==0 && ReadResourceProvider(c,context,"valentine/vial-count").value==2,"Resource provider misread an available sample");
        writeFlags(otherEntity,{25});writeFloat(otherEntity+4*0x63,3);writeFlags(entity,{24});
        Check(ReadResourceProvider(c,context,"valentine/loaded-vial").value==2 && ReadResourceProvider(mirrorValentine,mirrorContext,"valentine/loaded-vial").value==3,"Mirror resources shared an owner");
        writeFlags(entity,{23,24});Check(ReadResourceProvider(c,context,"valentine/loaded-vial").availability==HypeAvailability::Unavailable,"Ambiguous vial flags were accepted");writeFlags(entity,{24});
        auto vialA=rule("vial-a","valentine/loaded-vial",1,{{1,2}}),vialB=rule("vial-b","valentine/loaded-vial",2,{{1,3}});
        ApplyTransformation(c,vialA);ApplyTransformation(c,vialB);
        Check(Word(address+4)-Word(address)==88,"Exclusive vial values could not share a source");
        const DWORD aNode=Word(Word(address)+12),bNode=Word(Word(address)+44+12);
        Check(Read(aNode,1)[0]==0x20 && floatAt(aNode+4)==23.f && Read(aNode+32,1)[0]==0x15 && !Word(aNode+28),"Vial flag predicate lost the Filia flag shape");
        Check(!evaluate(aNode,entity) && evaluate(bNode,entity),"Vial flag predicate evaluated the wrong bit");
        writeFlags(entity,{23});Check(evaluate(aNode,entity) && !evaluate(bNode,entity),"Vial switch did not move the active rule");
        const int stableResource=allocations;ApplyTransformation(c,vialB);Check(allocations==stableResource,"Repeated resource Apply allocated memory");
        auto count=rule("count","valentine/vial-count",2,{{1,4}});const auto beforeOverlap=Read(address,12);
        Reject([&]{ApplyTransformation(c,count);});Check(Read(address,12)==beforeOverlap,"Different resources overlapped on one band");
        count.links={{5,6}};ApplyTransformation(c,count);
        const DWORD countNode=Word(Word(address)+88+12);
        Check(Read(countNode,1)[0]==1 && Word(countNode+4)==0x63 && Read(countNode+32,1)[0]==0x13 && floatAt(countNode+20)==2.f,"Vial count lower bound changed");
        const DWORD countUpper=Word(countNode+28);Check(Word(countUpper+4)==0x63 && Read(countUpper+32,1)[0]==0x10 && floatAt(countUpper+20)==3.f && !Word(countUpper+28),"Vial count upper bound is not exclusive");
        for(float sample:{0.f,1.f,2.f,3.f,2.5f,-1.f,std::numeric_limits<float>::quiet_NaN()}){writeFloat(entity+4*0x63,sample);Check(evaluate(countNode,entity)==(sample>=2.f && sample<3.f),"Vial count matched the wrong sample");}
        writeFloat(entity+4*0x63,2.5f);const auto beforeInvalid=Read(address,12);const int invalidAllocations=allocations;
        Check(ReadResourceProvider(c,context,"valentine/vial-count").availability==HypeAvailability::Unavailable,"Fractional vial count reported available");
        auto count3=count;count3.id="count3";count3.resourceValue=3;Reject([&]{ApplyTransformation(c,count3);});
        Check(allocations==invalidAllocations && Read(address,12)==beforeInvalid,"Invalid resource sample mutated appearance");writeFloat(entity+4*0x63,2);
        auto outOfRange=count;outOfRange.id="bad";outOfRange.resourceValue=4;Reject([&]{ApplyTransformation(c,outOfRange);});
        auto unknownResource=count;unknownResource.id="bad";unknownResource.resourceId="valentine/other";Reject([&]{ApplyTransformation(c,unknownResource);});
        auto mixedResource=count;mixedResource.id="bad";mixedResource.activationTag="ATTACK";Reject([&]{ApplyTransformation(c,mixedResource);});
        writeWord(entity+0x330,0x1111);Check(ReadResourceProvider(c,context,"valentine/vial-count").availability==HypeAvailability::Unavailable,"Wrong-owner resource accepted");writeWord(entity+0x330,context.actor);
        writeWord(base+0x80+8,0);Check(ReadResourceProvider(c,context,"valentine/vial-count").availability==HypeAvailability::Unsupported,"Unsupported build accepted");writeWord(base+0x80+8,0x6af3723f);
        Check(ReadResourceProvider(c,context,"squigly/punch-charge").availability==HypeAvailability::Unsupported,"Resource leaked to another character");
        auto changed=count;changed.links={{5,7}};failWrite=true;const auto beforeRollback=Read(address,12);
        Reject([&]{ApplyTransformation(c,changed);});Check(Read(address,12)==beforeRollback && colorAssignments.at(address).transformations[2]==count,"Resource rollback lost header or rule");
        Check(!observerInstalled,"Native-only resources installed the evaluator observer");
        for(auto id:{"vial-a","vial-b","count"})ResetTransformation(c,id);
        Check(Read(address,12)==original,"Removing resource rules failed to restore the native header");
        // Squigly: independent charge flags 15 and 16.
        c.Char_Name="Squigly";writeFlags(entity,{16});
        auto punch=rule("punch","squigly/punch-charge",1,{{1,2}}),kick=rule("kick","squigly/kick-charge",1,{{3,4}});
        ApplyTransformation(c,punch);ApplyTransformation(c,kick);
        Check(!evaluate(Word(Word(address)+12),entity) && evaluate(Word(Word(address)+44+12),entity),"Squigly charge flags crossed");
        auto kickOverlap=kick;kickOverlap.links={{1,4}};Reject([&]{ApplyTransformation(c,kickOverlap);});
        ResetTransformation(c,"punch");ResetTransformation(c,"kick");
        // Black Dahlia: rounds left (native count) and next round (DLL-computed gate).
        c.Char_Name="BlackDahlia";writeFloat(entity+4*0x63,6654321);
        auto rounds=rule("rounds","black-dahlia/rounds",6,{{5,6}});ApplyTransformation(c,rounds);
        const DWORD roundsNode=Word(Word(address)+12);
        for(float sample:{6654321.f,6111111.f,5165432.f,654321.f,7000000.f,std::numeric_limits<float>::quiet_NaN()}){
            writeFloat(entity+4*0x63,sample);Check(evaluate(roundsNode,entity)==(sample>=6000000.f && sample<7000000.f),"Rounds-left bounds failed");}
        writeFloat(entity+4*0x63,6654321);
        auto regular=rule("regular","black-dahlia/next-round",1,{{1,2}}),electric=rule("electric","black-dahlia/next-round",6,{{1,3}});
        ApplyTransformation(c,regular);ApplyTransformation(c,electric);
        Check(observerInstalled,"Computed resource did not install the evaluator observer");
        const auto& computed=colorAssignments.at(address).resourceGates;Check(computed.size()==2,"Each computed record must own one gate");
        for(DWORD record=Word(address);record<Word(address+4);record+=44) {
            const DWORD node=Word(record+12);if(Word(node+4)==0x63)continue; // rounds rule
            Check(Read(node,1)[0]==0 && Read(node+32,1)[0]==0x13 && floatAt(node+20)==1.f && !Word(node+28) && floatAt(node+4)==0.f,"Computed gate is not a closed literal >= 1 node");
            Check(std::any_of(computed.begin(),computed.end(),[&](const auto& g){return g.address==node+4;}),"Computed gate is not owned by its record");
        }
        auto sample=[&](uintptr_t target,int variable)->std::optional<float>{return floatAt((DWORD)target+4*variable);};
        auto gateValue=[&](int value){for(const auto& g:colorAssignments.at(address).resourceGates)if(g.value==value)return floatAt((DWORD)g.address);Check(false,"Missing gate");return -1.f;};
        PaletteData::ResourceFrame dahlia{context.actor,context.palette,entity,0,0,"BlackDahlia"};
        const std::vector<std::tuple<float,float,float>> chamber={{6654321,1,0},{5165432,0,0},{1543216,0,1},{654321,0,0},{std::numeric_limits<float>::quiet_NaN(),0,0},{6111111,1,0},{7111116,0,0},{1543210,0,0}};
        for(auto [value,regularGate,electricGate]:chamber) {
            writeFloat(entity+4*0x63,value);resourceGates.Observe(dahlia,sample,live,writeGate);
            Check(gateValue(1)==regularGate && gateValue(6)==electricGate,"Next-round gate disagreed with the last chamber digit");
        }
        writeFloat(entity+4*0x63,6654321);resourceGates.Observe(dahlia,sample,live,writeGate);Check(gateValue(1)==1,"Regular next round did not open its gate");
        PaletteData::ResourceFrame other{otherActor,0x2800,otherEntity,3,0,"BlackDahlia"};writeFloat(otherEntity+4*0x63,1543216);
        resourceGates.Observe(other,sample,live,writeGate);Check(gateValue(1)==1 && gateValue(6)==0,"Mirror frame changed this fighter's gates");
        auto wrongName=dahlia;wrongName.character="Valentine";resourceGates.Observe(wrongName,sample,live,writeGate);Check(gateValue(1)==0,"Invalid identity left a computed gate open");
        const int stableComputed=allocations;ApplyTransformation(c,electric);Check(allocations==stableComputed,"Repeated computed Apply allocated memory");
        auto computedMixed=regular;computedMixed.id="mixed";computedMixed.hypeLevel=1;Reject([&]{ApplyTransformation(c,computedMixed);});
        ResetTransformation(c,"regular");Check(observerInstalled,"Removing one computed rule removed the observer needed by another");
        ResetTransformation(c,"electric");ResetTransformation(c,"rounds");
        Check(!observerInstalled && Read(address,12)==original && resourceGates.Bindings().empty(),"Last computed removal kept the observer, bindings or header");
        // Schema 9: an ATTACK + vial-count rule is one native AND chain; a toggle owns a DLL latch gate.
        c.Char_Name="Valentine";writeFloat(entity+4*0x63,1);writeFlags(entity,{});
        auto both=rule("both","valentine/vial-count",2,{{1,2}});both.resourceId.clear();both.resourceValue=-1;both.activationTag="ATTACK";
        both.conditions={PaletteData::ResourceCondition("valentine/vial-count",2)};
        ApplyTransformation(c,both);Check(!observerInstalled,"A native-only combined rule installed the evaluator observer");
        const DWORD lower=Word(Word(address)+12),upper=Word(lower+28),tag=Word(upper+28);
        Check(Read(lower,1)[0]==1 && Word(lower+4)==0x63 && Read(lower+32,1)[0]==0x13 && floatAt(lower+20)==2.f,"Combined chain lost its count lower bound");
        Check(Word(upper+4)==0x63 && Read(upper+32,1)[0]==0x10 && floatAt(upper+20)==3.f,"Combined chain lost its count upper bound");
        Check(tag && Read(tag+32,1)[0]==0x20 && Word(tag+20)==NativeTagHash("ATTACK") && !Word(tag+28),"Tag is not the last node of the combined chain");
        const int stableCombined=allocations;ApplyTransformation(c,both);Check(allocations==stableCombined,"Repeated combined Apply allocated memory");
        auto contradictory=both;contradictory.conditions.push_back(PaletteData::ResourceCondition("valentine/vial-count",3));Reject([&]{ApplyTransformation(c,contradictory);});
        auto stance=rule("stance","valentine/vial-count",3,{{3,4}});stance.resourceId.clear();stance.resourceValue=-1;
        stance.toggle=PaletteData::Toggle{{PaletteData::ResourceCondition("valentine/vial-count",3)},{PaletteData::ResourceCondition("valentine/vial-count",0)}};
        auto tagToggle=stance;tagToggle.toggle->start={PaletteData::TagCondition("SUPER")};ApplyTransformation(c,tagToggle);Check(observerInstalled,"Tag toggle missing observer");ResetTransformation(c,"stance");
        ApplyTransformation(c,stance);Check(observerInstalled,"Toggle did not install the evaluator observer");
        const DWORD latchNode=Word(Word(address)+44+12);
        Check(Read(latchNode,1)[0]==0 && Read(latchNode+32,1)[0]==0x13 && floatAt(latchNode+20)==1.f && !Word(latchNode+28) && floatAt(latchNode+4)==0.f,"Toggle gate is not a closed literal >= 1 node");
        auto latchValue=[&]{for(const auto& g:colorAssignments.at(address).resourceGates)if(g.toggle)return floatAt((DWORD)g.address);Check(false,"Missing toggle gate");return -1.f;};
        auto flagBit=[&](uintptr_t target,int bit)->std::optional<bool>{return ((Word((DWORD)target+0x2c4+4*(bit/32))>>(bit%32))&1)!=0;};
        PaletteData::ResourceFrame val{context.actor,context.palette,entity,0,0,"Valentine"};
        for(auto [count,expected]:std::vector<std::pair<float,float>>{{1,0},{3,1},{2,1},{1,1},{0,0},{2,0},{3,1}}) {
            writeFloat(entity+4*0x63,count);resourceGates.Observe(val,sample,flagBit,live,writeGate);
            Check(latchValue()==expected,"Toggle latch did not follow start/stop");
        }
        writeFloat(entity+4*0x63,std::numeric_limits<float>::quiet_NaN());resourceGates.Observe(val,sample,flagBit,live,writeGate);
        Check(latchValue()==1,"NaN, which matches no native comparison, changed the latch");
        auto unreadable=[](uintptr_t,int)->std::optional<float>{return std::nullopt;};resourceGates.Observe(val,unreadable,flagBit,live,writeGate);
        Check(latchValue()==0,"Unreadable toggle sample left the gate open");
        writeFloat(entity+4*0x63,2);resourceGates.Observe(val,sample,flagBit,live,writeGate);Check(latchValue()==1,"Unreadable sample cleared the latch");
        resourceGates.Replace(ResourceBindings());resourceGates.Observe(val,sample,flagBit,live,writeGate);Check(latchValue()==1,"Unchanged toggle gate lost its latch on resync");
        auto wrongFighter=val;wrongFighter.character="Squigly";resourceGates.Observe(wrongFighter,sample,flagBit,live,writeGate);Check(latchValue()==0,"Invalid identity left a toggle gate open");
        ResetTransformation(c,"stance");Check(!observerInstalled,"Removing the toggle kept the observer");
        ResetTransformation(c,"both");Check(Read(address,12)==original && resourceGates.Bindings().empty(),"Removing combined rules failed to restore the header");
        c.Char_Name="Filia";
        // Battle stats (schema 10): DLL-computed gates, refused while the stat is unlocated.
        auto stat=[&](const char* id,PaletteData::StatCondition condition,std::map<int,int> links){auto r=chair;r.id=id;r.name=id;r.moveId.clear();r.enabled=true;r.stat=condition;r.links=links;return r;};
        auto low=stat("low",{"hp","self","<=",30},{{1,2}}),high=stat("high",{"hp","self",">",30},{{1,3}}),combo=stat("combo",{"combo","self",">=",10},{{5,6}});
        auto& layout=PaletteData::BattleStatLayout();const auto shipped=layout;
        // Shipped layout: health entity+0x100 over definition(+0x2E8)+0x100; hits received entity+0x36C; points root+0x19C.
        writeWord(entity+0x2e8,context.actor);writeFloat(entity+0x100,200);writeFloat(context.actor+0x100,1000);
        writeWord(root+0x19c,0);writeWord(root+0x19c+12,3);writeWord(otherEntity+0x36c,12);writeWord(entity+0x36c,0);
        layout.entries[0].field.located=false;const auto unlocatedHeader=Read(address,12);
        Check(ReadStatProvider(c,context,*low.stat).availability==HypeAvailability::Unsupported,"Unlocated stat reported available");
        Reject([&]{ApplyTransformation(c,low);});Check(Read(address,12)==unlocatedHeader,"Unlocated stat mutated appearance");
        layout=shipped;
        Check(ReadStatProvider(c,context,*low.stat).value==20 && ReadStatProvider(c,context,*combo.stat).value==12,"Stat provider misread a located sample");
        ApplyTransformation(c,low);ApplyTransformation(c,high);ApplyTransformation(c,combo);
        Check(Word(address+4)-Word(address)==132,"Exclusive health ranges could not share a source");
        Check(observerInstalled && colorAssignments.at(address).resourceGates.size()==3,"Stat rules did not install one gate per record");
        for(DWORD record=Word(address);record<Word(address+4);record+=44) {
            const DWORD node=Word(record+12);
            Check(Read(node,1)[0]==0 && Read(node+32,1)[0]==0x13 && floatAt(node+20)==1.f && !Word(node+28) && floatAt(node+4)==0.f,"Stat gate is not a closed literal >= 1 node");
        }
        auto statGate=[&](const char* compare){for(const auto& g:colorAssignments.at(address).resourceGates)if(g.stat && g.stat->compare==compare)return floatAt((DWORD)g.address);Check(false,"Missing stat gate");return -1.f;};
        auto noVariable=[](uintptr_t,int)->std::optional<float>{return std::nullopt;};
        auto noFlag=[](uintptr_t,int)->std::optional<bool>{return std::nullopt;};
        auto statSample=[&](const PaletteData::ResourceFrame& frame,const PaletteData::StatCondition& condition){
            return PaletteData::ReadBattleStat(root,frame.slot,condition,[](uintptr_t a,uint32_t& o){try{o=Word((DWORD)a);return true;}catch(...){return false;}},
                [&](uintptr_t a,float& o){try{o=floatAt((DWORD)a);return true;}catch(...){return false;}});
        };
        PaletteData::ResourceFrame filia{context.actor,context.palette,entity,0,0,"Filia"};
        resourceGates.Observe(filia,noVariable,noFlag,statSample,live,writeGate);
        Check(statGate("<=")==1 && statGate(">")==0 && statGate(">=")==1,"Stat gates disagree with 20 % health and a 12-hit combo");
        writeFloat(entity+0x100,900);writeWord(otherEntity+0x36c,3);resourceGates.Observe(filia,noVariable,noFlag,statSample,live,writeGate);
        Check(statGate("<=")==0 && statGate(">")==1 && statGate(">=")==0,"Stat gates did not follow the samples");
        writeFloat(entity+0x100,std::numeric_limits<float>::quiet_NaN());resourceGates.Observe(filia,noVariable,noFlag,statSample,live,writeGate);
        Check(statGate("<=")==0 && statGate(">")==0,"Invalid health left a stat gate open");writeFloat(entity+0x100,200);
        auto overlap=combo;overlap.id="overlap";overlap.links={{1,4}};Reject([&]{ApplyTransformation(c,overlap);});
        auto mixedStat=combo;mixedStat.id="mixed";mixedStat.activationTag="ATTACK";mixedStat.links={{7,8}};Reject([&]{ApplyTransformation(c,mixedStat);});
        const int stableStat=allocations;ApplyTransformation(c,combo);Check(allocations==stableStat,"Repeated stat Apply allocated memory");
        for(auto id:{"low","high","combo"})ResetTransformation(c,id);
        Check(!observerInstalled && Read(address,12)==original && resourceGates.Bindings().empty(),"Last stat removal kept the observer, bindings or header");
        layout=shipped;
    }
    // Reproduce the native teardown ownership requirement: two links and two
    // ranges require four fully independent graphs, including constant tails.
    fenrir.links={{1,4},{3,4}};ApplyTransformation(c,fenrir);
    Check(colorAssignments.at(address).contextGates.size()==4,"Multi-link/range records share a route gate");
    std::set<DWORD> released;
    for(DWORD rec=Word(address);rec<Word(address+4);rec+=44) {
        int chainLength=0;
        for(DWORD node=Word(rec+12);node;) {
            Check(++chainLength<=3 && released.insert(node).second,"Native cleanup would double-free a shared condition node");
            const DWORD next=Word(node+28);for(int byte=0;byte<48;++byte)memory.erase(node+byte);node=next;
        }
        Check(chainLength==3,"Context record lost its bounds or constant gate");
    }
    Check(released.size()==12,"Teardown did not cover every independent native graph");
    valid=false;const auto writesBeforeCleanup=writes;
    const auto generation=ruleGeneration;ClearColorAssignments();
    Check(ruleGeneration!=generation && colorAssignments.empty() && !observerInstalled,"Match cleanup retained rules/observer");
    Check(writes==writesBeforeCleanup,"Match cleanup wrote into already released condition memory");
    std::cout<<"Native rule runtime checks passed: independent updates, idempotency, conflicts, partial writes, refresh rollback, reset rollback, restoration, stale identity, character resources, battle stats, and combined and toggle conditions.\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<"\n";return 1;}}
