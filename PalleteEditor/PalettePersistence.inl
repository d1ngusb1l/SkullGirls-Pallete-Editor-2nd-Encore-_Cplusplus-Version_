// Included inside OverlayEditor after all effect backends.
inline void SyncPaletteModel(Character& c) {
    auto data=AppearanceData(c); auto bytes=Read(data.colors,4*data.colorCount);
    c.Num_Of_Color=data.colorCount; c.Character_Colors.resize(data.colorCount);
    memcpy(c.Character_Colors.data(),bytes.data(),bytes.size());
    c.LineColor=(__int32)Word(Word(data.palette+0x38)+4*c.Current_Pallete_Num);
    DWORD shadow=Word(Word(data.palette+0xc)+4*c.Current_Pallete_Num);
    c.SuperShadowColor1=(__int32)Word(shadow); c.SuperShadowColor2=(__int32)Word(shadow+4);
}
inline DWORD SuperShadowKey(const Character& c,const AppearanceContext& data) {
    return Word(data.palette+0xc)+4*c.Current_Pallete_Num;
}
inline std::optional<PaletteData::SuperShadow> AppliedSuperShadow(const Character& c) {
    auto found=superShadowAssignments.find(SuperShadowKey(c,AppearanceData(c)));
    if(found==superShadowAssignments.end())return std::nullopt;
    return found->second;
}
// Applies or removes only the trail effect; colors and native effects are untouched.
inline void SetSuperShadow(const Character& c,const std::optional<PaletteData::SuperShadow>& value) {
    auto data=AppearanceData(c);
    if(value) {
        PaletteData::ValidateSuperShadow(*value);
        if(value->tintBand)CheckAppearanceBand(data,value->tintBand);
        superShadowAssignments[SuperShadowKey(c,data)]=*value;
    } else superShadowAssignments.erase(SuperShadowKey(c,data));
}
inline DWORD LineEffectsKey(const Character& c,const AppearanceContext& data) {
    return Word(data.palette+0x38)+4*c.Current_Pallete_Num;
}
inline std::optional<PaletteData::LineEffects> AppliedLineEffects(const Character& c) {
    auto found=lineEffectAssignments.find(LineEffectsKey(c,AppearanceData(c)));
    if(found==lineEffectAssignments.end())return std::nullopt;
    return found->second;
}
// Applies or removes only the line effect; colors and other effects are untouched.
inline void SetLineEffects(const Character& c,const std::optional<PaletteData::LineEffects>& value) {
    auto data=AppearanceData(c);
    if(value) { PaletteData::ValidateLineEffects(*value); lineEffectAssignments[LineEffectsKey(c,data)]=*value; }
    else lineEffectAssignments.erase(LineEffectsKey(c,data));
}
inline std::map<std::string,PaletteData::LineEffects> AppliedRuleLineEffects(const Character& c) {
    auto found=ruleLineAssignments.find(LineEffectsKey(c,AppearanceData(c)));
    return found==ruleLineAssignments.end()?std::map<std::string,PaletteData::LineEffects>{}:found->second;
}
// Line effect drawn while the rule with this ID is active; the rule's own settings are untouched.
inline void SetRuleLineEffects(const Character& c,const std::string& id,const std::optional<PaletteData::LineEffects>& value) {
    auto key=LineEffectsKey(c,AppearanceData(c));
    ++colorAssignmentRevision;
    if(value) { PaletteData::ValidateLineEffects(*value); ruleLineAssignments[key][id]=*value; return; }
    auto found=ruleLineAssignments.find(key);
    if(found==ruleLineAssignments.end())return;
    found->second.erase(id);
    if(found->second.empty())ruleLineAssignments.erase(found);
}
inline PaletteData::Document CapturePalette(const Character& c,const ColorAssignment* staged=nullptr) {
    auto data=AppearanceData(c); PaletteData::Document d; d.character=c.Char_Name;
    auto bytes=Read(data.colors,4*data.colorCount); d.colors.resize(data.colorCount); memcpy(d.colors.data(),bytes.data(),bytes.size());
    d.lineColor=Word(Word(data.palette+0x38)+4*c.Current_Pallete_Num);
    DWORD shadow=Word(Word(data.palette+0xc)+4*c.Current_Pallete_Num); d.shadow1=Word(shadow); d.shadow2=Word(shadow+4);
    for(auto& group:data.groups) d.groupSizes.push_back(group.count);
    auto overlay=overlayAssignments.find(Word(data.palette+0x14)+12*c.Current_Pallete_Num);
    if(overlay!=overlayAssignments.end()) {
        auto& e=overlay->second;
        auto readOverlay=[](const nlohmann::json& value) {
            return PaletteData::Overlay{value.at("texture"),value.at("bands").get<std::set<int>>(),value.at("lighting"),value.at("tintBand")};
        };
        d.overlay=readOverlay(e);
        if(e.contains("secondOverlay"))d.secondOverlay=readOverlay(e.at("secondOverlay"));
    }
    auto rainbow=rainbowAssignments.find(RainbowAddress(c));
    if(rainbow!=rainbowAssignments.end()) {
        auto& e=rainbow->second;
        d.rainbow=PaletteData::Rainbow{e.at("bands").get<std::set<int>>(),e.at("speed"),e.at("interval")};
    }
    auto assignment=colorAssignments.find(ColorLinkAddress(c,data));
    if(staged || assignment!=colorAssignments.end()) {
        const auto& a=staged?*staged:assignment->second;
        if(!a.staticLinks.empty()) d.colorLinks=PaletteData::ColorLinks{a.staticLinks,a.staticMask};
        for(const auto& settings:a.transformations) {
            d.transformations.push_back(RuleValue(settings));
            if(!Combined(settings) && settings.moveId.empty() && settings.hypeLevel<0 && settings.resourceId.empty() && !settings.stat && settings.activationTag.empty())d.transformations.back().legacyTrigger=TransformTrigger(c);
        }
    }
    auto trail=superShadowAssignments.find(SuperShadowKey(c,data));
    if(trail!=superShadowAssignments.end()) d.superShadow=trail->second;
    auto lines=lineEffectAssignments.find(LineEffectsKey(c,data));
    if(lines!=lineEffectAssignments.end()) d.lineEffects=lines->second;
    auto ruleLines=ruleLineAssignments.find(LineEffectsKey(c,data));
    if(ruleLines!=ruleLineAssignments.end())
        for(auto& rule:d.transformations) { auto found=ruleLines->second.find(rule.id); if(found!=ruleLines->second.end()) rule.lineEffects=found->second; }
    PaletteData::Encode(d); return d;
}
inline TransformSettings DocumentTransformation(const Character& c,const AppearanceContext& data,const PaletteData::Transformation& value) {
    TransformSettings settings; settings.links=value.links; settings.shadeMask=value.shadeMask;
    settings.mode=(TransformMode)value.previewMode; settings.activationTag=value.activationTag;
    settings.id=value.id; settings.name=value.name; settings.enabled=value.enabled; settings.hypeLevel=value.hypeLevel;settings.moveId=value.moveId;
    settings.resourceId=value.resourceId;settings.resourceValue=value.resourceValue;settings.conditions=value.conditions;settings.toggle=value.toggle;settings.stat=value.stat;settings.fills=value.fills;settings.fillShaders=value.fillShaders;settings.trail=value.trail;settings.outline=value.outline;settings.outlineStatic=value.outlineStatic;
    if(!PaletteData::Combined(value) && value.moveId.empty() && value.hypeLevel<0 && value.resourceId.empty() && !value.stat && value.activationTag.empty() && value.legacyTrigger!=TransformTrigger(c)) throw std::runtime_error("Legacy transformation trigger does not match this character/palette.");
    ValidateTransformation(c,data,settings); return settings;
}
inline void ValidatePalette(const Character& c,const PaletteData::Document& document,bool allowTwo=false) {
    if(document.secondOverlay) {
        if(!allowTwo || !document.overlay)throw std::runtime_error("The second overlay requires a primary overlay.");
        if(document.overlay->texture==document.secondOverlay->texture)throw std::runtime_error("Choose two distinct textures.");
        if(document.overlay->lighting!=document.secondOverlay->lighting)throw std::runtime_error("Use the same lighting setting for both textures.");
    }
    auto data=AppearanceData(c);
    if(document.character!=c.Char_Name) throw std::runtime_error("Palette file belongs to a different character.");
    if(document.colors.size()!=(size_t)data.colorCount) throw std::runtime_error("Palette file color count does not match this character.");
    if(!document.legacy) {
        PaletteData::Encode(document);
        std::vector<int> sizes; for(auto& group:data.groups) sizes.push_back(group.count);
        if(document.groupSizes!=sizes) throw std::runtime_error("Palette file group layout does not match this game build.");
    }
    for(const auto* effect:{&document.overlay,&document.secondOverlay}) {
        if(!*effect)continue;
        const auto& overlay=**effect;
        bool needsNativePreset=true;
#ifndef SGPE_DLL_HOST
        needsNativePreset=effect==&document.overlay;
#endif
        if(needsNativePreset) {
            Catalog();
            if(!templates.count(overlay.texture))throw std::runtime_error("Could not load overlay texture '"+overlay.texture+"': no supported preset metadata is available.");
        }
        for(int band:overlay.bands)CheckAppearanceBand(data,band);
        if(overlay.tintBand)CheckAppearanceBand(data,overlay.tintBand);
    }
    if(document.rainbow) for(int band:document.rainbow->bands) CheckAppearanceBand(data,band);
    if(document.superShadow && document.superShadow->tintBand) CheckAppearanceBand(data,document.superShadow->tintBand);
    if(document.colorLinks) ValidateLinks(data,document.colorLinks->links,document.colorLinks->shadeMask);
    for(const auto& rule:document.transformations) DocumentTransformation(c,data,rule);
    // All document validation precedes resource loading or palette mutation.
    if(document.overlay) ResolveOverlayTexture(document.overlay->texture);
#ifdef SGPE_DLL_HOST
    if(document.secondOverlay) ResolveOverlayTexture(document.secondOverlay->texture);
#endif
}
inline void ApplyPalette(Character& c,const PaletteData::Document& document,bool allowTwo=false,bool keepOverlays=false) {
    ValidatePalette(c,document,allowTwo); auto data=AppearanceData(c);
    DWORD line=Word(data.palette+0x38)+4*c.Current_Pallete_Num,shadow=Word(Word(data.palette+0xc)+4*c.Current_Pallete_Num);
    DWORD overlay=Word(data.palette+0x14)+12*c.Current_Pallete_Num,hue=RainbowAddress(c),links=ColorLinkAddress(c,data);
    std::map<DWORD,Bytes> rollback={{data.colors,Read(data.colors,4*data.colorCount)},{line,Read(line,4)},
        {shadow,Read(shadow,8)},{overlay,Read(overlay,12)},{hue,Read(hue,16)},{links,Read(links,12)}};
    auto savedOriginals=originals; auto savedOverlays=overlayAssignments; auto savedRainbows=rainbowAssignments; auto savedLinks=colorAssignments;
    auto savedTrails=superShadowAssignments; auto savedLines=lineEffectAssignments; auto savedRuleLines=ruleLineAssignments;
    auto draftBands=selected,draftRainbowBands=rainbowBands; auto draftTexture=texture;
    int draftLighting=lighting,draftTint=tint,draftSpeed=rainbowSpeed,draftInterval=rainbowInterval;
    auto restoreDrafts=[&]() { selected=draftBands; rainbowBands=draftRainbowBands; texture=draftTexture; lighting=draftLighting; tint=draftTint; rainbowSpeed=draftSpeed; rainbowInterval=draftInterval; };
    Original owner{data.actor,data.palette,0,c.ID,{}};
    try {
        Bytes colors(4*data.colorCount); memcpy(colors.data(),document.colors.data(),colors.size());
        Bytes lineBytes(4),shadowBytes(8); Put(lineBytes,0,document.lineColor); Put(shadowBytes,0,document.shadow1); Put(shadowBytes,4,document.shadow2);
        if(document.legacyKeepsLineAndShadows) { lineBytes=rollback.at(line); shadowBytes=rollback.at(shadow); }
        AppearanceTransaction(owner,[&]() {
            Write(data.colors,colors); Write(line,lineBytes); Write(shadow,shadowBytes);
            // Loaded alpha becomes part of the saved colors, rather than an
            // opacity-preview backup that would overwrite it on editor exit.
            for(auto it=originals.begin();it!=originals.end();) {
                if(it->second.header.size()==1 && it->first>=data.colors && it->first<data.colors+4*data.colorCount && (it->first-data.colors)%4==3) it=originals.erase(it); else ++it;
            }
        });
        if(!document.legacy) {
            auto assignment=CurrentColorAssignment(c,data); assignment.staticLinks.clear(); assignment.transformations.clear();
            if(document.colorLinks) { assignment.staticLinks=document.colorLinks->links; assignment.staticMask=document.colorLinks->shadeMask; }
            for(const auto& rule:document.transformations) assignment.transformations.push_back(DocumentTransformation(c,data,rule));
            CommitColorAssignment(c,data,assignment);
            if(!keepOverlays) {
                if(document.overlay) { selected=document.overlay->bands; texture=document.overlay->texture; lighting=document.overlay->lighting; tint=document.overlay->tintBand; Apply(c,document.secondOverlay?&*document.secondOverlay:nullptr,&document); }
                else Remove(overlay);
            }
            if(document.rainbow) { rainbowBands=document.rainbow->bands; rainbowSpeed=document.rainbow->speed; rainbowInterval=document.rainbow->interval; ApplyRainbow(c); }
            else Remove(hue);
            if(document.superShadow) superShadowAssignments[SuperShadowKey(c,data)]=*document.superShadow;
            else superShadowAssignments.erase(SuperShadowKey(c,data));
            if(document.lineEffects) lineEffectAssignments[LineEffectsKey(c,data)]=*document.lineEffects;
            else lineEffectAssignments.erase(LineEffectsKey(c,data));
            std::map<std::string,PaletteData::LineEffects> ruleLines;
            for(const auto& rule:document.transformations) if(rule.lineEffects) ruleLines[rule.id]=*rule.lineEffects;
            ++colorAssignmentRevision;
            if(ruleLines.empty()) ruleLineAssignments.erase(LineEffectsKey(c,data)); else ruleLineAssignments[LineEffectsKey(c,data)]=std::move(ruleLines);
        } else {
            // A colors-only file has no rules, so the palette's rules (and their line
            // effects) are removed. Its other effects stay: recoloring keeps them.
            auto assignment=CurrentColorAssignment(c,data);
            if(!assignment.transformations.empty()){assignment.transformations.clear();CommitColorAssignment(c,data,assignment);}
            ++colorAssignmentRevision;
            ruleLineAssignments.erase(LineEffectsKey(c,data));
            if(document.legacyHueSpeed) {
                rainbowBands.clear(); for(auto& group:data.groups) if(group.band && group.count) rainbowBands.insert(group.band);
                rainbowSpeed=document.legacyHueSpeed; rainbowInterval=document.legacyHueInterval; ApplyRainbow(c);
            }
        }
        Refresh(); SyncPaletteModel(c); restoreDrafts(); selectionKey.clear();
    } catch(const std::exception& error) {
        auto message=std::string(error.what());
        try {
            AppearanceTransaction(owner,[&]() { for(auto& value:rollback) Write(value.first,value.second); });
            originals=savedOriginals; overlayAssignments=savedOverlays; rainbowAssignments=savedRainbows; colorAssignments=savedLinks;++colorAssignmentRevision;
            superShadowAssignments=savedTrails; lineEffectAssignments=savedLines; ruleLineAssignments=savedRuleLines;
            Refresh(); SyncPaletteModel(c);
        } catch(...) { restoreDrafts(); throw std::runtime_error(message+" Palette restoration also failed; the match may have ended."); }
        restoreDrafts(); throw std::runtime_error(message+" Previous palette restored.");
    }
}
