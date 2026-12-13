inline TransformSettings transformDraft;
inline int transformSource=1,transformDestination=2;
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
// One staged collection per current target; no writes until Apply rules.
inline std::vector<TransformSettings> ruleDraft,ruleObserved;
inline DWORD ruleActor=0,rulePalette=0;
inline int rulePaletteNumber=-1,ruleIndex=0;
inline unsigned long long ruleDraftGeneration=0;
inline int ruleTriggerCategory=0;
inline std::string ruleTriggerSelectionKey;
inline char ruleMoveFilter[97]{};
inline int ruleMoveCategory=0;
inline const char* ruleMoveCategories[]={"All moves","Normal","Special","Super","Throw","Attack"};
// Adds one condition for this character. dllOnly lists what a toggle can start or stop on.
inline bool ConditionPicker(const Character& c,bool dllOnly,PaletteData::Condition& picked) {
    bool chosen=false;
    if(ImGui::BeginCombo("##add","Add condition")) {
        auto offer=[&](const std::string& label,const PaletteData::Condition& condition,bool disabled) {
            ImGui::BeginDisabled(disabled);
            if(ImGui::Selectable(label.c_str())){picked=condition;chosen=true;}
            ImGui::EndDisabled();
        };
        if(!dllOnly)for(const auto& entry:nativeTriggers)offer(std::string("Tag: ")+entry.label,PaletteData::TagCondition(entry.tag),false);
        if(c.Char_Name=="Beowulf")for(int level=0;level<4;++level)offer("Hype level "+std::to_string(level),PaletteData::HypeCondition(level),false);
        for(const auto& resource:PaletteData::CharacterResources())if(c.Char_Name==resource.character)
            for(const auto& entry:resource.values)offer(std::string(resource.label)+": "+entry.label,PaletteData::ResourceCondition(resource.id,entry.value),resource.encoding==PaletteData::ResourceEncoding::ComputedDigit && !ContextSupported());
        for(const auto& move:PaletteData::CharacterMoves())if(move.character==c.Char_Name && !(dllOnly && move.contextual))
            offer("Move: "+move.label,PaletteData::MoveCondition(move.id),move.contextual && !ContextSupported());
        ImGui::EndCombo();
    }
    return chosen;
}
inline void ConditionList(const char* id,const Character& c,bool dllOnly,std::vector<PaletteData::Condition>& list) {
    ImGui::PushID(id);int erase=-1;
    for(int i=0;i<(int)list.size();++i) {
        ImGui::PushID(i);ImGui::BulletText("%s",PaletteData::ConditionLabel(list[i]).c_str());ImGui::SameLine();
        if(ImGui::SmallButton("Remove"))erase=i;ImGui::PopID();
    }
    if(erase>=0)list.erase(list.begin()+erase);
    PaletteData::Condition picked;
    if(list.size()<PaletteData::MaxRuleConditions && ConditionPicker(c,dllOnly,picked) && std::find(list.begin(),list.end(),picked)==list.end())list.push_back(picked);
    ImGui::PopID();
}
// Collapsed by default so the rule editor keeps its current layout.
inline void DrawRuleConditions(const Character& c,TransformSettings& rule) {
    if(!ImGui::TreeNode("Combined and toggle conditions"))return;
    ImGui::TextWrapped("Also require (all must hold at the same time as the trigger):");
    ConditionList("also",c,false,rule.conditions);
    bool toggle=rule.toggle.has_value();
    ImGui::BeginDisabled(!toggle && !ContextSupported());
    if(ImGui::Checkbox("Toggle: turn on at start, stay on until stop",&toggle)){if(toggle)rule.toggle=PaletteData::Toggle{};else rule.toggle.reset();}
    ImGui::EndDisabled();
    if(!ContextSupported())ImGui::TextDisabled("Toggles need the in-game (DLL) editor.");
    if(rule.toggle) {
        ImGui::TextUnformatted("Start when all of these hold:");ConditionList("start",c,true,rule.toggle->start);
        ImGui::TextUnformatted("Stop when all of these hold (stop wins):");ConditionList("stop",c,true,rule.toggle->stop);
        ImGui::TextWrapped("Tags cannot start or stop a toggle yet. Add a tag above to show the toggled colors only during it.");
    }
    if(Combined(rule))rule.mode=TransformMode::Automatic;
    ImGui::TreePop();
}
inline PaletteData::StatCondition ruleStatDraft{"hp","self","<=",30};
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
inline void DrawFillStudio(const std::string& label,std::vector<uint32_t>& colors) {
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
    if(ImGui::Button("Color Studio")) {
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
    if(ImGui::Button("Stage colors")){colors=edit.Preview();ImGui::CloseCurrentPopup();}
    ImGui::SameLine();if(ImGui::Button("Reset"))edit=Session{colors};
    ImGui::SameLine();if(ImGui::Button("Cancel"))ImGui::CloseCurrentPopup();
    ImGui::TextDisabled("Use Apply rules to commit staged colors.");
    ImGui::EndPopup();
}
inline void CommitRuleDraft(const Character& c,const AppearanceContext& data,const ColorAssignment& assignment);
inline void DrawRuleFills(TransformSettings& rule,const AppearanceContext& data) {
    if(!kPaintsColorFills)ImGui::TextDisabled("Set colors are saved with the palette. They show in game with the DLL editor only.");
    int erase=-1;
    for(auto& [band,colors]:rule.fills) {
        ImGui::PushID(band+1000);
        const std::string label=band<(int)data.groups.size()?data.groups[band].label:"Band "+std::to_string(band);
        ImGui::Text("%s: set colors",label.c_str());ImGui::SameLine();
        if(ImGui::SmallButton("Remove set colors"))erase=band;
        for(size_t i=0;i<colors.size();++i) {
            if(i%8)ImGui::SameLine();
            float rgb[3];ColorToFloats(colors[i],rgb);
            if(ImGui::ColorEdit3(("##fill"+std::to_string(i)).c_str(),rgb,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel))colors[i]=FloatsToColor(rgb,colors[i]);
        }
        ImGui::PushID(rule.id.c_str());
        ImGui::PushID((int)ruleActor);ImGui::PushID((int)rulePalette);ImGui::PushID(rulePaletteNumber);
        ImGui::PushID((int)ruleDraftGeneration);
        DrawFillStudio(label,colors);
        ImGui::SameLine();
        int shader=rule.fillShaders.count(band)?rule.fillShaders.at(band):0;
        ImGui::SetNextItemWidth(130);
        if(ImGui::Combo("Shader",&shader,"Off\0Primary\0Secondary\0")) {
            if(shader)rule.fillShaders[band]=shader;else rule.fillShaders.erase(band);
        }
        if(shader)ImGui::TextDisabled("Uses the applied %s texture while this rule is active.",shader==1?"primary":"secondary");
        ImGui::PopID();ImGui::PopID();ImGui::PopID();ImGui::PopID();ImGui::PopID();
        ImGui::ColorEdit3("##tint",ruleFillTint,ImGuiColorEditFlags_NoInputs|ImGuiColorEditFlags_NoLabel);ImGui::SameLine();
        if(ImGui::Button("Recolor from this color"))colors=RecolorFromOne(colors,ruleFillTint);
        if(ImGui::IsItemHovered()){ImGui::BeginTooltip();ImGui::TextUnformatted("Uses this color's hue and saturation and keeps each color's brightness.");ImGui::EndTooltip();}
        ImGui::SameLine();if(ImGui::Button("Reset to current colors"))colors=GroupColors(data,band);
        ImGui::PopID();
    }
    if(erase!=-1){rule.fills.erase(erase);rule.fillShaders.erase(erase);}
}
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
inline void DrawTransformationEditor(const Character& c,const std::set<int>& sourceBands={}) {
    try {
        auto data=AppearanceData(c); auto live=CurrentColorAssignment(c,data);
        if(ruleDraftGeneration!=ruleGeneration || ruleActor!=data.actor || rulePalette!=data.palette || rulePaletteNumber!=c.Current_Pallete_Num || ruleObserved!=live.transformations) {
            ruleDraftGeneration=ruleGeneration;ruleActor=data.actor; rulePalette=data.palette; rulePaletteNumber=c.Current_Pallete_Num;
            ruleObserved=ruleDraft=live.transformations; ruleIndex=0;ruleTriggerSelectionKey.clear();
        }
        if(!sourceBands.empty() && !sourceBands.count(transformSource))transformSource=*sourceBands.begin();
        ImGui::TextWrapped("Each rule owns its trigger and native band shades. Overlaps require mutually exclusive Hype levels, resource values, mapped moves or non-overlapping ranges of one battle stat. Changes are staged until Apply rules.");
        if(ImGui::BeginCombo("Rule",ruleDraft.empty()?"No rules":ruleDraft[std::clamp(ruleIndex,0,(int)ruleDraft.size()-1)].name.c_str())) {
            for(int i=0;i<(int)ruleDraft.size();++i)if(ImGui::Selectable((ruleDraft[i].name+"##"+ruleDraft[i].id).c_str(),ruleIndex==i))ruleIndex=i;
            ImGui::EndCombo();
        }
        if(ImGui::Button("New rule") && ruleDraft.size()<32) {
            TransformSettings rule;rule.mode=TransformMode::Automatic;rule.activationTag="ATTACK";
            int next=1;auto exists=[&](const std::string& id){return std::any_of(ruleDraft.begin(),ruleDraft.end(),[&](const auto& r){return r.id==id;});};
            while(exists("rule-"+std::to_string(next)))++next;
            rule.id="rule-"+std::to_string(next);rule.name="Rule "+std::to_string(next);
            ruleDraft.push_back(rule);ruleIndex=(int)ruleDraft.size()-1;
            if(!sourceBands.empty())transformSource=*sourceBands.begin();
        }
        if(!ruleDraft.empty()) {
            ruleIndex=std::clamp(ruleIndex,0,(int)ruleDraft.size()-1);auto& rule=ruleDraft[ruleIndex];
            ImGui::SameLine();bool remove=ImGui::Button("Remove selected rule");
            char name[97]{};memcpy(name,rule.name.data(),(std::min)(rule.name.size(),sizeof(name)-1));
            if(ImGui::InputText("Rule name",name,sizeof(name)))rule.name=name;
            ImGui::Checkbox("Enabled",&rule.enabled);
            const auto move=PaletteData::FindCharacterMove(rule.moveId);
            const auto resourceEntry=PaletteData::FindCharacterResource(rule.resourceId);
            const auto miscMove=PaletteData::FindMiscMoveCondition(rule.moveId);
            const int currentCategory=rule.stat?3:miscMove || (resourceEntry && resourceEntry->misc)?4:move?1:rule.hypeLevel>=0 || !rule.resourceId.empty()?2:0;
            if(ruleTriggerSelectionKey!=rule.id){ruleTriggerSelectionKey=rule.id;ruleTriggerCategory=currentCategory;ruleMoveFilter[0]=0;ruleMoveCategory=0;}
            const bool noPrimary=!move && !miscMove && !rule.stat && rule.hypeLevel<0 && rule.resourceId.empty() && rule.activationTag.empty() && Combined(rule);
            const std::string triggerLabel=noPrimary?"None (conditions below)":rule.stat?PaletteData::StatConditionLabel(*rule.stat):miscMove?miscMove->label:move?move->label:rule.hypeLevel>=0?"Beowulf Hype level "+std::to_string(rule.hypeLevel):
                !rule.resourceId.empty()?PaletteData::ResourceRuleLabel(rule.resourceId,rule.resourceValue):NativeTriggerLabel(rule.activationTag);
            ImGui::Combo("Trigger type",&ruleTriggerCategory,"General\0Character moves\0Resources\0Battle stats\0Misc\0");
            if(ruleTriggerCategory!=currentCategory)ImGui::TextWrapped("Current trigger: %s. Choose a replacement below.",triggerLabel.c_str());
            if(ruleTriggerCategory==1){ImGui::Combo("Move category",&ruleMoveCategory,ruleMoveCategories,6);ImGui::InputText("Find move",ruleMoveFilter,sizeof(ruleMoveFilter));}
            if(ruleTriggerCategory==3) {
                if(rule.stat) {
                    auto edited=*rule.stat;if(DrawStatConditionEditor(edited))rule.stat=edited;
                } else {
                    DrawStatConditionEditor(ruleStatDraft);
                    ImGui::BeginDisabled(!ContextSupported());
                    if(ImGui::Button("Use this condition")){rule.activationTag.clear();rule.hypeLevel=-1;rule.moveId.clear();rule.resourceId.clear();rule.resourceValue=-1;rule.mode=TransformMode::Automatic;rule.stat=ruleStatDraft;}
                    ImGui::EndDisabled();
                }
                if(!ContextSupported())ImGui::TextDisabled("Unsupported here: battle stats require the synchronized DLL host.");
                const auto sample=ReadStatProvider(c,data,rule.stat?*rule.stat:ruleStatDraft);ImGui::TextWrapped("%s",sample.message.c_str());
            } else if(ImGui::BeginCombo("Trigger",ruleTriggerCategory==currentCategory?triggerLabel.c_str():"Choose trigger")) {
                if(ruleTriggerCategory==0) {
                    for(const auto& entry:nativeTriggers)if(ImGui::Selectable(entry.label,currentCategory==0 && rule.activationTag==entry.tag)){rule.activationTag=entry.tag;rule.hypeLevel=-1;rule.moveId.clear();rule.resourceId.clear();rule.resourceValue=-1;rule.stat.reset();rule.mode=TransformMode::Automatic;}
                    if(Combined(rule) && ImGui::Selectable("None (conditions below)",noPrimary)){rule.activationTag.clear();rule.hypeLevel=-1;rule.moveId.clear();rule.resourceId.clear();rule.resourceValue=-1;rule.stat.reset();rule.mode=TransformMode::Automatic;}
                    if(TransformTrigger(c)!="preview-only" && ImGui::Selectable("Legacy character trigger",currentCategory==0 && rule.activationTag.empty() && !noPrimary)){rule.activationTag.clear();rule.hypeLevel=-1;rule.moveId.clear();rule.resourceId.clear();rule.resourceValue=-1;rule.stat.reset();rule.mode=TransformMode::Automatic;}
                } else if(ruleTriggerCategory==1) {
                    bool any=false;
                    for(const auto& entry:PaletteData::CharacterMoves())if(entry.character==c.Char_Name) {
                        if(ruleMoveCategory && entry.category!=ruleMoveCategories[ruleMoveCategory])continue;
                        if(ruleMoveFilter[0] && std::search(entry.label.begin(),entry.label.end(),ruleMoveFilter,ruleMoveFilter+strlen(ruleMoveFilter),[](unsigned char a,unsigned char b){return std::tolower(a)==std::tolower(b);})==entry.label.end())continue;
                        any=true;
                        ImGui::BeginDisabled(entry.contextual && !ContextSupported());
                        if(ImGui::Selectable(entry.label.c_str(),rule.moveId==entry.id)){rule.moveId=entry.id;rule.activationTag.clear();rule.hypeLevel=-1;rule.resourceId.clear();rule.resourceValue=-1;rule.stat.reset();rule.mode=TransformMode::Automatic;}
                        ImGui::EndDisabled();
                    }
                    if(!any)ImGui::TextDisabled("No mapped moves match this character/filter.");
                } else if(ruleTriggerCategory==4) {
                    for(const auto& resource:PaletteData::CharacterResources())if(resource.misc && c.Char_Name==resource.character) {
                        ImGui::BeginDisabled(PaletteData::ComputedResource(resource) && !ContextSupported());
                        for(const auto& entry:resource.values) {
                            const std::string label=std::string(resource.label)+": "+entry.label;
                            if(ImGui::Selectable(label.c_str(),rule.resourceId==resource.id && rule.resourceValue==entry.value)){rule.resourceId=resource.id;rule.resourceValue=entry.value;rule.hypeLevel=-1;rule.activationTag.clear();rule.moveId.clear();rule.stat.reset();rule.mode=TransformMode::Automatic;}
                        }
                        ImGui::EndDisabled();
                    }
                    for(const auto& entry:PaletteData::MiscMoveConditions())if(c.Char_Name==entry.character) {
                        const auto target=PaletteData::FindCharacterMove(entry.moveId);if(!target)continue;
                        ImGui::BeginDisabled(target->contextual && !ContextSupported());
                        if(ImGui::Selectable(entry.label,rule.moveId==entry.moveId)){rule.moveId=entry.moveId;rule.activationTag.clear();rule.hypeLevel=-1;rule.resourceId.clear();rule.resourceValue=-1;rule.stat.reset();rule.mode=TransformMode::Automatic;}
                        ImGui::EndDisabled();
                    }
                    if(!PaletteData::HasMiscConditions(c.Char_Name))ImGui::TextDisabled("No misc condition is researched for this character yet.");
                } else {
                    bool any=c.Char_Name=="Beowulf";
                    if(any)for(int level=0;level<4;++level)if(ImGui::Selectable(("Hype level "+std::to_string(level)).c_str(),rule.hypeLevel==level)){rule.hypeLevel=level;rule.activationTag.clear();rule.moveId.clear();rule.resourceId.clear();rule.resourceValue=-1;rule.stat.reset();rule.mode=TransformMode::Automatic;}
                    for(const auto& resource:PaletteData::CharacterResources())if(!resource.misc && c.Char_Name==resource.character) {
                        any=true;
                        const bool computed=PaletteData::ComputedResource(resource);
                        ImGui::BeginDisabled(computed && !ContextSupported());
                        for(const auto& entry:resource.values) {
                            const std::string label=std::string(resource.label)+": "+entry.label;
                            if(ImGui::Selectable(label.c_str(),rule.resourceId==resource.id && rule.resourceValue==entry.value)){rule.resourceId=resource.id;rule.resourceValue=entry.value;rule.hypeLevel=-1;rule.activationTag.clear();rule.moveId.clear();rule.stat.reset();rule.mode=TransformMode::Automatic;}
                        }
                        ImGui::EndDisabled();
                    }
                    if(!any)ImGui::TextDisabled("Unsupported: no character resource is researched for this character.");
                }
                ImGui::EndCombo();
            }
            if(ruleTriggerCategory==1) {
                const int count=(int)std::count_if(PaletteData::CharacterMoves().begin(),PaletteData::CharacterMoves().end(),[&](const auto& entry){return entry.character==c.Char_Name;});
                ImGui::TextDisabled("%d mapped character moves",count);
                if(ImGui::IsItemHovered()){ImGui::BeginTooltip();ImGui::TextWrapped("Roster additions await gameplay checks. Moves with shared phases require the synchronized DLL host. An unknown move origin keeps the transformation inactive.");ImGui::EndTooltip();}
                if(move && move->contextual)ImGui::TextDisabled("%s",moveContextHooks.status?moveContextHooks.status(c.ID):"Requires synchronized DLL host");
            }
            if(miscMove)ImGui::TextWrapped("%s",miscMove->note);
            if(const auto resource=resourceEntry) {
                ImGui::TextWrapped("%s",resource->note);
                if(PaletteData::ComputedResource(*resource) && !ContextSupported())ImGui::TextDisabled("Unsupported here: requires the synchronized DLL host.");
            }
            if(rule.hypeLevel>=0)ImGui::TextWrapped("Completed Hype amount only: level %d. Fractional progress stays in the lower level; this does not track a persistent boost after spending.",rule.hypeLevel);
            if(ruleTriggerCategory==0)ImGui::TextDisabled("Tags follow authored move phases; confirm them for the chosen fighter.");
            DrawRuleConditions(c,rule);
            if(rule.mode!=TransformMode::Automatic) {
                ImGui::TextWrapped("Imported live override: %s. Preserved from the old previewMode field; this affects the live palette, not the isolated viewer.",rule.mode==TransformMode::NormalPreview?"forced normal":"forced transformed");
                if(ImGui::Button("Use trigger instead of imported override"))rule.mode=TransformMode::Automatic;
            }
            ImGui::Checkbox("Show super shadow trail while active (DLL)",&rule.trail);
            if(rule.trail)ImGui::TextWrapped("No color link needed. Native super trails still appear when the rule ends.");
            ImGui::Checkbox("Show Star Power outline while active (DLL)",&rule.outline);
            if(rule.outline){ImGui::SameLine();ImGui::Checkbox("No offset",&rule.outlineStatic);}
            if(sourceBands.empty())AppearanceGroupCombo("Apply colors to",transformSource,data);
            else if(ImGui::BeginCombo("Apply colors to",data.groups.at(transformSource).label.c_str())) {
                for(int band:sourceBands)if(ImGui::Selectable(data.groups[band].label.c_str(),transformSource==band))transformSource=band;
                ImGui::EndCombo();
            }
            AppearanceGroupCombo("Copy colors from",transformDestination,data);
            if(ImGui::Button("Add / update link")) {
                CheckAppearanceBand(data,transformSource);CheckAppearanceBand(data,transformDestination);
                if(!sourceBands.empty() && !sourceBands.count(transformSource))throw std::runtime_error("Select a native band in this group.");
                if(transformSource==transformDestination)throw std::runtime_error("Choose different source and destination bands.");
                rule.links[transformSource]=transformDestination;rule.fills.erase(transformSource);rule.fillShaders.erase(transformSource);
            }
            ImGui::SameLine();
            if(ImGui::Button("Set colors instead")) {
                CheckAppearanceBand(data,transformSource);
                if(!sourceBands.empty() && !sourceBands.count(transformSource))throw std::runtime_error("Select a native band in this group.");
                rule.links.erase(transformSource);
                if(!rule.fills.count(transformSource))rule.fills[transformSource]=GroupColors(data,transformSource);
            }
            if(ImGui::IsItemHovered()){ImGui::BeginTooltip();ImGui::TextUnformatted("Give the group its own colors while this rule is active, without borrowing another group.");ImGui::EndTooltip();}
            int erase=-1;
            for(const auto& link:rule.links) {
                ImGui::PushID(link.first);ImGui::Text("Band %d <- band %d",link.first,link.second);ImGui::SameLine();
                if(ImGui::SmallButton("Remove link"))erase=link.first;ImGui::PopID();
            }
            if(erase!=-1)rule.links.erase(erase);
            DrawRuleFills(rule,data);
            ImGui::TextUnformatted("Native shader shades (shared by this rule's links and set colors):");
            for(int shade=0;shade<8;++shade) {
                if(shade)ImGui::SameLine();bool on=(rule.shadeMask&(1<<shade))!=0;
                if(ImGui::Checkbox((std::to_string(shade+1)+"##ruleShade").c_str(),&on)){if(on)rule.shadeMask|=1<<shade;else rule.shadeMask&=~(1<<shade);}
            }
            if(!sourceBands.empty() && (std::any_of(rule.links.begin(),rule.links.end(),[&](const auto& link){return !sourceBands.count(link.first);}) || std::any_of(rule.fills.begin(),rule.fills.end(),[&](const auto& fill){return !sourceBands.count(fill.first);})))ImGui::TextWrapped("This rule also affects other groups. Its trigger, enabled state and shades are shared across all its links.");
            if(remove){ruleDraft.erase(ruleDraft.begin()+ruleIndex);ruleIndex=0;}
        }
        if(ImGui::Button("Apply rules")) {
            auto assignment=CurrentColorAssignment(c,data);assignment.transformations=ruleDraft;
            CommitRuleDraft(c,data,assignment);
        }
        ImGui::SameLine();if(ImGui::Button("Discard rule edits")){ruleDraft=ruleObserved;ruleIndex=0;transformStatus.clear();}
        ImGui::TextWrapped("%s",transformStatus.c_str());
        if(c.Char_Name=="Beowulf"){const auto hype=ReadHypeProvider(c,data);ImGui::TextWrapped("Hype provider: %s",hype.message.c_str());}
        for(const auto& resource:PaletteData::CharacterResources())if(c.Char_Name==resource.character) {
            const auto sample=ReadResourceProvider(c,data,resource.id);ImGui::TextWrapped("%s: %s",resource.label,sample.message.c_str());
        }
    } catch(const std::exception& e){transformStatus=e.what();ImGui::TextWrapped("%s",transformStatus.c_str());}
}
inline void DrawTransformation(const Character& c) {
    if(ImGui::CollapsingHeader("Transformation rules"))DrawTransformationEditor(c);
}
