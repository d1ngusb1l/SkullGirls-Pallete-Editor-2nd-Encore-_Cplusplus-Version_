#include "pch.h"
#include "AdvancedPalette.h"
#include "PaletteMode.h"
#include "PlayableCharactersManager.h"
#include "ProcessManager.h"
#include "AutoLoadPalette.h"
#include "Files/Config.h"
#include "UI/SpriteViewer.h"
#include <set>
#include <map>
#include <array>
#include <optional>
#include <functional>
#include <future>
#include <memory>
#include "LocalTextures/TextureCompanion.h"
#include <algorithm>

// Adapt the DLL's palette model to the shared native backend. The render
// callback owns all backend calls, including auto-load and palette switching.
struct Character {
    std::string Char_Name;
    int ID=0,Current_Pallete_Num=0,Num_Of_Color=0;
    std::vector<__int32> Character_Colors;
    __int32 LineColor=0,SuperShadowColor1=0,SuperShadowColor2=0;
};
struct GroupColorGroup {
    inline static const auto& characterGroups=GroupColorManager::GetInstance().GetAllGroups();
};
#include "PaletteJobs.h"
#define SGPE_DLL_HOST
#include "../../PalleteEditor/OverlayEditor.h"
#include "../../PalleteEditor/Data/AtomicFile.h"
#include "../../PalleteEditor/OverlayControls.h"
#include "MainThread.h"
#include "MoveContextHost.inl"

#include "DirectXWrapper/LiveOverlays.h"
#include "DirectXWrapper/TrailShadowEffects.h"
#include "DirectXWrapper/LineEffects.h"
#include "DirectXWrapper/ColorFills.h"
#include "DirectXWrapper/StarOutline.h"
#include "LocalTextures/LocalTextures.h"
#ifdef SGPE_DLL_VALIDATION
void CancelOverlayDrawPreview();
#endif

namespace AdvancedPalette {
std::string Status;
bool LegacyOnly() {
    // First read occurs after config initialization. Live assignments outlast
    // individual matches, so changing this option takes effect on restart.
    static const bool active=config::get_bool("legacyOnly",false);
    return active;
}
namespace {
using MatchIdentity=std::array<DWORD,13>; // root plus actor and palette for each slot
MatchIdentity identity{};
std::map<std::string,std::string> attempted;
std::map<std::string,std::string> attemptResults;
std::map<std::string,std::string> preparedColors;
std::map<std::string,ULONGLONG> retryAfter;
ULONGLONG nextCheck=0;
// A packaged task avoids std::async's blocking future destructor when a match ends.
// Only render-thread continuations touch actors, UI, or live bindings.
namespace Companion=TextureCompanion;
using PaletteJobs::FileWork;
template<class T> bool Ready(std::future<T>& job) {
    return job.valid() && job.wait_for(std::chrono::seconds(0))==std::future_status::ready;
}
struct AutoResult {
    std::string fingerprint,error;
    std::shared_ptr<const Companion::Loaded> loaded;
};
struct AutoFile {
    std::future<AutoResult> pending;
    AutoResult current;
    ULONGLONG next=0;
};
std::map<std::string,AutoFile> parsedFiles;
Companion::Loaded LoadForMode(const std::filesystem::path& path,bool enabled) {
    auto loaded=Companion::Load(path,enabled);
    if(LegacyOnly())loaded.document=PaletteMode::ColorsOnly(std::move(loaded.document));
    return loaded;
}
const AutoResult* PollFile(const std::string& path) {
    if(parsedFiles.size()>=64 && !parsedFiles.count(path))parsedFiles.clear();
    auto& file=parsedFiles[path];
    if(Ready(file.pending))file.current=file.pending.get();
    if(!file.pending.valid() && GetTickCount64()>=file.next) {
        file.next=GetTickCount64()+500;
        file.pending=FileWork([path,enabled=!LegacyOnly() && LocalTextures::Enabled(),previous=file.current] {
            AutoResult result;
            try {
                auto p=std::filesystem::absolute(PaletteData::PathFromText(path));
                auto stamp=[](const auto& file) {
                    WIN32_FILE_ATTRIBUTE_DATA a{};
                    if(!GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&a))return std::string(":missing");
                    return ":"+std::to_string(a.ftLastWriteTime.dwHighDateTime)+":"+
                        std::to_string(a.ftLastWriteTime.dwLowDateTime)+":"+std::to_string(a.nFileSizeLow);
                };
                result.fingerprint=path+stamp(p);
                if(enabled)result.fingerprint+=stamp(Companion::Beside(p));
                if(previous.loaded && previous.fingerprint==result.fingerprint)return previous;
                result.loaded=std::make_shared<Companion::Loaded>(LoadForMode(p,enabled));
            }catch(const std::exception& e){result.error=e.what();}
            return result;
        });
    }
    if(!file.current.error.empty())throw std::runtime_error(file.current.error);
    return file.current.loaded?&file.current:nullptr;
}
std::future<Companion::Loaded> reading;
std::future<void> writing;
struct FileRequest {
    std::string path,character;
    int slot,number;
    unsigned generation;
    unsigned long long match;
    bool assign=false,legacy=false;
};
FileRequest request;
bool Filing(){return reading.valid() || writing.valid();}
Character Model(int slot) {
    DWORD root=OverlayEditor::Word(OverlayEditor::base+0x85ea4c);
    DWORD actor=OverlayEditor::Word(root+0x5e8+4*slot);
    if(!actor) throw std::runtime_error("Character is no longer loaded.");
    auto name=OverlayEditor::Read(actor+0x310,16);
    auto end=std::find(name.begin(),name.end(),0);
    if(end==name.end()) throw std::runtime_error("Invalid character identifier.");
    Character c; c.ID=slot;c.Char_Name=std::string(name.begin(),end);
    c.Current_Pallete_Num=OverlayEditor::Read(actor+0x330,1)[0];
    return c;
}
Character Current() {
    int slot=PlayableCharactersManager::GetCurrentCharacterIndex();
    if(slot<0 || slot>=6) throw std::runtime_error("Select a character first.");
    return Model(slot);
}
void Sync() {
    int slot=PlayableCharactersManager::GetCurrentCharacterIndex();
    if(slot>=0) PlayableCharactersManager::LoadCharacter(slot);
}
// Live fighters, read once per frame by Tick: actor, palette object and palette number per slot.
struct SlotActor {DWORD actor=0,palette=0;int number=0;bool valid=false;};
using SlotActors=std::array<SlotActor,6>;
SlotActors ReadSlotActors(const MatchIdentity& current) {
    SlotActors actors{};
    for(int slot=0;slot<6;slot++) {
        auto& value=actors[slot];
        value.actor=current[1+2*slot];value.palette=current[2+2*slot];
        if(!value.actor || !value.palette)continue;
        try {value.number=OverlayEditor::SampleValue<BYTE>(value.actor+0x330);value.valid=true;}catch(...) {}
    }
    return actors;
}
// Character identifiers per slot, read only while local custom textures have choices.
using SlotNames=std::array<std::string,6>;
SlotNames ReadSlotNames(const SlotActors& actors) {
    SlotNames names{};
    if(!LocalTextures::HasBindings())return names;
    for(int slot=0;slot<6;slot++) {
        if(!actors[slot].valid)continue;
        try {
            const auto name=OverlayEditor::SampleValue<std::array<char,16>>(actors[slot].actor+0x310);
            const auto end=std::find(name.begin(),name.end(),0);
            if(end!=name.end())names[slot].assign(name.begin(),end);
        }catch(...) {}
    }
    return names;
}
// Local custom texture for a slot's live palette, lower case (the draw path's lookup key), or empty.
std::string LocalTexture(const SlotNames& names,const SlotActors& actors,int slot,LocalTextures::Target target) {
    if(names[slot].empty())return {};
    return LocalTextureFiles::Lower(LocalTextures::Binding(names[slot],actors[slot].number,target));
}
// Per slot: an outline rule is active (read with the trail triggers, drawn by StarOutline).
std::array<StarOutline::Activity,6> outlineActive{};
bool HeaderMatches(DWORD address,const OverlayEditor::Bytes& expected) {
    auto header=OverlayEditor::SampleValue<std::array<BYTE,12>>(address);
    return expected.size()==header.size() && std::equal(header.begin(),header.end(),expected.begin());
}
// Trail emission follows the fighter entity, independent of shadow color matching.
void PushTrailTriggers(DWORD root,const SlotActors& actors) {
    using namespace OverlayEditor;
    std::array<uintptr_t,6> active{};
    outlineActive={};
    for(int slot=0;slot<6;++slot) {
        const auto& fighter=actors[slot];
        if(!fighter.valid || colorAssignments.empty())continue;
        const DWORD header=Word(fighter.palette+0x20)+12*fighter.number;
        const auto found=colorAssignments.find(header);
        if(found==colorAssignments.end())continue;
        const auto& binding=found->second;
        if((binding.trailOffsets.empty() && binding.outlineOffsets.empty()) || binding.original.actor!=fighter.actor ||
           binding.original.slot!=slot || binding.original.palette!=fighter.palette ||
           binding.paletteIndex!=fighter.number || !HeaderMatches(header,binding.installedHeader))continue;
        DWORD entity=0;
        for(int n=0;n<6;++n) {
            const DWORD candidate=Word(root+0x1d4+4*n);
            if(!candidate || Word(candidate+0x330)!=fighter.actor)continue;
            if(entity){entity=0;break;}
            entity=candidate;
        }
        if(!entity)continue;
        // 0x87ae5 selects cache byte 9 for variable 0x19 == 1, else 10.
        const auto side=MoveContextHost::Sample(entity,0x19);
        if(!side || !std::isfinite(*side))continue;
        const DWORD begin=Word(header),end=Word(header+4);
        auto on=[&](size_t offset){return begin && end>begin && offset+1<end-begin && SampleValue<BYTE>(begin+offset+(*side!=1.f))==1;};
        for(auto offset:binding.trailOffsets)if(on(offset)){active[slot]=entity;break;}
        auto& outline=outlineActive[slot];
        for(const auto& [offset,still]:binding.outlineOffsets)
            if(on(offset)){outline.active=true;outline.still=still;break;}
        // Annie's own Star Power timer (var 0x63, 100 down to 0) drives the native-style motion
        // while her install is on (0x8F bit 64; Star Cancel clears flag 25 mid-install), so a
        // rule on Star Power stays in step with the game's outline.
        const auto install=outline.active?MoveContextHost::Sample(entity,0x8F):std::nullopt;
        if(install && std::isfinite(*install) && (static_cast<int>(*install)&64)) {
            const auto name=SampleValue<std::array<char,6>>(fighter.actor+0x310);
            if(!memcmp(name.data(),"Annie",6))
                if(const auto timer=MoveContextHost::Sample(entity,0x63);timer && std::isfinite(*timer))outline.timer=*timer;
        }
    }
    NativePaletteObserver::SetTrails(base,MainThread::b_DisplaySuperShadows.load(),active);
}
// Styling uses the two shadow colors, keyed like OverlayEditor::SuperShadowKey.
void PushTrailEffects(const SlotActors& actors,const SlotNames& names) {
    using namespace OverlayEditor;
    std::array<TrailShadowEffects::SlotInput,6> input{};
    for(int slot=0;slot<6;slot++) {
        try {
            if(!actors[slot].valid)continue;
            const DWORD palette=actors[slot].palette;
            const int number=actors[slot].number;
            const DWORD entry=Word(palette+0xc)+4*number;
            const DWORD shadow=Word(entry);
            if(!shadow)continue;
            auto& value=input[slot];
            value.shadow1=Word(shadow);value.shadow2=Word(shadow+4);value.present=true;
            const auto found=superShadowAssignments.find(entry);
            if(found!=superShadowAssignments.end())value.effect=found->second;
            value.localTexture=LocalTexture(names,actors,slot,LocalTextures::Target::Trail);
        }catch(...) {input[slot]=TrailShadowEffects::SlotInput{};}
    }
    TrailShadowEffects::Update(input);
}
// Every frame: each slot's palette colors (line-effect ownership) and applied line effect, keyed
// like OverlayEditor::LineEffectsKey. The color set is rebuilt only when the colors change.
void PushLineEffects(const SlotActors& actors,const SlotNames& names) {
    using namespace OverlayEditor;
    struct Cache {std::vector<unsigned char> raw;std::shared_ptr<const ::LineEffects::ColorSet> colors;};
    static std::array<Cache,6> cache;
    static std::array<::LineEffects::SlotInput,6> input{};
    static std::array<unsigned char,4096*4> scratch{};
    struct Rules {
        DWORD key=0,actor=0,palette=0;
        unsigned long long revision=0;
        std::shared_ptr<const ::LineEffects::RuleList> rows;
    };
    static std::array<Rules,6> ruleCache{};
    for(int slot=0;slot<6;slot++) {
        auto& value=input[slot];
        value.present=false;value.colors.reset();value.effect.reset();value.rules.reset();
        value.primary.clear();value.secondary.clear();value.localTexture.clear();
        try {
            if(!actors[slot].valid)continue;
            const DWORD palette=actors[slot].palette;
            const int number=actors[slot].number;
            const DWORD count=Word(palette+0x4);
            const DWORD colors=Word(Word(palette+0x8)+4*number);
            if(!colors || count<2 || count>4096)continue;
            const size_t length=4*count;
            SIZE_T bytes=0;
            if(!ReadProcessMemory(process,reinterpret_cast<void*>(colors),scratch.data(),length,&bytes) || bytes!=length)continue;
            auto& entry=cache[slot];
            if(!entry.colors || entry.raw.size()!=length || memcmp(scratch.data(),entry.raw.data(),length)) {
                auto set=std::make_shared<::LineEffects::ColorSet>();
                for(size_t i=1;i<count;i++) {
                    uint32_t c;memcpy(&c,scratch.data()+4*i,4);
                    set->insert(c&0xffffff);
                    set->insert((c&0x00ff00)|((c&0xff)<<16)|((c>>16)&0xff));
                }
                entry.raw.assign(scratch.begin(),scratch.begin()+length);entry.colors=std::move(set);
            }
            value.present=true;value.colors=entry.colors;
            const DWORD key=Word(palette+0x38)+4*number;
            const auto found=lineEffectAssignments.find(key);
            if(found!=lineEffectAssignments.end())value.effect=found->second;
            value.localTexture=LocalTexture(names,actors,slot,LocalTextures::Target::Lines);
            if(!names[slot].empty()) {
                const DWORD table=Word(palette+0x14);
                const DWORD header=table+12*number;
                if(table && Word(header) && Word(header+4)>Word(header)) {
                    value.primary=LocalTexture(names,actors,slot,LocalTextures::Target::Primary);
                    value.secondary=LocalTexture(names,actors,slot,LocalTextures::Target::Secondary);
                }
            }
            const auto ruleLines=ruleLineAssignments.find(key);
            auto& cached=ruleCache[slot];
            if(ruleLines==ruleLineAssignments.end())cached.key=0;
            else {
                if(cached.key!=key || cached.actor!=actors[slot].actor || cached.palette!=palette ||
                   cached.revision!=colorAssignmentRevision) {
                    auto rows=std::make_shared<::LineEffects::RuleList>();
                    const auto document=CapturePalette(Model(slot));
                    const auto fillRows=PaletteData::AssignFillRows(document.transformations,(int)document.groupSizes.size());
                    for(int index=0;index<(int)document.transformations.size();++index) {
                        const auto& rule=document.transformations[index];
                        const auto effect=ruleLines->second.find(rule.id);
                        if(effect==ruleLines->second.end() || !rule.enabled || rule.previewMode==1)continue;
                        // A rule that only sets colors is detected by its first fill's spare row.
                        if(!rule.links.empty())rows->push_back({rule.links.begin()->first,rule.links.begin()->second,rule.shadeMask,effect->second});
                        else for(const auto& fill:fillRows)if(fill.rule==index){rows->push_back({fill.band,fill.row,rule.shadeMask,effect->second});break;}
                    }
                    if(rows->empty())rows.reset();
                    cached={key,actors[slot].actor,palette,colorAssignmentRevision,std::move(rows)};
                }
                value.rules=cached.rows;
            }
        }catch(...) {input[slot]=::LineEffects::SlotInput{};}
    }
    ::LineEffects::Update(input);
    std::array<StarOutline::SlotInput,6> outlines{};
    for(int slot=0;slot<6;slot++)outlines[slot]={input[slot].present,input[slot].colors,outlineActive[slot]};
    StarOutline::Update(outlines);
}
}
// Stable backing storage for the draw hook. Never copy vectors through Tick.
namespace {
struct FillCache {
    DWORD palette=0,key=0;
    unsigned long long revision=0;
    std::array<uint32_t,4096> colors{};
    std::array<std::array<uint32_t,16>,256> expected{};
    std::array<::ColorFills::Row,255> rows{};
    size_t count=0,bands=0,used=0;
    ULONGLONG nextCheck=0;
};
bool ReadFillData(DWORD address,void* destination,size_t size) {
    SIZE_T bytes=0;
    return ReadProcessMemory(OverlayEditor::process,(void*)address,destination,size,&bytes) && bytes==size;
}
void PushColorFills(const SlotActors& actors) {
    using namespace OverlayEditor;
    static std::array<FillCache,6> cache{};
    static unsigned long long revision=~0ull;
    static bool anyFills=false;
    bool dirty=revision!=colorAssignmentRevision;
    if(dirty) {
        revision=colorAssignmentRevision;
        anyFills=std::any_of(colorAssignments.begin(),colorAssignments.end(),[](const auto& item){
            return std::any_of(item.second.transformations.begin(),item.second.transformations.end(),[](const auto& rule){return !rule.fills.empty();});});
        if(!anyFills)::ColorFills::Update({});
    }
    if(!anyFills)return;
    const auto now=GetTickCount64();
    for(int slot=0;slot<6;++slot) {
        auto& c=cache[slot];
        const auto& actor=actors[slot];
        auto invalidate=[&](){if(c.palette){dirty=true;c.palette=0;c.used=0;}};
        if(!actor.valid){invalidate();continue;}
        const DWORD palette=actor.palette;
        DWORD table=0;
        if(!ReadFillData(palette+0x20,&table,4)){invalidate();continue;}
        const DWORD key=table+12*actor.number;
        const bool same=c.palette==palette && c.key==key && c.revision==revision;
        if(same && now<c.nextCheck)continue;
        const auto found=colorAssignments.find(key);
        if(found==colorAssignments.end()){invalidate();continue;}
        const auto& rules=found->second.transformations;
        if(std::none_of(rules.begin(),rules.end(),[](const auto& rule){return !rule.fills.empty();})){invalidate();continue;}
        DWORD header[2],colors=0;
        static std::array<uint32_t,4096> scratch{};
        if(!ReadFillData(palette+4,header,8) || header[0]<2 || header[0]>scratch.size() ||
           !ReadFillData(header[1]+4*actor.number,&colors,4) || !ReadFillData(colors,scratch.data(),4*header[0])) {
            invalidate();continue;
        }
        c.nextCheck=now+100;
        if(same && c.count==header[0] && !memcmp(scratch.data(),c.colors.data(),4*c.count))continue;
        invalidate();
        DWORD range[2];std::array<unsigned char,1024> sizes;
        if(!ReadFillData(palette+0x5c,range,8) || range[1]<=range[0])continue;
        const DWORD length=range[1]-range[0];
        if(length%4 || length>sizes.size() || !ReadFillData(range[0],sizes.data(),length))continue;
        c.bands=length/4;c.count=header[0];
        size_t offset=0;
        for(size_t i=0;i<c.bands;++i) {
            const int size=sizes[4*i];
            if(offset+size>c.count){offset=c.count+1;break;}
            c.expected[i]=PaletteTextureMatch::Gradient(scratch.data()+offset,size);
            offset+=size;
        }
        if(offset!=c.count)continue;
        c.used=0;
        try {
            PaletteData::VisitFillRows(rules,(int)c.bands,[&](PaletteData::FillRow fill){
                const auto& rule=rules[fill.rule];
                if(!rule.enabled || rule.mode==TransformMode::NormalPreview)return;
                const auto& values=rule.fills.at(fill.band);
                c.rows[c.used++]={fill.band,fill.row,PaletteTextureMatch::Gradient(values.data(),(int)values.size())};
            });
        }catch(...){c.used=0;continue;}
        memcpy(c.colors.data(),scratch.data(),4*c.count);
        c.palette=palette;c.key=key;c.revision=revision;dirty=true;
    }
    if(!dirty)return;
    std::array<::ColorFills::SlotInput,6> input{};
    for(size_t i=0;i<cache.size();++i) {
        const auto& c=cache[i];
        if(c.palette)input[i]={{c.expected.data(),c.bands},{c.rows.data(),c.used}};
    }
    ::ColorFills::Update(input);
}
}
#ifdef SGPE_DLL_VALIDATION
#include "../../tests/DllPaletteSmoke.inl"
#include "../../tests/DllOverlayProbe.inl"
#endif
namespace {
using OverlayCompletion=std::function<void(const std::string&)>;
struct NativeOverlayOverride {
    DWORD palette;
    int paletteNumber;
    OverlayEditor::Bytes original;
    std::shared_ptr<OverlayEditor::Bytes> written;
};
std::map<DWORD,NativeOverlayOverride> nativeDualOverlays;
std::map<DWORD,NativeOverlayOverride> retiredDualOverlays;

void RestoreRetiredOverlays(const MatchIdentity& match) {
    using namespace OverlayEditor;
    bool restored=false;
    for(const auto& [address,entry]:retiredDualOverlays) {
        for(int slot=0;slot<6;slot++) {
            if(match[2+2*slot]!=entry.palette)continue;
            if(entry.paletteNumber<static_cast<int>(Word(entry.palette)) &&
                Word(entry.palette+0x14)+12*entry.paletteNumber==address &&
                Read(address,12)==*entry.written) {
                PausedWrite(address,entry.original);
                restored=true;
            }
            break;
        }
    }
    retiredDualOverlays.clear();
    if(restored)Refresh();
}

void ApplyDualOverlay(Character c,PaletteData::Document document,OverlayCompletion report) {
    using namespace OverlayEditor;
    if(LiveOverlays::Busy())throw std::runtime_error("Wait for the current overlay operation.");
    ValidatePalette(c,document,true);
    const auto primary=PaletteData::RenderOverlay(document,1);
    const auto secondary=PaletteData::RenderOverlay(document,2);
    auto data=AppearanceData(c);
    const DWORD address=Word(data.palette+0x14)+12*c.Current_Pallete_Num;
    Original owner{data.actor,data.palette,address,c.ID,Read(address,12)};
    auto marker=primary;
    marker.texture=primary.texture=="Fire"?"Water":"Fire";
    const auto markerHeader=OverlayHeader(marker);
    const auto targetHeader=OverlayHeader(primary,&secondary);
    auto installed=std::make_shared<Bytes>(markerHeader);
    auto applied=std::make_shared<Bytes>();
    const auto previousEntry=nativeDualOverlays.find(address);
    const auto previous=previousEntry==nativeDualOverlays.end()?std::optional<NativeOverlayOverride>{}:previousEntry->second;
    auto current=[owner,c]() {
        try {return Valid(owner) && SampleValue<BYTE>(owner.actor+0x330)==c.Current_Pallete_Num;}
        catch(...) {return false;}
    };
    auto replace=[owner](const Bytes& header) {PausedWrite(owner.address,header);Refresh();};
    const auto baseline=OverlayEditor::CapturePalette(c);
    const auto baselineRows=PaletteTextureMatch::Build(baseline.colors,baseline.groupSizes);
    bool uniqueColors=true;
    for(int slot=0;slot<6;++slot)if(slot!=c.ID) {
        try {
            const auto other=OverlayEditor::CapturePalette(Model(slot));
            if(PaletteTextureMatch::Build(other.colors,other.groupSizes)==baselineRows)uniqueColors=false;
        }catch(...) {}
    }
    LiveOverlays::Request request{c.ID,c.Current_Pallete_Num,primary,secondary,
        baselineRows,PaletteTextureMatch::Build(document.colors,document.groupSizes),uniqueColors,
        [current,owner,installed]() {return current() && Read(owner.address,12)==*installed;},
        [replace,targetHeader,installed]() {
            *installed=targetHeader;
            replace(targetHeader);
        },
        [replace,markerHeader,installed]() {
            *installed=markerHeader;
            replace(markerHeader);
        },
        [owner,c,document=std::move(document),replace,installed,applied,report,previous](const std::string& error) mutable {
            auto restoreTracking=[&]() {
                if(!Valid(owner) || Read(owner.address,12)!=owner.header)return;
                if(previous)nativeDualOverlays.insert_or_assign(owner.address,*previous);
                else nativeDualOverlays.erase(owner.address);
            };
            try {
                if(Valid(owner) && Read(owner.address,12)==*installed)replace(owner.header);
                if(!error.empty()) {restoreTracking();report(error);return;}
                OverlayEditor::ApplyPalette(c,document,true);
                *applied=Read(owner.address,12);
                nativeDualOverlays.insert_or_assign(owner.address,NativeOverlayOverride{
                    owner.palette,c.Current_Pallete_Num,originals.at(owner.address).header,applied});
                if(c.ID==PlayableCharactersManager::GetCurrentCharacterIndex())Sync();
                report("");
            }catch(const std::exception& e) {
                try {restoreTracking();}catch(...) {}
                report(e.what());
                if(error.empty())throw;
            }
        },
        [current,owner,applied]() {
            try {return current() && !applied->empty() && HeaderMatches(owner.address,*applied);}
            catch(...) {return false;}
        },
        [palette=data.palette,number=c.Current_Pallete_Num,layout=baseline.groupSizes,
         previous=std::vector<uint32_t>{},scratch=std::vector<uint32_t>(baseline.colors.size())]
        (PaletteTextureMatch::Rows& rows) mutable {
            // active() already checked the actor, palette object and installed header.
            // Re-read the table pointer since the engine may replace color storage.
            const DWORD address=Word(Word(palette+8)+4*number);
            if(Word(palette+4)!=scratch.size() || !address ||
               !ReadFillData(address,scratch.data(),scratch.size()*sizeof(uint32_t)))
                throw std::runtime_error("Could not sample overlay colors.");
            if(previous==scratch)return;
            rows=PaletteTextureMatch::Build(scratch,layout);
            previous=scratch;
        }
    };
    LiveOverlays::Start(std::move(request));
    const auto original=originals.find(address);
    nativeDualOverlays.insert_or_assign(address,NativeOverlayOverride{
        owner.palette,c.Current_Pallete_Num,original==originals.end()?owner.header:original->second.header,installed});
    try {replace(markerHeader);}
    catch(...) {LiveOverlays::Cancel();throw;}
}
}
using namespace OverlayControls;
void ForgetMatch() {
    ++MatchGeneration;
    reading={};parsedFiles.clear();
    if(!LegacyOnly())LocalTextures::ClearAll();
    SpriteViewer::ForgetMatch();
#ifdef SGPE_DLL_VALIDATION
    CancelOverlayDrawPreview();
#endif
    LiveOverlays::Clear();
    NativePaletteObserver::ClearTrails();
    TrailShadowEffects::Clear();
    ::LineEffects::Clear();
    StarOutline::Clear();
    ::ColorFills::Clear();
    for(auto& [address,entry]:nativeDualOverlays)
        retiredDualOverlays.insert_or_assign(address,std::move(entry));
    nativeDualOverlays.clear();
    overlayDrafts.clear();
    OverlayEditor::ForgetMatch();identity={};attempted.clear();attemptResults.clear();preparedColors.clear();retryAfter.clear();nextCheck=0;
}
void ResetAutoLoad() {attempted.clear();attemptResults.clear();preparedColors.clear();retryAfter.clear();parsedFiles.clear();nextCheck=0;}
void PaletteChanged() {
#ifdef SGPE_DLL_VALIDATION
    CancelOverlayDrawPreview();
#endif
    try { OverlayEditor::Refresh();OverlayEditor::selectionKey.clear(); }
    catch(const std::exception& e) {Status=e.what();}
}
bool Load(const std::string& path) {
    try {
        if(Filing() || LiveOverlays::Busy())throw std::runtime_error("Wait for the current operation.");
        auto c=Current();
        request={path,c.Char_Name,c.ID,c.Current_Pallete_Num,LocalTextures::Generation(),MatchGeneration};
        reading=FileWork([path,enabled=!LegacyOnly() && LocalTextures::Enabled()] {
            return LoadForMode(PaletteData::PathFromText(path),enabled);
        });
        Status="Reading palette.";
        return true;
    }catch(const std::exception& e){Status=std::string("Load failed: ")+e.what();return false;}
}
bool Save(const std::string& path,bool legacy,bool assign) {
    try {
        if(LegacyOnly())legacy=true;
        if(Filing() || LiveOverlays::Busy())throw std::runtime_error("Wait for the current operation.");
        auto c=Current();
        request={path,c.Char_Name,c.ID,c.Current_Pallete_Num,LocalTextures::Generation(),MatchGeneration,assign,legacy};
        writing=FileWork([path,legacy,d=OverlayEditor::CapturePalette(c),enabled=!LegacyOnly() && LocalTextures::Enabled(),
                          choices=LegacyOnly()?Companion::Choices{}:LocalTextures::Snapshot(c.Char_Name,c.Current_Pallete_Num)] {
            const auto target=PaletteData::PathFromText(path);
            if(LegacyOnly())Companion::CheckColorsOnlyTarget(target);
            Companion::Save(target,d,legacy,enabled,choices);
        });
        Status="Saving palette.";
        return true;
    }catch(const std::exception& e){Status=std::string("Save failed: ")+e.what();return false;}
}
void FinishFileWork() {
    if(Ready(writing))try {
        writing.get();
        if(request.assign) {
            bool found=false;
            for(auto& entry:AutoPalette::Auto_Pals) {
                if(entry.CharName!=request.character || entry.PalNum!=request.number)continue;
                entry.PalPath=request.path;entry.Enabled=true;found=true;break;
            }
            if(!found)AutoPalette::Auto_Pals.push_back({request.character,request.number,request.path});
            AutoPalette::save();
        }
        Status=request.legacy?"Legacy colors exported.":"Palette saved with applied shader settings.";
    }catch(const std::exception& e){Status=std::string("Save failed: ")+e.what();}
    if(!Ready(reading))return;
    try {
        auto loaded=reading.get();
        auto c=Current();
        if(request.match!=MatchGeneration || request.slot!=c.ID || request.character!=c.Char_Name ||
           request.number!=c.Current_Pallete_Num)throw std::runtime_error("The selected fighter or palette changed.");
        auto& d=loaded.document;
        if(d.secondOverlay) {
            ApplyDualOverlay(c,d,[key=DraftKey(c),c,choices=loaded.choices,generation=request.generation,
                                  warning=loaded.warning](const std::string& error) {
                if(error.empty()){
                    overlayDrafts.erase(key);
                    LocalTextures::Replace(c.Char_Name,c.Current_Pallete_Num,choices,generation);
                }
                Status=error.empty()?"Colors and both overlays applied."+warning:"Load failed: "+error;
            });
            Status="Preparing both overlays.";
            return;
        }
        OverlayEditor::ApplyPalette(c,d);
        if(!LegacyOnly())LocalTextures::Replace(c.Char_Name,c.Current_Pallete_Num,loaded.choices,request.generation);
        Sync();
        overlayDrafts.erase(DraftKey(c));
        Status=LegacyOnly()?"Loaded colors only.":d.legacy?"Legacy colors loaded; existing advanced assignments preserved.":"Colors and applied shader settings loaded."+loaded.warning;
    }catch(const std::exception& e){Status=std::string("Load failed: ")+e.what();}
}
// Keep predicate polling at game speed, but do not scan palette colors or
// shadows unless a consumer exists. Clear previously published state once.
void UpdateEffects(DWORD root,const SlotActors& actors) {
    using namespace OverlayEditor;
    static bool hadTriggers=false,hadTrails=false,hadLines=false;
    static unsigned long long revision=~0ull;
    static bool triggerRules=false;
    if(revision!=colorAssignmentRevision) {
        revision=colorAssignmentRevision;
        triggerRules=std::any_of(colorAssignments.begin(),colorAssignments.end(),[](const auto& item){
            return !item.second.trailOffsets.empty() || !item.second.outlineOffsets.empty();
        });
    }
    const bool triggers=triggerRules || MainThread::b_DisplaySuperShadows.load();
    if(triggers) {
        try {PushTrailTriggers(root,actors);}
        catch(const std::exception& e){NativePaletteObserver::ClearTrails();outlineActive={};Status=e.what();}
    } else if(hadTriggers) {
        NativePaletteObserver::ClearTrails();
        outlineActive={};
    }
    hadTriggers=triggers;
    const bool trails=!superShadowAssignments.empty();
    const bool lines=!lineEffectAssignments.empty() || !ruleLineAssignments.empty() ||
        LocalTextures::HasBindings() || std::any_of(outlineActive.begin(),outlineActive.end(),
            [](const auto& activity){return activity.active;});
    if(trails || lines) {
        const auto names=ReadSlotNames(actors);
        if(trails)PushTrailEffects(actors,names);
        if(lines)PushLineEffects(actors,names);
    }
    if(!trails && hadTrails)TrailShadowEffects::Clear();
    if(!lines && hadLines){::LineEffects::Clear();StarOutline::Clear();}
    hadTrails=trails;hadLines=lines;
    PushColorFills(actors);
}

void Tick() {
    if(writing.valid())FinishFileWork();
    // The hook table never changes, so build it once instead of on every frame.
    static bool hostRegistered=false;
    if(!hostRegistered && !LegacyOnly()){MoveContextHost::Register();hostRegistered=true;}
    try {
        auto& process=ProcessManager::instance();if(!process.s_SG_Process)return;
        OverlayEditor::Bind(process.s_SG_Process,process.s_BaseAddress);OverlayEditor::Tick();
        DWORD root=OverlayEditor::Word(process.s_BaseAddress+0x85ea4c);
        if(!root || OverlayEditor::Word(root+0x168)!=4) {if(identity[0])ForgetMatch();return;}
        MatchIdentity current{root};
        for(int slot=0;slot<6;slot++) {
            const DWORD actor=OverlayEditor::Word(root+0x5e8+4*slot);
            current[1+2*slot]=actor;
            current[2+2*slot]=actor?OverlayEditor::Word(actor+0x328):0;
        }
        if(identity!=current) {
            ForgetMatch();
            RestoreRetiredOverlays(current);
            identity=current;
        }
        const auto actors=ReadSlotActors(current);
        int selected=PlayableCharactersManager::GetCurrentCharacterIndex();
        if(selected>=0 && selected<6 && actors[selected].valid && actors[selected].number!=PlayableCharactersManager::GetCurrentCharacter().Current_Palette_Num) {
            PaletteChanged();
            Sync();
        }
        FinishFileWork();
        static auto cachedGeneration=LocalTextures::Generation();
        if(cachedGeneration!=LocalTextures::Generation()) {
            parsedFiles.clear();cachedGeneration=LocalTextures::Generation();
        }
        if(!LegacyOnly())UpdateEffects(root,actors);
        auto now=GetTickCount64();if(now<nextCheck)return;nextCheck=now+250;
#ifdef SGPE_DLL_VALIDATION
        if(!LiveOverlays::Busy() && TickOverlayProbe())return;
        if(std::filesystem::exists("dll-texture-resources.request")) {
            std::filesystem::remove("dll-texture-resources.request");
            nlohmann::json results=nlohmann::json::object();
            OverlayEditor::Catalog();
            for(auto& entry:OverlayEditor::templates) {
                try {OverlayEditor::ResolveOverlayTexture(entry.first); results[entry.first]="Loaded";}
                catch(const std::exception& e) {results[entry.first]=e.what();}
            }
            try {OverlayEditor::ResolveOverlayTexture("MissingTexture");results["missingResource"]="Unexpected success";}
            catch(const std::exception& e) {results["missingResource"]=e.what();}
            PaletteData::AtomicWriteText("dll-texture-resources-result.json",results.dump(2));
        }
        if(std::filesystem::exists("dll-smoke.request")) {
            std::filesystem::remove("dll-smoke.request");RunDllSmoke();
        }
#endif
        if(Filing())return;
        std::set<std::pair<std::string,int>> entries;
        // Reuse the frame snapshot across assignments, including duplicate characters.
        std::array<Character,6> models{};
        for(int slot=0;slot<6 && !AutoPalette::Auto_Pals.empty();++slot) {
            if(!actors[slot].valid)continue;
            const auto name=OverlayEditor::SampleValue<std::array<char,16>>(actors[slot].actor+0x310);
            const auto end=std::find(name.begin(),name.end(),0);
            if(end==name.end())continue;
            auto& model=models[slot];
            model.ID=slot;model.Current_Pallete_Num=actors[slot].number;
            model.Char_Name.assign(name.begin(),end);
        }
        for(auto& entry:AutoPalette::Auto_Pals) {
            if(!entry.Enabled) {entry.Status="Disabled";continue;}
            if(!entries.insert({entry.CharName,entry.PalNum}).second){entry.Status="Duplicate assignment";continue;}
            bool found=false;
            for(int slot=0;slot<6;slot++) {
                auto& c=models[slot];
                if(c.Char_Name.empty() || c.Char_Name!=entry.CharName || c.Current_Pallete_Num!=entry.PalNum)continue;
                found=true;
                auto key=std::to_string(current[2+2*slot])+":"+std::to_string(entry.PalNum);
                try {
                    if(entry.PalPath.empty())throw std::runtime_error("Choose a .pal file.");
                    auto file=PollFile(entry.PalPath);
                    if(!file){entry.Status="Reading palette.";continue;}
                    const auto& fingerprint=file->fingerprint;
                    if(attempted.count(key) && attempted[key]==fingerprint){if(attemptResults.count(key))entry.Status=attemptResults[key];continue;}
                    if(LiveOverlays::Busy())continue;
                    auto document=file->loaded->document;
                    const auto& choices=file->loaded->choices;
                    const auto& warning=file->loaded->warning;
                    const auto generation=LocalTextures::Generation();
                    if(document.secondOverlay) {
                        if(!preparedColors.count(key) || preparedColors[key]!=fingerprint) {
                            // Validate the complete assignment before any early color write.
                            // A legacy-shaped colors-only import preserves all live effects.
                            OverlayEditor::ValidatePalette(c,document,true);
                            PaletteData::Document colors;
                            colors.character=document.character;colors.colors=document.colors;colors.groupSizes=document.groupSizes;
                            colors.lineColor=document.lineColor;colors.shadow1=document.shadow1;colors.shadow2=document.shadow2;colors.legacy=true;colors.legacyKeepsLineAndShadows=document.legacyKeepsLineAndShadows;
                            OverlayEditor::ApplyPalette(c,colors,false,true);
                            preparedColors[key]=fingerprint;
                            if(slot==selected)Sync();
                        }
                        if(LiveOverlays::Busy()) {entry.Status="Base colors loaded; waiting for overlay preparation.";continue;}
                        if(retryAfter.count(key) && GetTickCount64()<retryAfter[key]) {entry.Status="Base colors loaded; waiting for fighter to be visible (tag in).";continue;}
                        const auto live=OverlayEditor::CapturePalette(c);
                        if(!LiveOverlays::VisiblePalette(PaletteTextureMatch::Build(live.colors,live.groupSizes))) {
                            entry.Status="Base colors loaded; waiting for fighter to be visible (tag in).";continue;
                        }
                        // Do not overwrite manual colors edited while shaders waited.
                        document.colors=live.colors;document.lineColor=live.lineColor;
                        document.shadow1=live.shadow1;document.shadow2=live.shadow2;
                        attempted[key]=fingerprint;
                        const auto character=entry.CharName;
                        const auto palette=entry.PalNum;
                        const auto savedPath=entry.PalPath;
                        ApplyDualOverlay(c,std::move(document),[character,palette,savedPath,key,draftKey=DraftKey(c),choices,generation,warning](const std::string& failure) {
                            if(failure.empty()) {
                                overlayDrafts.erase(draftKey);
                                LocalTextures::Replace(character,palette,choices,generation);
                            }
                            if(failure==LiveOverlays::WaitingForDraw){attempted.erase(key);retryAfter[key]=GetTickCount64()+1000;}
                            attemptResults[key]=failure.empty()?"Loaded colors and both overlays."+warning:
                                failure==LiveOverlays::WaitingForDraw?"Base colors loaded; waiting for fighter to be visible (tag in).":"Auto-load failed: "+failure;
                            for(auto& target:AutoPalette::Auto_Pals)
                                if(target.CharName==character && target.PalNum==palette && target.PalPath==savedPath)
                                    target.Status=attemptResults[key];
                        });
                        entry.Status="Preparing both overlays.";
                        continue;
                    }
                    if(LiveOverlays::Busy())continue;
                    attempted[key]=fingerprint;
                    OverlayEditor::ApplyPalette(c,document);
                    if(!LegacyOnly())LocalTextures::Replace(c.Char_Name,c.Current_Pallete_Num,choices,generation);
                    overlayDrafts.erase(DraftKey(c));
                    if(slot==selected)Sync();
                    entry.Status=LegacyOnly()?"Loaded colors only.":"Loaded colors and shader settings."+warning;attemptResults[key]=entry.Status;
                } catch(const std::exception& e) {entry.Status=std::string("Auto-load failed: ")+e.what();attemptResults[key]=entry.Status;}
            }
            if(!found)entry.Status="Waiting for this character and palette number.";
        }
    } catch(const std::exception& e) {NativePaletteObserver::ClearTrails();Status=e.what();}
}
std::vector<int> PreviewLayout() {
    std::vector<int> layout;
    for(const auto& group:OverlayEditor::AppearanceData(Current()).groups)layout.push_back(group.count);
    return layout;
}
std::set<int> PreviewBands(const ColorGroup& group) { return GroupBands(OverlayEditor::AppearanceData(Current()),group); }
bool Busy() { return Filing() || LiveOverlays::Busy(); }
namespace {
PaletteData::Document PendingDocument() {
    auto c=Current(); auto document=OverlayEditor::CapturePalette(c); auto& draft=Draft(c);
    if(draft.primary.bands.empty())document.overlay.reset(); else document.overlay=draft.primary;
    if(draft.hasSecond && !draft.secondary.bands.empty())document.secondOverlay=draft.secondary; else document.secondOverlay.reset();
    if(!document.overlay && document.secondOverlay){document.overlay=document.secondOverlay;document.secondOverlay.reset();}
    return document;
}
}
bool HasPending() {
    if(LegacyOnly())return false;
    try {
        auto c=Current();if(!overlayDrafts.count(DraftKey(c)))return false;
        auto live=OverlayEditor::CapturePalette(c);auto staged=PendingDocument();
        auto same=[](const auto& a,const auto& b) {
            return bool(a)==bool(b) && (!a || (a->texture==b->texture && a->bands==b->bands && a->lighting==b->lighting && a->tintBand==b->tintBand));
        };
        return !same(live.overlay,staged.overlay) || !same(live.secondOverlay,staged.secondOverlay);
    }catch(...) { return false; }
}
void DiscardPending() { try {overlayDrafts.erase(DraftKey(Current()));Status="Pending assignments discarded.";}catch(const std::exception& e){Status=e.what();} }
void ApplyPending() {
    try {
        auto c=Current();auto document=PendingDocument();
        if(document.secondOverlay) {
            ApplyDualOverlay(c,std::move(document),[key=DraftKey(c)](const std::string& error) {
                if(error.empty())overlayDrafts.erase(key);
                Status=error.empty()?"Applied":"Apply failed: "+error;
            });Status="Pending: preparing both overlays";
        } else {
            if(Busy())throw std::runtime_error("Wait for the overlay operation.");
            OverlayEditor::ApplyPalette(c,document);overlayDrafts.erase(DraftKey(c));Sync();Status="Applied";
        }
    }catch(const std::exception& e){Status=std::string("Apply failed: ")+e.what();}
}
std::vector<PaletteData::Transformation> PreviewRules() {if(LegacyOnly())return {};return OverlayEditor::CapturePalette(Current()).transformations;}
std::string GroupEffects(const ColorGroup& group) {
    try {
        auto c=Current();
        static int frame=-1;static std::pair<int,int> target;
        static OverlayEditor::AppearanceContext data;static PaletteData::Document d;
        if(frame!=ImGui::GetFrameCount() || target!=DraftKey(c)) {
            data=OverlayEditor::AppearanceData(c);d=OverlayEditor::CapturePalette(c);frame=ImGui::GetFrameCount();target=DraftKey(c);
        }
        auto bands=GroupBands(data,group);
        std::string result;
        auto add=[&](const auto& effect,const std::string& name) {if(effect && std::any_of(bands.begin(),bands.end(),[&](int band){return effect->bands.count(band);})) {if(!result.empty())result+=", ";result+=name;}};
        add(d.overlay,d.overlay?d.overlay->texture:"");add(d.secondOverlay,d.secondOverlay?d.secondOverlay->texture:"");add(d.rainbow,"Rainbow");
        if(d.colorLinks)for(int b:bands)if(d.colorLinks->links.count(b)){result+=" Borrow colors";break;}
        int ruleCount=0,enabledCount=0;
        for(const auto& rule:d.transformations)for(int b:bands)if(rule.links.count(b) || rule.fills.count(b)){++ruleCount;if(rule.enabled)++enabledCount;break;}
        if(ruleCount) {
            if(!result.empty())result+=", ";
            result+=std::to_string(ruleCount)+(ruleCount==1?" rule":" rules");
            if(enabledCount!=ruleCount)result+=" ("+std::to_string(enabledCount)+" enabled)";
        }
        return result.empty()?"No applied effects":result;
    }catch(...) {return "Native band controls in Advanced";}
}
namespace {
// Super-shadow trail: an effect on the afterimages only. Edits are staged until Apply.
void DrawSuperShadow(const Character& c) {
    SectionUi::Section section("Super shadow trail");if(!section)return;
    static std::pair<int,int> key{-1,-1};
    static PaletteData::SuperShadow draft{"Space",1,0,0,0};
    static int groupCount=0;
    static std::optional<PaletteData::SuperShadow> seen;
    const auto applied=OverlayEditor::AppliedSuperShadow(c);
    // Reload the draft for a new target, or when Load/Auto-load changed the applied effect.
    if(key!=DraftKey(c) || applied!=seen) {
        key=DraftKey(c);seen=applied;
        draft=applied?*applied:PaletteData::SuperShadow{"Space",1,0,0,0};
        groupCount=static_cast<int>(OverlayEditor::CapturePalette(c).groupSizes.size());
    }
    ImGui::TextWrapped("Draws on the super-shadow afterimages only; the fighter keeps its normal look. "
        "Use a transformation rule to trigger a trail. Display super shadow previews both players.");
    static const char* names[]={"BlueSpace","bunny_fishnet","Fire","Fire_large","krainbow","Space","Space_large",
        "umbrellawater","umbrella_crack","umbrella_veins","Water","Water_large"};
    const char* preview=draft.texture.empty()?"None (hue only)":draft.texture.c_str();
    SectionUi::Title("Texture and tint");
    if(ImGui::BeginCombo("Trail texture",preview)) {
        if(ImGui::Selectable("None (hue only)",draft.texture.empty())){draft.texture.clear();draft.tintBand=0;}
        for(auto* name:names)if(ImGui::Selectable(name,draft.texture==name))draft.texture=name;
        ImGui::EndCombo();
    }
    ImGui::BeginDisabled(draft.texture.empty());
    ImGui::RadioButton("Texture colors",&draft.blend,1);ImGui::SameLine();
    ImGui::RadioButton("Multiply with shadow colors",&draft.blend,0);
    bool tint=draft.tintBand!=0;
    if(ImGui::Checkbox("Recolor texture with shadow colors",&tint))draft.tintBand=tint?std::min(1,groupCount-1):0;
    if(tint && groupCount>1) {
        ImGui::SliderInt("Shadow color row",&draft.tintBand,1,groupCount-1);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Each row spans part of the Shadow 1 to Shadow 2 range. Try rows until the texture covers both colors.");
    }
    ImGui::EndDisabled();
    SectionUi::Title("Trail color");
    ImGui::SliderInt("Hue shift",&draft.hueDegrees,0,359,"%d deg");
    if(ImGui::Button("Rainbow trail preset")) {
        draft=PaletteData::SuperShadow{"",1,0,0,120,true};
    }
    ImGui::Checkbox("Rainbow trail (spread hue across afterimages)",&draft.rainbowTrail);
    if(draft.rainbowTrail)ImGui::TextWrapped("Use saturated shadow colors. Gray shadows have no hue to rotate.");
    ImGui::SliderInt("Hue cycle speed",&draft.hueSpeed,-720,720,"%d deg/s");
    const bool changed=!applied || *applied!=draft;
    ImGui::BeginDisabled(!changed);
    if(ImGui::Button("Apply trail effect")) {
        try {OverlayEditor::SetSuperShadow(c,draft);Status="Super-shadow trail effect applied.";}
        catch(const std::exception& e){Status=std::string("Trail effect not applied: ")+e.what();}
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!applied);
    if(ImGui::Button("Remove trail effect")) {
        try {OverlayEditor::SetSuperShadow(c,std::nullopt);Status="Super-shadow trail effect removed.";}
        catch(const std::exception& e){Status=e.what();}
    }
    ImGui::EndDisabled();
    if(applied) {
        std::string summary="Applied: "+(applied->texture.empty()?std::string("hue only"):applied->texture);
        if(!applied->texture.empty())summary+=applied->blend?", texture colors":", multiplied";
        if(applied->tintBand)summary+=", recolored (row "+std::to_string(applied->tintBand)+")";
        if(applied->rainbowTrail)summary+=", rainbow";
        if(applied->hueDegrees || applied->hueSpeed)summary+=", hue "+std::to_string(applied->hueDegrees)+" deg at "+std::to_string(applied->hueSpeed)+" deg/s";
        ImGui::TextWrapped("%s",summary.c_str());
        const auto error=TrailShadowEffects::TextureError(applied->texture);
        if(!error.empty())ImGui::TextWrapped("Texture could not be loaded: %s",error.c_str());
        if(TrailShadowEffects::SharedShadowConflict())
            ImGui::TextWrapped("Two fighters have the same Shadow 1 and Shadow 2 colors but different trail effects, so neither trail is styled. Change a shadow color on one of them.");
        const auto local=LocalTextures::Binding(c.Char_Name,c.Current_Pallete_Num,LocalTextures::Target::Trail);
        if(!local.empty() && !applied->texture.empty())ImGui::TextDisabled("On this PC: custom texture %s (see Custom textures).",local.c_str());
    } else ImGui::TextDisabled("No trail effect on this palette.");
    if(changed && applied)ImGui::TextDisabled("Unapplied changes.");
}
// Line effects: texture, rainbow, opacity and pulse on the fighter's line art. Staged until Apply.
void DrawLineEffects(const Character& c) {
    SectionUi::Section section("Line effects");if(!section)return;
    static std::pair<int,int> key{-1,-1};
    static std::string target,seenTarget;   // empty: base effect; otherwise a transformation rule ID
    static std::optional<PaletteData::LineEffects> seen;
    static PaletteData::LineEffects draft{"",0,100,90,50,100,0,10};
    const auto rules=OverlayEditor::CapturePalette(c).transformations;
    const auto ruleEffects=OverlayEditor::AppliedRuleLineEffects(c);
    if(key!=DraftKey(c))target.clear();
    if(!target.empty() && std::none_of(rules.begin(),rules.end(),[&](const auto& rule){return rule.id==target;}))target.clear();
    auto appliedFor=[&](const std::string& id)->std::optional<PaletteData::LineEffects> {
        if(id.empty())return OverlayEditor::AppliedLineEffects(c);
        const auto found=ruleEffects.find(id);
        return found==ruleEffects.end()?std::nullopt:std::optional<PaletteData::LineEffects>(found->second);
    };
    const auto applied=appliedFor(target);
    if(key!=DraftKey(c) || applied!=seen || target!=seenTarget) {
        key=DraftKey(c);seen=applied;seenTarget=target;
        draft=applied?*applied:PaletteData::LineEffects{"",0,100,90,50,100,0,10};
    }
    ImGui::TextWrapped("Changes the fighter's line art: a texture or cycling rainbow color in the lines, "
        "faded or removed lines, and a brightness pulse. Black lines only pulse with a texture or rainbow color.");
    // Target: the always-on base effect, or an effect drawn only while a transformation rule is active.
    auto ruleLabel=[&](const PaletteData::Transformation& rule) {
        std::string label="While rule: "+rule.name;
        if(!rule.enabled)label+=" (disabled)";
        if(ruleEffects.count(rule.id))label+=" *";
        return label+"##"+rule.id;
    };
    std::string preview=OverlayEditor::AppliedLineEffects(c)?"Always (base effect) *":"Always (base effect)";
    for(const auto& rule:rules)if(rule.id==target)preview=ruleLabel(rule);
    SectionUi::Title("When");
    if(ImGui::BeginCombo("Applies",preview.substr(0,preview.find("##")).c_str())) {
        if(ImGui::Selectable(OverlayEditor::AppliedLineEffects(c)?"Always (base effect) *##base":"Always (base effect)##base",target.empty()))target.clear();
        for(const auto& rule:rules)if(ImGui::Selectable(ruleLabel(rule).c_str(),rule.id==target))target=rule.id;
        ImGui::EndCombo();
    }
    if(ImGui::IsItemHovered())ImGui::SetTooltip("A rule's line effect replaces the base effect while the game has that rule active "
        "(its trigger, move or Hype level). The first active rule in the list wins. * marks targets with an applied effect.");
    if(rules.empty())ImGui::TextDisabled("Add transformation rules to link line effects to triggers.");
    static const char* names[]={"BlueSpace","bunny_fishnet","Fire","Fire_large","krainbow","Space","Space_large",
        "umbrellawater","umbrella_crack","umbrella_veins","Water","Water_large"};
    SectionUi::Title("Line color");
    if(ImGui::BeginCombo("Line texture",draft.texture.empty()?"None":draft.texture.c_str())) {
        if(ImGui::Selectable("None",draft.texture.empty())){draft.texture.clear();draft.textureStrength=0;}
        for(auto* name:names)if(ImGui::Selectable(name,draft.texture==name)) {
            draft.texture=name;if(!draft.textureStrength)draft.textureStrength=100;
        }
        ImGui::EndCombo();
    }
    if(!draft.texture.empty())ImGui::SliderInt("Texture strength",&draft.textureStrength,1,100,"%d%%");
    ImGui::SliderInt("Rainbow color",&draft.rainbow,0,100,"%d%%");
    ImGui::BeginDisabled(!draft.rainbow);
    ImGui::SliderInt("Rainbow speed",&draft.rainbowSpeed,-720,720,"%d deg/s");
    ImGui::SliderInt("Rainbow spread",&draft.rainbowSpread,0,200);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("How quickly the hue changes across the fighter. 0 colors all lines the same.");
    ImGui::EndDisabled();
    SectionUi::Title("Opacity and pulse");
    ImGui::SliderInt("Line opacity",&draft.opacity,0,100,"%d%%");
    if(ImGui::IsItemHovered())ImGui::SetTooltip("100% is the game's normal lines. 0% removes lines and the outline.");
    ImGui::SliderInt("Pulse",&draft.pulse,0,100,"%d%%");
    ImGui::BeginDisabled(!draft.pulse);
    float rate=draft.pulseRate/10.0f;
    if(ImGui::SliderFloat("Pulse rate",&rate,0.1f,10.0f,"%.1f Hz"))draft.pulseRate=std::clamp(static_cast<int>(rate*10.0f+0.5f),1,100);
    ImGui::EndDisabled();
    const bool noOp=draft.texture.empty() && !draft.rainbow && draft.opacity==100 && !draft.pulse;
    const bool changed=!applied || *applied!=draft;
    ImGui::BeginDisabled(!changed || noOp);
    if(ImGui::Button("Apply line effects")) {
        try {
            if(target.empty())OverlayEditor::SetLineEffects(c,draft);else OverlayEditor::SetRuleLineEffects(c,target,draft);
            Status=target.empty()?"Line effects applied.":"Rule line effects applied.";
        }
        catch(const std::exception& e){Status=std::string("Line effects not applied: ")+e.what();}
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!applied);
    if(ImGui::Button("Remove line effects")) {
        try {
            if(target.empty())OverlayEditor::SetLineEffects(c,std::nullopt);else OverlayEditor::SetRuleLineEffects(c,target,std::nullopt);
            Status=target.empty()?"Line effects removed.":"Rule line effects removed.";
        }
        catch(const std::exception& e){Status=e.what();}
    }
    ImGui::EndDisabled();
    if(noOp)ImGui::TextDisabled("Choose a texture, rainbow, opacity below 100% or a pulse.");
    if(applied) {
        std::string summary="Applied:";
        if(!applied->texture.empty())summary+=" "+applied->texture+" "+std::to_string(applied->textureStrength)+"%,";
        if(applied->rainbow)summary+=" rainbow "+std::to_string(applied->rainbow)+"%,";
        if(applied->opacity!=100)summary+=" opacity "+std::to_string(applied->opacity)+"%,";
        if(applied->pulse)summary+=" pulse "+std::to_string(applied->pulse)+"%,";
        summary.pop_back();
        ImGui::TextWrapped("%s",summary.c_str());
        const auto shaderError=::LineEffects::ShaderError();
        if(!shaderError.empty())ImGui::TextWrapped("Line effects cannot be drawn: %s",shaderError.c_str());
        const auto textureError=::LineEffects::TextureError(applied->texture);
        if(!textureError.empty())ImGui::TextWrapped("Texture could not be loaded: %s",textureError.c_str());
        const auto local=LocalTextures::Binding(c.Char_Name,c.Current_Pallete_Num,LocalTextures::Target::Lines);
        if(!local.empty() && !applied->texture.empty())ImGui::TextDisabled("On this PC: custom texture %s (see Custom textures).",local.c_str());
    } else ImGui::TextDisabled(target.empty()?"No base line effect on this palette.":"No line effect for this rule.");
    if(changed && applied)ImGui::TextDisabled("Unapplied changes.");
}
// Local custom textures: an explicit, off-by-default option. Choices are per character, palette
// number and target, kept in the local settings only. Palette files keep their built-in textures.
void DrawCustomTextureChoice(const Character& c,LocalTextures::Target target,const char* label,
    const std::string& builtIn,const char* builtInMissing) {
    const auto& catalog=LocalTextures::Available();
    const auto chosen=LocalTextures::Binding(c.Char_Name,c.Current_Pallete_Num,target);
    ImGui::PushID(label);
    if(ImGui::BeginCombo(label,chosen.empty()?"Built-in (palette's own)":chosen.c_str())) {
        if(ImGui::Selectable("Built-in (palette's own)",chosen.empty()))
            try {LocalTextures::SetBinding(c.Char_Name,c.Current_Pallete_Num,target,"");}catch(const std::exception& e){Status=e.what();}
        for(const auto& name:catalog.names)
            if(ImGui::Selectable(name.c_str(),LocalTextureFiles::Lower(name)==LocalTextureFiles::Lower(chosen)))
                try {LocalTextures::SetBinding(c.Char_Name,c.Current_Pallete_Num,target,name);}catch(const std::exception& e){Status=e.what();}
        ImGui::EndCombo();
    }
    if(!chosen.empty()) {
        ImGui::SameLine();
        if(ImGui::Button("Clear"))
            try {LocalTextures::SetBinding(c.Char_Name,c.Current_Pallete_Num,target,"");}catch(const std::exception& e){Status=e.what();}
        if(builtIn.empty())ImGui::TextDisabled("%s",builtInMissing);
        else {
            const auto status=LocalTextures::Status(chosen);
            if(status=="Ready")ImGui::TextDisabled("Showing %s here. Others see %s.",chosen.c_str(),builtIn.c_str());
            else if(status=="Loading" || status.empty())ImGui::TextDisabled("Loading %s...",chosen.c_str());
            else ImGui::TextWrapped("%s could not be used: %s Showing %s instead.",chosen.c_str(),status.c_str(),builtIn.c_str());
        }
    }
    ImGui::PopID();
}
void DrawCustomTextures(const Character& c) {
    SectionUi::Section section("Custom textures (this PC only)");if(!section)return;
    ImGui::TextWrapped("Use your own PNG or DDS images in place of a palette's built-in overlay, line or trail texture. "
        "Save Palette stores choices beside the .pal in a .pal.textures.json file. Keep the pair together. The .pal alone uses built-in textures.");
    bool enabled=!LegacyOnly() && LocalTextures::Enabled();
    if(ImGui::Checkbox("Use custom textures",&enabled)) {
        LocalTextures::SetEnabled(enabled);
        Status=enabled?"Custom textures turned on.":"Custom textures off. Saved companions are preserved.";
    }
    if(ImGui::IsItemHovered())ImGui::SetTooltip("Turning this off clears active choices and unloads images. Saved companions are preserved.");
    if(!enabled)return;
    SectionUi::Title("Image folder");
    const auto folder=LocalTextureFiles::Utf8(LocalTextures::Folder());
    ImGui::TextWrapped("Folder: %s",folder.c_str());
    ImGui::TextWrapped("PNG, or DDS saved as DXT5. Sides must be powers of two up to 2048 (such as 512 x 512). Up to 16 MB.");
    const auto& catalog=LocalTextures::Available();
    ImGui::BeginDisabled(catalog.scanning);
    if(ImGui::Button("Rescan folder"))LocalTextures::Rescan();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(ImGui::Button("Open folder"))ShellExecuteW(nullptr,L"open",LocalTextures::Folder().c_str(),nullptr,nullptr,SW_SHOWNORMAL);
    if(catalog.scanning)ImGui::TextDisabled("Reading the folder...");
    else if(!catalog.error.empty())ImGui::TextWrapped("%s",catalog.error.c_str());
    else if(catalog.names.empty())ImGui::TextDisabled("No usable images in the folder yet. Add some, then click Rescan folder.");
    for(const auto& [file,reason]:catalog.skipped)ImGui::TextWrapped("Skipped %s: %s",file.c_str(),reason.c_str());
    SectionUi::Title("Replace textures");
    ImGui::Text("%s, palette %d",c.Char_Name.c_str(),c.Current_Pallete_Num+1);
    const auto applied=OverlayEditor::CapturePalette(c);
    DrawCustomTextureChoice(c,LocalTextures::Target::Primary,"Primary overlay",applied.overlay?applied.overlay->texture:"",
        "Apply a built-in overlay first.");
    DrawCustomTextureChoice(c,LocalTextures::Target::Secondary,"Secondary overlay",applied.secondOverlay?applied.secondOverlay->texture:"",
        "Apply a second built-in overlay first.");
    const auto lines=OverlayEditor::AppliedLineEffects(c);
    std::string lineTexture=lines?lines->texture:"";
    if(lineTexture.empty())for(const auto& [id,effect]:OverlayEditor::AppliedRuleLineEffects(c))if(!effect.texture.empty()){lineTexture=effect.texture;break;}
    DrawCustomTextureChoice(c,LocalTextures::Target::Lines,"Line texture",lineTexture,
        "Shows once this palette has a line effect with a texture (that texture is what others see).");
    const auto trail=OverlayEditor::AppliedSuperShadow(c);
    DrawCustomTextureChoice(c,LocalTextures::Target::Trail,"Trail texture",trail?trail->texture:"",
        "Shows once this palette has a super-shadow trail effect with a texture (that texture is what others see).");
    if(LocalTextures::HasBindings() && ImGui::Button("Clear all custom textures")) {
        LocalTextures::ClearAll();Status="All custom texture choices were cleared.";
    }
}
}
void Draw() {
    if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
    try {
        auto c=Current();ImGui::BeginDisabled(Busy());
        OverlayEditor::Draw(OverlayEditor::process,OverlayEditor::base,c);ImGui::EndDisabled();
        if(RevealNativeBands){ImGui::SetNextItemOpen(true);ImGui::SetScrollHereY(0.0f);RevealNativeBands=false;}
        OverlayControls::Draw(c,Status,LiveOverlays::Busy(),true,[&](PaletteData::Document document) {
            if(document.secondOverlay) {
                ApplyDualOverlay(c,std::move(document),[](const std::string& error) {
                    Status=error.empty()?"Both overlays applied.":"Apply failed: "+error;
                });
                Status="Preparing both overlays.";
            } else {
                OverlayEditor::ApplyPalette(c,document);
                Status="Overlay applied.";
            }
        });
        ImGui::BeginDisabled(Busy());
        // Own ID scopes: their labels (e.g. "Rainbow") must not collide with other Advanced panels.
        ImGui::PushID("SuperShadowTrail");DrawSuperShadow(c);ImGui::PopID();
        ImGui::PushID("LineEffects");DrawLineEffects(c);ImGui::PopID();
        ImGui::PushID("CustomTextures");DrawCustomTextures(c);ImGui::PopID();
        ImGui::EndDisabled();
        // The shared controls may change alpha; keep the DLL color editor in sync.
        auto& dst=PlayableCharactersManager::GetCurrentCharacter();
        if(!c.Character_Colors.empty())dst.Character_Colors.assign(c.Character_Colors.begin(),c.Character_Colors.end());
    } catch(const std::exception& e) {ImGui::TextWrapped("%s",e.what());}
}
#include "GroupShaderControls.inl"
}

void OverlayEditor::ApplyShaderRules(Character c,PaletteData::Document document) {
    if(AdvancedPalette::Busy())throw std::runtime_error("Wait for the overlay operation to finish.");
    if(document.secondOverlay) {
        transformStatus="Preparing rule shaders...";
        AdvancedPalette::ApplyDualOverlay(c,std::move(document),[](const std::string& error){
            transformStatus=error.empty()?"Rules and shaders applied.":error;
        });
    } else {
        ApplyPalette(c,document,true);
        transformStatus="Rules and shaders applied.";
    }
}
