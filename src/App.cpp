#include "App.h"

#include "Common.h"
#include "Config.h"
#include "EngineController.h"
#include "Logger.h"
#include "OverlayWindow.h"
#include "ProcessLoopbackCapture.h"
#include "SettingsWindow.h"
#include "TargetHooks.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <thread>

namespace gtasubs {

namespace {

CaptionSnapshot MakeDemoSnapshot() {
    CaptionSnapshot snapshot;
    const int64_t until = NowMicroseconds() + 120'000'000;

    CaptionLine npc;
    npc.channel = Channel::Npc;
    npc.id = "demo-npc";
    npc.chinese = "这附近最近不太平，晚上最好别一个人走。";
    npc.english = "It's not safe around here lately. Don't walk alone at night.";
    npc.previous = CueText{"你听见刚才那声了吗？", "Did you hear that just now?"};
    npc.next = CueText{"我会记住的。", "I'll keep that in mind."};
    npc.untilUs = until;
    snapshot.At(Channel::Npc) = npc;

    CaptionLine radio;
    radio.channel = Channel::Radio;
    radio.id = "demo-radio";
    radio.chinese = "欢迎收听今晚的本地新闻，我们稍后关注沿海地区的天气变化。";
    radio.english = "Welcome to tonight's local news. Weather along the coast is coming up.";
    radio.previous = CueText{"这里是洛圣都公共电台。", "This is Los Santos Public Radio."};
    radio.next = CueText{"接下来是一段交通快讯。", "Traffic updates are next."};
    radio.untilUs = until;
    snapshot.At(Channel::Radio) = radio;

    CaptionLine police;
    police.channel = Channel::Police;
    police.id = "demo-police";
    police.chinese = "所有单位注意，海滨大道发生车辆碰撞，请就近单位前往处置。";
    police.english = "All units, collision reported on Ocean Drive. Nearby units respond.";
    police.untilUs = until;
    snapshot.At(Channel::Police) = police;

    CaptionLine music;
    music.channel = Channel::Music;
    music.id = "demo-music";
    music.song = "Midnight Lines - Demo Artist";
    music.chinese = "沿着灯火一直向前";
    music.english = "Keep moving through the city lights";
    music.previous = CueText{"城市在车窗外醒来", "The city wakes beyond the glass"};
    music.next = CueText{"我们会找到回家的路", "We will find our way home"};
    music.untilUs = until;
    snapshot.At(Channel::Music) = music;
    return snapshot;
}

std::filesystem::path LocateConfig(const std::filesystem::path& moduleDirectory) {
    const std::filesystem::path beside = moduleDirectory / "gtasubs.ini";
    std::error_code error;
    if (std::filesystem::is_regular_file(beside, error)) {
        return beside;
    }
    return moduleDirectory / "gtasubs-data" / "gtasubs.ini";
}

std::string SourceSummary(const SourceConfig& sources) {
    std::string summary;
    auto add = [&](const char* name, bool enabled) {
        if (!summary.empty()) {
            summary += " ";
        }
        summary += name;
        summary += enabled ? "=on" : "=off";
    };
    add("radio", sources.radio);
    add("music", sources.music);
    add("npc", sources.npc);
    add("police", sources.police);
    return summary;
}

bool SameSources(const SourceConfig& left, const SourceConfig& right) {
    return left.radio == right.radio && left.music == right.music && left.npc == right.npc &&
           left.police == right.police;
}

SettingsWindow::StatusLine MakeStatus(std::string text, SettingsWindow::StatusTone tone) {
    return SettingsWindow::StatusLine{std::move(text), tone};
}

SettingsWindow::StatusLine LocalizeEngineStatus(const std::string& status) {
    const auto has = [&](const char* text) { return status.find(text) != std::string::npos; };
    if (status.empty()) {
        return MakeStatus("未启动", SettingsWindow::StatusTone::Neutral);
    }
    if (has("Native: ready")) {
        return MakeStatus("原生引擎就绪", SettingsWindow::StatusTone::Good);
    }
    if (has("Native: loading")) {
        return MakeStatus("正在加载字幕库", SettingsWindow::StatusTone::Warning);
    }
    if (has("Native: load failed")) {
        return MakeStatus("字幕库加载失败", SettingsWindow::StatusTone::Error);
    }
    if (has("Native: stopped")) {
        return MakeStatus("已停止", SettingsWindow::StatusTone::Neutral);
    }
    if (has("GameSub: ready")) {
        return MakeStatus("兼容引擎就绪", SettingsWindow::StatusTone::Good);
    }
    if (has("GameSub: idle")) {
        return MakeStatus("待机", SettingsWindow::StatusTone::Neutral);
    }
    if (has("GameSub: loading")) {
        return MakeStatus("正在加载字幕库", SettingsWindow::StatusTone::Warning);
    }
    if (has("GameSub: starting")) {
        return MakeStatus("正在启动兼容引擎", SettingsWindow::StatusTone::Warning);
    }
    if (has("GameSub: worker exited") || has("GameSub: pipe write failed")) {
        return MakeStatus("兼容引擎通信失败", SettingsWindow::StatusTone::Error);
    }
    if (has("GameSub: resource issue") || has("GameSub: error")) {
        return MakeStatus("字幕资源异常", SettingsWindow::StatusTone::Error);
    }
    if (has("GameSub: stopped")) {
        return MakeStatus("已停止", SettingsWindow::StatusTone::Neutral);
    }
    if (has("Engine: path not found")) {
        return MakeStatus("字幕路径未找到", SettingsWindow::StatusTone::Error);
    }
    if (has("Engine: start failed")) {
        return MakeStatus("引擎启动失败", SettingsWindow::StatusTone::Error);
    }
    if (has("Engine: restart failed")) {
        return MakeStatus("引擎重启失败", SettingsWindow::StatusTone::Error);
    }
    return MakeStatus(status, SettingsWindow::StatusTone::Neutral);
}

SettingsWindow::StatusLine LocalizeAudioStatus(const std::string& status) {
    const auto has = [&](const char* text) { return status.find(text) != std::string::npos; };
    if (has("process loopback active")) {
        return MakeStatus("进程音频正常", SettingsWindow::StatusTone::Good);
    }
    if (has("default device loopback active")) {
        return MakeStatus("默认设备音频正常", SettingsWindow::StatusTone::Good);
    }
    if (has("starting process loopback")) {
        return MakeStatus("正在连接进程音频", SettingsWindow::StatusTone::Warning);
    }
    if (has("capture disabled")) {
        return MakeStatus("未启用", SettingsWindow::StatusTone::Neutral);
    }
    if (has("capture failed")) {
        return MakeStatus("音频捕获失败", SettingsWindow::StatusTone::Error);
    }
    if (has("unavailable")) {
        return MakeStatus("音频设备不可用", SettingsWindow::StatusTone::Error);
    }
    return MakeStatus(status.empty() ? "等待音频" : status, SettingsWindow::StatusTone::Neutral);
}

SettingsWindow::StatusLine LocalizeHookStatus(const std::string& status) {
    const auto has = [&](const char* text) { return status.find(text) != std::string::npos; };
    if (has("speech line active")) {
        return MakeStatus("游戏对白事件已启用", SettingsWindow::StatusTone::Good);
    }
    if (has("disabled")) {
        return MakeStatus("未启用", SettingsWindow::StatusTone::Neutral);
    }
    if (has("waiting for title image")) {
        return MakeStatus("等待游戏模块", SettingsWindow::StatusTone::Warning);
    }
    if (has("title signature mismatch")) {
        return MakeStatus("游戏版本不匹配", SettingsWindow::StatusTone::Error);
    }
    if (has("failed")) {
        return MakeStatus("初始化失败", SettingsWindow::StatusTone::Error);
    }
    return MakeStatus(status.empty() ? "未就绪" : status, SettingsWindow::StatusTone::Neutral);
}

}  // namespace

int RunApplication(HMODULE module) {
    const std::filesystem::path moduleDirectory = ModuleDirectory(module);
    const std::filesystem::path dataDirectory = moduleDirectory / "gtasubs-data";
    Logger::Instance().Initialize(dataDirectory / "logs" / "gtasubs-mod.log");
    Logger::Instance().Info("Starting " + WideToUtf8(kModName) + " " + WideToUtf8(kModVersion) +
                            " pid=" + std::to_string(GetCurrentProcessId()));
    Logger::Instance().Info("Module directory: " + WideToUtf8(moduleDirectory.wstring()));

    Config config;
    std::wstring configError;
    const std::filesystem::path configPath = LocateConfig(moduleDirectory);
    if (!LoadConfig(configPath, config, configError)) {
        Logger::Instance().Error("Config load failed: " + WideToUtf8(configError));
        config = {};
    }
    config.dataDirectory = dataDirectory;
    Logger::Instance().Info("Config loaded: " + WideToUtf8(configPath.wstring()) + " demo=" +
                            (config.overlay.demoMode ? "true" : "false") + " sources=" +
                            std::to_string(config.sources.Count()));

    EngineController engine;
    TargetHooks hooks;
    ProcessLoopbackCapture capture;
    std::atomic<float> audioPeak{0.0f};
    std::atomic<bool> captureNonZero{false};
    std::atomic<bool> captureRunning{false};
    std::mutex audioStatusMutex;
    std::string audioStatus = config.captureEnabled ? "starting process loopback" : "capture disabled";
    std::string engineStatusOverride;

    auto snapshotProvider = [&]() {
        if (config.overlay.demoMode) {
            return MakeDemoSnapshot();
        }
        CaptionSnapshot snapshot = engine.Snapshot();
        if (config.sources.npc) {
            if (auto direct = hooks.CurrentCaption()) {
                snapshot.At(Channel::Npc) = std::move(*direct);
            }
        }
        return snapshot;
    };

    auto stateProvider = [&]() {
        OverlayRenderState state;
        state.snapshot = snapshotProvider();
        if (config.overlay.demoMode) {
            state.engineStatus = "demo mode";
            state.audioStatus = "demo mode";
            state.hookStatus = "demo mode";
        } else {
            state.engineStatus = engine.Status();
            state.hookStatus = hooks.Status();
            {
                std::scoped_lock lock(audioStatusMutex);
                state.audioStatus = audioStatus;
            }
        }
        if (!engineStatusOverride.empty() && !config.overlay.demoMode) {
            state.engineStatus = engineStatusOverride;
        }
        state.sourceStatus = SourceSummary(config.sources);
        state.audioPeak = audioPeak.load(std::memory_order_relaxed);
        return state;
    };

    OverlayWindow overlay;
    std::wstring overlayError;
    Logger::Instance().Info("Creating overlay window");
    if (!overlay.Create(module, config, stateProvider, overlayError)) {
        Logger::Instance().Error("Overlay creation failed: " + WideToUtf8(overlayError));
        return 1;
    }
    Logger::Instance().Info("Overlay window created");

    SettingsWindow settings;
    std::wstring settingsError;
    auto settingsStatus = [&]() {
        if (config.overlay.demoMode) {
            return SettingsWindow::Status{
                MakeStatus("演示模式", SettingsWindow::StatusTone::Neutral),
                MakeStatus("演示模式", SettingsWindow::StatusTone::Neutral),
                MakeStatus("演示模式", SettingsWindow::StatusTone::Neutral),
            };
        }
        std::string engineText =
            engineStatusOverride.empty() ? engine.Status() : engineStatusOverride;
        std::string audioText;
        {
            std::scoped_lock lock(audioStatusMutex);
            audioText = audioStatus;
        }
        return SettingsWindow::Status{
            LocalizeEngineStatus(engineText),
            LocalizeAudioStatus(audioText),
            LocalizeHookStatus(hooks.Status()),
        };
    };
    if (!settings.Create(
            module, config,
            [&](const Config& next) {
                const bool sourcesChanged = !SameSources(config.sources, next.sources);
                const bool hooksChanged = config.speechHooksEnabled != next.speechHooksEnabled;
                config = next;
                config.dataDirectory = dataDirectory;
                overlay.SetConfig(config.overlay);

                if (hooksChanged && !config.overlay.demoMode) {
                    hooks.Stop();
                    hooks.Start(moduleDirectory, config.speechHooksEnabled);
                }

                if (sourcesChanged && !config.overlay.demoMode && !config.engineRoot.empty()) {
                    engine.Shutdown();
                    std::wstring restartError;
                    if (engine.Start(config.engineRoot, config, restartError)) {
                        engineStatusOverride.clear();
                    } else {
                        engineStatusOverride = "Engine: restart failed";
                        Logger::Instance().Error("GameSub restart failed: " +
                                                 WideToUtf8(restartError));
                    }
                }

                std::wstring saveError;
                if (!SaveConfig(configPath, config, saveError)) {
                    Logger::Instance().Error("Config save failed: " + WideToUtf8(saveError));
                } else {
                    Logger::Instance().Info("Config saved to " + WideToUtf8(configPath.wstring()));
                }
            },
            settingsStatus, snapshotProvider, settingsError)) {
        Logger::Instance().Error("Settings window creation failed: " + WideToUtf8(settingsError));
    }
    overlay.SetPanelToggleCallback([&] { settings.Toggle(); });
    overlay.SetMessagePreFilter([&](MSG& message) { return settings.PreTranslateMessage(message); });
    if (config.overlay.showPanelOnStart) {
        settings.Show();
    }
    hooks.Start(moduleDirectory, config.speechHooksEnabled && !config.overlay.demoMode);

    std::thread captureInitiator;
    if (!config.overlay.demoMode) {
        std::wstring engineRootError;
        if (!ResolveEngineRoot(moduleDirectory, config, engineRootError)) {
            engineStatusOverride = "Engine: path not found";
            Logger::Instance().Error(WideToUtf8(engineRootError));
            settings.Show();
        } else {
            std::wstring engineError;
            if (!engine.Start(config.engineRoot, config, engineError)) {
                engineStatusOverride = "Engine: start failed";
                Logger::Instance().Error("GameSub start failed: " + WideToUtf8(engineError));
                settings.Show();
            }
        }

        if (config.captureEnabled && engine.Running()) {
            captureInitiator = std::thread([&] {
                auto audioCallback = [&](const float* samples, size_t count) {
                    float peak = 0.0f;
                    for (size_t i = 0; i < count; ++i) {
                        peak = std::max(peak, std::abs(samples[i]));
                    }
                    if (peak > 1e-4f) {
                        captureNonZero.store(true, std::memory_order_relaxed);
                    }
                    const float previous = audioPeak.load(std::memory_order_relaxed);
                    audioPeak.store(previous * 0.88f + peak * 0.12f, std::memory_order_relaxed);
                    engine.PushAudio(samples, count);
                };
                auto errorCallback = [&](const std::wstring& message) {
                    Logger::Instance().Error("Audio capture error: " + WideToUtf8(message));
                    captureRunning.store(false, std::memory_order_relaxed);
                    std::scoped_lock lock(audioStatusMutex);
                    audioStatus = "loopback capture failed";
                };
                auto startWithRetries = [&](bool defaultDevice) {
                    std::wstring lastError;
                    for (int attempt = 1; attempt <= 8; ++attempt) {
                        captureNonZero.store(false, std::memory_order_relaxed);
                        if (capture.Start(GetCurrentProcessId(), true, defaultDevice, audioCallback,
                                          errorCallback, lastError)) {
                            Logger::Instance().Info(defaultDevice
                                                        ? "Default-device loopback capture started"
                                                        : "Process loopback capture started");
                            return true;
                        }
                        Logger::Instance().Warn("Capture attempt " + std::to_string(attempt) +
                                                " failed: " + WideToUtf8(lastError));
                        std::this_thread::sleep_for(std::chrono::seconds(1));
                    }
                    return false;
                };

                const bool forceDefault = config.loopbackMode == "default";
                const bool autoMode = config.loopbackMode == "auto";
                if (startWithRetries(forceDefault)) {
                    bool usingDefault = forceDefault;
                    if (!forceDefault && autoMode) {
                        for (int check = 0; check < 6 && !captureNonZero.load(); ++check) {
                            std::this_thread::sleep_for(std::chrono::milliseconds(500));
                        }
                        if (!captureNonZero.load(std::memory_order_relaxed)) {
                            Logger::Instance().Warn(
                                "Process loopback produced no signal; switching to default device");
                            capture.Stop();
                            if (!startWithRetries(true)) {
                                std::scoped_lock lock(audioStatusMutex);
                                audioStatus = "default loopback unavailable";
                                return;
                            }
                            usingDefault = true;
                        }
                    }
                    captureRunning.store(true, std::memory_order_relaxed);
                    {
                        std::scoped_lock lock(audioStatusMutex);
                        audioStatus = usingDefault ? "default device loopback active"
                                                   : "process loopback active";
                    }
                    return;
                }
                std::scoped_lock lock(audioStatusMutex);
                audioStatus = "loopback unavailable";
            });
        }
    }

    Logger::Instance().Info("Entering overlay message loop");
    overlay.RunMessageLoop();
    Logger::Instance().Info("Overlay message loop exited");

    capture.Stop();
    if (captureInitiator.joinable()) {
        captureInitiator.join();
    }
    hooks.Stop();
    engine.Shutdown();
    Logger::Instance().Info("Stopped " + WideToUtf8(kModName));
    return 0;
}

}  // namespace gtasubs

