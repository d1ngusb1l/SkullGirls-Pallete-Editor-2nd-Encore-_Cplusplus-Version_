// One composed native redirect table per palette: static links form the normal
// look, and active transformation rules override only their selected shades.
#include "NativeTriggers.inl"
enum class TransformMode { Automatic=0, NormalPreview=1, TransformedPreview=2 };
struct TransformSettings {
    std::map<int,int> links;
    std::string activationTag; // empty retains version-1 character profiles
    int shadeMask=255;
    TransformMode mode=TransformMode::NormalPreview;
    std::string id="legacy",name="Imported transformation";
    bool enabled=true;
    int hypeLevel=-1;
    std::string moveId;
    std::string resourceId; // allowlisted character resource (schema 8)
    int resourceValue=-1;
    std::vector<PaletteData::Condition> conditions; // also required at the same time (schema 9)
    std::optional<PaletteData::Toggle> toggle;      // latched start/stop, evaluated by the DLL (schema 9)
    std::optional<PaletteData::StatCondition> stat; // numeric battle-stat condition (schema 10)
    std::map<int,int> fillShaders;
    PaletteData::Fills fills; // group -> its own colors while active (schema 11); painted by the DLL only
    bool trail=false;
    bool outline=false;  // Star Power-style outline while active (schema 14); drawn by the DLL only
    bool outlineStatic=false;  // plain ring around the fighter instead of the native drifting copy
    bool operator==(const TransformSettings&) const = default;
};
// Portable value of a live rule. legacyTrigger is filled in by the persistence layer.
inline PaletteData::Transformation RuleValue(const TransformSettings& s) {
    PaletteData::Transformation rule{s.links,s.shadeMask,(int)s.mode,s.activationTag,"",s.id,s.name,s.enabled,s.hypeLevel,s.moveId};
    rule.resourceId=s.resourceId;rule.resourceValue=s.resourceValue;rule.conditions=s.conditions;rule.toggle=s.toggle;rule.stat=s.stat;rule.fills=s.fills;rule.fillShaders=s.fillShaders;rule.trail=s.trail;rule.outline=s.outline;rule.outlineStatic=s.outline && s.outlineStatic;
    return rule;
}
inline bool Combined(const TransformSettings& s){return !s.conditions.empty() || s.toggle.has_value();}
struct ColorAssignment {
    Original original;
    std::map<int,int> staticLinks;
    int staticMask=255;
    std::vector<TransformSettings> transformations;
    std::vector<size_t> trailOffsets;
    std::vector<std::pair<size_t,bool>> outlineOffsets;   // record cache offset, static style
    Bytes installedHeader;
    const PaletteData::MoveRouteTable* contextTable=nullptr;
    std::vector<PaletteData::MoveContextGate> contextGates;
    std::vector<PaletteData::ResourceGate> resourceGates;
    std::string contextCharacter;
    int paletteIndex=-1;
};
struct MoveContextHooks {
    bool (*supported)()=nullptr;
    bool (*installed)()=nullptr;
    void (*install)()=nullptr;
    void (*remove)()=nullptr;
    void (*sync)()=nullptr;
    void (*reset)()=nullptr;
    const PaletteData::MoveRouteTable* (*table)(const std::string&)=nullptr;
    const char* (*status)(int)=nullptr;
    void (*syncResources)()=nullptr;
};
inline MoveContextHooks moveContextHooks;
inline std::string moveContextFault;
inline std::map<DWORD,ColorAssignment> colorAssignments;
inline unsigned long long ruleGeneration=0;
// Bumped whenever any color assignment may have changed; the DLL rebuilds its color-fill rows
// only when this moves, so palettes without fills cost nothing per frame.
inline unsigned long long colorAssignmentRevision=0;
inline void ClearColorAssignments() {
    try{if(moveContextHooks.reset)moveContextHooks.reset();}catch(...){moveContextFault="Move context reset failed.";}
    colorAssignments.clear();++ruleGeneration;++colorAssignmentRevision;
    try{if(moveContextHooks.installed && moveContextHooks.installed() && moveContextHooks.remove)moveContextHooks.remove();}catch(...){moveContextFault="Move context observer cleanup failed.";}
}
inline bool ContextSupported(){return moveContextHooks.supported && moveContextHooks.supported();}
inline std::vector<PaletteData::MoveContextBinding> ContextBindings() {
    std::vector<PaletteData::MoveContextBinding> bindings;
    for(const auto& [address,assignment]:colorAssignments)if(assignment.contextTable) {
        try{if(!Valid(assignment.original))continue;}catch(...){continue;}
        if(assignment.installedHeader.size()!=12)throw std::runtime_error("Invalid context table header.");
        PaletteData::MoveContextBinding binding;
        binding.actor=assignment.original.actor;binding.palette=assignment.original.palette;binding.slot=assignment.original.slot;binding.paletteIndex=assignment.paletteIndex;
        binding.headerAddress=address;std::copy_n(assignment.installedHeader.begin(),12,binding.header.begin());
        binding.character=assignment.contextCharacter;binding.table=assignment.contextTable;binding.gates=assignment.contextGates;bindings.push_back(std::move(binding));
    }
    return bindings;
}
inline std::vector<PaletteData::ResourceBinding> ResourceBindings() {
    std::vector<PaletteData::ResourceBinding> bindings;
    for(const auto& [address,assignment]:colorAssignments)if(!assignment.resourceGates.empty()) {
        try{if(!Valid(assignment.original))continue;}catch(...){continue;}
        if(assignment.installedHeader.size()!=12)throw std::runtime_error("Invalid resource table header.");
        PaletteData::ResourceBinding binding;
        binding.actor=assignment.original.actor;binding.palette=assignment.original.palette;binding.slot=assignment.original.slot;binding.paletteIndex=assignment.paletteIndex;
        binding.headerAddress=address;std::copy_n(assignment.installedHeader.begin(),12,binding.header.begin());
        binding.character=assignment.contextCharacter;binding.gates=assignment.resourceGates;bindings.push_back(std::move(binding));
    }
    return bindings;
}
inline void ReconcileContextHost() {
    const bool needed=std::any_of(colorAssignments.begin(),colorAssignments.end(),[](const auto& item){return !item.second.contextGates.empty() || !item.second.resourceGates.empty();});
    if(moveContextHooks.sync)moveContextHooks.sync();
    if(moveContextHooks.syncResources)moveContextHooks.syncResources();
    if(needed) {
        if(!ContextSupported() || !moveContextHooks.install || !moveContextHooks.installed)throw std::runtime_error("Synchronized move context is unavailable.");
        if(!moveContextHooks.installed())moveContextHooks.install();
    } else if(moveContextHooks.installed && moveContextHooks.installed() && moveContextHooks.remove)moveContextHooks.remove();
}
inline std::string TransformTrigger(const Character& c) {
    if(c.Char_Name=="Annie") return "annie-supers";
    if(c.Char_Name=="Filia" && c.Current_Pallete_Num==29) return "filia-color30-flag20";
    return "preview-only";
}
inline void ValidateLinks(const AppearanceContext& data,const std::map<int,int>& links,int mask) {
    if(mask<1 || mask>255) throw std::runtime_error("Select at least one shader shade.");
    for(auto& rule:links) {
        CheckAppearanceBand(data,rule.first); CheckAppearanceBand(data,rule.second);
        if(rule.first==rule.second) throw std::runtime_error("Source and destination groups must differ.");
    }
}
enum class HypeAvailability { Available, Unsupported, Unavailable };
struct HypeSnapshot {HypeAvailability availability=HypeAvailability::Unavailable;float amount=0;int level=-1;std::string message="Unavailable: actor ownership missing.";};
inline HypeSnapshot ReadHypeProvider(const Character& c,const AppearanceContext& data) {
    if(c.Char_Name!="Beowulf")return {HypeAvailability::Unsupported,0,-1,"Unsupported: Hype requires Beowulf."};
    try {
        const DWORD pe=Word(base+0x3c);
        if(pe>0x10000 || Word(base+pe+8)!=0x6af3723f || Word(base+pe+24+56)!=0x8bd000)return {HypeAvailability::Unsupported,0,-1,"Unsupported: Hype requires game build 26588330."};
        const DWORD root=Word(base+0x85ea4c);
        if(!root || Word(root+0x168)!=4 || c.ID<0 || c.ID>=6 || Word(root+0x5e8+4*c.ID)!=data.actor)return {};
        std::set<DWORD> entities;
        for(int slot=0;slot<6;++slot){const DWORD entity=Word(root+0x1d4+4*slot);if(entity && Word(entity+0x330)==data.actor)entities.insert(entity);}
        if(entities.size()!=1)return {};
        const DWORD entity=*entities.begin();float amount=0;auto bytes=Read(entity+0x190,4);memcpy(&amount,bytes.data(),4);
        const int level=PaletteData::BeowulfHypeLevel(amount);
        if(level<0)return {HypeAvailability::Unavailable,0,-1,"Unavailable: Hype sample outside validated range."};
        if(Word(base+0x85ea4c)!=root || Word(root+0x168)!=4 || Word(root+0x5e8+4*c.ID)!=data.actor || Word(entity+0x330)!=data.actor || Word(data.actor+0x328)!=data.palette)return {};
        return {HypeAvailability::Available,amount,level,"Available: completed Hype level "+std::to_string(level)+"."};
    } catch(...) {return {};}
}
// Capability check for an allowlisted character resource: build, character, active match,
// one actor-bound entity, an in-domain sample and an ownership recheck.
struct ResourceSnapshot {HypeAvailability availability=HypeAvailability::Unavailable;int value=-1;std::string message="Unavailable: actor ownership missing.";};
inline ResourceSnapshot ReadResourceProvider(const Character& c,const AppearanceContext& data,const std::string& id) {
    const auto resource=PaletteData::FindCharacterResource(id);
    if(!resource)return {HypeAvailability::Unsupported,-1,"Unsupported: unknown character resource."};
    if(c.Char_Name!=resource->character)return {HypeAvailability::Unsupported,-1,std::string("Unsupported: ")+resource->label+" requires "+resource->character+"."};
    try {
        const DWORD pe=Word(base+0x3c);
        if(pe>0x10000 || Word(base+pe+8)!=0x6af3723f || Word(base+pe+24+56)!=0x8bd000)return {HypeAvailability::Unsupported,-1,"Unsupported: character resources require game build 26588330."};
        const DWORD root=Word(base+0x85ea4c);
        if(!root || Word(root+0x168)!=4 || c.ID<0 || c.ID>=6 || Word(root+0x5e8+4*c.ID)!=data.actor)return {};
        std::set<DWORD> entities;
        for(int slot=0;slot<6;++slot){const DWORD entity=Word(root+0x1d4+4*slot);if(entity && Word(entity+0x330)==data.actor)entities.insert(entity);}
        if(entities.size()!=1)return {};
        const DWORD entity=*entities.begin();int value=-1;std::string text;
        const int required=resource->requiredFlag;
        // Both resources must install together. The native condition checks the mode each frame.
        const bool inactive=required>=0 && bool(Word(entity+0x2c4+4*(required/32))&(1u<<(required%32)))!=resource->requiredFlagSet;
        if(resource->encoding==PaletteData::ResourceEncoding::Flag) {
            int set=0;
            for(const auto& entry:resource->values) {
                const int bit=resource->variable+entry.value-1;
                if(Word(entity+0x2c4+4*(bit/32))&(1u<<(bit%32))){value=entry.value;++set;}
            }
            if(set>1)return {HypeAvailability::Unavailable,-1,"Unavailable: more than one value flag is set."};
            if(!set)value=0;
            text=value?PaletteData::FindResourceValue(*resource,value)->label:"none";
        } else if(resource->encoding==PaletteData::ResourceEncoding::ComputedHelperCount) {
            if(resource->variable<0 || resource->variable>=(int)PaletteData::HelperKinds.size())return {HypeAvailability::Unsupported,-1,"Unsupported: unknown helper kind."};
            std::array<uintptr_t,6> fighters{};
            for(int slot=0;slot<6;++slot)fighters[slot]=Word(root+0x1d4+4*slot);
            const auto count=PaletteData::ReadHelperValue(fighters,entity,PaletteData::HelperKinds[resource->variable],
                [](uintptr_t address,uint32_t& out){try{out=Word((DWORD)address);return true;}catch(...){return false;}},
                [](uintptr_t address,float& out){try{auto bytes=Read((DWORD)address,4);memcpy(&out,bytes.data(),4);return true;}catch(...){return false;}});
            const auto current=count?PaletteData::ResourceCountValue(*resource,(float)*count):std::nullopt;
            if(!current)return {HypeAvailability::Unavailable,-1,"Unavailable: helper pool outside the validated layout or values."};
            value=*current;text=PaletteData::FindResourceValue(*resource,value)->label;
        } else {
            float sample=0;auto bytes=Read(entity+4*resource->variable,4);memcpy(&sample,bytes.data(),4);
            const auto current=PaletteData::ResourceCountValue(*resource,sample);
            if(!current)return {HypeAvailability::Unavailable,-1,"Unavailable: resource sample outside the validated range."};
            value=*current;const auto entry=PaletteData::FindResourceValue(*resource,value);
            text=entry?entry->label:"none (empty)";
        }
        if(Word(base+0x85ea4c)!=root || Word(root+0x168)!=4 || Word(root+0x5e8+4*c.ID)!=data.actor || Word(entity+0x330)!=data.actor || Word(data.actor+0x328)!=data.palette)return {};
        if(inactive)return {HypeAvailability::Available,-1,resource->requiredFlagSet?"Inactive outside Det Mode.":"Inactive during Det Mode."};
        return {HypeAvailability::Available,value,std::string("Available: ")+resource->label+" is "+text+"."};
    } catch(...) {return {};}
}
// Capability check for a battle-stat condition: build, located stat, active match, actor
// ownership and an in-domain sample, then an ownership recheck. Reads only.
inline ResourceSnapshot ReadStatProvider(const Character& c,const AppearanceContext& data,const PaletteData::StatCondition& condition) {
    try{PaletteData::ValidateStatCondition(condition);}catch(const std::exception& e){return {HypeAvailability::Unsupported,-1,std::string("Unsupported: ")+e.what()};}
    if(!PaletteData::BattleStatLocated(condition))
        return {HypeAvailability::Unsupported,-1,"Unsupported: this stat's memory location is not verified for this game build yet."};
    try {
        const DWORD pe=Word(base+0x3c);
        if(pe>0x10000 || Word(base+pe+8)!=0x6af3723f || Word(base+pe+24+56)!=0x8bd000)return {HypeAvailability::Unsupported,-1,"Unsupported: battle stats require game build 26588330."};
        const DWORD root=Word(base+0x85ea4c);
        if(!root || Word(root+0x168)!=4 || c.ID<0 || c.ID>=6 || Word(root+0x5e8+4*c.ID)!=data.actor)return {};
        auto word=[](uintptr_t address,uint32_t& out){try{out=Word((DWORD)address);return true;}catch(...){return false;}};
        auto real=[](uintptr_t address,float& out){try{auto bytes=Read((DWORD)address,4);memcpy(&out,bytes.data(),4);return true;}catch(...){return false;}};
        const auto value=PaletteData::ReadBattleStat(root,c.ID,condition,word,real);
        if(!value)return {HypeAvailability::Unavailable,-1,"Unavailable: stat sample unreadable or outside the expected range."};
        if(Word(base+0x85ea4c)!=root || Word(root+0x168)!=4 || Word(root+0x5e8+4*c.ID)!=data.actor || Word(data.actor+0x328)!=data.palette)return {};
        const auto stat=PaletteData::FindBattleStat(condition.stat);
        char text[64];snprintf(text,sizeof(text),"%.1f %s",*value/stat->scale,stat->unit);
        return {HypeAvailability::Available,(int)std::lround(*value),std::string("Available: ")+(condition.subject=="self"?stat->selfLabel:stat->opponentLabel)+" is "+text+"."};
    } catch(...) {return {};}
}
inline void ValidateCharacterMoveSupport(const Character& c,const AppearanceContext& data,const std::string& id) {
    const auto move=PaletteData::FindCharacterMove(id);
    if(!move || move->character!=c.Char_Name)throw std::runtime_error("Unsupported: no mapped move for this character.");
    if(move->contextual && !ContextSupported())throw std::runtime_error("Unsupported: shared move phases require the synchronized DLL host.");
    const DWORD pe=Word(base+0x3c);
    if(pe>0x10000 || Word(base+pe+8)!=0x6af3723f || Word(base+pe+24+56)!=0x8bd000)throw std::runtime_error("Unsupported: character moves require game build 26588330.");
    const DWORD root=Word(base+0x85ea4c);
    if(!root || Word(root+0x168)!=4 || c.ID<0 || c.ID>=6 || Word(root+0x5e8+4*c.ID)!=data.actor)throw std::runtime_error("Unavailable: move actor ownership missing.");
    std::set<DWORD> entities;
    for(int slot=0;slot<6;++slot){const DWORD entity=Word(root+0x1d4+4*slot);if(entity && Word(entity+0x330)==data.actor)entities.insert(entity);}
    if(entities.size()!=1)throw std::runtime_error("Unavailable: move entity ownership missing or ambiguous.");
    const DWORD entity=*entities.begin();float animation=0;auto bytes=Read(entity+4*0x27,4);memcpy(&animation,bytes.data(),4);
    if(move->animationCount<1 || !std::isfinite(animation) || animation<0 || animation>=move->animationCount || std::floor(animation)!=animation)throw std::runtime_error("Unavailable: current animation is outside the mapped table.");
    if(Word(base+0x85ea4c)!=root || Word(root+0x168)!=4 || Word(root+0x5e8+4*c.ID)!=data.actor || Word(entity+0x330)!=data.actor || Word(data.actor+0x328)!=data.palette)throw std::runtime_error("Unavailable: move actor changed.");
}
// Runtime availability of one condition of a combined or toggle rule.
inline void ValidateRuntimeCondition(const Character& c,const AppearanceContext& data,const PaletteData::Condition& condition) {
    PaletteData::ValidateCondition(condition,c.Char_Name);
    if(condition.stat) {
        if(!ContextSupported())throw std::runtime_error("Battle stats require the synchronized DLL host.");
        const auto sample=ReadStatProvider(c,data,*condition.stat);
        if(sample.availability!=HypeAvailability::Available)throw std::runtime_error(sample.message);
        return;
    }
    if(!condition.tag.empty()){if(!KnownNativeTrigger(condition.tag))throw std::runtime_error("Unknown native animation trigger.");return;}
    if(!condition.moveId.empty()){ValidateCharacterMoveSupport(c,data,condition.moveId);return;}
    if(condition.hypeLevel>=0) {
        const auto sample=ReadHypeProvider(c,data);
        if(sample.availability!=HypeAvailability::Available)throw std::runtime_error(sample.message);
        return;
    }
    const auto& resource=PaletteData::RequireCharacterResource(condition.resourceId,condition.resourceValue,c.Char_Name);
    if(PaletteData::ComputedResource(resource) && !ContextSupported())throw std::runtime_error("Unsupported: this resource requires the synchronized DLL host.");
    const auto sample=ReadResourceProvider(c,data,condition.resourceId);
    if(sample.availability!=HypeAvailability::Available)throw std::runtime_error(sample.message);
}
// The standalone editor saves and previews fills but leaves them out of the native table: only the
// DLL paints the spare palette rows that fills redirect to.
#ifdef SGPE_DLL_HOST
constexpr bool kPaintsColorFills=true;
#else
constexpr bool kPaintsColorFills=false;
#endif
inline void ValidateFills(const AppearanceContext& data,const TransformSettings& settings) {
    for(const auto& [band,colors]:settings.fills) {
        CheckAppearanceBand(data,band);
        if(settings.links.count(band)) throw std::runtime_error("A group cannot both copy and set colors in one rule.");
        if(colors.size()!=(size_t)data.groups[band].count) throw std::runtime_error("Set colors needs one color for each color in the group.");
    }
}
inline void ValidateTransformation(const Character& c,const AppearanceContext& data,const TransformSettings& settings) {
    if(settings.links.empty() && settings.fills.empty() && !settings.trail && !settings.outline) throw std::runtime_error("Add at least one color link, set color, trail or outline.");
    ValidateLinks(data,settings.links,settings.shadeMask);
    ValidateFills(data,settings);
    if((int)settings.mode<0 || (int)settings.mode>2) throw std::runtime_error("Invalid transformation preview mode.");
    if(Combined(settings)) {
        if(settings.mode!=TransformMode::Automatic)throw std::runtime_error("Combined and toggle conditions cannot use a live override.");
        const auto rule=RuleValue(settings);PaletteData::ValidateCombinedRule(rule);
        auto all=PaletteData::RuleConditionSet(rule);
        if(settings.toggle) {
            if(!ContextSupported())throw std::runtime_error("Unsupported: toggle rules require the synchronized DLL host.");
            all.insert(all.end(),settings.toggle->start.begin(),settings.toggle->start.end());
            all.insert(all.end(),settings.toggle->stop.begin(),settings.toggle->stop.end());
        }
        for(const auto& condition:all)ValidateRuntimeCondition(c,data,condition);
        return;
    }
    if(settings.stat) {
        if(settings.mode!=TransformMode::Automatic || settings.hypeLevel!=-1 || !settings.activationTag.empty() || !settings.moveId.empty() || !settings.resourceId.empty() || settings.resourceValue!=-1)
            throw std::runtime_error("Battle stat conditions cannot combine with other triggers or live overrides.");
        if(!ContextSupported())throw std::runtime_error("Unsupported: battle stat conditions require the synchronized DLL host.");
        const auto sample=ReadStatProvider(c,data,*settings.stat);
        if(sample.availability!=HypeAvailability::Available)throw std::runtime_error(sample.message);
        return;
    }
    if(!settings.resourceId.empty() || settings.resourceValue!=-1) {
        if(settings.mode!=TransformMode::Automatic || settings.hypeLevel!=-1 || !settings.activationTag.empty() || !settings.moveId.empty())throw std::runtime_error("Character resources cannot combine with other triggers or live overrides.");
        const auto& resource=PaletteData::RequireCharacterResource(settings.resourceId,settings.resourceValue,c.Char_Name);
        if(PaletteData::ComputedResource(resource) && !ContextSupported())throw std::runtime_error("Unsupported: this resource requires the synchronized DLL host.");
        const auto sample=ReadResourceProvider(c,data,settings.resourceId);
        if(sample.availability!=HypeAvailability::Available)throw std::runtime_error(sample.message);
        return;
    }
    if(!settings.moveId.empty()) {
        if(settings.mode!=TransformMode::Automatic || settings.hypeLevel!=-1 || !settings.activationTag.empty())throw std::runtime_error("Character moves cannot combine with other triggers or live overrides.");
        ValidateCharacterMoveSupport(c,data,settings.moveId);return;
    }
    if(settings.hypeLevel!=-1) {
        if(settings.hypeLevel<0 || settings.hypeLevel>3 || settings.mode!=TransformMode::Automatic || !settings.activationTag.empty())throw std::runtime_error("Invalid or mixed Beowulf Hype predicate.");
        const auto sample=ReadHypeProvider(c,data);
        if(sample.availability!=HypeAvailability::Available)throw std::runtime_error(sample.message);
        return;
    }
    if(!settings.activationTag.empty() && !KnownNativeTrigger(settings.activationTag)) throw std::runtime_error("Unknown native animation trigger.");
    if(settings.mode==TransformMode::Automatic && settings.activationTag.empty() && TransformTrigger(c)=="preview-only")
        throw std::runtime_error("Automatic activation is validated for Annie and Filia Color 30 only. Use a manual preview here.");
}
inline DWORD FlagConditionNode(int bit,DWORD next,bool set=true) {
    Bytes node(48);node[0]=0x20;float flag=(float)bit;memcpy(node.data()+4,&flag,4);
    node[24]=1;Put(node,28,next);node[32]=set?0x15:0x12;
    const DWORD memory=Allocate(node.size());Write(memory,node);return memory;
}
inline DWORD TransformCondition(const Character& c,const TransformSettings& settings,int rangeIndex=0,DWORD contextGate=0) {
    if(settings.stat) {
        if(!contextGate)throw std::runtime_error("Missing battle stat gate.");
        return contextGate;
    }
    if(!settings.resourceId.empty()) {
        const auto& resource=PaletteData::RequireCharacterResource(settings.resourceId,settings.resourceValue,c.Char_Name);
        if(resource.encoding==PaletteData::ResourceEncoding::Flag) {
            // Flag bit != 0: the live-validated Filia Color 30 shape (kind 0x20, opcode 0x15).
            return FlagConditionNode(resource.variable+settings.resourceValue-1,0);
        }
        if(resource.encoding==PaletteData::ResourceEncoding::Count) {
            // Lower bound, then exclusive upper bound, as Beowulf Hype. NaN fails both.
            DWORD next=0;const auto comparisons=PaletteData::ResourceComparisons(resource,settings.resourceValue);
            for(auto it=comparisons.rbegin();it!=comparisons.rend();++it) {
                Bytes node(48);node[0]=1;Put(node,4,resource.variable);memcpy(node.data()+20,&it->rhs,4);
                node[24]=1;Put(node,28,next);node[32]=static_cast<unsigned char>(it->opcode);
                const DWORD memory=Allocate(node.size());Write(memory,node);next=memory;
            }
            return resource.requiredFlag>=0?FlagConditionNode(resource.requiredFlag,next,resource.requiredFlagSet):next;
        }
        if(!contextGate)throw std::runtime_error("Missing computed resource gate.");
        return contextGate;
    }
    if(!settings.moveId.empty()) {
        const auto move=PaletteData::FindCharacterMove(settings.moveId);
        if(!move || move->character!=c.Char_Name || rangeIndex<0 || rangeIndex>=(int)move->ranges.size())throw std::runtime_error("Unsupported character move predicate.");
        if(move->contextual && !contextGate)throw std::runtime_error("Missing synchronized move gate.");
        const auto range=move->ranges[rangeIndex];DWORD next=contextGate;
        for(auto comparison:std::array<std::pair<int,int>,2>{{{0x14,range.second},{0x13,range.first}}}) {
            Bytes node(48);node[0]=1;Put(node,4,0x27);float rhs=(float)comparison.second;memcpy(node.data()+20,&rhs,4);
            node[24]=1;Put(node,28,next);node[32]=static_cast<unsigned char>(comparison.first);
            const DWORD memory=Allocate(node.size());Write(memory,node);next=memory;
        }
        return next;
    }
    if(settings.hypeLevel>=0) {
        DWORD next=0;const auto comparisons=PaletteData::HypeComparisons(settings.hypeLevel);
        for(auto it=comparisons.rbegin();it!=comparisons.rend();++it) {
            Bytes node(48);node[0]=1;Put(node,4,0x64);memcpy(node.data()+20,&it->rhs,4);
            node[24]=1;Put(node,28,next);node[32]=static_cast<unsigned char>(it->opcode);
            const DWORD memory=Allocate(node.size());Write(memory,node);next=memory;
        }
        return next;
    }
    if(!settings.activationTag.empty()) {
        auto node=NativeTagCondition(settings.activationTag); DWORD memory=Allocate(node.size()); Write(memory,node); return memory;
    }
    if(TransformTrigger(c)=="annie-supers") {
        DWORD next=0;
        // Native linked comparisons are ANDed: animation >= 215, <= 239,
        // != 219 (the post-Autograph dispatcher). Each rule owns its own chain.
        for(auto comparison:std::array<std::pair<int,int>,3>{{{0x15,219},{0x14,239},{0x13,215}}}) {
            Bytes node(48); node[0]=1; Put(node,4,0x27);
            float rhs=(float)comparison.second; memcpy(node.data()+20,&rhs,4);
            node[24]=1; Put(node,28,next); node[32]=(unsigned char)comparison.first;
            DWORD memory=Allocate(node.size()); Write(memory,node); next=memory;
        }
        return next;
    }
    if(TransformTrigger(c)=="filia-color30-flag20") {
        Bytes node(48); node[0]=0x20; float flag=20; memcpy(node.data()+4,&flag,4);
        node[24]=1; node[32]=0x15;
        DWORD memory=Allocate(node.size()); Write(memory,node); return memory;
    }
    throw std::runtime_error("No validated automatic trigger for this character and palette.");
}
inline DWORD ConditionNode(const Bytes& node){const DWORD memory=Allocate(node.size());Write(memory,node);return memory;}
// DLL-owned literal at +4 (starts 0.0), compared >= 1.0, then the rest of the chain.
inline DWORD GateNode(DWORD next) {
    Bytes node(48);float one=1;memcpy(node.data()+20,&one,4);node[24]=1;Put(node,28,next);node[32]=0x13;return ConditionNode(node);
}
// Comparisons of kind-1 variable `variable`, head first, ending in `next`.
inline DWORD ComparisonChain(int variable,const std::vector<std::pair<int,float>>& comparisons,DWORD next) {
    for(auto it=comparisons.rbegin();it!=comparisons.rend();++it) {
        Bytes node(48);node[0]=1;Put(node,4,variable);memcpy(node.data()+20,&it->second,4);
        node[24]=1;Put(node,28,next);node[32]=static_cast<unsigned char>(it->first);next=ConditionNode(node);
    }
    return next;
}
// One record's complete graph for a combined or toggle rule. Native linked comparisons are
// ANDed, so each condition is a segment of one chain. The tag node goes last: chaining
// after its opcode is untested, while the comparison opcodes already chain live (Hype,
// moves, Annie). A toggle puts its latch gate first. Every record owns all its nodes and
// gates; nothing is shared between records (native teardown frees them per record).
inline DWORD CombinedCondition(const Character& c,const TransformSettings& settings,int rangeIndex,ColorAssignment& installing) {
    auto set=PaletteData::RuleConditionSet(RuleValue(settings));
    std::stable_partition(set.begin(),set.end(),[](const auto& condition){return condition.tag.empty();});
    DWORD next=0;
    for(auto it=set.rbegin();it!=set.rend();++it) {
        const auto& condition=*it;
        if(condition.stat) {
            next=GateNode(next);
            PaletteData::ResourceGate gate;gate.address=next+4;gate.stat=condition.stat;
            installing.resourceGates.push_back(gate);
        } else if(!condition.tag.empty()) {
            auto node=NativeTagCondition(condition.tag);Put(node,28,next);next=ConditionNode(node);
        } else if(condition.hypeLevel>=0) {
            std::vector<std::pair<int,float>> comparisons;
            for(const auto& comparison:PaletteData::HypeComparisons(condition.hypeLevel))comparisons.push_back({comparison.opcode,comparison.rhs});
            next=ComparisonChain(0x64,comparisons,next);
        } else if(!condition.moveId.empty()) {
            const auto move=PaletteData::FindCharacterMove(condition.moveId);
            if(!move || move->character!=c.Char_Name || rangeIndex<0 || rangeIndex>=(int)move->ranges.size())throw std::runtime_error("Unsupported character move predicate.");
            if(move->contextual) {
                if(!moveContextHooks.table)throw std::runtime_error("Move context table provider missing.");
                if(!installing.contextTable)installing.contextTable=moveContextHooks.table(c.Char_Name);
                const int route=installing.contextTable?installing.contextTable->Find(condition.moveId):-1;
                if(route<0)throw std::runtime_error("Move is absent from its context table.");
                next=GateNode(next);installing.contextGates.push_back({next+4,route});
            }
            const auto range=move->ranges[rangeIndex];
            next=ComparisonChain(0x27,{{0x13,(float)range.first},{0x14,(float)range.second}},next);
        } else {
            const auto& resource=PaletteData::RequireCharacterResource(condition.resourceId,condition.resourceValue,c.Char_Name);
            if(resource.encoding==PaletteData::ResourceEncoding::Flag) {
                next=FlagConditionNode(resource.variable+condition.resourceValue-1,next);
            } else if(resource.encoding==PaletteData::ResourceEncoding::Count) {
                std::vector<std::pair<int,float>> comparisons;
                for(const auto& comparison:PaletteData::ResourceComparisons(resource,condition.resourceValue))comparisons.push_back({comparison.opcode,comparison.rhs});
                next=ComparisonChain(resource.variable,comparisons,next);
                if(resource.requiredFlag>=0)next=FlagConditionNode(resource.requiredFlag,next,resource.requiredFlagSet);
            } else {
                next=GateNode(next);installing.resourceGates.push_back({next+4,condition.resourceId,condition.resourceValue});
            }
        }
    }
    if(settings.toggle) {
        // A toggle can need route tracking even without a separate native move gate.
        for(const auto* list:{&settings.toggle->start,&settings.toggle->stop})for(const auto& condition:*list) {
            const auto move=PaletteData::FindCharacterMove(condition.moveId);
            if(!move || !move->contextual)continue;
            if(!moveContextHooks.table)throw std::runtime_error("Move context table provider missing.");
            if(!installing.contextTable)installing.contextTable=moveContextHooks.table(c.Char_Name);
            if(!installing.contextTable || installing.contextTable->Find(condition.moveId)<0)
                throw std::runtime_error("Toggle move is absent from its context table.");
        }
        next=GateNode(next);PaletteData::ResourceGate gate;gate.address=next+4;gate.toggle=settings.toggle;installing.resourceGates.push_back(gate);
    }
    if(!next)throw std::runtime_error("Combined rule has no condition.");
    return next;
}
inline ColorAssignment CurrentColorAssignment(const Character& c,const AppearanceContext& data) {
    DWORD address=ColorLinkAddress(c,data);
    auto found=colorAssignments.find(address);
    if(found!=colorAssignments.end()) {
        if(!Valid(found->second.original)) throw std::runtime_error("Match changed; retry in the new match.");
        return found->second;
    }
    ColorAssignment assignment; assignment.original={data.actor,data.palette,address,c.ID,Read(address,12)};
    auto saved=originals.find(address); if(saved!=originals.end()) assignment.original=saved->second;
    return assignment;
}
inline DWORD AllocateRedirectTable(const Bytes& records) {
    // Native vector teardown at 0x48903f uses a 32-byte aligned allocation with
    // its original pointer stored at data-4 for buffers of at least 4096 bytes.
    const bool large=records.size()>=4096;
    const DWORD owner=Allocate(records.size()+(large?35:0));
    if(owner>UINT32_MAX-records.size()-(large?35:0))throw std::runtime_error("Native redirect allocation overflow.");
    const DWORD data=large?(owner+35)&~DWORD(31):owner;
    if(large){Bytes prefix(4);Put(prefix,0,owner);Write(data-4,prefix);}
    Write(data,records);return data;
}
inline void CommitColorAssignment(const Character& c,const AppearanceContext& data,const ColorAssignment& assignment) {
    DWORD address=assignment.original.address;
    if(!Valid(assignment.original)) throw std::runtime_error("Match changed; retry in the new match.");
    std::vector<PaletteData::Transformation> rules;
    for(const auto& settings:assignment.transformations) {
        ValidateTransformation(c,data,settings);
        rules.push_back(RuleValue(settings));
    }
    PaletteData::ValidateRuleConflicts(rules);
    ValidateLinks(data,assignment.staticLinks,assignment.staticMask);
    const auto current=colorAssignments.find(address);
    if(current!=colorAssignments.end() && current->second.staticLinks==assignment.staticLinks && current->second.staticMask==assignment.staticMask &&
        current->second.transformations==assignment.transformations && Read(address,12)==current->second.installedHeader) return;
    const bool restoring=assignment.staticLinks.empty() && assignment.transformations.empty();
    DWORD begin=0,end=0;
    memcpy(&begin,assignment.original.header.data(),4); memcpy(&end,assignment.original.header.data()+4,4);
    if(end<begin || (end-begin)%44 || end-begin>44*1024) throw std::runtime_error("Unsupported native color-link vector.");
    const auto plan=PaletteData::BuildRedirectPlan(Read(begin,end-begin),assignment.staticLinks,assignment.staticMask,rules,(int)data.groups.size(),kPaintsColorFills);
    auto installing=assignment;installing.contextGates.clear();installing.resourceGates.clear();installing.contextTable=nullptr;installing.contextCharacter=c.Char_Name;installing.paletteIndex=c.Current_Pallete_Num;
    Bytes records;
    installing.trailOffsets.clear();installing.outlineOffsets.clear();
    for(auto entry:plan) {
        if(entry.trail)installing.trailOffsets.push_back(records.size()+9);
        if(entry.outline)installing.outlineOffsets.emplace_back(records.size()+9,entry.outlineStatic);
        if(entry.conditionRule>=0) {
            // The reproduced cleanup crash freed a gate referenced by two
            // records. Each record must own its complete independent graph.
            const auto& settings=assignment.transformations.at(entry.conditionRule);
            if(Combined(settings)) {
                PaletteData::RedirectPut(entry.bytes.data()+12,CombinedCondition(c,settings,entry.conditionRange,installing));entry.bytes[16]=1;
                records.insert(records.end(),entry.bytes.begin(),entry.bytes.end());continue;
            }
            const auto move=PaletteData::FindCharacterMove(settings.moveId);
            DWORD gate=0;
            const auto resource=PaletteData::FindCharacterResource(settings.resourceId);
            if(settings.stat) {
                // DLL-owned gate, as for computed resources: literal operand compared >= 1.0, starts closed.
                Bytes node(48);float one=1;memcpy(node.data()+20,&one,4);node[24]=1;node[32]=0x13;
                gate=Allocate(node.size());Write(gate,node);
                PaletteData::ResourceGate statGate;statGate.address=gate+4;statGate.stat=settings.stat;
                installing.resourceGates.push_back(statGate);
            } else if(resource && PaletteData::ComputedResource(*resource)) {
                // DLL-owned gate: literal operand at +4, compared >= 1.0. Starts closed.
                Bytes node(48);float one=1;memcpy(node.data()+20,&one,4);node[24]=1;node[32]=0x13;
                gate=Allocate(node.size());Write(gate,node);
                installing.resourceGates.push_back({gate+4,settings.resourceId,settings.resourceValue});
            } else if(move && move->contextual) {
                if(!moveContextHooks.table)throw std::runtime_error("Move context table provider missing.");
                if(!installing.contextTable)installing.contextTable=moveContextHooks.table(c.Char_Name);
                const int route=installing.contextTable?installing.contextTable->Find(settings.moveId):-1;
                if(route<0)throw std::runtime_error("Move is absent from its context table.");
                Bytes node(48);float one=1;memcpy(node.data()+20,&one,4);node[24]=1;node[32]=0x13;
                gate=Allocate(node.size());Write(gate,node);
                installing.contextGates.push_back({gate+4,route});
            }
            const DWORD condition=TransformCondition(c,settings,entry.conditionRange,gate);
            PaletteData::RedirectPut(entry.bytes.data()+12,condition);entry.bytes[16]=1;
        }
        records.insert(records.end(),entry.bytes.begin(),entry.bytes.end());
    }
    // A normal preview can contain no records on palettes without native links.
    Bytes header(12);
    if(restoring)header=assignment.original.header;
    else if(!records.empty()) {
        DWORD memory=AllocateRedirectTable(records);
        Put(header,0,memory); Put(header,4,memory+(DWORD)records.size()); Put(header,8,memory+(DWORD)records.size());
    }
    const auto previousHeader=Read(address,12);
    auto previousOriginals=originals; auto previousAssignments=colorAssignments;
    try {
        AppearanceTransaction(assignment.original,[&]() {
            if(Word(data.actor+0x328)!=data.palette || Read(data.actor+0x330,1)[0]!=c.Current_Pallete_Num) throw std::runtime_error("Character palette data changed.");
            Write(address,header);
            if(Read(address,12)!=header) throw std::runtime_error("Color-link write verification failed.");
            if(restoring){originals.erase(address);colorAssignments.erase(address);}
            else {
                originals[address]=assignment.original;
                installing.installedHeader=header;colorAssignments[address]=installing;
            }
        });
        ++colorAssignmentRevision;ReconcileContextHost();Refresh();
    } catch(const std::exception& error) {
        auto message=std::string(error.what());
        ++colorAssignmentRevision;
        try {
            AppearanceTransaction(assignment.original,[&]() { Write(address,previousHeader); if(Read(address,12)!=previousHeader)throw std::runtime_error("Restore verification failed."); });
            originals=previousOriginals; colorAssignments=previousAssignments;ReconcileContextHost();Refresh();
        } catch(...) { throw std::runtime_error(message+" Color-link restoration also failed; match may have ended."); }
        throw std::runtime_error(message+" Previous color links restored.");
    }
}
inline void ApplyColorLinks(const Character& c) {
    auto data=AppearanceData(c);
    if(colorLinks.empty()) throw std::runtime_error("Add at least one always-on color link.");
    ValidateLinks(data,colorLinks,linkShadeMask);
    auto assignment=CurrentColorAssignment(c,data); assignment.staticLinks=colorLinks; assignment.staticMask=linkShadeMask;
    CommitColorAssignment(c,data,assignment); appearanceStatus="Always-on color links applied; transformation settings preserved.";
}
inline void ResetColorLinks(const Character& c) {
    auto data=AppearanceData(c); auto assignment=CurrentColorAssignment(c,data);
    assignment.staticLinks.clear(); CommitColorAssignment(c,data,assignment);
    appearanceStatus="Always-on links reset; transformation settings preserved.";
}
inline void ApplyTransformation(const Character& c,const TransformSettings& settings) {
    auto data=AppearanceData(c); ValidateTransformation(c,data,settings);
    auto assignment=CurrentColorAssignment(c,data);
    auto found=std::find_if(assignment.transformations.begin(),assignment.transformations.end(),[&](const auto& rule){return rule.id==settings.id;});
    if(found==assignment.transformations.end()) assignment.transformations.push_back(settings); else *found=settings;
    CommitColorAssignment(c,data,assignment);
}
inline void ResetTransformation(const Character& c,const std::string& id="legacy") {
    auto data=AppearanceData(c); auto assignment=CurrentColorAssignment(c,data);
    assignment.transformations.erase(std::remove_if(assignment.transformations.begin(),assignment.transformations.end(),[&](const auto& rule){return rule.id==id;}),assignment.transformations.end()); CommitColorAssignment(c,data,assignment);
}
