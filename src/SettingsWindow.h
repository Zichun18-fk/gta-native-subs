#pragma once

#include "Config.h"
#include "MatchEngine.h"

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

namespace gtasubs {

class SettingsWindow final {
public:
    enum class StatusTone {
        Neutral,
        Good,
        Warning,
        Error,
    };

    struct StatusLine {
        std::string text;
        StatusTone tone = StatusTone::Neutral;

        bool operator==(const StatusLine&) const = default;
    };

    struct Status {
        StatusLine engine;
        StatusLine audio;
        StatusLine hooks;

        bool operator==(const Status&) const = default;
    };

    using ApplyCallback = std::function<void(const Config&)>;
    using StatusProvider = std::function<Status()>;
    using PreviewProvider = std::function<CaptionSnapshot()>;

    SettingsWindow();
    ~SettingsWindow();

    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    bool Create(HINSTANCE instance, const Config& config, ApplyCallback applyCallback,
                StatusProvider statusProvider, PreviewProvider previewProvider,
                std::wstring& error);
    void Toggle();
    void Show();
    void Hide();
    bool visible() const;
    bool PreTranslateMessage(MSG& message);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gtasubs
