#include "Drawing.h"
#include "../ReleaseVersion.h"
#include "PalleteEditor.h"
#include "Auto-Load-Pallete.h"
#include "Config.h"
#include "Memory.h"
#include "tinyfiledialogs.h"
#include "ColorWheel.h"
#include "Data/PalleteFiles.h"
#include "Data/AtomicFile.h"
#include "OverlayEditor.h"
#include "OverlayControls.h"
#define SGPE_SPRITE_DX11
#include "../DllEditor/PalleteEditor/UI/SpriteViewer.h"
#include "../DllEditor/PalleteEditor/UI/PalettePasteHistory.h"

namespace {
bool previewOpen=false;
int selectedGroup=0;
char groupSearch[128]{};
std::string groupTarget;
std::vector<ImU32> clipboard;
std::vector<PalettePasteHistory::Entry> undo;
ColorGroup previewGroup{};
std::set<int> previewBands;

void StartPreparation(const std::filesystem::path& archive) {
    if(SpriteViewer::PreparationRunning())return;
    const auto folder=archive.parent_path();
    if(folder.filename()!=L"data01" || (archive.filename()!=L"characters-foits.gfs" && archive.filename()!=L"characters-foits-retail.gfs")) {
        SpriteViewer::preparationStatus="Select characters-foits.gfs from the local game's data01 folder.";return;
    }
    SpriteViewer::preparationCancel=false;
    {std::lock_guard lock(SpriteViewer::preparationMutex);SpriteViewer::preparationProgress.clear();}
    const auto output=std::filesystem::current_path();
    SpriteViewer::preparationWorker=std::async(std::launch::async,[game=folder.parent_path(),output] {
        SpritePreviewPreparation::Options options;options.cancel=&SpriteViewer::preparationCancel;
        options.progress=[](const std::string& value){std::lock_guard lock(SpriteViewer::preparationMutex);SpriteViewer::preparationProgress=value;};
        return SpritePreviewPreparation::Prepare(game,output,options);
    });
}
void Dialogs() {
    SpriteViewer::PollAnimationExport();
    if(SpriteViewer::PreparationRunning()) {
        if(SpriteViewer::preparationWorker.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {const auto summary=SpriteViewer::preparationWorker.get();SpriteViewer::ResetAsset();SpriteViewer::preparationStatus="Prepared local sprite asset. "+summary;}
            catch(const std::exception& error){SpriteViewer::preparationStatus=error.what();}
        } else {std::lock_guard lock(SpriteViewer::preparationMutex);SpriteViewer::preparationStatus=SpriteViewer::preparationProgress;}
    }
}

void PaletteWide(Character& c) {
    auto color=[&](const char* label,__int32& packed,auto apply) {
        auto rgba=ColorsTools::ImU32BGRAtoImVec4RGBA(packed);
        if(ImGui::ColorEdit4(label,&rgba.x,ImGuiColorEditFlags_NoInputs)){packed=ColorsTools::ImVec4RGBAtoImU32BGRA(rgba);apply();}
    };
    color("Line color",c.LineColor,[]{PalEdit::ChangeLineColor();});ImGui::SameLine();
    color("Shadow 1",c.SuperShadowColor1,[]{PalEdit::ChangeSuperShadow1();});ImGui::SameLine();
    color("Shadow 2",c.SuperShadowColor2,[]{PalEdit::ChangeSuperShadow2();});
    if(ImGui::Checkbox("Hide character",&PalEdit::bNODisplayChar))PalEdit::NODisplayChar();ImGui::SameLine();
    if(ImGui::Checkbox("Hide shadows",&PalEdit::bNODisplayShadows))PalEdit::NODisplayShadow();ImGui::SameLine();
    if(ImGui::Checkbox("Show super shadow",&PalEdit::bDisplaySuperShadows))PalEdit::DisplaySuperShadow();
}
void Groups(Character& c) {
    const auto data=OverlayEditor::AppearanceData(c);
    std::vector<ColorGroup> groups;
    if(auto named=GroupColorGroup::characterGroups.find(c.Char_Name);named!=GroupColorGroup::characterGroups.end())groups=named->second;
    if(groups.empty())for(const auto& g:data.groups)if(g.band && g.count)groups.push_back({g.label,g.start,g.count});
    groups.erase(std::remove_if(groups.begin(),groups.end(),[&](const auto& g){return g.startIndex<1 || g.count<1 || size_t(g.startIndex)+g.count>c.Character_Colors.size();}),groups.end());
    if(groups.empty()){ImGui::TextUnformatted("No editable color groups.");return;}
    const std::string key=std::to_string(PalEdit::sessionGeneration)+":"+std::to_string(c.ID)+":"+c.Char_Name;
    if(key!=groupTarget){groupTarget=key;selectedGroup=0;groupSearch[0]=0;undo.clear();SpriteViewer::ForgetMatch();}
    selectedGroup=std::clamp(selectedGroup,0,(int)groups.size()-1);
    ImGui::InputTextWithHint("##GroupSearch","Search color groups",groupSearch,sizeof(groupSearch));
    ImGui::BeginChild("Group list",ImVec2(250,0),true);
    std::string query=groupSearch;std::transform(query.begin(),query.end(),query.begin(),::tolower);
    for(int i=0;i<(int)groups.size();++i) {
        std::string name=groups[i].groupName;std::transform(name.begin(),name.end(),name.begin(),::tolower);
        if(!query.empty() && name.find(query)==std::string::npos)continue;
        if(ImGui::Selectable((groups[i].groupName+"##"+std::to_string(i)).c_str(),i==selectedGroup))selectedGroup=i;
    }
    ImGui::EndChild();ImGui::SameLine();ImGui::BeginChild("Group colors",ImVec2(0,0),true);
    const auto& g=groups[selectedGroup];previewGroup=g;previewBands=OverlayControls::GroupBands(data,g);
    ImGui::Text("%s | %d colors",g.groupName.c_str(),g.count);
    if(ImGui::Button("Color Studio"))ColorWheel::Open(g);ImGui::SameLine();
    if(ImGui::Button("Sprite viewer"))previewOpen=true;ImGui::SameLine();
    if(ImGui::Button("Effects"))ImGui::OpenPopup("Group effects");
    if(ImGui::BeginPopup("Group effects")){OverlayControls::DrawDraftGroup(c,previewBands,OverlayEditor::status);ImGui::EndPopup();}
    if(ImGui::Button("Copy group"))clipboard.assign(c.Character_Colors.begin()+g.startIndex,c.Character_Colors.begin()+g.startIndex+g.count);
    ImGui::SameLine();ImGui::BeginDisabled(clipboard.empty());
    if(ImGui::Button("Paste matching")) {
        const size_t count=std::min(clipboard.size(),size_t(g.count));
        PalettePasteHistory::Entry entry{c.ID,c.Current_Pallete_Num,g.startIndex,{},{},PalEdit::sessionGeneration};
        entry.before.assign(c.Character_Colors.begin()+g.startIndex,c.Character_Colors.begin()+g.startIndex+count);entry.after.assign(clipboard.begin(),clipboard.begin()+count);
        if(PalEdit::ChangeColors(g.startIndex,entry.after,entry.before)){if(undo.size()==32)undo.erase(undo.begin());undo.push_back(std::move(entry));}
    }
    ImGui::EndDisabled();ImGui::SameLine();std::vector<ImU32> live(c.Character_Colors.begin(),c.Character_Colors.end());
    ImGui::BeginDisabled(undo.empty() || !undo.back().CanUndo(c.ID,c.Current_Pallete_Num,PalEdit::sessionGeneration,live));
    if(ImGui::Button("Undo paste") && PalEdit::ChangeColors(undo.back().start,undo.back().before,undo.back().after))undo.pop_back();
    ImGui::EndDisabled();ImGui::Separator();
    const int columns=std::max(1,int(ImGui::GetContentRegionAvail().x/(ImGui::GetFrameHeight()+ImGui::GetStyle().ItemSpacing.x)));
    for(int offset=0;offset<g.count;++offset) {
        const int i=g.startIndex+offset;ImGui::PushID(i);auto value=ColorsTools::ImU32BGRAtoImVec4RGBA(c.Character_Colors[i]);
        if(ImGui::ColorEdit4("##Color",&value.x,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel|ImGuiColorEditFlags_AlphaPreview|ImGuiColorEditFlags_AlphaBar))PalEdit::ChangeColor(i,ColorsTools::ImVec4RGBAtoImU32BGRA(value));
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Palette index %d",i);ImGui::PopID();if((offset+1)%columns && offset+1<g.count)ImGui::SameLine();
    }
    ImGui::EndChild();
}
}
void Drawing::Active(){bDraw=true;}
bool Drawing::isActive(){return bDraw;}
void Drawing::InitializePreview(ID3D11Device* device,ID3D11DeviceContext* context) {
    SpriteViewer::device=device;SpriteViewer::deviceContext=context;
    SpriteViewer::prepareDialog=[] {
        tinyfd_winUtf8=1;const char* filters[]={"*.gfs"};
        if(const char* path=tinyfd_openFileDialog("Select local characters-foits.gfs","",1,filters,"Game character archive",0))StartPreparation(PaletteData::PathFromText(path));
    };
    SpriteViewer::pngDialog=[] {
        tinyfd_winUtf8=1;const char* filters[]={"*.png"};
        const char* path=tinyfd_saveFileDialog("Export transparent sprite PNG",SpriteViewer::pendingPngExport->name.c_str(),1,filters,"PNG image");
        if(path){auto destination=PaletteData::PathFromText(path);if(destination.extension().empty())destination+=".png";SpriteViewer::SavePngExport(destination);}
        else SpriteViewer::pendingPngExport.reset();
    };
    SpriteViewer::animationDialog=[](bool gif) {
        tinyfd_winUtf8=1;const char* filters[]={gif?"*.gif":"*.apng"};
        const char* path=tinyfd_saveFileDialog(gif?"Export transparent GIF":"Export transparent APNG",SpriteViewer::pendingAnimationExport->name.c_str(),1,filters,gif?"GIF animation":"APNG animation");
        if(path){auto destination=PaletteData::PathFromText(path);if(destination.extension().empty())destination+=gif?".gif":".apng";SpriteViewer::StartAnimationExport(destination);}
        else SpriteViewer::pendingAnimationExport.reset();
    };
}
void Drawing::ShutdownPreview(){ColorWheel::Close();SpriteViewer::Shutdown();}
void Drawing::Draw() {
    if(!bDraw)return;PalEdit::Init();const auto* viewport=ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);ImGui::SetNextWindowSize(viewport->WorkSize);ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::Begin(lpWindowName,nullptr,ImGuiWindowFlags_MenuBar|ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoCollapse);
    const int index=PalEdit::FindVectorIndexByID(PalEdit::current_character_idx);
    if(ImGui::BeginMenuBar()) {
        if(ImGui::BeginMenu("File")) {
            if(ImGui::MenuItem("Select game executable")) {
                tinyfd_winUtf8=1;const char* filters[]={"*.exe"};
                if(const char* path=tinyfd_openFileDialog("Choose the running Skullgirls executable","",1,filters,"Skullgirls executable",0)) {
                    PalEdit::Disconnect();Memory::TargetExecutable=PaletteData::PathFromText(path).wstring();
                }
            }
            if(ImGui::MenuItem("Load character groups"))GroupColorGroup::LoadFromFile();
            ImGui::BeginDisabled(index<0 || !PalEdit::bMatchStarted);
            if(ImGui::MenuItem("Load palette"))PalleteFile::LoadFromFile(PalEdit::Character_Vector[index]);
            if(ImGui::MenuItem("Save palette"))PalleteFile::SaveToFile(PalEdit::Character_Vector[index]);
            if(ImGui::MenuItem("Save palette and auto-load")){auto& c=PalEdit::Character_Vector[index];if(PalleteFile::SaveToFile(c))AutoPallete::Assign(c.Char_Name,c.Current_Pallete_Num,PaletteData::PathText(PalleteFile::LastSavedPath));}
            if(ImGui::MenuItem("Export legacy colors only"))PalleteFile::SaveToFile(PalEdit::Character_Vector[index],true);
            ImGui::EndDisabled();ImGui::Separator();if(ImGui::MenuItem("Exit"))bDraw=false;ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("Help")){ImGui::TextUnformatted("Skullgirls Palette Editor " SGPE_VERSION);ImGui::TextWrapped("Frame-synchronized move tracking, numeric conditions and custom render shaders require the DLL.");ImGui::EndMenu();}
        ImGui::EndMenuBar();
    }
    if(ImGui::BeginTabBar("Editor")) {
        if(ImGui::BeginTabItem("Palette")) {
            if(!PalleteFile::Status.empty())ImGui::TextWrapped("%s",PalleteFile::Status.c_str());if(!config::Status.empty())ImGui::TextWrapped("%s",config::Status.c_str());
            if(!Memory::AttachStatus.empty())ImGui::TextWrapped("%s",Memory::AttachStatus.c_str());
            if(!PalEdit::bGameOpenned)ImGui::TextUnformatted("Open Skullgirls to use the editor.");
            else if(!PalEdit::bMatchStarted)ImGui::TextUnformatted("Start a match to edit palettes.");
            else {
                std::string label=index<0?"Select fighter":PalEdit::Character_Vector[index].Char_Name+" | Team "+std::to_string(PalEdit::current_character_idx/3+1);
                if(ImGui::BeginCombo("Fighter",label.c_str())) {
                    for(const auto& c:PalEdit::Character_Vector)if(ImGui::Selectable((c.Char_Name+" | Team "+std::to_string(c.ID/3+1)+" | Slot "+std::to_string(c.ID%3+1)).c_str(),c.ID==PalEdit::current_character_idx)){PalEdit::current_character_idx=c.ID;PalEdit::Read_Character();}
                    ImGui::EndCombo();
                }
                const int current=PalEdit::FindVectorIndexByID(PalEdit::current_character_idx);
                if(current>=0) {
                    auto& c=PalEdit::Character_Vector[current];int number=c.Current_Pallete_Num+1;
                    if(ImGui::SliderInt("Palette number",&number,1,c.Max_Pallete_Num)){c.Current_Pallete_Num=number-1;PalEdit::ChangePallete();PalEdit::Read_Character();}
                    if(ImGui::Button("Refresh match colors"))PalEdit::Read_Character();PaletteWide(c);
                    if(ImGui::CollapsingHeader("Advanced"))PalEdit::DrawAdvanced();
                    try {Groups(c);}catch(const std::exception& error){ImGui::TextWrapped("%s",error.what());}
                }
            }
            ImGui::EndTabItem();
        }
        if(ImGui::BeginTabItem("Auto-load")){AutoPallete::Draw();ImGui::EndTabItem();}ImGui::EndTabBar();
    }
    ImGui::End();ColorWheel::Draw();
    if(previewOpen) {
        ImGui::SetNextWindowSize(ImVec2(850,800),ImGuiCond_FirstUseEver);
        if(ImGui::Begin("Sprite viewer",&previewOpen)) {
            const int current=PalEdit::FindVectorIndexByID(PalEdit::current_character_idx);
            if(current<0 || !PalEdit::bMatchStarted)ImGui::TextUnformatted("Select a fighter and color group in the palette tab.");
            else try {
                const auto& c=PalEdit::Character_Vector[current];const auto data=OverlayEditor::AppearanceData(c);std::vector<int> layout;for(const auto& g:data.groups)layout.push_back(g.count);
                std::vector<ImU32> colors(c.Character_Colors.begin(),c.Character_Colors.end());
                std::vector<PaletteData::Transformation> rules;
                if(auto assignment=OverlayEditor::colorAssignments.find(OverlayEditor::ColorLinkAddress(c,data));assignment!=OverlayEditor::colorAssignments.end())
                    for(const auto& settings:assignment->second.transformations) {
                        PaletteData::Transformation rule{settings.links,settings.shadeMask,(int)settings.mode,settings.activationTag,"",settings.id,settings.name,settings.enabled,settings.hypeLevel,settings.moveId};
                        rule.resourceId=settings.resourceId;rule.resourceValue=settings.resourceValue;rule.stat=settings.stat;rules.push_back(std::move(rule));
                    }
                SpriteViewer::Draw(c.ID,c.Current_Pallete_Num,c.Char_Name.c_str(),colors,c.LineColor,layout,previewGroup,previewBands,rules);
            }catch(const std::exception& error){ImGui::TextWrapped("%s",error.what());}
        }
        ImGui::End();
    }
    Dialogs();
}
