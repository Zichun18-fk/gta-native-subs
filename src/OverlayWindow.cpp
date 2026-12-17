#include "OverlayWindow.h"

#include "Common.h"
#include "Logger.h"
#include "SubtitleRenderer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

namespace gtasubs {

namespace {

constexpr wchar_t kWindowClass[] = L"GtaSubsNativeOverlay";
constexpr wchar_t kWindowTitle[] = L"GTA Native Subs Overlay";
constexpr int kZonePaddingX = 12;
constexpr int kZonePaddingY = 10;
constexpr int kAccentWidth = 2;
constexpr int kAccentGap = 12;
constexpr int kMediaBlockGap = 18;
constexpr int kNpcPaddingX = 24;
constexpr int kNpcAccentWidth = 46;
constexpr int kNpcAccentHeight = 2;
constexpr int kNpcAccentGap = 8;
constexpr int kScreenMargin = 12;

struct ZoneView {
    std::vector<SubtitleBlock> blocks;
    SubtitleTextStyle style;
    int left = 0;
    int top = 0;
    int width = 0;
    int height = 0;
    int textLeft = 0;
    int textWidth = 0;
    bool sideZone = false;
    bool rightAligned = false;
    bool npcZone = false;
};

std::string TrimAscii(std::string value) {
    const auto begin = std::find_if_not(value.begin(), value.end(),
                                        [](unsigned char ch) { return std::isspace(ch) != 0; });
    const auto end = std::find_if_not(value.rbegin(), value.rend(),
                                      [](unsigned char ch) { return std::isspace(ch) != 0; })
                         .base();
    return begin >= end ? std::string() : std::string(begin, end);
}

std::optional<std::pair<UINT, UINT>> ParseHotkey(const std::string& text) {
    std::vector<std::string> tokens;
    std::string current;
    for (char ch : text) {
        if (ch == '+') {
            std::string token = TrimAscii(current);
            if (token.empty()) {
                return std::nullopt;
            }
            tokens.push_back(std::move(token));
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    std::string last = TrimAscii(current);
    if (!last.empty()) {
        tokens.push_back(std::move(last));
    }
    if (tokens.empty()) {
        return std::nullopt;
    }

    UINT modifiers = 0;
    UINT key = 0;
    for (size_t index = 0; index < tokens.size(); ++index) {
        std::string token = tokens[index];
        std::transform(token.begin(), token.end(), token.begin(),
                       [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
        if (token == "CTRL" || token == "CONTROL") {
            modifiers |= MOD_CONTROL;
        } else if (token == "ALT") {
            modifiers |= MOD_ALT;
        } else if (token == "SHIFT") {
            modifiers |= MOD_SHIFT;
        } else if (token == "WIN" || token == "WINDOWS") {
            modifiers |= MOD_WIN;
        } else if (index + 1 == tokens.size()) {
            if (token.size() >= 2 && token[0] == 'F') {
                const int number = std::atoi(token.c_str() + 1);
                if (number >= 1 && number <= 24) {
                    key = static_cast<UINT>(VK_F1 + number - 1);
                }
            } else if (token.size() == 1) {
                const char ch = token[0];
                if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
                    key = static_cast<UINT>(ch);
                }
            } else if (token == "SPACE") {
                key = VK_SPACE;
            } else if (token == "TAB") {
                key = VK_TAB;
            } else if (token == "ESC" || token == "ESCAPE") {
                key = VK_ESCAPE;
            } else if (token == "INSERT" || token == "INS") {
                key = VK_INSERT;
            } else if (token == "DELETE" || token == "DEL") {
                key = VK_DELETE;
            } else if (token == "HOME") {
                key = VK_HOME;
            } else if (token == "END") {
                key = VK_END;
            }
        }
    }
    if (key == 0) {
        return std::nullopt;
    }
    return std::make_pair(modifiers, key);
}

Gdiplus::Color FadeColor(const Gdiplus::Color& color, float fade, BYTE opacity) {
    const int alpha = std::clamp(static_cast<int>(std::lround(opacity * fade)), 0, 255);
    return Gdiplus::Color(static_cast<BYTE>(alpha), color.GetR(), color.GetG(), color.GetB());
}

int SumBlockHeights(const ZoneView& view) {
    int total = 0;
    for (const auto& block : view.blocks) {
        total += block.totalHeight;
    }
    return total;
}

}  // namespace

OverlayWindow::~OverlayWindow() {
    CloseWindows();
    if (classRegistered_ && instance_ != nullptr) {
        UnregisterClassW(kWindowClass, instance_);
        classRegistered_ = false;
    }
    if (gdiplusStarted_) {
        Gdiplus::GdiplusShutdown(gdiplusToken_);
        gdiplusStarted_ = false;
        gdiplusToken_ = 0;
    }
}

bool OverlayWindow::Create(HINSTANCE instance, const Config& config,
                           StateProvider stateProvider, std::wstring& error) {
    instance_ = instance;
    config_ = config.overlay;
    hotkeyToggleCaptions_ = config.hotkeyToggleCaptions;
    hotkeyTogglePanel_ = config.hotkeyTogglePanel;
    stateProvider_ = std::move(stateProvider);
    RefreshAnimationPreference();

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = &OverlayWindow::WindowProc;
    windowClass.hInstance = instance_;
    windowClass.lpszClassName = kWindowClass;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (RegisterClassExW(&windowClass) != 0) {
        classRegistered_ = true;
    } else if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        error = L"RegisterClassExW failed: " + Utf8ToWide(FormatWindowsError(GetLastError()));
        return false;
    }
    Logger::Instance().Info("Overlay class registered");

    Gdiplus::GdiplusStartupInput startupInput;
    if (Gdiplus::GdiplusStartup(&gdiplusToken_, &startupInput, nullptr) != Gdiplus::Ok) {
        error = L"GDI+ startup failed";
        return false;
    }
    gdiplusStarted_ = true;
    InitializeSubtitleFonts(config.dataDirectory / "fonts");

    const DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                          WS_EX_NOACTIVATE;
    for (size_t index = 0; index < zones_.size(); ++index) {
        zoneBindings_[index] = ZoneBinding{this, static_cast<Zone>(index)};
        zones_[index].window = CreateWindowExW(
            exStyle, kWindowClass, kWindowTitle, WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_,
            &zoneBindings_[index]);
        if (zones_[index].window == nullptr) {
            error = L"CreateWindowExW failed: " + Utf8ToWide(FormatWindowsError(GetLastError()));
            CloseWindows();
            return false;
        }
    }
    window_ = zones_[0].window;
    Logger::Instance().Info("Overlay zone windows created");

    RegisterHotkeys();
    SetTimer(window_, kUpdateTimer, 50, nullptr);
    Logger::Instance().Info("Overlay timer and hotkeys initialized");
    return true;
}

void OverlayWindow::RunMessageLoop() {
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (messagePreFilter_ && messagePreFilter_(message)) {
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
}

void OverlayWindow::SetConfig(const OverlayConfig& config) {
    config_ = config;
    for (auto& zone : zones_) {
        zone.lastKey.clear();
    }
    if (window_ != nullptr) {
        Update();
    }
}

void OverlayWindow::SetPanelToggleCallback(PanelToggleCallback callback) {
    panelToggleCallback_ = std::move(callback);
}

void OverlayWindow::SetMessagePreFilter(MessagePreFilter filter) {
    messagePreFilter_ = std::move(filter);
}

void OverlayWindow::Close() {
    if (window_ != nullptr) {
        PostMessageW(window_, WM_CLOSE, 0, 0);
    }
}

void OverlayWindow::CloseWindows() {
    for (size_t index = 1; index < zones_.size(); ++index) {
        const HWND zoneWindow = zones_[index].window;
        zones_[index].window = nullptr;
        zones_[index].visible = false;
        zones_[index].lastKey.clear();
        if (zoneWindow != nullptr) {
            DestroyWindow(zoneWindow);
        }
    }
    const HWND mainWindow = zones_[0].window;
    if (mainWindow != nullptr) {
        DestroyWindow(mainWindow);
    }
    zones_[0].window = nullptr;
    zones_[0].visible = false;
    zones_[0].lastKey.clear();
    window_ = nullptr;
}

LRESULT CALLBACK OverlayWindow::WindowProc(HWND window, UINT message, WPARAM wParam,
                                           LPARAM lParam) {
    ZoneBinding* binding = nullptr;
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        binding = static_cast<ZoneBinding*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(binding));
        if (binding != nullptr && binding->owner != nullptr && binding->zone == Zone::Media) {
            binding->owner->window_ = window;
        }
    } else {
        binding = reinterpret_cast<ZoneBinding*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    }
    if (binding != nullptr && binding->owner != nullptr) {
        return binding->owner->HandleMessage(window, binding->zone, message, wParam, lParam);
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

LRESULT OverlayWindow::HandleMessage(HWND window, Zone zone, UINT message, WPARAM wParam,
                                     LPARAM lParam) {
    static_cast<void>(zone);
    switch (message) {
        case WM_TIMER:
            if (window_ != nullptr && window == window_ && wParam == kUpdateTimer) {
                Update();
            }
            return 0;

        case WM_HOTKEY:
            if (wParam == kToggleCaptionsHotkey) {
                captionsVisible_ = !captionsVisible_;
                for (auto& runtime : zones_) {
                    runtime.lastKey.clear();
                }
                Update();
            } else if (wParam == kTogglePanelHotkey && panelToggleCallback_) {
                panelToggleCallback_();
            }
            return 0;

        case WM_SETTINGCHANGE:
            RefreshAnimationPreference();
            for (auto& runtime : zones_) {
                runtime.lastKey.clear();
            }
            Update();
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(window, &paint);
            EndPaint(window, &paint);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_CLOSE:
            if (window_ != nullptr && window == window_) {
                CloseWindows();
            } else if (window_ != nullptr) {
                PostMessageW(window_, WM_CLOSE, 0, 0);
            }
            return 0;

        case WM_DESTROY:
            if (window_ != nullptr && window == window_) {
                KillTimer(window, kUpdateTimer);
                UnregisterHotkeys();
                PostQuitMessage(0);
            }
            return 0;

        case WM_NCDESTROY:
            SetWindowLongPtrW(window, GWLP_USERDATA, 0);
            return DefWindowProcW(window, message, wParam, lParam);

        default:
            return DefWindowProcW(window, message, wParam, lParam);
    }
}

void OverlayWindow::RegisterHotkeys() {
    hotkeysRegistered_ = true;
    auto registerOne = [&](int id, const std::string& configured, UINT fallbackModifiers,
                           UINT fallbackKey) {
        auto parsed = ParseHotkey(configured);
        UINT modifiers = parsed ? parsed->first : fallbackModifiers;
        UINT key = parsed ? parsed->second : fallbackKey;
        if (!parsed) {
            Logger::Instance().Warn("Invalid hotkey in config: " + configured +
                                    "; using fallback");
        }
        if (!RegisterHotKey(window_, id, modifiers | MOD_NOREPEAT, key)) {
            Logger::Instance().Warn("RegisterHotKey failed for " + configured + ": " +
                                    FormatWindowsError(GetLastError()));
            if (!parsed ||
                !RegisterHotKey(window_, id, fallbackModifiers | MOD_NOREPEAT, fallbackKey)) {
                hotkeysRegistered_ = false;
                return;
            }
        }
        Logger::Instance().Info("Registered hotkey: " + configured);
    };
    registerOne(kToggleCaptionsHotkey, hotkeyToggleCaptions_, MOD_CONTROL, VK_F6);
    registerOne(kTogglePanelHotkey, hotkeyTogglePanel_, MOD_CONTROL, VK_F7);
}

void OverlayWindow::UnregisterHotkeys() {
    if (!hotkeysRegistered_) {
        return;
    }
    if (window_ != nullptr) {
        UnregisterHotKey(window_, kToggleCaptionsHotkey);
        UnregisterHotKey(window_, kTogglePanelHotkey);
    }
    hotkeysRegistered_ = false;
}

void OverlayWindow::RefreshAnimationPreference() {
    BOOL enabled = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) {
        enabled = TRUE;
    }
    animationsEnabled_ = enabled != FALSE;
}

std::wstring OverlayWindow::ChannelTitle(Channel channel) {
    switch (channel) {
        case Channel::Npc:
            return L"路人对话";
        case Channel::Radio:
            return L"电台";
        case Channel::Police:
            return L"警用电台";
        case Channel::Music:
            return L"音乐";
        default:
            return L"字幕";
    }
}

void OverlayWindow::Update() {
    if (window_ == nullptr || !stateProvider_) {
        return;
    }
    renderState_ = stateProvider_();
    const int64_t now = NowMicroseconds();

    const HWND foreground = GetForegroundWindow();
    bool ownForeground = false;
    for (const auto& runtime : zones_) {
        if (runtime.window != nullptr && runtime.window == foreground) {
            ownForeground = true;
            break;
        }
    }
    const HMONITOR monitor =
        MonitorFromWindow(foreground != nullptr && !ownForeground ? foreground : nullptr,
                          MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        monitorInfo.rcWork = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    const RECT work = monitorInfo.rcWork;
    const int workLeft = static_cast<int>(work.left);
    const int workRight = static_cast<int>(work.right);
    const int workTop = static_cast<int>(work.top);
    const int workBottom = static_cast<int>(work.bottom);
    const int workWidth = std::max(1, workRight - workLeft);
    const int workHeight = std::max(1, workBottom - workTop);
    const int inset = workWidth * std::clamp(config_.insetPercent, 0, 25) / 100;
    const int availableWidth = std::max(240, workWidth - inset * 2);
    const int sideWidth =
        std::min(std::clamp(static_cast<int>(std::lround(workWidth * 0.285)), 380, 620),
                 availableWidth);
    const int sideTextWidth =
        std::max(120, sideWidth - kZonePaddingX * 2 - kAccentWidth - kAccentGap);
    const int sideCenterY =
        workTop + workHeight * std::clamp(config_.sideVerticalPercent, 20, 65) / 100;

    std::array<ZoneView, 3> views;

    views[0].style = MakeSubtitleTextStyle(config_, 0.84f, SubtitleAnchor::Left);
    views[0].sideZone = true;
    views[0].left = workLeft + inset;
    views[0].width = sideWidth;
    views[0].textLeft = kZonePaddingX + kAccentWidth + kAccentGap;
    views[0].textWidth = sideTextWidth;

    views[1].style = MakeSubtitleTextStyle(config_, 0.82f, SubtitleAnchor::Right);
    views[1].sideZone = true;
    views[1].rightAligned = true;
    views[1].left = workRight - inset - sideWidth;
    views[1].width = sideWidth;
    views[1].textLeft = kZonePaddingX;
    views[1].textWidth = sideTextWidth;

    const int npcWidth = std::clamp(config_.width, std::min(360, availableWidth), availableWidth);
    views[2].style = MakeSubtitleTextStyle(config_, 1.0f, SubtitleAnchor::Center);
    views[2].npcZone = true;
    views[2].left = workLeft + (workWidth - npcWidth) / 2;
    views[2].width = npcWidth;
    views[2].textLeft = kNpcPaddingX;
    views[2].textWidth = std::max(160, npcWidth - kNpcPaddingX * 2);

    auto appendBlock = [&](ZoneView& view, Channel channel, int zoneIndex) {
        if (!captionsVisible_) {
            return;
        }
        const auto& line = renderState_.snapshot.At(channel);
        if (!line || line->untilUs <= now) {
            return;
        }
        SubtitleBlock block;
        block.channel = channel;
        block.chinese = Utf8ToWide(line->chinese);
        block.english = view.style.showEnglish ? Utf8ToWide(line->english) : std::wstring();
        if (block.chinese.empty() && block.english.empty()) {
            return;
        }
        if (config_.showChannelLabels) {
            block.channelLabel = ChannelTitle(channel);
            if (zoneIndex == 0 && channel == Channel::Music && !line->song.empty()) {
                block.trackTitle = Utf8ToWide(line->song);
            }
        }
        block.fade = 1.0f;
        if (animationsEnabled_ && line->fadeAtUs > 0 && line->fadeAtUs < line->untilUs &&
            now > line->fadeAtUs) {
            const float span = static_cast<float>(line->untilUs - line->fadeAtUs);
            const float remaining =
                std::clamp(static_cast<float>(line->untilUs - now) / span, 0.0f, 1.0f);
            block.fade = remaining * remaining * (3.0f - 2.0f * remaining);
        }
        view.blocks.push_back(std::move(block));
    };

    appendBlock(views[0], Channel::Music, 0);
    appendBlock(views[0], Channel::Radio, 0);
    appendBlock(views[1], Channel::Police, 1);
    appendBlock(views[2], Channel::Npc, 2);

    HDC screen = GetDC(nullptr);
    if (screen != nullptr) {
        Gdiplus::Graphics measure(screen);
        for (auto& view : views) {
            for (auto& block : view.blocks) {
                PrepareSubtitleBlock(measure, block, view.style,
                                     static_cast<float>(view.textWidth));
            }
        }
        ReleaseDC(nullptr, screen);
    }

    auto positionSideZone = [&](ZoneView& view) {
        if (view.blocks.empty()) {
            view.height = 0;
            view.top = workTop;
            return;
        }
        view.height = kZonePaddingY * 2 + SumBlockHeights(view) +
                      kMediaBlockGap * static_cast<int>(view.blocks.size() - 1);
        const int minimumTop = workTop + kScreenMargin;
        const int maximumTop = std::max(minimumTop, workBottom - kScreenMargin - view.height);
        view.top = std::clamp(sideCenterY - view.height / 2, minimumTop, maximumTop);
    };
    positionSideZone(views[0]);
    positionSideZone(views[1]);

    if (views[2].blocks.empty()) {
        views[2].height = 0;
        views[2].top = workTop;
    } else {
        views[2].height = kZonePaddingY * 2 + kNpcAccentHeight + kNpcAccentGap +
                          SumBlockHeights(views[2]) +
                          kMediaBlockGap * static_cast<int>(views[2].blocks.size() - 1);
        const int anchor =
            workTop + workHeight * std::clamp(config_.verticalPercent, 55, 96) / 100;
        const int minimumTop = workTop + kScreenMargin;
        const int maximumTop = std::max(minimumTop, workBottom - kScreenMargin - views[2].height);
        views[2].top = std::clamp(anchor - views[2].height, minimumTop, maximumTop);
    }

    auto updateZone = [&](size_t index) {
        auto& view = views[index];
        auto& runtime = zones_[index];
        if (runtime.window == nullptr) {
            return;
        }
        if (view.blocks.empty()) {
            if (runtime.visible) {
                ShowWindow(runtime.window, SW_HIDE);
                runtime.visible = false;
            }
            runtime.lastKey.clear();
            return;
        }

        std::ostringstream key;
        key.precision(7);
        key << view.width << 'x' << view.height << '@' << view.left << ',' << view.top << '|'
            << view.textLeft << ':' << view.textWidth << '|' << static_cast<int>(view.style.anchor)
            << '|' << WideToUtf8(view.style.fontFamily) << '|' << view.style.labelSize << '|'
            << view.style.chineseSize << '|' << view.style.englishSize << '|'
            << view.style.lineGap << '|' << view.style.outlineWidth << '|'
            << static_cast<int>(view.style.opacity) << '|' << view.style.bold << '|'
            << view.style.showEnglish;
        for (const auto& block : view.blocks) {
            key << '|' << static_cast<int>(block.channel) << ':' << block.fade << ':'
                << WideToUtf8(block.channelLabel) << ':' << WideToUtf8(block.trackTitle) << ':'
                << WideToUtf8(block.chinese) << ':' << WideToUtf8(block.english) << ':'
                << block.labelHeight << ':' << block.trackHeight << ':' << block.chineseHeight << ':'
                << block.englishHeight << ':' << block.totalHeight;
        }
        const std::string keyText = key.str();
        if (runtime.visible && runtime.lastKey == keyText) {
            return;
        }

        Gdiplus::Bitmap bitmap(view.width, view.height, PixelFormat32bppPARGB);
        Gdiplus::Graphics graphics(&bitmap);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        graphics.Clear(Gdiplus::Color(0, 0, 0, 0));

        if (view.npcZone) {
            int y = kZonePaddingY;
            for (const auto& block : view.blocks) {
                const Gdiplus::Color accent =
                    FadeColor(SubtitleChannelColor(block.channel), block.fade, view.style.opacity);
                Gdiplus::SolidBrush accentBrush(accent);
                const float accentX = (static_cast<float>(view.width) - kNpcAccentWidth) * 0.5f;
                graphics.FillRectangle(&accentBrush, accentX, static_cast<float>(y),
                                       static_cast<float>(kNpcAccentWidth),
                                       static_cast<float>(kNpcAccentHeight));
                y += kNpcAccentHeight + kNpcAccentGap;
                DrawSubtitleBlock(graphics, block, view.style, static_cast<float>(view.textLeft),
                                  static_cast<float>(y), static_cast<float>(view.textWidth));
                y += block.totalHeight + kMediaBlockGap;
            }
        } else {
            int y = kZonePaddingY;
            for (const auto& block : view.blocks) {
                const Gdiplus::Color accent =
                    FadeColor(SubtitleChannelColor(block.channel), block.fade, view.style.opacity);
                Gdiplus::SolidBrush accentBrush(accent);
                const float accentX =
                    view.rightAligned
                        ? static_cast<float>(view.width - kZonePaddingX - kAccentWidth)
                        : static_cast<float>(kZonePaddingX);
                const float accentY = static_cast<float>(y + 2);
                const float accentHeight =
                    std::max(1.0f, static_cast<float>(block.totalHeight - 4));
                graphics.FillRectangle(&accentBrush, accentX, accentY,
                                       static_cast<float>(kAccentWidth), accentHeight);
                DrawSubtitleBlock(graphics, block, view.style, static_cast<float>(view.textLeft),
                                  static_cast<float>(y), static_cast<float>(view.textWidth));
                y += block.totalHeight + kMediaBlockGap;
            }
        }

        HBITMAP bitmapHandle = nullptr;
        if (bitmap.GetHBITMAP(Gdiplus::Color(0, 0, 0, 0), &bitmapHandle) != Gdiplus::Ok ||
            bitmapHandle == nullptr) {
            Logger::Instance().Warn("Failed to create layered overlay bitmap");
            return;
        }
        HDC screenDc = GetDC(nullptr);
        HDC memoryDc = CreateCompatibleDC(screenDc);
        HGDIOBJ oldBitmap = SelectObject(memoryDc, bitmapHandle);
        POINT destination{view.left, view.top};
        POINT source{0, 0};
        SIZE size{view.width, view.height};
        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;
        const BOOL updated = UpdateLayeredWindow(runtime.window, screenDc, &destination, &size,
                                                 memoryDc, &source, 0, &blend, ULW_ALPHA);
        SelectObject(memoryDc, oldBitmap);
        DeleteObject(bitmapHandle);
        DeleteDC(memoryDc);
        ReleaseDC(nullptr, screenDc);
        if (!updated) {
            Logger::Instance().Warn("UpdateLayeredWindow failed: " +
                                    FormatWindowsError(GetLastError()));
            return;
        }
        runtime.lastKey = keyText;
        if (!runtime.visible) {
            ShowWindow(runtime.window, SW_SHOWNOACTIVATE);
            runtime.visible = true;
            const char* zoneName = index == 0 ? "media" : index == 1 ? "police" : "npc";
            const int firstChannel = static_cast<int>(view.blocks.front().channel);
            const std::string text = WideToUtf8(view.blocks.front().chinese);
            Logger::Instance().Info("Overlay shown zone=" + std::string(zoneName) +
                                    " channel=" + std::to_string(firstChannel) +
                                    " text=" + text.substr(0, 96));
        }
    };

    const bool hadVisible =
        std::any_of(zones_.begin(), zones_.end(),
                    [](const ZoneRuntime& runtime) { return runtime.visible; });
    updateZone(0);
    updateZone(1);
    updateZone(2);
    const bool hasVisible =
        std::any_of(zones_.begin(), zones_.end(),
                    [](const ZoneRuntime& runtime) { return runtime.visible; });
    if (hadVisible && !hasVisible) {
        Logger::Instance().Info("Overlay hidden");
    }
}

}  // namespace gtasubs
