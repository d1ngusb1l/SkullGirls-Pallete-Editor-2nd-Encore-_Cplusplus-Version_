#pragma once
// Section headers that read as headers rather than buttons: larger bright text on a neutral
// band with an accent edge (buttons are filled with the accent color), space above and
// indented contents. Shared by the standalone and in-game editors.
namespace SectionUi {
inline ImVec4 Accent() {return ImGui::GetStyle().Colors[ImGuiCol_CheckMark];}
inline ImVec4 WithAlpha(ImVec4 color,float alpha) {color.w=alpha;return color;}
inline float IndentWidth() {return ImGui::GetFontSize()*0.75f;}
// A collapsible top-level section. Its contents are indented until the object goes out of scope.
class Section {
    bool open=false;
    float indent=0;
public:
    explicit Section(const char* label,ImGuiTreeNodeFlags flags=0) {
        // Moving the cursor is not an item, so a caller's SetNextItemOpen still reaches the header.
        ImGui::SetCursorPosY(ImGui::GetCursorPosY()+ImGui::GetFontSize()*0.5f);
        const ImVec4 text=ImGui::GetStyle().Colors[ImGuiCol_Text];
        ImGui::PushStyleColor(ImGuiCol_Header,WithAlpha(text,0.07f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered,WithAlpha(text,0.13f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,WithAlpha(text,0.18f));
        ImGui::PushStyleColor(ImGuiCol_Text,WithAlpha(text,1.0f));
        ImGui::PushFont(nullptr,ImGui::GetStyle().FontSizeBase*1.10f);
        open=ImGui::CollapsingHeader(label,flags);
        ImGui::PopFont();ImGui::PopStyleColor(4);
        const ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(min,ImVec2(min.x+4,max.y),ImGui::GetColorU32(Accent()));
        draw->AddLine(ImVec2(min.x,max.y),max,ImGui::GetColorU32(WithAlpha(Accent(),0.7f)),1.5f);
        if(open){indent=IndentWidth();ImGui::Indent(indent);}
    }
    ~Section() {if(open){ImGui::Unindent(indent);ImGui::Spacing();}}
    Section(const Section&)=delete;
    Section& operator=(const Section&)=delete;
    explicit operator bool() const {return open;}
};
// A titled divider inside a section, such as When and Then in a rule.
inline void Title(const char* label) {
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()+ImGui::GetFontSize()*0.35f);
    ImGui::PushStyleColor(ImGuiCol_Text,Accent());
    ImGui::PushStyleColor(ImGuiCol_Separator,WithAlpha(Accent(),0.8f));
    ImGui::PushStyleVar(ImGuiStyleVar_SeparatorTextBorderSize,2.0f);
    ImGui::PushFont(nullptr,ImGui::GetStyle().FontSizeBase*1.04f);
    ImGui::SeparatorText(label);
    ImGui::PopFont();ImGui::PopStyleVar();ImGui::PopStyleColor(2);
}
}
