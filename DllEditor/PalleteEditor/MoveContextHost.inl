// Runs at the appearance evaluator entry, before its native predicates read gates.
#include "NativePaletteObserver.h"
#include "../../PalleteEditor/Data/CharacterMoveRoutes.h"
#include "../../PalleteEditor/Data/HelperCount.h"
#include <mutex>
#include <cmath>
#include <optional>
namespace MoveContextHost {
inline PaletteData::MoveContextService service;
inline PaletteData::ResourceGateService resources;
inline std::recursive_mutex mutex;
inline std::map<std::string,std::unique_ptr<PaletteData::MoveRouteTable>> tables;
// Observe runs inside the game's palette evaluator, many times per frame, and makes dozens of reads
// per call. These are reads of this process's own memory, so they are done directly under a
// structured exception guard instead of through a ReadProcessMemory system call each. An
// unreadable address still returns false, as ReadProcessMemory did. No C++ objects live in this
// function, as __try requires.
inline bool ReadFault(DWORD code) {
    return code==EXCEPTION_ACCESS_VIOLATION || code==EXCEPTION_GUARD_PAGE || code==EXCEPTION_IN_PAGE_ERROR;
}
inline bool Read(uintptr_t address,void* out,size_t count) {
    if(!address)return false;
    __try {memcpy(out,reinterpret_cast<const void*>(address),count);return true;}
    __except(ReadFault(GetExceptionCode())?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH) {return false;}
}
inline bool Word(uintptr_t address,DWORD& value){return Read(address,&value,4);}
inline bool Write(uintptr_t address,float value) {
    SIZE_T done=0;float check=-1;
    return WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,4,&done) && done==4 && Read(address,&check,4) && check==value;
}
inline bool Header(uintptr_t address,const std::array<unsigned char,12>& expected) {
    std::array<unsigned char,12> bytes;return Read(address,bytes.data(),bytes.size()) && bytes==expected;
}
inline std::optional<float> Sample(uintptr_t entity,int variable) {
    float value=0;if(variable<0 || variable>0xff || !Read(entity+4*variable,&value,4))return std::nullopt;return value;
}
// Bit of the entity flag words at +0x2C4 (native operand kind 0x20), for toggle conditions.
inline std::optional<bool> Flag(uintptr_t entity,int bit) {
    DWORD word=0;if(bit<0 || bit>=32*16 || !Word(entity+0x2c4+4*(bit/32),word))return std::nullopt;return ((word>>(bit%32))&1)!=0;
}
inline void SuspendAll(int slot=-1) noexcept {service.Suspend(slot);resources.Suspend(slot);}
inline void Observe(uintptr_t palette,int index,uintptr_t,uintptr_t entity) {
    std::lock_guard lock(mutex);
    try {
        DWORD root=0,mode=0,actor=0,actualPalette=0,actualIndex=0;
        if(!Word(OverlayEditor::base+0x85ea4c,root) || !root || !Word(root+0x168,mode) || mode!=4){SuspendAll();return;}
        if(!entity)return; // Initialization calls have no fighter context.
        if(!Word(entity+0x330,actor) || !actor || !Word(actor+0x328,actualPalette) || !Word(actor+0x330,actualIndex)){SuspendAll();return;}
        if(actualPalette!=palette || actualIndex!=static_cast<DWORD>(index))return;
        int slot=-1,matches=0,entities=0;DWORD candidate=0,owner=0;
        for(int n=0;n<6;++n) {
            if(!Word(root+0x5e8+4*n,candidate)){SuspendAll();return;}
            if(candidate==actor){slot=n;++matches;}
            if(!Word(root+0x1d4+4*n,candidate)){SuspendAll();return;}
            if(candidate) {
                if(!Word(candidate+0x330,owner)){SuspendAll();return;}
                if(owner==actor){++entities;if(candidate!=entity)return;}
            }
        }
        if(matches!=1 || entities!=1){SuspendAll();return;}
        const bool moves=service.HasActor(actor,palette),computed=resources.HasActor(actor,palette);
        if(!moves && !computed)return;
        char name[32]{};float motion[2]{};
        if(!Read(actor+0x310,name,sizeof(name)) || !memchr(name,0,sizeof(name))){SuspendAll(slot);return;}
        const bool motionValid=Read(entity+0x9c,motion,sizeof(motion)) &&
           std::isfinite(motion[0]) && std::isfinite(motion[1]) && motion[0]>=0 && motion[0]<=65534 && motion[1]>=-1 && motion[1]<=65534 &&
           std::floor(motion[0])==motion[0] && std::floor(motion[1])==motion[1];
        if(moves && !motionValid)service.Suspend(slot);
        DWORD verifyRoot=0,verifyActor=0,verifyOwner=0,verifyPalette=0,verifyIndex=0;
        if(!Word(OverlayEditor::base+0x85ea4c,verifyRoot) || verifyRoot!=root || !Word(root+0x168,mode) || mode!=4 ||
           !Word(root+0x5e8+4*slot,verifyActor) || verifyActor!=actor || !Word(entity+0x330,verifyOwner) || verifyOwner!=actor ||
           !Word(actor+0x328,verifyPalette) || verifyPalette!=palette || !Word(actor+0x330,verifyIndex) || verifyIndex!=actualIndex){SuspendAll(slot);return;}
        if(moves && motionValid) {
            PaletteData::MoveContextFrame frame;
            frame.identity={root,actor,entity,palette,OverlayEditor::ruleGeneration,slot};
            frame.character=name;frame.paletteIndex=index;frame.animation=static_cast<int>(motion[0]);frame.previous=static_cast<int>(motion[1]);
            service.Observe(frame,Header,Write);
        }
        if(computed) {
            PaletteData::ResourceFrame frame;
            if(moves && motionValid)frame.activeMove=service.ActiveMove(slot);
            if(motionValid)frame.animation=static_cast<int>(motion[0]);
            frame.actor=actor;frame.palette=palette;frame.entity=entity;frame.slot=slot;frame.character=name;frame.paletteIndex=index;
            // Helper counts and held charges: a bounded walk of the shared entity pool, only for this fighter's kinds.
            std::array<uintptr_t,6> fighters{};bool tableRead=true;
            for(int n=0;n<6 && tableRead;++n){DWORD value=0;tableRead=Word(root+0x1d4+4*n,value);fighters[n]=value;}
            for(size_t kind=0;tableRead && kind<PaletteData::HelperKinds.size() && kind<frame.helperCounts.size();++kind)
                if(!strcmp(name,PaletteData::HelperKinds[kind].character))
                    frame.helperCounts[kind]=PaletteData::ReadHelperValue(fighters,entity,PaletteData::HelperKinds[kind],
                        [](uintptr_t address,uint32_t& value){DWORD word=0;if(!Word(address,word))return false;value=word;return true;},
                        [](uintptr_t address,float& value){return Read(address,&value,4);});
            // Battle stats: a few direct reads of the match root and fighter actors, no allocation.
            auto statSample=[root](const PaletteData::ResourceFrame& stat,const PaletteData::StatCondition& condition)->std::optional<double> {
                return PaletteData::ReadBattleStat(root,stat.slot,condition,
                    [](uintptr_t address,uint32_t& out){DWORD value=0;if(!Word(address,value))return false;out=value;return true;},
                    [](uintptr_t address,float& out){return Read(address,&out,4);});
            };
            resources.Observe(frame,Sample,Flag,statSample,Header,Write);
        }
    } catch(...) {SuspendAll();}
}
inline void Register() {
    OverlayEditor::moveContextHooks={
        [](){return NativePaletteObserver::Supported(OverlayEditor::base);},
        [](){return NativePaletteObserver::Installed();},
        [](){NativePaletteObserver::Install(OverlayEditor::base,Observe);},
        [](){NativePaletteObserver::Remove();},
        [](){std::lock_guard lock(mutex);service.Replace(OverlayEditor::ContextBindings());},
        [](){std::lock_guard lock(mutex);service.Abandon();resources.Abandon();},
        [](const std::string& character)->const PaletteData::MoveRouteTable* {
            std::lock_guard lock(mutex);auto& table=tables[character];
            if(!table)table=std::make_unique<PaletteData::MoveRouteTable>(PaletteData::BuildCharacterMoveRoutes(character));return table.get();
        },
        [](int slot)->const char* {std::lock_guard lock(mutex);switch(service.Status(slot).status){
            case PaletteData::MoveRouteStatus::Active:return "Tracking move";
            case PaletteData::MoveRouteStatus::Inactive:return "Idle";
            default:return "Move origin unavailable";
        }},
        [](){std::lock_guard lock(mutex);resources.Replace(OverlayEditor::ResourceBindings());}
    };
}
}
