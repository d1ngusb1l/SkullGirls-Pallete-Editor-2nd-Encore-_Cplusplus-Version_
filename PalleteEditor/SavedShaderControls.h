#pragma once
#include <tuple>
// Metadata-only controls: these settings round-trip through the shared .pal model.
// Drawing them in the game requires the DLL's render hooks.
namespace SavedShaderControls {
inline std::string Status;
inline auto DraftKey(const Character& c){return std::tuple<unsigned long long,int,int>{PalEdit::sessionGeneration,c.ID,c.Current_Pallete_Num};}
void DrawSuperShadow(const Character& c) {
    if(!ImGui::CollapsingHeader("Super shadow trail"))return;
    static std::tuple<unsigned long long,int,int> key{0,-1,-1};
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
    if(ImGui::Button("Store trail settings")) {
        try {OverlayEditor::SetSuperShadow(c,draft);Status="Super-shadow trail settings stored for the DLL.";}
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
        std::string summary="Stored: "+(applied->texture.empty()?std::string("hue only"):applied->texture);
        if(!applied->texture.empty())summary+=applied->blend?", texture colors":", multiplied";
        if(applied->tintBand)summary+=", recolored (row "+std::to_string(applied->tintBand)+")";
        if(applied->hueDegrees || applied->hueSpeed)summary+=", hue "+std::to_string(applied->hueDegrees)+" deg at "+std::to_string(applied->hueSpeed)+" deg/s";
        ImGui::TextWrapped("%s",summary.c_str());
    } else ImGui::TextDisabled("No trail effect on this palette.");
    if(changed && applied)ImGui::TextDisabled("Unstored changes.");
}
// Line effects: texture, rainbow, opacity and pulse on the fighter's line art. Staged until Apply.
void DrawLineEffects(const Character& c) {
    if(!ImGui::CollapsingHeader("Line effects"))return;
    static std::tuple<unsigned long long,int,int> key{0,-1,-1};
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
    if(ImGui::Button("Store line settings")) {
        try {
            if(target.empty())OverlayEditor::SetLineEffects(c,draft);else OverlayEditor::SetRuleLineEffects(c,target,draft);
            Status=target.empty()?"Line settings stored for the DLL.":"Rule line settings stored for the DLL.";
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
        std::string summary="Stored:";
        if(!applied->texture.empty())summary+=" "+applied->texture+" "+std::to_string(applied->textureStrength)+"%,";
        if(applied->rainbow)summary+=" rainbow "+std::to_string(applied->rainbow)+"%,";
        if(applied->opacity!=100)summary+=" opacity "+std::to_string(applied->opacity)+"%,";
        if(applied->pulse)summary+=" pulse "+std::to_string(applied->pulse)+"%,";
        summary.pop_back();
        ImGui::TextWrapped("%s",summary.c_str());

    } else ImGui::TextDisabled(target.empty()?"No base line effect on this palette.":"No line effect for this rule.");
    if(changed && applied)ImGui::TextDisabled("Unstored changes.");
}
inline void Draw(const Character& c) {
    if(!ImGui::CollapsingHeader("DLL shader settings (saved only)"))return;
    ImGui::TextWrapped("These settings are saved in the palette for the in-game DLL. The standalone EXE cannot draw the custom line and trail shaders.");
    if(!Status.empty())ImGui::TextWrapped("%s",Status.c_str());
    ImGui::PushID("SavedTrail");DrawSuperShadow(c);ImGui::PopID();
    ImGui::PushID("SavedLines");DrawLineEffects(c);ImGui::PopID();
}
}
