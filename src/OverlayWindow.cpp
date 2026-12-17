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

namespace gtasubs {

namespace {

constexpr wchar_t kWindowClass[] = L"GtaSubsNativeOverlay";
constexpr wchar_t kWindowTitle[] = L"GTA Native Subs Overlay";
constexpr int kHorizontalPadding = 28;
constexpr int kVerticalPadding = 10;
constexpr int kBlockGap = 12;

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

}  // namespace

OverlayWindow::~OverlayWindow() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
        window_ = nullptr;
    }
    if (instance_ != nullptr) {
        UnregisterClassW(kWindowClass, instance_);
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
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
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

    const DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                          WS_EX_NOACTIVATE;
    window_ = CreateWindowExW(exStyle, kWindowClass, kWindowTitle, WS_POPUP, 0, 0, 1, 1, nullptr,
                              nullptr, instance_, this);
    if (window_ == nullptr) {
        error = L"CreateWindowExW failed: " + Utf8ToWide(FormatWindowsError(GetLastError()));
        return false;
    }
    Logger::Instance().Info("Overlay HWND created");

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
    lastKey_.clear();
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

LRESULT CALLBACK OverlayWindow::WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    OverlayWindow* self = nullptr;
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<OverlayWindow*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->window_ = window;
    } else {
        self = reinterpret_cast<OverlayWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    }
    return self != nullptr ? self->HandleMessage(message, wParam, lParam)
                           : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT OverlayWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_TIMER:
            if (wParam == kUpdateTimer) {
                Update();
            }
            return 0;

        case WM_HOTKEY:
            if (wParam == kToggleCaptionsHotkey) {
                captionsVisible_ = !captionsVisible_;
                lastKey_.clear();
                Update();
            } else if (wParam == kTogglePanelHotkey && panelToggleCallback_) {
                panelToggleCallback_();
            }
            return 0;

        case WM_SETTINGCHANGE:
            RefreshAnimationPreference();
            lastKey_.clear();
            Update();
            return 0;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(window_, &paint);
            EndPaint(window_, &paint);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_CLOSE:
            DestroyWindow(window_);
            return 0;

        case WM_DESTROY:
            KillTimer(window_, kUpdateTimer);
            UnregisterHotkeys();
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(window_, message, wParam, lParam);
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
    UnregisterHotKey(window_, kToggleCaptionsHotkey);
    UnregisterHotKey(window_, kTogglePanelHotkey);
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
            return L"路人 / 电话";
        case Channel::Radio:
            return L"电台";
        case Channel::Police:
            return L"警用电台";
        case Channel::Music:
            return L"音乐歌词";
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
    const HMONITOR monitor =
        MonitorFromWindow(foreground != nullptr && foreground != window_ ? foreground : nullptr,
                          MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(monitor, &monitorInfo)) {
        monitorInfo.rcWork = RECT{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    }
    const int workWidth = monitorInfo.rcWork.right - monitorInfo.rcWork.left;
    const int workHeight = monitorInfo.rcWork.bottom - monitorInfo.rcWork.top;
    const int workTop = monitorInfo.rcWork.top;
    const int workBottom = monitorInfo.rcWork.bottom;
    const int inset = workWidth * config_.insetPercent / 100;
    const int width = std::clamp(config_.width, 320, std::max(320, workWidth - inset * 2));
    const int textWidth = std::max(120, width - kHorizontalPadding * 2);
    const SubtitleTextStyle style = MakeSubtitleTextStyle(config_);

    std::vector<SubtitleBlock> blocks;
    if (captionsVisible_) {
        HDC screen = GetDC(nullptr);
        {
            Gdiplus::Graphics measure(screen);
            for (Channel channel : {Channel::Npc, Channel::Radio, Channel::Police, Channel::Music}) {
                const auto& line = renderState_.snapshot.At(channel);
                if (!line || line->untilUs <= now) {
                    continue;
                }
                SubtitleBlock block;
                block.channel = channel;
                block.chinese = Utf8ToWide(line->chinese);
                block.english = style.showEnglish ? Utf8ToWide(line->english) : std::wstring();
                if (block.chinese.empty() && block.english.empty()) {
                    continue;
                }
                if (config_.showChannelLabels) {
                    block.channelLabel = ChannelTitle(channel);
                    if (channel == Channel::Music && !line->song.empty()) {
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
                PrepareSubtitleBlock(measure, block, style, static_cast<float>(textWidth));
                blocks.push_back(std::move(block));
            }
        }
        ReleaseDC(nullptr, screen);
    }

    if (blocks.empty()) {
        if (windowVisible_) {
            ShowWindow(window_, SW_HIDE);
            windowVisible_ = false;
            lastKey_.clear();
            Logger::Instance().Info("Overlay hidden");
        }
        return;
    }

    int contentHeight =
        kVerticalPadding * 2 + static_cast<int>(blocks.size() - 1) * kBlockGap;
    for (const auto& block : blocks) {
        contentHeight += block.totalHeight;
    }
    const int height = std::min(contentHeight, workHeight - 24);
    const int bottom =
        std::clamp(workTop + workHeight * config_.verticalPercent / 100, workTop + height + 12,
                   workBottom - 12);
    const int top = std::max(workTop + 12, bottom - height);
    const int anchorX = monitorInfo.rcWork.left + workWidth * config_.horizontalPercent / 100;
    int desiredLeft = anchorX;
    if (config_.horizontalAlign == "left") {
        desiredLeft = anchorX;
    } else if (config_.horizontalAlign == "right") {
        desiredLeft = anchorX - width;
    } else {
        desiredLeft = anchorX - width / 2;
    }
    const int minimumLeft = monitorInfo.rcWork.left + inset;
    const int workRight = static_cast<int>(monitorInfo.rcWork.right);
    const int maximumLeft = std::max(minimumLeft, workRight - inset - width);
    const int left = std::clamp(desiredLeft, minimumLeft, maximumLeft);

    std::ostringstream key;
    key << width << 'x' << height << '@' << left << ',' << top << '|'
        << config_.fontSize << '|' << config_.opacity << '|' << config_.english << '|'
        << config_.showChannelLabels << '|' << config_.bold << '|' << config_.outlineWidth << '|'
        << config_.englishScalePercent << '|' << config_.lineGap << '|'
        << config_.horizontalPercent << '|' << config_.horizontalAlign << '|'
        << config_.fontFamily;
    for (const auto& block : blocks) {
        key << '|' << static_cast<int>(block.channel) << ':' << block.fade << ':'
            << WideToUtf8(block.channelLabel) << ':' << WideToUtf8(block.trackTitle) << ':'
            << WideToUtf8(block.chinese) << ':' << WideToUtf8(block.english) << ':'
            << block.labelHeight << ':' << block.trackHeight << ':' << block.chineseHeight << ':'
            << block.englishHeight << ':' << block.totalHeight;
    }
    if (key.str() == lastKey_ && windowVisible_) {
        return;
    }

    Gdiplus::Bitmap bitmap(width, height, PixelFormat32bppPARGB);
    Gdiplus::Graphics graphics(&bitmap);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.Clear(Gdiplus::Color(0, 0, 0, 0));

    int y = kVerticalPadding;
    for (const auto& block : blocks) {
        DrawSubtitleBlock(graphics, block, style, static_cast<float>(kHorizontalPadding),
                          static_cast<float>(y), static_cast<float>(textWidth));
        y += block.totalHeight;
        y += kBlockGap;
    }

    HBITMAP bitmapHandle = nullptr;
    if (bitmap.GetHBITMAP(Gdiplus::Color(0, 0, 0, 0), &bitmapHandle) != Gdiplus::Ok ||
        bitmapHandle == nullptr) {
        Logger::Instance().Warn("Failed to create layered overlay bitmap");
        return;
    }
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    HGDIOBJ oldBitmap = SelectObject(memory, bitmapHandle);
    POINT destination{left, top};
    POINT source{0, 0};
    SIZE size{width, height};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.SourceConstantAlpha = 255;
    blend.AlphaFormat = AC_SRC_ALPHA;
    if (!windowVisible_) {
        ShowWindow(window_, SW_SHOWNOACTIVATE);
        windowVisible_ = true;
        const std::string text = WideToUtf8(blocks.front().chinese);
        Logger::Instance().Info("Overlay shown channel=" +
                                std::to_string(static_cast<int>(blocks.front().channel)) +
                                " text=" + text.substr(0, 96));
    }
    const BOOL updated = UpdateLayeredWindow(window_, screen, &destination, &size, memory, &source, 0,
                                             &blend, ULW_ALPHA);
    SelectObject(memory, oldBitmap);
    DeleteObject(bitmapHandle);
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    if (!updated) {
        Logger::Instance().Warn("UpdateLayeredWindow failed: " +
                                FormatWindowsError(GetLastError()));
        return;
    }
    lastKey_ = key.str();
}

}  // namespace gtasubs
