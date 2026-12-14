#include "Data/MoveContextService.h"
#include "Data/CharacterMoveRoutes.h"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace PaletteData;
static size_t allocations=0;
void* operator new(size_t size){++allocations;if(void* value=std::malloc(size?size:1))return value;throw std::bad_alloc();}
void operator delete(void* value) noexcept{std::free(value);}
void operator delete(void* value,size_t) noexcept{std::free(value);}
void Check(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int main(){try {
    auto table=BuildCharacterMoveRoutes("Filia");MoveContextService service;
    MoveContextBinding a;a.actor=2;a.palette=4;a.headerAddress=10;a.slot=0;a.paletteIndex=4;a.character="Filia";a.table=&table;
    a.gates={{100,table.Find("filia/trap-jaw")},{101,table.Find("filia/fenrir")}};
    auto b=a;b.actor=5;b.palette=7;b.slot=3;b.paletteIndex=2;b.headerAddress=11;b.gates={{102,table.Find("filia/trap-jaw")},{103,table.Find("filia/fenrir")}};
    auto alternate=a;alternate.paletteIndex=5;alternate.headerAddress=12;alternate.gates={{104,table.Find("filia/fenrir")}};
    std::array<float,5> values={1,1,1,1,1};std::array<bool,3> headers={true,true,true};int writes=0;bool fail=false;
    auto live=[&](uintptr_t address,const auto&){return headers.at(address-10);};
    auto write=[&](uintptr_t address,float value){++writes;if(fail){fail=false;return false;}values.at(address-100)=value;return true;};
    MoveContextFrame p1{{1,2,3,4,1,0},"Filia",4,20,20},p2{{1,5,6,7,1,3},"Filia",2,20,20};
    service.Replace({a,b,alternate});service.Observe(p1,live,write);
    Check(service.ActiveMove(0)==std::string_view{} && !service.ActiveMove(2),"Idle and unreadable routes were conflated");
    Check(values[0]==0 && values[1]==0 && values[4]==0,"First idle snapshot failed to clear unknown gate contents");
    p1.animation=185;p1.previous=184;service.Observe(p1,live,write);p1.animation=167;p1.previous=185;service.Observe(p1,live,write);p1.previous=167;service.Observe(p1,live,write);
    Check(values[0]==0 && values[1]==1 && values[4]==1,"Fenrir gate did not persist through repeated shared loops or inactive palette");
    p2.animation=166;p2.previous=165;service.Observe(p2,live,write);p2.animation=167;p2.previous=166;service.Observe(p2,live,write);
    Check(service.ActiveMove(0)=="filia/fenrir" && service.ActiveMove(3)=="filia/trap-jaw","Shared-phase toggle identity mismatch");
    {
        MoveContextService toggleOnly;
        auto tracker=a;tracker.gates.clear();
        toggleOnly.Replace({tracker});
        auto sample=p1;sample.animation=185;sample.previous=184;
        toggleOnly.Observe(sample,live,write);
        sample.animation=167;sample.previous=185;
        toggleOnly.Observe(sample,live,write);
        Check(toggleOnly.ActiveMove(0)=="filia/fenrir","No route without a standalone move gate");
        toggleOnly.Suspend(0);
        Check(!toggleOnly.ActiveMove(0),"Suspended route still active");
    }
    Check(values[2]==1 && values[3]==0 && values[1]==1,"Opposing fighters shared route gates");
    const auto stable=writes;const auto allocated=allocations;
    for(int repeat=0;repeat<10000;++repeat){service.Observe(p1,live,write);service.Observe(p2,live,write);}
    Check(writes==stable && allocations==allocated,"Stable observations wrote gates or allocated memory");
    p1.paletteIndex=5;service.Observe(p1,live,write);Check(values[4]==1,"Palette selection lost logical move context");
    // Rebinding existing native gate nodes must force their first value, even if
    // the new CPU registration would otherwise assume they already contained zero.
    service.Replace({a,b,alternate});p1.animation=203;p1.previous=167;service.Observe(p1,live,write);
    Check(service.ActiveMove(0)==std::string_view{} && !service.ActiveMove(2),"Idle and unreadable routes were conflated");
    Check(values[0]==0 && values[1]==0 && values[4]==0,"Configuration resync left an old active native gate");
    p1.animation=167;p1.previous=167;service.Observe(p1,live,write);Check(service.Status(0).status==MoveRouteStatus::Unavailable && values[1]==0,"Unknown shared origin did not fail closed");
    p1.animation=185;p1.previous=184;service.Observe(p1,live,write);headers[0]=headers[2]=false;const auto beforeStale=writes;service.Observe(p1,live,write);
    Check(service.Status(0).status==MoveRouteStatus::Unavailable && writes==beforeStale && values[2]==1,"Stale header wrote retired gates or affected another fighter");
    headers[0]=headers[2]=true;p1.animation=167;p1.previous=167;service.Observe(p1,live,write);Check(values[1]==0,"Restored header inherited stale route context");
    p1.animation=185;p1.previous=184;service.Observe(p1,live,write);p1.animation=203;p1.previous=185;fail=true;service.Observe(p1,live,write);
    Check(service.Status(0).status==MoveRouteStatus::Unavailable && values[1]==0 && values[4]==0,"Failed gate update was reported active or not retried closed");
    p1.animation=185;p1.previous=184;service.Observe(p1,live,write);++p1.identity.generation;p1.animation=167;p1.previous=167;service.Observe(p1,live,write);Check(values[1]==0,"New match inherited old route");
    service.Invalidate(-1,write);Check(values==std::array<float,5>{0,0,0,0,0},"Global cleanup left native gates active");
    p1.animation=185;p1.previous=184;service.Observe(p1,live,write);const auto beforeSuspend=writes;service.Suspend();
    Check(writes==beforeSuspend && service.Status(0).status==MoveRouteStatus::Unavailable,"Suspension wrote potentially retired native gates");
    p1.animation=20;p1.previous=185;service.Observe(p1,live,write);Check(values[1]==0 && values[4]==0,"Live owner failed to resume and force fresh gate values");
    const auto beforeAbandon=writes;service.Abandon();headers={false,false,false};service.Observe(p1,live,write);
    Check(writes==beforeAbandon && !service.HasActor(2,4),"Teardown retained bindings or wrote already freed gates");
    // A manual load enrolls its actor only, even when another fighter uses the
    // same physical palette and palette number.
    headers={true,true,true};service.Replace({a});
    auto unregistered=p2;unregistered.identity.palette=a.palette;
    unregistered.paletteIndex=a.paletteIndex;unregistered.animation=185;unregistered.previous=184;
    const auto beforeUnregistered=writes;service.Observe(unregistered,live,write);
    Check(!service.HasActor(b.actor,a.palette) && writes==beforeUnregistered &&
        service.Status(b.slot).status==MoveRouteStatus::Unavailable,
        "Matching palette implicitly enrolled a fighter without a manual load");
    auto explicitMirror=b;explicitMirror.palette=a.palette;explicitMirror.paletteIndex=a.paletteIndex;
    service.Replace({a,explicitMirror});service.Observe(unregistered,live,write);
    Check(service.HasActor(b.actor,a.palette) && values[2]==0 && values[3]==1,
        "Explicit mirror load failed to enroll its independent move context");
    service.Abandon();
    std::cout<<"Move context service tests passed: explicit per-player loading, mirrors, shared loops, palette changes, resync, stale headers, failure closure and allocation/write-free stable updates.\n";
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<"\n";return 1;}}
