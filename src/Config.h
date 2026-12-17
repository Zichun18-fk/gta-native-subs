#pragma once

#include <filesystem>
#include <string>

namespace gtasubs {

struct SourceConfig {
    bool radio = true;
    bool music = true;
    bool npc = false;
    bool police = false;

    int Count() const;
};

struct OverlayConfig {
    int width = 1100;
    int fontSize = 28;
    int opacity = 244;
    bool showChannelLabels = true;
    bool bold = true;
    int insetPercent = 3;
    int horizontalPercent = 50;
    int sideVerticalPercent = 42;
    int verticalPercent = 90;
    int outlineWidth = 3;
    int englishScalePercent = 70;
    int lineGap = 6;
    bool english = true;
    bool showPanelOnStart = false;
    bool demoMode = false;
    std::string fontFamily = "OPPO Sans";
    std::string horizontalAlign = "center";
};

struct Config {
    std::wstring engineRoot;
    std::filesystem::path dataDirectory;
    SourceConfig sources;
    OverlayConfig overlay;
    int offsetMs = 0;
    bool captureEnabled = true;
    bool speechHooksEnabled = true;
    bool nativeMatcher = true;
    std::string loopbackMode = "auto";
    std::string hotkeyToggleCaptions = "Ctrl+F6";
    std::string hotkeyTogglePanel = "Ctrl+F7";
};

bool LoadConfig(const std::filesystem::path& path, Config& config, std::wstring& error);
bool SaveConfig(const std::filesystem::path& path, const Config& config, std::wstring& error);
bool ResolveEngineRoot(const std::filesystem::path& moduleDirectory, Config& config, std::wstring& error);

}  // namespace gtasubs

