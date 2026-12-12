#include "PalleteEditor.h"
#include "Memory.h"
#include "FileLoad.h"
#include "Auto-Load-Pallete.h"
#include "OverlayEditor.h"
#include "OverlayControls.h"
#include "Data/StandaloneSession.h"
#include "ColorWheel.h"
#include "SavedShaderControls.h"

void PalEdit::DrawAdvanced() {
    int index=FindVectorIndexByID(current_character_idx);
    if(index<0)return;
    auto& character=Character_Vector[index];
    OverlayEditor::Draw(s_SG_Process,s_BaseAddress,character);
    try {
        OverlayControls::Draw(character,OverlayEditor::status,false,false,[&](PaletteData::Document document) {
            OverlayEditor::ApplyPalette(character,document,true);
            OverlayEditor::status=document.secondOverlay?"Previewing the primary texture only. Save Palette keeps both slots for the in-game DLL.":"Overlay applied.";
        });
        SavedShaderControls::Draw(character);
    }catch(const std::exception& error) {
        ImGui::TextWrapped("%s",error.what());
    }
}
void PalEdit::CloseOverlay() { OverlayEditor::Shutdown(); OverlayControls::overlayDrafts.clear(); }
void PalEdit::Disconnect() {
    CloseOverlay();ColorWheel::Close();
    if(s_SG_Process)CloseHandle(s_SG_Process);s_SG_Process=nullptr;
    bGameOpenned=bMatchStarted=false;Character_Vector.clear();current_character_idx=-1;
    AutoPallete::ResetSession();++sessionGeneration;
}

#define GAME_STATUS_MATCH_STARTED 0x4

namespace PatchStuff {
    std::vector<unsigned char> CodeCave = { //"Skullgirls.exe" + 338A50
    0x60, 0x8B, 0x81, 0x30, 0x03, 0x00, 0x00, 0x8B, 0x88, 0x28, 0x03, 0x00, 0x00, 0x05, 0x30, 0x03,
    0x00, 0x00, 0x89, 0xC2, 0x8B, 0x45, 0xA4, 0x6A, 0x00, 0x8B, 0x7D, 0x80, 0x6B, 0xFF, 0x56, 0x01,
    0xF8, 0x05, 0xEC, 0x06, 0x00, 0x00, 0x50, 0x8B, 0x02, 0x50, 0xE8, 0x71, 0xE9, 0xD4, 0xFF, 0x61,
    0x60, 0x8B, 0x81, 0x30, 0x03, 0x00, 0x00, 0x8B, 0x88, 0x28, 0x03, 0x00, 0x00, 0x05, 0x30, 0x03,
    0x00, 0x00, 0x89, 0xC2, 0x8B, 0x45, 0xA4, 0x6A, 0x01, 0x8B, 0x7D, 0x80, 0x6B, 0xFF, 0x56, 0x01,
    0xF8, 0x05, 0x54, 0x10, 0x00, 0x00, 0x50, 0x8B, 0x02, 0x50, 0xE8, 0x41, 0xE9, 0xD4, 0xFF, 0x61,
    0xE9, 0x69, 0x88, 0xE5, 0xFF
    };
    std::vector<unsigned char> JmpToCodeCave = { //"Skullgirls.exe" + 191313
        0xE9, 0x38, 0x77, 0x1A, 0x00 };
};

int PalEdit::FindVectorIndexByID(int id) {
    for (int i = 0; i < PalEdit::Character_Vector.size(); i++) {
        if (PalEdit::Character_Vector[i].ID == id) {
            return i;
        }
    }
    return -1;
}

void PalEdit::Init() {
    static ULONGLONG nextDiscovery=0,nextPoll=0;
    static StandaloneSession::Snapshot previous;
    const auto now=GetTickCount64();
    // Cache a live process handle. Enumerating every Windows process is only needed
    // while disconnected, at most twice a second.
    if(s_SG_Process && WaitForSingleObject(s_SG_Process,0)==WAIT_OBJECT_0) {
        CloseOverlay();CloseHandle(s_SG_Process);s_SG_Process=nullptr;
        Character_Vector.clear();current_character_idx=-1;previous={};
        AutoPallete::ResetSession();bMatchStarted=bGameOpenned=false;++sessionGeneration;
        nextDiscovery=0;
    }
    if(!s_SG_Process) {
        if(now<nextDiscovery)return;
        nextDiscovery=now+500;
        s_ProcessId=Memory::FindProcessId(L"Skullgirls.exe");
        if(!s_ProcessId)return;
        s_BaseAddress=Memory::GetModuleBaseAddress(s_ProcessId,L"Skullgirls.exe");
        s_SG_Process=OpenProcess(PROCESS_QUERY_INFORMATION|PROCESS_VM_READ|PROCESS_VM_WRITE|PROCESS_VM_OPERATION|PROCESS_CREATE_THREAD|PROCESS_SUSPEND_RESUME|SYNCHRONIZE,FALSE,s_ProcessId);
        if(!s_SG_Process)return;
        try {OverlayEditor::Bind(s_SG_Process,s_BaseAddress);}
        catch(const std::exception& error) {
            PalleteFile::Status=error.what();CloseHandle(s_SG_Process);s_SG_Process=nullptr;return;
        }
        // Preserve the existing game's palette-selection patch.
        WriteProcessMemory(s_SG_Process,(LPVOID)(s_BaseAddress+0x338A50),PatchStuff::CodeCave.data(),PatchStuff::CodeCave.size(),nullptr);
        WriteProcessMemory(s_SG_Process,(LPVOID)(s_BaseAddress+0x191313),PatchStuff::JmpToCodeCave.data(),PatchStuff::JmpToCodeCave.size(),nullptr);
        bGameOpenned=true;nextPoll=0;
    }
    try {OverlayEditor::Tick();}catch(...){}
    if(now<nextPoll)return;
    nextPoll=now+33;
    try {
        const auto current=StandaloneSession::Capture(s_BaseAddress,[&](uint32_t address,void* out,size_t count) {
            SIZE_T read=0;
            if(!ReadProcessMemory(s_SG_Process,(LPCVOID)address,out,count,&read) || read!=count)throw std::runtime_error("Could not read match snapshot.");
        });
        if(!current.SameMatch(previous)) {
            OverlayEditor::ForgetMatch();OverlayControls::overlayDrafts.clear();ColorWheel::Close();
            Character_Vector.clear();current_character_idx=-1;AutoPallete::ResetSession();++sessionGeneration;
            bNODisplayChar=bNODisplayShadows=bDisplaySuperShadows=false;
        }
        previous=current;bMatchStarted=current.match;
        if(!current.match)return;
        if(Character_Vector.empty()) {
            for(int slot=0;slot<6;++slot) {
                const auto& fighter=current.fighters[slot];if(!fighter.actor)continue;
                Character c{};c.ID=slot;c.Char_Name=fighter.name;c.Current_Pallete_Num=fighter.number;
                c.Max_Pallete_Num=(int)OverlayEditor::Word(fighter.palette);
                OverlayEditor::SyncPaletteModel(c);Character_Vector.push_back(std::move(c));
            }
        } else for(auto& character:Character_Vector) {
            const int number=current.fighters[character.ID].number;
            if(character.Current_Pallete_Num!=number) {
                character.Current_Pallete_Num=number;
                if(character.ID==current_character_idx)Read_Character();
            }
        }
        AutoPallete::Tick();
    }catch(const std::exception& error) {
        PalleteFile::Status=error.what();bMatchStarted=false;
        Character_Vector.clear();current_character_idx=-1;previous={};AutoPallete::ResetSession();
    }
}

void PalEdit::Read_Character() {
    int index=FindVectorIndexByID(current_character_idx);
    if(index<0) return;
    try { OverlayEditor::SyncPaletteModel(Character_Vector[index]); }
    catch(const std::exception& error) { PalleteFile::Status=error.what(); }
}

void PalEdit::ChangePallete() {
    int VectorID = FindVectorIndexByID(current_character_idx);
    unsigned __int8 New_Pal = static_cast<unsigned __int8>(Character_Vector[VectorID].Current_Pallete_Num);
    Memory::WriteProcessMemoryWithOffsets(
        s_SG_Process,
        s_BaseAddress, {
        static_cast<uintptr_t>(AddressTable::Base_Adress()),
        static_cast<uintptr_t>(AddressTable::Offset_Character() + current_character_idx * 4),  // Приведение к нужному типу
        static_cast<uintptr_t>(AddressTable::Offset_CurrentPalette()),
        },
        New_Pal
        );
    // Palette colors and shader-feature masks have separate GPU caches.
    try { OverlayEditor::Refresh(); } catch(...) {}
}

bool PalEdit::ChangeColors(int start,const std::vector<unsigned int>& colors,const std::vector<unsigned int>& expected) {
    const int index=FindVectorIndexByID(current_character_idx);if(index<0)return false;
    auto& character=Character_Vector[index];
    try {
        const auto data=OverlayEditor::AppearanceData(character);
        if(start<1 || colors.empty() || size_t(start)+colors.size()>size_t(data.colorCount))throw std::runtime_error("Color edit is outside this palette.");
        OverlayEditor::Bytes bytes(colors.size()*4);memcpy(bytes.data(),colors.data(),bytes.size());
        OverlayEditor::Original owner{data.actor,data.palette,0,character.ID,{}};
        OverlayEditor::AppearanceTransaction(owner,[&] {
            if(OverlayEditor::Read(data.actor+0x330,1)[0]!=character.Current_Pallete_Num)throw std::runtime_error("Palette changed before applying colors.");
            const DWORD address=data.colors+4*start;const auto before=OverlayEditor::Read(address,bytes.size());
            if(!expected.empty() && (expected.size()!=colors.size() || memcmp(before.data(),expected.data(),before.size())!=0))
                throw std::runtime_error("Match colors changed outside this edit. Refresh or reload them before applying.");
            try {
                OverlayEditor::Write(address,bytes);
                if(OverlayEditor::Read(address,bytes.size())!=bytes)throw std::runtime_error("Color write verification failed.");
            }catch(...) {OverlayEditor::Write(address,before);throw;}
        });
        std::copy(colors.begin(),colors.end(),character.Character_Colors.begin()+start);
        return true;
    }catch(const std::exception& error){PalleteFile::Status=error.what();try{OverlayEditor::SyncPaletteModel(character);}catch(...){}return false;}
}
void PalEdit::ChangeColor(int index,__int32 color) {ChangeColors(index,{static_cast<unsigned int>(color)});}
void PalEdit::ChangeAllColors() {
    const int index=FindVectorIndexByID(current_character_idx);if(index<0)return;
    const auto& colors=Character_Vector[index].Character_Colors;
    if(colors.size()>1)ChangeColors(1,{colors.begin()+1,colors.end()});
}

void PalEdit::NODisplayChar() {
    static char MEM[] = {0x77, 0x20};
    if (bNODisplayChar) {
        
        const char NOPE[] = { 0x90, 0x90 };
        Memory::WriteProcessMemoryWithOffsets(
            s_SG_Process,
            s_BaseAddress, {
            static_cast<uintptr_t>(AddressTable::NEW_Base_Adress_DonotdisplayCHAR())  // Приведение к нужному типу
            },
            NOPE);

    }
    else {
        Memory::WriteProcessMemoryWithOffsets(
            s_SG_Process,
            s_BaseAddress, {
            static_cast<uintptr_t>(AddressTable::NEW_Base_Adress_DonotdisplayCHAR())  // Приведение к нужному типу
            },
            MEM);
    }
}

void PalEdit::NODisplayShadow() {
    static char MEM[] = {0x75, 0x20};
    if (bNODisplayShadows) {

        const char NOPE[] = { 0xEB, 0x1D };
        Memory::WriteProcessMemoryWithOffsets(
            s_SG_Process,
            s_BaseAddress, {
            static_cast<uintptr_t>(AddressTable::NEW_Base_Adress_DonotdisplaySHADOWS())  // Приведение к нужному типу
            },
            NOPE);

    }
    else {
        Memory::WriteProcessMemoryWithOffsets(
            s_SG_Process,
            s_BaseAddress, {
            static_cast<uintptr_t>(AddressTable::NEW_Base_Adress_DonotdisplaySHADOWS())  // Приведение к нужному типу
            },
            MEM);
    }
}

void PalEdit::DisplaySuperShadow() {
    static char MEM[6] = { 0x0F, 0x8B,0x22, 0x01, 0x00, 0x00 };
    if (bDisplaySuperShadows) {

        const char NOPE[] = { 0x90, 0x90,0x90,0x90,0x90,0x90, };
        Memory::WriteProcessMemoryWithOffsets(
            s_SG_Process,
            s_BaseAddress, {
            static_cast<uintptr_t>(AddressTable::NEW_Base_Adress_Display_SuperShadowforever())  // Приведение к нужному типу
            },
            NOPE);

    }
    else {
        Memory::WriteProcessMemoryWithOffsets(
            s_SG_Process,
            s_BaseAddress, {
            static_cast<uintptr_t>(AddressTable::NEW_Base_Adress_Display_SuperShadowforever())  // Приведение к нужному типу
            },
            MEM);
    }
}

void PalEdit::ChangeLineColor() {
    int VectorID = FindVectorIndexByID(current_character_idx);
    Memory::WriteProcessMemoryWithOffsets(
        s_SG_Process,
        s_BaseAddress, {
        static_cast<uintptr_t>(AddressTable::Base_Adress()),
        static_cast<uintptr_t>(AddressTable::Offset_Character() + current_character_idx * 4),  // Приведение к нужному типу
        static_cast<uintptr_t>(AddressTable::Offset_PaletteData()),
        static_cast<uintptr_t>(AddressTable::NEW_Offset_LineColor()),
        static_cast<uintptr_t>(4 * Character_Vector[VectorID].Current_Pallete_Num),
        },
        Character_Vector[VectorID].LineColor
        );
}
void PalEdit::ChangeSuperShadow1() {
    int VectorID = FindVectorIndexByID(current_character_idx);
    Memory::WriteProcessMemoryWithOffsets(
        s_SG_Process,
        s_BaseAddress, {
        static_cast<uintptr_t>(AddressTable::Base_Adress()),
        static_cast<uintptr_t>(AddressTable::Offset_Character() + current_character_idx * 4),  // Приведение к нужному типу
        static_cast<uintptr_t>(AddressTable::Offset_PaletteData()),
        static_cast<uintptr_t>(AddressTable::NEW_Offset_SuperShadow()),
        static_cast<uintptr_t>(4 * Character_Vector[VectorID].Current_Pallete_Num),
        0
        },
        Character_Vector[VectorID].SuperShadowColor1
    );
}
void PalEdit::ChangeSuperShadow2() {
    int VectorID = FindVectorIndexByID(current_character_idx);
    Memory::WriteProcessMemoryWithOffsets(
        s_SG_Process,
        s_BaseAddress, {
        static_cast<uintptr_t>(AddressTable::Base_Adress()),
        static_cast<uintptr_t>(AddressTable::Offset_Character() + current_character_idx * 4),  // Приведение к нужному типу
        static_cast<uintptr_t>(AddressTable::Offset_PaletteData()),
        static_cast<uintptr_t>(AddressTable::NEW_Offset_SuperShadow()),
        static_cast<uintptr_t>(4 * Character_Vector[VectorID].Current_Pallete_Num),
        4
        },
        Character_Vector[VectorID].SuperShadowColor2
    );
}

void PalEdit::UpdateAllCharacters() {
    for (Character currentChar : PalEdit::Character_Vector) {
        current_character_idx = currentChar.ID;
        PalEdit::ChangeAllColors();
        PalEdit::ChangeLineColor();
        PalEdit::ChangeSuperShadow1();
        PalEdit::ChangeSuperShadow2();
        PalEdit::Read_Character();
    }
    current_character_idx = -1;
}



