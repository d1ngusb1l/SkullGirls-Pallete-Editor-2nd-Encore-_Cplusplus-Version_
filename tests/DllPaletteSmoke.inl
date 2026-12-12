// Included inside AdvancedPalette. Only enabled in explicit validation builds.
void RunDllSmoke() {
    using namespace OverlayEditor;
    auto c=Model(0);auto baseline=CapturePalette(c);nlohmann::json report;std::string v8Result="not reached";
    auto restore=[&](){ApplyPalette(c,baseline);};
    try {
        auto data=AppearanceData(c);CheckAppearanceBand(data,13);CheckAppearanceBand(data,14);
        auto expected=baseline;
        expected.colors[data.groups[13].start]^=0x00010101;
        expected.overlay=PaletteData::Overlay{"Fire",{13},1,0};
        expected.rainbow=PaletteData::Rainbow{{14},6,12};
        expected.colorLinks=PaletteData::ColorLinks{{{3,4}},255};
        expected.transformations={PaletteData::Transformation{{{4,3}},255,0,"SUPER",""}};
        ApplyPalette(c,expected);
        auto path=std::filesystem::path("dll-smoke-palette.pal");
        PaletteData::AtomicWrite(path,PaletteData::EncodePal(CapturePalette(c)));
        restore();ApplyPalette(c,PaletteData::ReadFile(path));
        if(PaletteData::Encode(CapturePalette(c))!=PaletteData::Encode(expected))throw std::runtime_error("DLL effect round-trip mismatch.");
        auto invalid=PaletteData::EncodePal(expected);invalid.pop_back();
        bool rejected=false;try {PaletteData::DecodePal(invalid);}catch(...){rejected=true;}
        if(!rejected)throw std::runtime_error("Truncated file accepted.");
        auto legacy=PaletteData::DecodePal(PaletteData::EncodePal(expected,true));
        if(!legacy.legacy || legacy.colors!=expected.colors)throw std::runtime_error("DLL legacy export mismatch.");

        // V6/V7: super-shadow trail, base line effect and a rule-linked line effect.
        auto editorEffects=expected;
        editorEffects.superShadow=PaletteData::SuperShadow{"Space",0,0,30,90};
        editorEffects.lineEffects=PaletteData::LineEffects{"Fire",70,40,120,50,80,20,15};
        editorEffects.transformations[0].lineEffects=PaletteData::LineEffects{"",0,100,240,80,100,0,10};
        auto effectsOf=[](const PaletteData::Document& d) {
            nlohmann::json e={{"trail",d.superShadow?PaletteData::Encode(d)["effects"]["superShadow"]:nlohmann::json(nullptr)},
                {"lines",d.lineEffects?PaletteData::WriteLineEffects(*d.lineEffects):nlohmann::json(nullptr)},{"rules",nlohmann::json::array()}};
            for(const auto& rule:d.transformations)e["rules"].push_back(rule.lineEffects?PaletteData::WriteLineEffects(*rule.lineEffects):nlohmann::json(nullptr));
            return e;
        };
        ApplyPalette(c,editorEffects);
        auto v7=std::filesystem::path("dll-smoke-v7.pal");
        PaletteData::AtomicWrite(v7,PaletteData::EncodePal(CapturePalette(c)));
        restore();
        if(CapturePalette(c).superShadow || CapturePalette(c).lineEffects)throw std::runtime_error("Baseline restore kept editor effects.");
        ApplyPalette(c,PaletteData::ReadFile(v7));
        const auto loaded=CapturePalette(c);
        if(PaletteData::Encode(loaded)!=PaletteData::Encode(editorEffects) || PaletteData::Encode(loaded)["version"]!=7)
            throw std::runtime_error("V7 trail/line/rule effect round-trip mismatch.");
        // A legacy (colors-only) import removes the rules and keeps the other editor effects.
        auto legacyColors=PaletteData::DecodePal(PaletteData::EncodePal(baseline,true));
        ApplyPalette(c,legacyColors);
        const auto afterLegacy=CapturePalette(c);
        auto withoutRules=editorEffects;withoutRules.transformations.clear();
        if(afterLegacy.colors!=baseline.colors || effectsOf(afterLegacy)!=effectsOf(withoutRules) || !afterLegacy.transformations.empty())
            throw std::runtime_error("Legacy import kept rules or changed trail/line effects.");
        // An older extended file (V3, written before these effects) clears them.
        ApplyPalette(c,PaletteData::ReadFile(path));
        const auto afterV3=CapturePalette(c);
        if(afterV3.superShadow || afterV3.lineEffects || afterV3.transformations.empty() || afterV3.transformations[0].lineEffects)
            throw std::runtime_error("V3 import kept trail/line effects.");

        // V8: a character resource rule, when the slot-0 fighter has an available resource.
        v8Result="skipped: no available character resource for "+c.Char_Name;
        for(const auto& resource:PaletteData::CharacterResources())if(resource.character==c.Char_Name) {
            if(ReadResourceProvider(c,data,resource.id).availability!=HypeAvailability::Available)continue;
            if(resource.encoding==PaletteData::ResourceEncoding::ComputedDigit && !ContextSupported())continue;
            auto withResource=expected;
            PaletteData::Transformation rule{{{4,3}},255,0,"","","resource","Resource",true};
            rule.resourceId=resource.id;rule.resourceValue=resource.values.back().value;
            withResource.transformations={rule};
            ApplyPalette(c,withResource);
            auto v8=std::filesystem::path("dll-smoke-v8.pal");
            PaletteData::AtomicWrite(v8,PaletteData::EncodePal(CapturePalette(c)));
            restore();ApplyPalette(c,PaletteData::ReadFile(v8));
            const auto loaded8=CapturePalette(c);
            if(PaletteData::Encode(loaded8)!=PaletteData::Encode(withResource) || PaletteData::Encode(loaded8)["version"]!=8)
                throw std::runtime_error("V8 character resource round-trip mismatch.");
            v8Result=std::string("passed: ")+resource.id;break;
        }

        restore();
        if(PaletteData::Encode(CapturePalette(c))!=PaletteData::Encode(baseline))throw std::runtime_error("DLL baseline restoration mismatch.");

        // Real palette files (smoke-palettes/*.pal) for every on-screen fighter of the same character:
        // apply, compare what the editor captures, then restore that fighter's own palette.
        nlohmann::json corpus=nlohmann::json::array();
        int corpusFailures=0;
        std::error_code missing;
        for(const auto& entry:std::filesystem::directory_iterator("smoke-palettes",missing)) {
            if(entry.path().extension()!=L".pal")continue;
            nlohmann::json result={{"file",PaletteData::PathText(entry.path().filename())}};
            try {
                const auto document=PaletteData::ReadFile(entry.path());
                result["format"]=document.legacy?nlohmann::json("legacy"):PaletteData::Encode(document)["version"];
                result["character"]=document.character;
                int slot=-1;
                for(int s=0;s<6 && slot<0;s++)try {if(Model(s).Char_Name==document.character)slot=s;}catch(...){}
                if(slot<0){result["result"]="skipped: character not in match";corpus.push_back(result);continue;}
                if(document.secondOverlay){result["result"]="skipped: two-texture files load through the overlay preparation path";corpus.push_back(result);continue;}
                auto target=Model(slot);
                const auto own=CapturePalette(target);
                result["slot"]=slot;
                try {
                    ApplyPalette(target,document);
                    const auto captured=CapturePalette(target);
                    bool match=captured.colors==document.colors && captured.lineColor==document.lineColor &&
                        captured.shadow1==document.shadow1 && captured.shadow2==document.shadow2;
                    if(!document.legacy) {
                        auto a=PaletteData::Encode(captured),b=PaletteData::Encode(document);
                        match=match && a["effects"]==b["effects"];
                    }
                    result["result"]=match?"applied and matched":"applied but captured state differs";
                    if(!match)++corpusFailures;
                }catch(const std::exception& error) {
                    result["result"]=std::string("rejected before writing: ")+error.what();
                }
                ApplyPalette(target,own);
                if(PaletteData::Encode(CapturePalette(target))!=PaletteData::Encode(own)){result["restored"]=false;++corpusFailures;}
            }catch(const std::exception& error) {
                result["result"]=std::string("unreadable: ")+error.what();++corpusFailures;
            }
            corpus.push_back(result);
        }
        report={{"passed",corpusFailures==0},{"restored",true},{"v8",v8Result},{"renderThread",GetCurrentThreadId()},
            {"fullEffectsRoundTrip",true},{"legacyCompatibility",true},{"invalidFileRejected",true},
            {"v7TrailLineRuleRoundTrip",true},{"legacyImportKeepsEditorEffects",true},{"v3ImportClearsEditorEffects",true},
            {"corpus",corpus},{"corpusFailures",corpusFailures}};
    } catch(const std::exception& e) {
        bool restored=false;try{restore();restored=PaletteData::Encode(CapturePalette(c))==PaletteData::Encode(baseline);}catch(...){}
        report={{"passed",false},{"restored",restored},{"error",e.what()}};
    }
    PaletteData::AtomicWriteText("dll-smoke-result.json",report.dump(2));
}
