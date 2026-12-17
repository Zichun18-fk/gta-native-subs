#pragma once

#include "Config.h"
#include "MatchEngine.h"

#include <windows.h>

#include <array>
#include <functional>
#include <string>

namespace gtasubs {

struct OverlayRenderState {
    CaptionSnapshot snapshot;
    std::string engineStatus;
    std::string audioStatus;
    std::string sourceStatus;
    std::string hookStatus;
    float audioPeak = 0.0f;
};

class OverlayWindow final {
public:
    using StateProvider = std::function<OverlayRenderState()>;
    using PanelToggleCallback = std::function<void()>;
    using MessagePreFilter = std::function<bool(MSG&)>;

    OverlayWindow() = default;
    ~OverlayWindow();

    bool Create(HINSTANCE instance, const Config& config, StateProvider stateProvider,
                std::wstring& error);
    void RunMessageLoop();
    void SetConfig(const OverlayConfig& config);
    void SetPanelToggleCallback(PanelToggleCallback callback);
    void SetMessagePreFilter(MessagePreFilter filter);
    void Close();

private:
    enum class Zone {
        Media = 0,
        Police = 1,
        Npc = 2,
    };

    struct ZoneBinding {
        OverlayWindow* owner = nullptr;
        Zone zone = Zone::Media;
    };

    struct ZoneRuntime {
        HWND window = nullptr;
        bool visible = false;
        std::string lastKey;
    };

    static constexpr UINT_PTR kUpdateTimer = 1;
    static constexpr int kToggleCaptionsHotkey = 1001;
    static constexpr int kTogglePanelHotkey = 1002;

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(HWND window, Zone zone, UINT message, WPARAM wParam, LPARAM lParam);

    void Update();
    void CloseWindows();
    void RegisterHotkeys();
    void UnregisterHotkeys();
    void RefreshAnimationPreference();
    static std::wstring ChannelTitle(Channel channel);

    HWND window_ = nullptr;
    HINSTANCE instance_ = nullptr;
    bool classRegistered_ = false;
    OverlayConfig config_;
    std::string hotkeyToggleCaptions_;
    std::string hotkeyTogglePanel_;
    StateProvider stateProvider_;
    PanelToggleCallback panelToggleCallback_;
    MessagePreFilter messagePreFilter_;
    OverlayRenderState renderState_;
    bool captionsVisible_ = true;
    bool animationsEnabled_ = true;
    bool hotkeysRegistered_ = false;
    bool gdiplusStarted_ = false;
    ULONG_PTR gdiplusToken_ = 0;
    std::array<ZoneBinding, 3> zoneBindings_;
    std::array<ZoneRuntime, 3> zones_;
};

}  // namespace gtasubs
