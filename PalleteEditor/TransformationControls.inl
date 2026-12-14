inline TransformSettings transformDraft;
inline std::string transformStatus;
inline void SelectTransformationPalette(const Character& c) {
    transformDraft=TransformSettings{};
    transformDraft.activationTag="SUPER"; transformDraft.mode=TransformMode::Automatic;
    auto data=AppearanceData(c); auto found=colorAssignments.find(ColorLinkAddress(c,data));
    if(found!=colorAssignments.end()) {
        colorLinks=found->second.staticLinks; linkShadeMask=found->second.staticMask;
        if(!found->second.transformations.empty()) transformDraft=found->second.transformations.front();
    }
    transformStatus.clear();
}
inline nlohmann::json TransformationPreset(const Character& c,const TransformSettings& settings) {
    ValidateTransformation(c,AppearanceData(c),settings);
    if(settings.hypeLevel>=0 || !settings.moveId.empty() || !settings.resourceId.empty() || Combined(settings) || settings.stat)throw std::runtime_error("Typed predicates require a .pal save; legacy presets cannot represent them.");
    if(settings.trail || settings.outline)throw std::runtime_error("Trail and outline rules require a .pal save.");
    if(!settings.fills.empty())throw std::runtime_error("Set colors require a .pal save; legacy presets cannot represent them.");
    return {{"version",2},{"character",c.Char_Name},{"trigger",settings.activationTag.empty()?TransformTrigger(c):"tag:"+settings.activationTag},{"activationTag",settings.activationTag},
            {"previewMode",(int)settings.mode},{"links",settings.links},{"shadeMask",settings.shadeMask}};
}
inline TransformSettings ReadTransformationPreset(const Character& c,const nlohmann::json& j) {
    if(j.contains("predicate"))throw std::runtime_error("Resource predicates require a V4 .pal file.");
    if((j.at("version")!=1 && j.at("version")!=2) || j.at("character")!=c.Char_Name) throw std::runtime_error("Preset version or character does not match.");
    TransformSettings settings; settings.activationTag=j.value("activationTag",std::string{}); settings.links=j.at("links").get<std::map<int,int>>();
    settings.shadeMask=j.at("shadeMask"); int mode=j.at("previewMode"); settings.mode=(TransformMode)mode;
    if(mode<0 || mode>2) throw std::runtime_error("Invalid preview mode.");
    if(settings.mode==TransformMode::Automatic && j.at("trigger")!=(settings.activationTag.empty()?TransformTrigger(c):"tag:"+settings.activationTag))
        throw std::runtime_error("Automatic trigger does not match this character and palette.");
    ValidateTransformation(c,AppearanceData(c),settings); return settings;
}
inline float ruleFillTint[3]{1.0f,0.3f,0.3f};
// Palette colors are 0xAARRGGBB; fills keep each color's alpha.
inline void ColorToFloats(uint32_t value,float out[3]){out[0]=((value>>16)&255)/255.0f;out[1]=((value>>8)&255)/255.0f;out[2]=(value&255)/255.0f;}
inline uint32_t FloatsToColor(const float rgb[3],uint32_t alphaFrom) {
    auto channel=[](float v){return (uint32_t)std::lround(std::clamp(v,0.0f,1.0f)*255.0f);};
    return (alphaFrom&0xff000000u)|(channel(rgb[0])<<16)|(channel(rgb[1])<<8)|channel(rgb[2]);
}
inline std::vector<uint32_t> GroupColors(const AppearanceContext& data,int band) {
    CheckAppearanceBand(data,band);const auto& group=data.groups[band];
    const auto bytes=Read(data.colors+4*group.start,4*group.count);std::vector<uint32_t> colors(group.count);
    memcpy(colors.data(),bytes.data(),bytes.size());return colors;
}
// Hue and saturation from one color; each original color keeps its brightness, so shading survives.
inline std::vector<uint32_t> RecolorFromOne(const std::vector<uint32_t>& colors,const float rgb[3]) {
    float h=0,s=0,v=0;ImGui::ColorConvertRGBtoHSV(rgb[0],rgb[1],rgb[2],h,s,v);
    std::vector<uint32_t> result;
    for(auto color:colors) {
        float c[3];ColorToFloats(color,c);float oh=0,os=0,ov=0;ImGui::ColorConvertRGBtoHSV(c[0],c[1],c[2],oh,os,ov);
        float out[3];ImGui::ColorConvertHSVtoRGB(h,s,ov,out[0],out[1],out[2]);result.push_back(FloatsToColor(out,color));
    }
    return result;
}
// The rule's "Set colors" groups: each shows its own colors while the rule is active.
inline void DrawFillStudio(const std::string& label,std::vector<uint32_t>& colors,const std::vector<uint32_t>& current) {
    if(colors.empty())return;
    struct Session {
        std::vector<uint32_t> source;
        int selected=0,effect=0;
        float hue=0,sat=0,value=0;
        bool linked=true;
        std::vector<uint32_t> Preview() const {
            auto result=source;
            for(int i=0;i<(int)result.size();++i)if(linked || selected==i)
                result[i]=PaletteRamp::Effect(PaletteRamp::Adjust(source[i],hue/360,sat,value),effect);
            return result;
        }
        void Bake() {source=Preview();hue=sat=value=0;effect=0;}
    };
    static Session edit;
    if(ImGui::SmallButton("Edit...")) {
        edit=Session{colors};
        ImGui::OpenPopup("Fill studio");
    }
    if(!ImGui::BeginPopup("Fill studio"))return;
    ImGui::Text("Color Studio | %s",label.c_str());
    ImGui::TextDisabled("Select a swatch to edit. Effects follow wheel adjustments.");
    const auto preview=edit.Preview();
    for(int i=0;i<(int)preview.size();++i) {
        if(i%8)ImGui::SameLine();
        float rgb[3];ColorToFloats(preview[i],rgb);
        ImGui::PushID(i);
        if(ImGui::ColorButton("##preview",ImVec4(rgb[0],rgb[1],rgb[2],1))) {
            edit.Bake();edit.selected=i;
        }
        ImGui::PopID();
    }
    ImGui::Text("Swatch %d",edit.selected+1);ImGui::SameLine();
    bool linked=edit.linked;
    if(ImGui::Checkbox("Link whole group",&linked)){edit.Bake();edit.linked=linked;}
    ImGui::PushItemWidth(220);
    auto anchor=PaletteRamp::Decode(edit.source[edit.selected]);
    float hsv[]={PaletteRamp::Wrap(anchor.h+edit.hue/360),PaletteRamp::Shift(anchor.s,edit.sat),PaletteRamp::Shift(anchor.v,edit.value)};
    if(ImGui::ColorPicker3("##wheel",hsv,ImGuiColorEditFlags_InputHSV|ImGuiColorEditFlags_PickerHueWheel|ImGuiColorEditFlags_NoSidePreview|ImGuiColorEditFlags_NoInputs)) {
        edit.hue=360*PaletteRamp::HueDelta(anchor.h,hsv[0]);
        edit.sat=PaletteRamp::ShiftTo(anchor.s,hsv[1]);
        edit.value=PaletteRamp::ShiftTo(anchor.v,hsv[2]);
    }
    ImGui::SliderFloat("Hue shift",&edit.hue,-180,180,"%.0f deg");
    ImGui::SliderFloat("Saturation",&edit.sat,-1,1);
    ImGui::SliderFloat("Brightness",&edit.value,-1,1);
    ImGui::Combo("Effects",&edit.effect,"None\0Desaturate\0Invert RGB\0Complementary hue\0");
    ImGui::PopItemWidth();
    ImGui::ColorEdit3("##tint",ruleFillTint,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel);ImGui::SameLine();
    if(ImGui::Button("Recolor from this color")){edit.source=RecolorFromOne(edit.Preview(),ruleFillTint);edit.hue=edit.sat=edit.value=0;edit.effect=0;}
    ImGui::SetItemTooltip("Uses this color's hue and saturation and keeps each color's brightness.");
    ImGui::SameLine();if(ImGui::Button("Start from current colors") && !current.empty())edit=Session{current};
    if(ImGui::Button("Stage colors")){colors=edit.Preview();ImGui::CloseCurrentPopup();}
    ImGui::SameLine();if(ImGui::Button("Reset"))edit=Session{colors};
    ImGui::SameLine();if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();
    ImGui::TextDisabled("Use Apply rules to commit staged colors.");
    ImGui::EndPopup();
}
inline void CommitRuleDraft(const Character& c,const AppearanceContext& data,const ColorAssignment& assignment);
// Numeric battle-stat condition: stat, whose, comparison and number. Returns true when edited.
inline bool DrawStatConditionEditor(PaletteData::StatCondition& draft) {
    bool changed=false;
    auto stat=PaletteData::FindBattleStat(draft.stat);
    if(!stat){draft=PaletteData::StatCondition{"hp","self","<=",30};stat=PaletteData::FindBattleStat(draft.stat);changed=true;}
    if(ImGui::BeginCombo("Stat",stat->label)) {
        for(const auto& entry:PaletteData::BattleStats())if(ImGui::Selectable(entry.label,draft.stat==entry.id) && draft.stat!=entry.id) {
            draft.stat=entry.id;draft.value=std::clamp(draft.value*entry.scale/stat->scale,entry.minimum,entry.maximum);changed=true;
        }
        ImGui::EndCombo();
    }
    stat=PaletteData::FindBattleStat(draft.stat);
    if(ImGui::BeginCombo("Whose",draft.subject=="self"?stat->selfLabel:stat->opponentLabel)) {
        if(ImGui::Selectable(stat->selfLabel,draft.subject=="self")){draft.subject="self";changed=true;}
        if(ImGui::Selectable(stat->opponentLabel,draft.subject=="opponent")){draft.subject="opponent";changed=true;}
        ImGui::EndCombo();
    }
    if(ImGui::BeginCombo("Comparison",draft.compare.c_str())) {
        for(const auto& compare:PaletteData::StatComparisons())if(ImGui::Selectable(compare.c_str(),draft.compare==compare)){draft.compare=compare;changed=true;}
        ImGui::EndCombo();
    }
    const std::string format=std::string(stat->scale==1?"%.0f ":"%.1f ")+stat->unit;
    float shown=(float)draft.value/stat->scale;
    if(ImGui::InputFloat("Value",&shown,stat->scale==1?1.f:0.5f,stat->scale==1?10.f:1.f,format.c_str())) {
        draft.value=std::clamp((int)std::lround(shown*stat->scale),stat->minimum,stat->maximum);changed=true;
    }
    ImGui::TextWrapped("%s",stat->note);
    try{PaletteData::ValidateStatCondition(draft);}catch(const std::exception& e){ImGui::TextDisabled("%s",e.what());}
    return changed;
}
// Rule editor: a list of rules, then the selected rule as "When" (conditions) and "Then"
// (what changes). Mouse-first: nothing here reads keys or moves keyboard focus, because
// players keep the keyboard for the game while the in-game editor is open.
// One staged collection per current target; no writes until Apply rules.
inline std::vector<TransformSettings> ruleDraft,ruleObserved;
inline DWORD ruleActor=0,rulePalette=0;
inline int rulePaletteNumber=-1,ruleIndex=0;
inline unsigned long long ruleDraftGeneration=0;
inline bool ruleShowAll=false;
inline std::string ruleNotice; // why the last pick did not apply
inline char rulePickerQuery[64]{};
inline int rulePickerCategory=0;
inline const char* ruleMoveCategories[]={"All","Normal","Special","Super","Throw","Attack"};
// Which chip list the open picker edits, and which chip it replaces (-1 adds, -2 primary).
enum class PickList {When,Start,Stop};
inline PickList rulePickList=PickList::When;
inline int rulePickIndex=-1;
inline ImGuiID rulePickerId=0; // taken where the picker is drawn, so chips can open it from inside their own ID scope
constexpr int kAddChip=-1000;
inline const std::vector<RuleEditor::TagName>& RuleTags() {
    static const auto tags=[]{std::vector<RuleEditor::TagName> out;for(const auto& entry:nativeTriggers)out.push_back({entry.tag,entry.label});return out;}();
    return tags;
}
inline std::string GroupLabel(const AppearanceContext& data,int band) {
    return band>=0 && band<(int)data.groups.size() && !data.groups[band].label.empty()?data.groups[band].label:"Group "+std::to_string(band);
}
inline void RuleHelp(const char* text) {
    ImGui::SameLine();ImGui::TextDisabled("(?)");
    if(ImGui::BeginItemTooltip()){ImGui::PushTextWrapPos(ImGui::GetFontSize()*28);ImGui::TextUnformatted(text);ImGui::PopTextWrapPos();ImGui::EndTooltip();}
}
inline void WrappedTooltip(const std::string& text) {
    if(text.empty() || !ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip|ImGuiHoveredFlags_AllowWhenDisabled))return;
    ImGui::BeginTooltip();ImGui::PushTextWrapPos(ImGui::GetFontSize()*28);ImGui::TextUnformatted(text.c_str());ImGui::PopTextWrapPos();ImGui::EndTooltip();
}
// Keeps a row of buttons inside the available width, wrapping when the next one won't fit.
struct FlowRow {
    float right;bool first=true;
    FlowRow():right(ImGui::GetCursorScreenPos().x+ImGui::GetContentRegionAvail().x){}
    void Next(float width) {
        if(!first && ImGui::GetItemRectMax().x+ImGui::GetStyle().ItemSpacing.x+width<=right)ImGui::SameLine();
        first=false;
    }
};
inline float ButtonWidth(const std::string& label) {return ImGui::CalcTextSize(label.c_str(),nullptr,true).x+2*ImGui::GetStyle().FramePadding.x;}
inline void OpenConditionPicker(PickList list,int index) {
    rulePickList=list;rulePickIndex=index;rulePickerQuery[0]=0;rulePickerCategory=0;
    ImGui::OpenPopup(rulePickerId);
}
// Live value and notes for one condition, shown when hovering its chip.
inline std::string ConditionNote(const Character& c,const AppearanceContext& data,const PaletteData::Condition& condition) {
    if(condition.stat)return ReadStatProvider(c,data,*condition.stat).message;
    if(!condition.tag.empty())return "Follows the game's own animation tags. Check it on your fighter.";
    if(condition.hypeLevel>=0)return "Completed Hype amount only. Fractional progress stays in the lower level.\nNow: "+ReadHypeProvider(c,data).message;
    if(const auto misc=PaletteData::FindMiscMoveCondition(condition.moveId))return misc->note;
    if(const auto move=PaletteData::FindCharacterMove(condition.moveId)) {
        if(move->contextual)return moveContextHooks.status?moveContextHooks.status(c.ID):RuleEditor::kInGameOnly;
        return "Active during this move's animations.";
    }
    if(const auto resource=PaletteData::FindCharacterResource(condition.resourceId))return std::string(resource->note)+"\nNow: "+ReadResourceProvider(c,data,resource->id).message;
    return {};
}
// Draws the picker if open. Returns the option clicked, if any.
inline std::optional<RuleEditor::Option> DrawConditionPicker(const Character& c) {
    std::optional<RuleEditor::Option> picked;
    if(!ImGui::BeginPopup("Choose condition"))return picked;
    const auto slot=rulePickList==PickList::When?RuleEditor::Slot::When:rulePickList==PickList::Start?RuleEditor::Slot::ToggleStart:RuleEditor::Slot::ToggleStop;
    const auto options=RuleEditor::Catalog(c.Char_Name,RuleTags(),ContextSupported(),slot);
    ImGui::TextUnformatted(slot==RuleEditor::Slot::When?"Choose a condition":slot==RuleEditor::Slot::ToggleStart?"Turn on when":"Turn off when");
    ImGui::SetNextItemWidth(360);
    ImGui::InputTextWithHint("##search","Click here to search",rulePickerQuery,sizeof(rulePickerQuery));
    const bool hasMoves=std::any_of(options.begin(),options.end(),[](const auto& o){return o.section=="Moves";});
    if(hasMoves) {
        ImGui::TextDisabled("Moves:");
        for(int i=0;i<6;++i){ImGui::SameLine();ImGui::RadioButton(ruleMoveCategories[i],&rulePickerCategory,i);}
    }
    const std::string category=rulePickerCategory?ruleMoveCategories[rulePickerCategory]:"";
    if(ImGui::BeginChild("##options",ImVec2(360,300),ImGuiChildFlags_Borders)) {
        std::string section;bool any=false;
        for(const auto& option:options) {
            if(!RuleEditor::Matches(option,rulePickerQuery,category))continue;
            if(option.section!=section){section=option.section;ImGui::SeparatorText(section.c_str());}
            any=true;
            ImGui::BeginDisabled(option.disabled);
            const std::string label=option.label+(option.disabled?"  (in-game only)":"")+"##"+option.section+option.label;
            if(ImGui::Selectable(label.c_str()))picked=option;
            ImGui::EndDisabled();
            if(option.disabled)WrappedTooltip(option.reason);
        }
        if(!any)ImGui::TextDisabled("Nothing matches. Clear the search or pick another move type.");
    }
    ImGui::EndChild();
    if(ImGui::Button("Close"))ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    return picked;
}
// One editable chip list for toggle start/stop. At least one condition stays in each list.
inline void DrawToggleList(const Character& c,const AppearanceContext& data,PickList which,std::vector<PaletteData::Condition>& list) {
    ImGui::PushID((int)which);
    FlowRow row;int erase=-1;
    for(int i=0;i<(int)list.size();++i) {
        ImGui::PushID(i);
        const auto label=RuleEditor::ConditionText(list[i],RuleTags());
        row.Next(ButtonWidth(label)+(list.size()>1?ButtonWidth("x")+4:0));
        if(ImGui::Button(label.c_str())) {
            if(list[i].stat)ImGui::OpenPopup("Edit toggle stat");
            else OpenConditionPicker(which,i);
        }
        if(list[i].stat && ImGui::BeginPopup("Edit toggle stat")) {
            auto edited=*list[i].stat;
            if(DrawStatConditionEditor(edited))list[i].stat=edited;
            ImGui::TextWrapped("%s",ReadStatProvider(c,data,*list[i].stat).message.c_str());
            const bool replace=ImGui::Button("Use a different condition");ImGui::SameLine();
            if(ImGui::Button("Done") || replace)ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            if(replace)OpenConditionPicker(which,i);
        }
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))WrappedTooltip(ConditionNote(c,data,list[i])+"\nClick to change.");
        if(list.size()>1){ImGui::SameLine(0,4);if(ImGui::SmallButton("x"))erase=i;ImGui::SetItemTooltip("Remove");}
        ImGui::PopID();
    }
    if(erase>=0)list.erase(list.begin()+erase);
    if(list.size()<PaletteData::MaxRuleConditions) {
        const char* add=list.empty()?"+ Add condition":"+ and...";
        row.Next(ButtonWidth(add));
        if(ImGui::Button(add))OpenConditionPicker(which,kAddChip);
    }
    ImGui::PopID();
}
inline void DrawWhenRow(const Character& c,const AppearanceContext& data,TransformSettings& rule) {
    FlowRow row;int erase=-2;
    const auto chips=RuleEditor::WhenChips(rule,RuleTags());
    for(const auto& chip:chips) {
        ImGui::PushID(chip.index);
        const bool removable=RuleEditor::CanRemoveChip(rule,chip);
        row.Next(ButtonWidth(chip.label)+(removable?ButtonWidth("x")+4:0));
        if(ImGui::Button(chip.label.c_str())) {
            if(chip.stat)ImGui::OpenPopup("Edit stat");
            else OpenConditionPicker(PickList::When,chip.index<0?-2:chip.index);
        }
        std::string note;
        if(!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)){}
        else if(chip.legacy)note="The trigger this character used before rules existed. Click to pick a condition instead.";
        else if(chip.stat && rule.stat) {
            const auto stat=PaletteData::FindBattleStat(rule.stat->stat);
            note=std::string(stat?stat->note:"")+"\nNow: "+ReadStatProvider(c,data,*rule.stat).message+"\nClick to change the comparison.";
        } else {
            const auto condition=chip.index<0?RuleEditor::PrimaryAsCondition(rule):std::optional<PaletteData::Condition>(rule.conditions[chip.index]);
            if(condition)note=ConditionNote(c,data,*condition)+"\nClick to change.";
        }
        WrappedTooltip(note);
        if(chip.stat && ImGui::BeginPopup("Edit stat")) {
            auto edited=*rule.stat;if(DrawStatConditionEditor(edited))rule.stat=edited;
            ImGui::TextWrapped("%s",ReadStatProvider(c,data,*rule.stat).message.c_str());
            bool replace=ImGui::Button("Use a different condition");ImGui::SameLine();
            if(ImGui::Button("Done") || replace)ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            if(replace)OpenConditionPicker(PickList::When,-2);
        }
        if(removable){ImGui::SameLine(0,4);if(ImGui::SmallButton("x"))erase=chip.index;ImGui::SetItemTooltip("Remove this condition");}
        ImGui::PopID();
        if(chip.index<0 && chips.size()>1){ImGui::SameLine();ImGui::TextDisabled("and");}
    }
    if(erase!=-2){RuleEditor::RemoveChip(rule,erase);ruleNotice.clear();}
    const bool legacy=RuleEditor::LegacyTrigger(rule);
    if(!legacy && RuleEditor::ChipCount(rule)<(int)PaletteData::MaxRuleConditions+1) {
        const char* add=chips.empty()?"+ Add condition":"+ and...";
        row.Next(ButtonWidth(add));
        if(ImGui::Button(add))OpenConditionPicker(PickList::When,kAddChip);
        if(!chips.empty())ImGui::SetItemTooltip("Add a condition that must also hold.");
    }
}
// Applies a picker choice to the chip list it was opened for.
inline void ApplyPick(TransformSettings& rule,const RuleEditor::Option& option) {
    std::string error;
    if(rulePickList==PickList::When) {
        if(rulePickIndex==kAddChip)error=RuleEditor::AddChip(rule,option);
        else error=RuleEditor::ReplaceChip(rule,rulePickIndex==-2?-1:rulePickIndex,option);
        if(error.empty())rule.mode=TransformMode::Automatic;
    } else if(rule.toggle) {
        auto& list=rulePickList==PickList::Start?rule.toggle->start:rule.toggle->stop;
        auto copy=list;
        if(rulePickIndex>=0 && rulePickIndex<(int)copy.size())copy.erase(copy.begin()+rulePickIndex);
        error=RuleEditor::AddToggleCondition(copy,option);
        if(error.empty()) {
            if(rulePickIndex>=0 && rulePickIndex<(int)list.size()){std::rotate(copy.begin()+rulePickIndex,copy.end()-1,copy.end());}
            list=copy;
        }
    }
    ruleNotice=error;
}
inline void DrawWhen(const Character& c,const AppearanceContext& data,TransformSettings& rule) {
    SectionUi::Title("When");
    rulePickerId=ImGui::GetID("Choose condition");
    int mode=rule.toggle?1:0;
    if(ImGui::RadioButton("While these hold",&mode,0) && rule.toggle){RuleEditor::SetToggle(rule,false);rule.mode=TransformMode::Automatic;ruleNotice=rule.toggle?"Keep one battle stat in Turn on when before switching modes.":"";}
    ImGui::SameLine();
    ImGui::BeginDisabled(!rule.toggle && !ContextSupported());
    if(ImGui::RadioButton("Toggle on and off",&mode,1) && !rule.toggle){RuleEditor::SetToggle(rule,true);rule.mode=TransformMode::Automatic;ruleNotice.clear();}
    ImGui::EndDisabled();
    WrappedTooltip(ContextSupported()?"Turns on when one set of conditions holds and stays on until another set holds.":"Toggles need the in-game (DLL) editor.");
    if(rule.toggle) {
        ImGui::TextUnformatted("Turn on when");DrawToggleList(c,data,PickList::Start,rule.toggle->start);
        ImGui::TextUnformatted("Turn off when");RuleHelp("If both lists hold at once, off wins.");
        DrawToggleList(c,data,PickList::Stop,rule.toggle->stop);
        ImGui::TextUnformatted("Only while (optional)");RuleHelp("Leave empty to show the colors whenever the toggle is on.");
        DrawWhenRow(c,data,rule);
        if(rule.toggle->start.empty() || rule.toggle->stop.empty())ImGui::TextDisabled("Add a condition to turn on and one to turn off.");
    } else DrawWhenRow(c,data,rule);
    if(auto picked=DrawConditionPicker(c))ApplyPick(rule,*picked);
    if(!ruleNotice.empty())ImGui::TextColored(ImVec4(1.0f,0.75f,0.3f,1.0f),"%s",ruleNotice.c_str());
    if(Combined(rule))rule.mode=TransformMode::Automatic;
}
inline void DrawSwatches(const std::vector<uint32_t>& colors) {
    for(size_t i=0;i<colors.size() && i<8;++i) {
        ImGui::SameLine(0,i?2:8);float rgb[3];ColorToFloats(colors[i],rgb);
        ImGui::ColorButton(("##s"+std::to_string(i)).c_str(),ImVec4(rgb[0],rgb[1],rgb[2],1),ImGuiColorEditFlags_NoTooltip|ImGuiColorEditFlags_NoBorder,ImVec2(ImGui::GetFrameHeight()*0.6f,ImGui::GetFrameHeight()));
    }
    if(colors.size()>8){ImGui::SameLine(0,4);ImGui::TextDisabled("+%d",(int)colors.size()-8);}
}
inline void DrawThen(const Character& c,const AppearanceContext& data,TransformSettings& rule,const std::set<int>& sourceBands) {
    SectionUi::Title("Then");
    const auto groups=RuleEditor::ChangedGroups(rule);
    auto inScope=[&](int band){return sourceBands.empty() || sourceBands.count(band)!=0;};
    int erase=-1,shown=0;
    for(int band:groups) {
        if(!inScope(band))continue;
        ++shown;ImGui::PushID(band);
        ImGui::AlignTextToFramePadding();ImGui::TextUnformatted(GroupLabel(data,band).c_str());ImGui::SameLine(140);
        const bool own=rule.fills.count(band)!=0;
        const int from=own?0:rule.links.at(band);
        const std::string preview=own?"Own colors":"Copy colors from: "+GroupLabel(data,from);
        ImGui::SetNextItemWidth(230);
        if(ImGui::BeginCombo("##how",preview.c_str())) {
            if(ImGui::Selectable("Own colors",own) && !own){rule.links.erase(band);rule.fills[band]=GroupColors(data,band);}
            ImGui::SetItemTooltip("Give this group its own colors while the rule is active.");
            for(const auto& group:data.groups)if(group.band && group.count && group.band!=band)
                if(ImGui::Selectable(("Copy colors from: "+group.label+"##"+std::to_string(group.band)).c_str(),!own && from==group.band)) {
                    rule.links[band]=group.band;rule.fills.erase(band);rule.fillShaders.erase(band);
                }
            ImGui::EndCombo();
        }
        if(rule.fills.count(band)) {
            auto& colors=rule.fills[band];
            DrawSwatches(colors);ImGui::SameLine();
            ImGui::PushID(rule.id.c_str());ImGui::PushID((int)ruleActor);ImGui::PushID((int)rulePalette);ImGui::PushID(rulePaletteNumber);ImGui::PushID((int)ruleDraftGeneration);
            std::vector<uint32_t> current;try{current=GroupColors(data,band);}catch(...){}
            DrawFillStudio(GroupLabel(data,band),colors,current);
            ImGui::PopID();ImGui::PopID();ImGui::PopID();ImGui::PopID();ImGui::PopID();
            // The shader belongs to this group's own colors, so it sits on the same row.
            const char* shaders[]={"Shader: Off","Shader: Primary","Shader: Secondary"};
            const int shader=rule.fillShaders.count(band)?std::clamp(rule.fillShaders.at(band),0,2):0;
            ImGui::SameLine();ImGui::SetNextItemWidth(ImGui::CalcTextSize(shaders[2]).x+ImGui::GetFrameHeight()+2*ImGui::GetStyle().FramePadding.x);
            if(ImGui::BeginCombo("##shader",shaders[shader])) {
                for(int i=0;i<3;++i)if(ImGui::Selectable(shaders[i]+8,shader==i)){if(i)rule.fillShaders[band]=i;else rule.fillShaders.erase(band);}
                ImGui::EndCombo();
            }
            WrappedTooltip("Draws this group's own colors with the applied primary or secondary overlay texture while the rule is active.");
        } else if(rule.links.count(band)) {
            try{DrawSwatches(GroupColors(data,rule.links.at(band)));}catch(...){}
        }
        ImGui::SameLine();if(ImGui::SmallButton("x"))erase=band;
        ImGui::SetItemTooltip("Stop changing this group");
        ImGui::PopID();
    }
    if(erase!=-1){rule.links.erase(erase);rule.fills.erase(erase);rule.fillShaders.erase(erase);}
    if(!shown)ImGui::TextDisabled(sourceBands.empty()?"Choose a group to change.":"This rule doesn't change this group yet.");
    const int outside=(int)std::count_if(groups.begin(),groups.end(),[&](int band){return !inScope(band);});
    if(outside)ImGui::TextDisabled("Also changes %d other group%s. Edit those in the Advanced tab.",outside,outside==1?"":"s");
    ImGui::SetNextItemWidth(230);
    if(ImGui::BeginCombo("##addGroup","+ Change a group",ImGuiComboFlags_HeightLarge)) {
        for(const auto& group:data.groups)if(group.band && group.count && inScope(group.band) && !groups.count(group.band))
            if(ImGui::Selectable((group.label+"##"+std::to_string(group.band)).c_str())) {
                int from=0;
                for(const auto& other:data.groups)if(other.band && other.count && other.band!=group.band){from=other.band;break;}
                if(from)rule.links[group.band]=from;else rule.fills[group.band]=GroupColors(data,group.band);
            }
        ImGui::EndCombo();
    }
    if(!kPaintsColorFills && !rule.fills.empty())ImGui::TextDisabled("Own colors are saved with the palette and show in game with the in-game editor.");
    ImGui::Checkbox("Super shadow trail while active (in-game)",&rule.trail);
    WrappedTooltip("Shows the super shadow trail while this rule is active. No color change is needed. Native super trails still appear when the rule ends.");
    ImGui::Checkbox("Show Star Power outline while active (DLL)",&rule.outline);
    if(rule.outline){ImGui::SameLine();ImGui::Checkbox("No offset",&rule.outlineStatic);}
}
inline void DrawMoreOptions(const Character& c,const AppearanceContext& data,TransformSettings& rule) {
    if(!ImGui::TreeNode("More options"))return;
    ImGui::TextUnformatted("Native shader shades");
    RuleHelp("Which of the game's 8 native shading levels this rule's colors replace. Leave all on unless you are matching a specific shader.");
    for(int shade=0;shade<8;++shade) {
        if(shade)ImGui::SameLine();bool on=(rule.shadeMask&(1<<shade))!=0;
        if(ImGui::Checkbox((std::to_string(shade+1)+"##ruleShade").c_str(),&on)){if(on)rule.shadeMask|=1<<shade;else rule.shadeMask&=~(1<<shade);}
    }
    if(rule.mode!=TransformMode::Automatic) {
        ImGui::TextWrapped("Imported live override: %s. Kept from an older preset; it affects the live palette, not the isolated viewer.",rule.mode==TransformMode::NormalPreview?"forced normal":"forced transformed");
        if(ImGui::Button("Use the conditions instead"))rule.mode=TransformMode::Automatic;
    }
    if(TransformTrigger(c)!="preview-only" && !RuleEditor::LegacyTrigger(rule)) {
        if(ImGui::SmallButton("Use the original character trigger")){RuleEditor::ClearPrimary(rule);rule.conditions.clear();rule.toggle.reset();rule.mode=TransformMode::Automatic;}
        WrappedTooltip("The single trigger this character had before rules existed. Replaces this rule's conditions.");
    }
    ImGui::TreePop();
}
inline std::string Shorten(const std::string& text,size_t limit) {return text.size()<=limit?text:text.substr(0,limit-3)+"...";}
inline TransformSettings NewRule(const RuleEditor::Option& start,const std::string& name) {
    TransformSettings rule;rule.mode=TransformMode::Automatic;
    if(start.stat)rule.stat=start.stat;else RuleEditor::SetPrimary(rule,start.condition);
    int next=1;auto exists=[&](const std::string& id){return std::any_of(ruleDraft.begin(),ruleDraft.end(),[&](const auto& r){return r.id==id;});};
    while(exists("rule-"+std::to_string(next)))++next;
    rule.id="rule-"+std::to_string(next);rule.name=name;
    return rule;
}
// The list of rules; returns false when there is no selected rule to edit.
inline bool DrawRuleList(const Character& c,const AppearanceContext& data,const std::set<int>& sourceBands) {
    auto touches=[&](const TransformSettings& rule) {
        if(sourceBands.empty())return true;
        const auto groups=RuleEditor::ChangedGroups(rule);
        return groups.empty() || std::any_of(groups.begin(),groups.end(),[&](int band){return sourceBands.count(band)!=0;});
    };
    int hidden=0;
    // Keep the selection on a rule this view lists.
    if(!ruleShowAll && (ruleIndex<0 || ruleIndex>=(int)ruleDraft.size() || !touches(ruleDraft[ruleIndex])))
        for(int i=0;i<(int)ruleDraft.size();++i)if(touches(ruleDraft[i])){ruleIndex=i;break;}
    if(!ruleDraft.empty() && ImGui::BeginTable("##rules",4,ImGuiTableFlags_RowBg|ImGuiTableFlags_BordersInnerH|ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("On");ImGui::TableSetupColumn("Rule");ImGui::TableSetupColumn("When");ImGui::TableSetupColumn("Then");
        ImGui::TableHeadersRow();
        for(int i=0;i<(int)ruleDraft.size();++i) {
            auto& rule=ruleDraft[i];
            if(!ruleShowAll && !touches(rule)){++hidden;continue;}
            ImGui::PushID(i);ImGui::TableNextRow();ImGui::TableNextColumn();
            if(ImGui::Selectable("##row",ruleIndex==i,ImGuiSelectableFlags_SpanAllColumns|ImGuiSelectableFlags_AllowOverlap,ImVec2(0,ImGui::GetFrameHeight())))ruleIndex=i;
            ImGui::SameLine(0,0);ImGui::Checkbox("##on",&rule.enabled);ImGui::SetItemTooltip(rule.enabled?"On. Untick to keep the rule but switch it off.":"Off");
            const auto when=RuleEditor::WhenSummary(rule,RuleTags());
            ImGui::TableNextColumn();ImGui::AlignTextToFramePadding();
            if(rule.enabled)ImGui::TextUnformatted(Shorten(rule.name,28).c_str());else ImGui::TextDisabled("%s",Shorten(rule.name,28).c_str());
            ImGui::TableNextColumn();ImGui::AlignTextToFramePadding();ImGui::TextDisabled("%s",Shorten(when,40).c_str());
            if(when.size()>40)WrappedTooltip(when);
            ImGui::TableNextColumn();ImGui::AlignTextToFramePadding();ImGui::TextDisabled("%s",RuleEditor::ThenSummary(rule).c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if(ruleDraft.empty())ImGui::TextDisabled("No rules yet. A rule changes colors while something happens in a match.");
    if(ImGui::Button("+ New rule"))ImGui::OpenPopup("New rule");
    if(ImGui::BeginPopup("New rule")) {
        ImGui::TextDisabled("Start from");
        for(const auto& starter:RuleEditor::Starters(c.Char_Name,RuleTags(),ContextSupported())) {
            ImGui::BeginDisabled(starter.option.disabled || ruleDraft.size()>=32);
            if(ImGui::Selectable(starter.label.c_str())){ruleDraft.push_back(NewRule(starter.option,starter.label));ruleIndex=(int)ruleDraft.size()-1;ruleNotice.clear();}
            ImGui::EndDisabled();
            if(starter.option.disabled)WrappedTooltip(starter.option.reason);
        }
        ImGui::TextDisabled("You can change or add conditions afterwards.");
        ImGui::EndPopup();
    }
    const bool selected=ruleIndex>=0 && ruleIndex<(int)ruleDraft.size() && (ruleShowAll || touches(ruleDraft[ruleIndex]));
    ImGui::SameLine();ImGui::BeginDisabled(!selected || ruleDraft.size()>=32);
    if(ImGui::Button("Duplicate")) {
        auto copy=ruleDraft[ruleIndex];auto fresh=NewRule(RuleEditor::Option{},copy.name+" copy");
        copy.id=fresh.id;copy.name=fresh.name;ruleDraft.insert(ruleDraft.begin()+ruleIndex+1,copy);++ruleIndex;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();ImGui::BeginDisabled(!selected);
    if(ImGui::Button("Delete")){ruleDraft.erase(ruleDraft.begin()+ruleIndex);ruleIndex=(std::max)(0,ruleIndex-1);ruleNotice.clear();}
    ImGui::EndDisabled();
    if(selected)ImGui::SetItemTooltip("Discard brings it back until you press Apply.");
    if(!sourceBands.empty() && (hidden || ruleShowAll)){ImGui::SameLine();ImGui::Checkbox(((hidden?"Show all rules (+"+std::to_string(hidden)+")":std::string("Show all rules"))+"###showAll").c_str(),&ruleShowAll);}
    if(!selected)return false;
    auto& rule=ruleDraft[ruleIndex];
    char name[97]{};memcpy(name,rule.name.data(),(std::min)(rule.name.size(),sizeof(name)-1));
    ImGui::SetNextItemWidth(230);
    if(ImGui::InputText("Name",name,sizeof(name)))rule.name=name;
    return true;
}
inline void DrawTransformationEditor(const Character& c,const std::set<int>& sourceBands={}) {
    try {
        auto data=AppearanceData(c); auto live=CurrentColorAssignment(c,data);
        if(ruleDraftGeneration!=ruleGeneration || ruleActor!=data.actor || rulePalette!=data.palette || rulePaletteNumber!=c.Current_Pallete_Num || ruleObserved!=live.transformations) {
            ruleDraftGeneration=ruleGeneration;ruleActor=data.actor; rulePalette=data.palette; rulePaletteNumber=c.Current_Pallete_Num;
            ruleObserved=ruleDraft=live.transformations; ruleIndex=0;ruleNotice.clear();
        }
        if(DrawRuleList(c,data,sourceBands)) {
            auto& rule=ruleDraft[ruleIndex];
            DrawWhen(c,data,rule);
            DrawThen(c,data,rule,sourceBands);
            DrawMoreOptions(c,data,rule);
        }
        ImGui::Separator();
        const int pending=RuleEditor::PendingRules(ruleDraft,ruleObserved);
        const auto incomplete=std::find_if(ruleDraft.begin(),ruleDraft.end(),[](const auto& draft){
            return draft.toggle && (draft.toggle->start.empty() || draft.toggle->stop.empty());
        });
        if(incomplete!=ruleDraft.end())
            ImGui::TextWrapped("%s needs both a Turn on and a Turn off condition.",incomplete->name.c_str());
        ImGui::BeginDisabled(!pending || incomplete!=ruleDraft.end());
        const bool apply=ImGui::Button("Apply rules");
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!pending);
        const bool discard=ImGui::Button("Discard");
        ImGui::EndDisabled();
        // Validation can throw. Finish the ImGui scope first so recovery cannot
        // restore an uninitialized disabled alpha and hide the entire editor.
        if(apply) {
            auto assignment=CurrentColorAssignment(c,data);assignment.transformations=ruleDraft;
            CommitRuleDraft(c,data,assignment);
        }
        if(discard){ruleDraft=ruleObserved;ruleIndex=0;transformStatus.clear();ruleNotice.clear();}
        ImGui::SameLine();
        if(pending)ImGui::TextColored(ImVec4(1.0f,0.75f,0.3f,1.0f),"%d rule%s not applied yet",pending,pending==1?"":"s");
        else ImGui::TextDisabled("All rules applied");
        RuleHelp("Edits wait here until Apply rules. Rules that change the same group must never be active together: use different Hype levels, states or moves, or non-overlapping ranges of one battle stat.");
        if(!transformStatus.empty())ImGui::TextWrapped("%s",transformStatus.c_str());
    } catch(const std::exception& e){transformStatus=e.what();ImGui::TextWrapped("%s",transformStatus.c_str());}
}
inline void DrawTransformation(const Character& c) {
    SectionUi::Section section("Transformation rules");if(section)DrawTransformationEditor(c);
}
