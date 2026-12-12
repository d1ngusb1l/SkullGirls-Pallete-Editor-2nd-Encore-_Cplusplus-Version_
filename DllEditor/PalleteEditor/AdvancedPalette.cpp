#include "pch.h"
#include "AdvancedPalette.h"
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
#include <algorithm>
#include <climits>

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
#define SGPE_DLL_HOST
#include "../../PalleteEditor/OverlayEditor.h"
#include "../../PalleteEditor/Data/AtomicFile.h"
#include "../../PalleteEditor/OverlayControls.h"
#include "MoveContextHost.inl"

#include "DirectXWrapper/LiveOverlays.h"
#include "DirectXWrapper/TrailShadowEffects.h"
#include "DirectXWrapper/LineEffects.h"
#ifdef SGPE_DLL_VALIDATION
void CancelOverlayDrawPreview();
#endif

namespace AdvancedPalette {
std::string Status;
namespace {
std::vector<DWORD> identity;
std::map<std::string,std::string> attempted;
std::map<std::string,std::string> attemptResults;
std::map<std::string,std::string> preparedColors;
std::map<std::string,ULONGLONG> retryAfter;
ULONGLONG nextCheck=0;
// Parsed auto-load files keyed by path and modification time. Auto-load is checked every 250 ms
// on the render thread; an entry that is waiting (fighter not visible yet) or failing would
// otherwise re-read and re-parse its file on every check.
struct ParsedFile {std::optional<PaletteData::Document> document;std::string error;};
std::map<std::string,ParsedFile> parsedFiles;
PaletteData::Document ReadCached(const std::filesystem::path& path,const std::string& fingerprint) {
    auto found=parsedFiles.find(fingerprint);
    if(found==parsedFiles.end()) {
        ParsedFile parsed;
        try {parsed.document=PaletteData::ReadFile(path);}
        catch(const std::exception& e) {parsed.error=e.what();}
        if(parsedFiles.size()>=64)parsedFiles.clear();
        found=parsedFiles.emplace(fingerprint,std::move(parsed)).first;
    }
    if(!found->second.document)throw std::runtime_error(found->second.error);
    return *found->second.document;
}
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
SlotActors ReadSlotActors(const std::vector<DWORD>& current) {
    SlotActors actors{};
    for(int slot=0;slot<6;slot++) {
        auto& value=actors[slot];
        value.actor=current[1+2*slot];value.palette=current[2+2*slot];
        if(!value.actor || !value.palette)continue;
        try {value.number=OverlayEditor::Read(value.actor+0x330,1)[0];value.valid=true;}catch(...) {}
    }
    return actors;
}
// Every frame: each slot's live shadow colors (trail ownership) and its applied trail effect,
// keyed like OverlayEditor::SuperShadowKey so palette switches take effect immediately.
void PushTrailEffects(const SlotActors& actors) {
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
        }catch(...) {input[slot]=TrailShadowEffects::SlotInput{};}
    }
    TrailShadowEffects::Update(input);
}
// Every frame: each slot's palette colors (line-effect ownership) and applied line effect, keyed
// like OverlayEditor::LineEffectsKey. The color set is rebuilt only when the colors change.
void PushLineEffects(const SlotActors& actors) {
    using namespace OverlayEditor;
    struct Cache {std::vector<unsigned char> raw;std::shared_ptr<const ::LineEffects::ColorSet> colors;};
    static std::array<Cache,6> cache;
    std::array<::LineEffects::SlotInput,6> input{};
    for(int slot=0;slot<6;slot++) {
        try {
            if(!actors[slot].valid)continue;
            const DWORD palette=actors[slot].palette;
            const int number=actors[slot].number;
            const DWORD count=Word(palette+0x4);
            const DWORD colors=Word(Word(palette+0x8)+4*number);
            if(!colors || count<2 || count>4096)continue;
            auto raw=Read(colors,4*count);
            auto& entry=cache[slot];
            if(raw!=entry.raw || !entry.colors) {
                auto set=std::make_shared<::LineEffects::ColorSet>();
                for(size_t i=1;i<count;i++) {
                    uint32_t c;memcpy(&c,raw.data()+4*i,4);
                    set->insert(c&0xffffff);
                    set->insert((c&0x00ff00)|((c&0xff)<<16)|((c>>16)&0xff));
                }
                entry.raw=std::move(raw);entry.colors=std::move(set);
            }
            auto& value=input[slot];
            value.present=true;value.colors=entry.colors;
            const DWORD key=Word(palette+0x38)+4*number;
            const auto found=lineEffectAssignments.find(key);
            if(found!=lineEffectAssignments.end())value.effect=found->second;
            // Rule-linked effects: refresh rule geometry (first link, shades) every 250 ms.
            static std::array<std::pair<ULONGLONG,std::vector<::LineEffects::RuleInput>>,6> ruleCache{};
            const auto ruleLines=ruleLineAssignments.find(key);
            if(ruleLines==ruleLineAssignments.end()){ruleCache[slot]={};}
            else {
                auto& cached=ruleCache[slot];
                if(GetTickCount64()>=cached.first) {
                    cached.first=GetTickCount64()+250;cached.second.clear();
                    for(const auto& rule:CapturePalette(Model(slot)).transformations) {
                        const auto effect=ruleLines->second.find(rule.id);
                        if(effect==ruleLines->second.end() || !rule.enabled || rule.previewMode==1 || rule.links.empty())continue;
                        cached.second.push_back({rule.links.begin()->first,rule.links.begin()->second,rule.shadeMask,effect->second});
                    }
                }
                value.rules=cached.second;
            }
        }catch(...) {input[slot]=::LineEffects::SlotInput{};}
    }
    ::LineEffects::Update(input);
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

void RestoreRetiredOverlays(const std::vector<DWORD>& match) {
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
    if(!std::filesystem::exists("overlay-shader/prototype.bin"))
        throw std::runtime_error("Missing overlay-shader/prototype.bin. Install the shader included with the DLL.");
    ValidatePalette(c,document,true);
    const auto& primary=*document.overlay;
    const auto& secondary=*document.secondOverlay;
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
        try {return Valid(owner) && Read(owner.actor+0x330,1)[0]==c.Current_Pallete_Num;}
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
            try {return current() && !applied->empty() && Read(owner.address,12)==*applied;}
            catch(...) {return false;}
        },
        [c]() {
            auto live=OverlayEditor::CapturePalette(c);
            return PaletteTextureMatch::Build(live.colors,live.groupSizes);
        }
    };
    LiveOverlays::Start(std::move(request));
    const auto original=originals.find(address);
    nativeDualOverlays.insert_or_assign(address,NativeOverlayOverride{
        owner.palette,c.Current_Pallete_Num,original==originals.end()?owner.header:original->second.header,installed});
    try {replace(markerHeader);}
    catch(...) {LiveOverlays::Cancel();throw;}
}
// Umbrella's Hunger shaders lead the overlay vector a palette overlay installs (see
// OverlayEditor::Apply). The draw binds one Chowder texture, so while the game enables
// one of them its texture also covered the palette overlay's bands. Once per installed
// vector, identify Umbrella's draw as two-texture overlays do, then substitute only
// while the game enables a Hunger record: the palette texture stays on its bands and the
// Hunger texture on Hungern's. Without overlay-shader/prototype.bin nothing changes.
// Her palette as drawn, for draw matching. Color links (static and rule links, enabled or
// not) can change the drawn rows of the bands they touch, so those rows match anything.
PaletteTextureMatch::Rows HungerRows(const Character& c) {
    const auto live=OverlayEditor::CapturePalette(c);
    auto rows=PaletteTextureMatch::Build(live.colors,live.groupSizes);
    std::set<int> linked;
    auto add=[&](const PaletteData::Links& links){for(const auto& [from,to]:links){linked.insert(from);linked.insert(to);}};
    if(live.colorLinks)add(live.colorLinks->links);
    for(const auto& rule:live.transformations)add(rule.links);
    if(linked.empty())return rows;
    const auto data=OverlayEditor::AppearanceData(c);
    for(size_t row=0;row<data.groups.size();++row)if(linked.count(data.groups[row].band))PaletteTextureMatch::IgnoreRow(rows,row);
    return rows;
}
struct HungerAttempt {OverlayEditor::Bytes header;ULONGLONG retryAfter=0;int failures=0;};
std::map<DWORD,HungerAttempt> hungerAttempts;
void StartHungerOverlay(const Character& c,DWORD address,const OverlayEditor::Bytes& installed,
    const PaletteData::Overlay& primary,std::vector<PaletteData::Overlay> alternates) {
    using namespace OverlayEditor;
    const auto data=AppearanceData(c);
    const Original owner{data.actor,data.palette,address,c.ID,installed};
    auto marker=primary;marker.texture=primary.texture=="Fire"?"Water":"Fire";
    // Staged vectors leave the Hunger records out, so an enabled one cannot mask the marker.
    const auto markerHeader=OverlayHeader(marker);
    const auto primaryHeader=OverlayHeader(primary);
    const auto rows=HungerRows(c);
    bool uniqueColors=true;
    for(int slot=0;slot<6;++slot)if(slot!=c.ID) {
        try {
            const auto other=CapturePalette(Model(slot));
            if(PaletteTextureMatch::Build(other.colors,other.groupSizes)==rows)uniqueColors=false;
        }catch(...) {}
    }
    auto staged=std::make_shared<Bytes>(markerHeader);
    auto current=[owner,c]() {
        try {return Valid(owner) && Read(owner.actor+0x330,1)[0]==c.Current_Pallete_Num;}
        catch(...) {return false;}
    };
    auto replace=[owner](const Bytes& header) {PausedWrite(owner.address,header);Refresh();};
    LiveOverlays::Request request{c.ID,c.Current_Pallete_Num,primary,primary,rows,rows,uniqueColors,
        [current,owner,staged]() {return current() && Read(owner.address,12)==*staged;},
        [replace,primaryHeader,staged]() {*staged=primaryHeader;replace(primaryHeader);},
        [replace,markerHeader,staged]() {*staged=markerHeader;replace(markerHeader);},
        [owner,installed,staged,replace](const std::string& error) {
            // Put the full vector back unless something else replaced the staged one.
            try {if(Valid(owner) && Read(owner.address,12)==*staged)replace(installed);}catch(...) {}
            // Each attempt stages vectors without the Hunger records for up to 6 s, so failed
            // attempts back off (2, 4, 8 s) and stop after four.
            auto& attempt=hungerAttempts[owner.address];
            if(error.empty()) {attempt.failures=0;attempt.retryAfter=GetTickCount64()+1000;}
            else if(error==LiveOverlays::WaitingForDraw && ++attempt.failures<4)attempt.retryAfter=GetTickCount64()+(1000ull<<attempt.failures);
            else {attempt.retryAfter=ULLONG_MAX;Status="Hunger shader separation failed: "+error;}
        },
        [current,owner,installed]() {
            try {return current() && Read(owner.address,12)==installed;}
            catch(...) {return false;}
        },
        [c]() {return HungerRows(c);}
    };
    request.alternates=std::move(alternates);
    request.alternate=[address]() {
        try {return EnabledGameDrivenOverlay(address);}catch(...) {return -1;}
    };
    LiveOverlays::Start(std::move(request));
    try {replace(markerHeader);}
    catch(...) {LiveOverlays::Cancel();throw;}
}
// Every 250 ms: start one identification for an Umbrella whose palette overlay keeps
// Hunger records and has no live two-texture effect yet.
void WatchHungerOverlays(const std::vector<DWORD>& match) {
    using namespace OverlayEditor;
    static int shaderPresent=-1;
    if(shaderPresent<0)shaderPresent=std::filesystem::exists("overlay-shader/prototype.bin")?1:0;
    if(!shaderPresent || LiveOverlays::Busy())return;
    for(int slot=0;slot<6;++slot) {
        if(!match[1+2*slot])continue;
        const auto c=Model(slot);
        if(c.Char_Name!="Umbrella")continue;
        const DWORD address=Word(match[2+2*slot]+0x14)+12*c.Current_Pallete_Num;
        const auto assignment=overlayAssignments.find(address);
        if(assignment==overlayAssignments.end() || assignment->second.contains("secondOverlay"))continue;
        const auto installed=Read(address,12);
        auto alternates=GameDrivenOverlaySpecs(installed);
        if(alternates.empty() || LiveOverlays::HasActiveEffect(slot,c.Current_Pallete_Num))continue;
        auto& attempt=hungerAttempts[address];
        if(attempt.header!=installed)attempt={installed,0,0};
        if(GetTickCount64()<attempt.retryAfter)continue;
        // Stage nothing until her current palette has been seen in a draw (tagged in and
        // matching), as Auto-load does for two-texture palettes.
        if(!LiveOverlays::VisiblePalette(HungerRows(c))) {
            attempt.retryAfter=GetTickCount64()+1000;continue;
        }
        attempt.retryAfter=ULLONG_MAX;
        const auto& e=assignment->second;
        const PaletteData::Overlay primary{e.at("texture"),e.at("bands").get<std::set<int>>(),e.at("lighting"),e.at("tintBand")};
        try {StartHungerOverlay(c,address,installed,primary,std::move(alternates));}
        catch(...) {attempt.retryAfter=GetTickCount64()+5000;throw;}
        return;
    }
}
}
using namespace OverlayControls;
void ForgetMatch() {
    ++MatchGeneration;
    SpriteViewer::ForgetMatch();
#ifdef SGPE_DLL_VALIDATION
    CancelOverlayDrawPreview();
#endif
    LiveOverlays::Clear();
    TrailShadowEffects::Clear();
    ::LineEffects::Clear();
    for(auto& [address,entry]:nativeDualOverlays)
        retiredDualOverlays.insert_or_assign(address,std::move(entry));
    nativeDualOverlays.clear();
    hungerAttempts.clear();
    overlayDrafts.clear();
    OverlayEditor::ForgetMatch();identity.clear();attempted.clear();attemptResults.clear();preparedColors.clear();retryAfter.clear();nextCheck=0;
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
        auto c=Current();auto d=PaletteData::ReadFile(PaletteData::PathFromText(path));
        if(d.secondOverlay) {
            ApplyDualOverlay(c,d,[key=DraftKey(c)](const std::string& error) {
                if(error.empty())overlayDrafts.erase(key);
                Status=error.empty()?"Colors and both overlays applied.":"Load failed: "+error;
            });
            Status="Preparing both overlays.";
            return true;
        }
        OverlayEditor::ApplyPalette(c,d);Sync();
        overlayDrafts.erase(DraftKey(c));
        Status=d.legacy?"Legacy colors loaded; existing advanced assignments preserved.":"Colors and applied shader settings loaded.";
        return true;
    } catch(const std::exception& e) {Status=std::string("Load failed: ")+e.what();return false;}
}
bool Save(const std::string& path,bool legacy) {
    try {
        auto c=Current();auto d=OverlayEditor::CapturePalette(c);
        PaletteData::AtomicWrite(PaletteData::PathFromText(path),PaletteData::EncodePal(d,legacy));
        Status=legacy?"Legacy colors exported.":"Palette saved with applied shader settings.";return true;
    } catch(const std::exception& e) {Status=std::string("Save failed: ")+e.what();return false;}
}
void Tick() {
    // The hook table never changes, so build it once instead of on every frame.
    static bool hostRegistered=false;
    if(!hostRegistered){MoveContextHost::Register();hostRegistered=true;}
    try {
        auto& process=ProcessManager::instance();if(!process.s_SG_Process)return;
        OverlayEditor::Bind(process.s_SG_Process,process.s_BaseAddress);OverlayEditor::Tick();
        DWORD root=OverlayEditor::Word(process.s_BaseAddress+0x85ea4c);
        if(!root || OverlayEditor::Word(root+0x168)!=4) {if(!identity.empty())ForgetMatch();return;}
        std::vector<DWORD> current{root};
        for(int slot=0;slot<6;slot++) {auto actor=OverlayEditor::Word(root+0x5e8+4*slot);current.push_back(actor);current.push_back(actor?OverlayEditor::Word(actor+0x328):0);}
        if(identity!=current) {
            ForgetMatch();
            RestoreRetiredOverlays(current);
            identity=current;
        }
        int selected=PlayableCharactersManager::GetCurrentCharacterIndex();
        if(selected>=0 && Model(selected).Current_Pallete_Num!=PlayableCharactersManager::GetCurrentCharacter().Current_Palette_Num) {
            PaletteChanged();
            Sync();
        }
        const auto actors=ReadSlotActors(current);
        PushTrailEffects(actors);
        PushLineEffects(actors);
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
        try {WatchHungerOverlays(current);}catch(const std::exception& e) {Status=std::string("Hunger shader separation failed: ")+e.what();}
        std::set<std::pair<std::string,int>> entries;
        for(auto& entry:AutoPalette::Auto_Pals) {
            if(!entry.Enabled) {entry.Status="Disabled";continue;}
            if(!entries.insert({entry.CharName,entry.PalNum}).second){entry.Status="Duplicate assignment";continue;}
            bool found=false;
            for(int slot=0;slot<6;slot++) {
                if(!current[1+2*slot])continue;
                auto c=Model(slot);if(c.Char_Name!=entry.CharName || c.Current_Pallete_Num!=entry.PalNum)continue;
                found=true;
                auto key=std::to_string(current[2+2*slot])+":"+std::to_string(entry.PalNum);
                try {
                    if(entry.PalPath.empty())throw std::runtime_error("Choose a .pal file.");
                    auto path=std::filesystem::absolute(PaletteData::PathFromText(entry.PalPath));
                    std::error_code error;auto time=std::filesystem::last_write_time(path,error);
                    auto fingerprint=PaletteData::PathText(path)+(error?":missing":":"+std::to_string(time.time_since_epoch().count()));
                    if(attempted.count(key) && attempted[key]==fingerprint){if(attemptResults.count(key))entry.Status=attemptResults[key];continue;}
                    auto document=ReadCached(path,fingerprint);
                    if(document.secondOverlay) {
                        if(!preparedColors.count(key) || preparedColors[key]!=fingerprint) {
                            // Validate the complete assignment before any early color write.
                            // A legacy-shaped colors-only import preserves all live effects.
                            OverlayEditor::ValidatePalette(c,document,true);
                            PaletteData::Document colors;
                            colors.character=document.character;colors.colors=document.colors;colors.groupSizes=document.groupSizes;
                            colors.lineColor=document.lineColor;colors.shadow1=document.shadow1;colors.shadow2=document.shadow2;colors.legacy=true;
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
                        ApplyDualOverlay(c,std::move(document),[character,palette,savedPath,key,draftKey=DraftKey(c)](const std::string& failure) {
                            if(failure.empty())overlayDrafts.erase(draftKey);
                            if(failure==LiveOverlays::WaitingForDraw){attempted.erase(key);retryAfter[key]=GetTickCount64()+1000;}
                            attemptResults[key]=failure.empty()?"Loaded colors and both overlays.":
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
                    overlayDrafts.erase(DraftKey(c));
                    if(slot==selected)Sync();entry.Status="Loaded colors and shader settings.";attemptResults[key]=entry.Status;
                } catch(const std::exception& e) {entry.Status=std::string("Auto-load failed: ")+e.what();attemptResults[key]=entry.Status;}
            }
            if(!found)entry.Status="Waiting for this character and palette number.";
        }
    } catch(const std::exception& e) {Status=e.what();}
}
std::vector<int> PreviewLayout() { return OverlayEditor::CapturePalette(Current()).groupSizes; }
std::set<int> PreviewBands(const ColorGroup& group) { return GroupBands(OverlayEditor::AppearanceData(Current()),group); }
bool Busy() { return LiveOverlays::Busy(); }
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
std::vector<PaletteData::Transformation> PreviewRules() {return OverlayEditor::CapturePalette(Current()).transformations;}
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
        for(const auto& rule:d.transformations)for(int b:bands)if(rule.links.count(b)){++ruleCount;if(rule.enabled)++enabledCount;break;}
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
    if(!ImGui::CollapsingHeader("Super shadow trail"))return;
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
        "To preview outside a super, enable Display super shadow.");
    static const char* names[]={"BlueSpace","bunny_fishnet","Fire","Fire_large","krainbow","Space","Space_large",
        "umbrellawater","umbrella_crack","umbrella_veins","Water","Water_large"};
    const char* preview=draft.texture.empty()?"None (hue only)":draft.texture.c_str();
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
    ImGui::SliderInt("Hue shift",&draft.hueDegrees,0,359,"%d deg");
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
        if(applied->hueDegrees || applied->hueSpeed)summary+=", hue "+std::to_string(applied->hueDegrees)+" deg at "+std::to_string(applied->hueSpeed)+" deg/s";
        ImGui::TextWrapped("%s",summary.c_str());
        const auto error=TrailShadowEffects::TextureError(applied->texture);
        if(!error.empty())ImGui::TextWrapped("Texture could not be loaded: %s",error.c_str());
    } else ImGui::TextDisabled("No trail effect on this palette.");
    if(changed && applied)ImGui::TextDisabled("Unapplied changes.");
}
// Line effects: texture, rainbow, opacity and pulse on the fighter's line art. Staged until Apply.
void DrawLineEffects(const Character& c) {
    if(!ImGui::CollapsingHeader("Line effects"))return;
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
    } else ImGui::TextDisabled(target.empty()?"No base line effect on this palette.":"No line effect for this rule.");
    if(changed && applied)ImGui::TextDisabled("Unapplied changes.");
}
}
void Draw() {
    if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
    try {
        auto c=Current();ImGui::BeginDisabled(LiveOverlays::Busy());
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
        ImGui::BeginDisabled(LiveOverlays::Busy());
        // Own ID scopes: their labels (e.g. "Rainbow") must not collide with other Advanced panels.
        ImGui::PushID("SuperShadowTrail");DrawSuperShadow(c);ImGui::PopID();
        ImGui::PushID("LineEffects");DrawLineEffects(c);ImGui::PopID();
        ImGui::EndDisabled();
        // The shared controls may change alpha; keep the DLL color editor in sync.
        auto& dst=PlayableCharactersManager::GetCurrentCharacter();
        if(!c.Character_Colors.empty())dst.Character_Colors.assign(c.Character_Colors.begin(),c.Character_Colors.end());
    } catch(const std::exception& e) {ImGui::TextWrapped("%s",e.what());}
}
#include "GroupShaderControls.inl"
}
