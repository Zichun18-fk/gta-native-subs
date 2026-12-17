#include "Config.h"

#include "Common.h"
#include "Logger.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <vector>

namespace gtasubs {

namespace {

using Json = nlohmann::json;

template <typename T>
void ReadNumber(const Json& object, const char* key, T& value) {
    if (object.contains(key) && object[key].is_number()) {
        value = object[key].get<T>();
    }
}

void ReadBool(const Json& object, const char* key, bool& value) {
    if (object.contains(key) && object[key].is_boolean()) {
        value = object[key].get<bool>();
    }
}

bool HasEngine(const std::filesystem::path& directory) {
    std::error_code error;
    return std::filesystem::is_regular_file(directory / "GameSub" / "resources.json", error);
}

}  // namespace

int SourceConfig::Count() const {
    return static_cast<int>(radio) + static_cast<int>(music) + static_cast<int>(npc) + static_cast<int>(police);
}

bool LoadConfig(const std::filesystem::path& path, Config& config, std::wstring& error) {
    std::error_code fsError;
    if (!std::filesystem::is_regular_file(path, fsError)) {
        Logger::Instance().Warn("Config not found, using defaults: " + WideToUtf8(path.wstring()));
        return true;
    }

    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
        error = L"Cannot open config: " + path.wstring();
        return false;
    }

    Json root;
    try {
        stream >> root;
    } catch (const std::exception& exception) {
        error = L"Invalid JSON in config: " + Utf8ToWide(exception.what());
        return false;
    }

    if (!root.is_object()) {
        error = L"Config root must be a JSON object";
        return false;
    }

    if (root.contains("engineRoot") && root["engineRoot"].is_string()) {
        config.engineRoot = Utf8ToWide(root["engineRoot"].get<std::string>());
    }
    if (root.contains("loopbackMode") && root["loopbackMode"].is_string()) {
        const std::string mode = root["loopbackMode"].get<std::string>();
        if (mode == "auto" || mode == "process" || mode == "default") {
            config.loopbackMode = mode;
        }
    }
    ReadNumber(root, "offsetMs", config.offsetMs);
    ReadBool(root, "captureEnabled", config.captureEnabled);
    ReadBool(root, "speechHooksEnabled", config.speechHooksEnabled);
    ReadBool(root, "nativeMatcher", config.nativeMatcher);
    if (root.contains("hotkeys") && root["hotkeys"].is_object()) {
        if (root["hotkeys"].contains("toggleCaptions") &&
            root["hotkeys"]["toggleCaptions"].is_string()) {
            config.hotkeyToggleCaptions =
                root["hotkeys"]["toggleCaptions"].get<std::string>();
        }
        if (root["hotkeys"].contains("togglePanel") &&
            root["hotkeys"]["togglePanel"].is_string()) {
            config.hotkeyTogglePanel = root["hotkeys"]["togglePanel"].get<std::string>();
        }
    }

    if (root.contains("sources") && root["sources"].is_object()) {
        const auto& sources = root["sources"];
        ReadBool(sources, "radio", config.sources.radio);
        ReadBool(sources, "music", config.sources.music);
        ReadBool(sources, "npc", config.sources.npc);
        ReadBool(sources, "police", config.sources.police);
    }

    if (root.contains("overlay") && root["overlay"].is_object()) {
        const auto& overlay = root["overlay"];
        ReadNumber(overlay, "width", config.overlay.width);
        ReadNumber(overlay, "fontSize", config.overlay.fontSize);
        ReadNumber(overlay, "opacity", config.overlay.opacity);
        ReadNumber(overlay, "outlineWidth", config.overlay.outlineWidth);
        ReadNumber(overlay, "englishScalePercent", config.overlay.englishScalePercent);
        ReadNumber(overlay, "lineGap", config.overlay.lineGap);
        ReadNumber(overlay, "insetPercent", config.overlay.insetPercent);
        ReadNumber(overlay, "horizontalPercent", config.overlay.horizontalPercent);
        ReadNumber(overlay, "sideVerticalPercent", config.overlay.sideVerticalPercent);
        ReadNumber(overlay, "verticalPercent", config.overlay.verticalPercent);
        ReadBool(overlay, "showChannelLabels", config.overlay.showChannelLabels);
        ReadBool(overlay, "bold", config.overlay.bold);
        ReadBool(overlay, "english", config.overlay.english);
        ReadBool(overlay, "showPanelOnStart", config.overlay.showPanelOnStart);
        ReadBool(overlay, "demoMode", config.overlay.demoMode);
        if (overlay.contains("fontFamily") && overlay["fontFamily"].is_string()) {
            config.overlay.fontFamily = overlay["fontFamily"].get<std::string>();
        }
        if (overlay.contains("horizontalAlign") && overlay["horizontalAlign"].is_string()) {
            const std::string align = overlay["horizontalAlign"].get<std::string>();
            if (align == "left" || align == "center" || align == "right") {
                config.overlay.horizontalAlign = align;
            }
        }
    }

    config.overlay.width = std::clamp(config.overlay.width, 320, 2400);
    config.overlay.fontSize = std::clamp(config.overlay.fontSize, 14, 64);
    config.overlay.opacity = std::clamp(config.overlay.opacity, 80, 255);
    config.overlay.outlineWidth = std::clamp(config.overlay.outlineWidth, 0, 10);
    config.overlay.englishScalePercent =
        std::clamp(config.overlay.englishScalePercent, 50, 110);
    config.overlay.lineGap = std::clamp(config.overlay.lineGap, 0, 24);
    config.overlay.insetPercent = std::clamp(config.overlay.insetPercent, 0, 25);
    config.overlay.horizontalPercent = std::clamp(config.overlay.horizontalPercent, 0, 100);
    config.overlay.sideVerticalPercent =
        std::clamp(config.overlay.sideVerticalPercent, 20, 65);
    config.overlay.verticalPercent = std::clamp(config.overlay.verticalPercent, 55, 96);
    if (config.overlay.fontFamily.empty()) {
        config.overlay.fontFamily = "OPPO Sans";
    }
    return true;
}

bool SaveConfig(const std::filesystem::path& path, const Config& config, std::wstring& error) {
    Json root = {
        {"engineRoot", WideToUtf8(config.engineRoot)},
        {"captureEnabled", config.captureEnabled},
        {"speechHooksEnabled", config.speechHooksEnabled},
        {"nativeMatcher", config.nativeMatcher},
        {"loopbackMode", config.loopbackMode},
        {"hotkeys",
         {
             {"toggleCaptions", config.hotkeyToggleCaptions},
             {"togglePanel", config.hotkeyTogglePanel},
         }},
        {"offsetMs", config.offsetMs},
        {"sources",
         {
             {"radio", config.sources.radio},
             {"music", config.sources.music},
             {"npc", config.sources.npc},
             {"police", config.sources.police},
         }},
        {"overlay",
         {
             {"width", config.overlay.width},
             {"fontSize", config.overlay.fontSize},
             {"opacity", config.overlay.opacity},
             {"showChannelLabels", config.overlay.showChannelLabels},
             {"bold", config.overlay.bold},
             {"insetPercent", config.overlay.insetPercent},
             {"horizontalPercent", config.overlay.horizontalPercent},
             {"sideVerticalPercent", config.overlay.sideVerticalPercent},
             {"verticalPercent", config.overlay.verticalPercent},
             {"outlineWidth", config.overlay.outlineWidth},
             {"englishScalePercent", config.overlay.englishScalePercent},
             {"lineGap", config.overlay.lineGap},
             {"english", config.overlay.english},
             {"showPanelOnStart", config.overlay.showPanelOnStart},
             {"demoMode", config.overlay.demoMode},
             {"fontFamily", config.overlay.fontFamily},
             {"horizontalAlign", config.overlay.horizontalAlign},
         }},
    };

    const std::filesystem::path temporary = path.wstring() + L".tmp";
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) {
            error = L"Cannot write config: " + temporary.wstring();
            return false;
        }
        const std::string text = root.dump(2) + "\n";
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
    }

    std::error_code fsError;
    std::filesystem::remove(path, fsError);
    std::filesystem::rename(temporary, path, fsError);
    if (fsError) {
        error = L"Cannot replace config: " + Utf8ToWide(fsError.message());
        return false;
    }
    return true;
}

bool ResolveEngineRoot(const std::filesystem::path& moduleDirectory, Config& config, std::wstring& error) {
    if (!config.engineRoot.empty() && HasEngine(config.engineRoot)) {
        return true;
    }

    if (const wchar_t* environment = _wgetenv(L"GTASUBS_ENGINE_ROOT");
        environment != nullptr && *environment != L'\0') {
        const std::filesystem::path candidate(environment);
        if (HasEngine(candidate)) {
            config.engineRoot = candidate.wstring();
            return true;
        }
    }
    if (const wchar_t* environment = _wgetenv(L"VEYRA_LOCALIZATIONPLUS_ROOT");
        environment != nullptr && *environment != L'\0') {
        const std::filesystem::path candidate(environment);
        if (HasEngine(candidate)) {
            config.engineRoot = candidate.wstring();
            return true;
        }
    }

    std::vector<std::filesystem::path> candidates;
    std::error_code fsError;
    for (std::filesystem::path current = moduleDirectory; !current.empty(); current = current.parent_path()) {
        candidates.push_back(current / "Veyra-LocalizationPlus");
        candidates.push_back(current / "GTA6Subtitles-0.3.0");
        candidates.push_back(current);
        if (current == current.root_path()) {
            break;
        }
    }

    std::filesystem::path root = moduleDirectory;
    for (int i = 0; i < 3 && !root.empty(); ++i) {
        root = root.parent_path();
    }
    if (!root.empty() && std::filesystem::is_directory(root, fsError)) {
        for (const auto& entry : std::filesystem::directory_iterator(root, fsError)) {
            if (!entry.is_directory(fsError)) {
                continue;
            }
            const std::wstring name = entry.path().filename().wstring();
            if (name.rfind(L"Veyra-LocalizationPlus", 0) == 0 ||
                name.rfind(L"GTA6Subtitles", 0) == 0) {
                candidates.push_back(entry.path());
            }
        }
    }

    for (const auto& candidate : candidates) {
        if (HasEngine(candidate)) {
            config.engineRoot = candidate.wstring();
            Logger::Instance().Info("Resolved GameSub engine root: " + WideToUtf8(config.engineRoot));
            return true;
        }
    }

    error = L"Cannot locate Veyra-LocalizationPlus or GTA6Subtitles GameSub data. Set engineRoot in gtasubs.ini.";
    return false;
}

}  // namespace gtasubs

