// Included inside OverlayEditor. Only the UI thread may inspect or change editor state.
struct PresetJob {
#ifdef SGPE_DLL_HOST
    std::future<nlohmann::json> pending;
    std::string owner;
#endif
    template<class Capture,class Restore>
    void Draw(const char* name,std::string& message,Capture capture,Restore restore) {
#ifdef SGPE_DLL_HOST
        if(pending.valid()) {
            if(pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready) {
                ImGui::TextDisabled("Working on %s preset...",name);
                return;
            }
            auto result=pending.get();
            if(result.is_null()) message=std::string("Saved ")+name+"-preset.json.";
            else if(owner==selectionKey) restore(result);
            else message="Palette changed. Load the preset again.";
        }
#endif
        ImGui::PushID(name);
        const bool open=ImGui::CollapsingHeader("Presets");
        bool save=false,load=false;
        if(open) {
            save=ImGui::Button("Save preset");
            ImGui::SameLine();
            load=ImGui::Button("Load preset");
        }
        ImGui::PopID();
        if(!save && !load)return;
        auto work=[path=std::string(name)+"-preset.json",save,
                   snapshot=save?capture():nlohmann::json()]() {
            if(save) {
                PaletteData::AtomicWriteText(path,snapshot.dump(2));
                return nlohmann::json();
            }
            std::ifstream input(path);
            if(!input)throw std::runtime_error("Cannot open "+path);
            auto data=nlohmann::json::parse(input);
            if(!data.is_object())throw std::runtime_error("Expected a preset object.");
            return data;
        };
#ifdef SGPE_DLL_HOST
        owner=selectionKey;
        pending=PaletteJobs::FileWork(std::move(work));
        message.clear();
#else
        auto result=work();
        if(save)message=std::string("Saved ")+name+"-preset.json.";
        else restore(result);
#endif
    }
};
