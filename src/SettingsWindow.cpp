#include "SettingsWindow.h"

#include "Common.h"
#include "Logger.h"
#include "SubtitleRenderer.h"

#include <commctrl.h>
#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gtasubs {

namespace {

constexpr wchar_t kWindowClass[] = L"GtaSubsSettingsWindow";
constexpr wchar_t kUiFontFamily[] = L"Microsoft YaHei UI";
constexpr int kLogicalClientWidth = 880;
constexpr int kLogicalClientHeight = 640;
constexpr UINT_PTR kStatusTimer = 1;
constexpr UINT_PTR kControlSubclassId = 1;
constexpr wchar_t kHoverProperty[] = L"GtaSubsHover";
constexpr DWORD kImmersiveDarkModeAttribute = 20;
constexpr DWORD kImmersiveDarkModeLegacyAttribute = 19;

enum ControlId : int {
    IdRadio = 100,
    IdMusic = 101,
    IdNpc = 102,
    IdPolice = 103,
    IdEnglish = 104,
    IdChannelLabels = 105,
    IdBold = 106,
    IdHooks = 107,
    IdHorizontalAlign = 108,
    IdFontFamily = 109,
    IdFontSize = 110,
    IdWidth = 111,
    IdOpacity = 112,
    IdOutline = 113,
    IdEnglishScale = 114,
    IdLineGap = 115,
    IdHorizontal = 116,
    IdVertical = 117,
    IdFontValue = 118,
    IdWidthValue = 119,
    IdOpacityValue = 120,
    IdOutlineValue = 121,
    IdEnglishScaleValue = 122,
    IdLineGapValue = 123,
    IdHorizontalValue = 124,
    IdVerticalValue = 125,
    IdStatus = 126,
    IdApply = 127,
    IdClose = 128,
    IdAlignLeft = 129,
    IdAlignCenter = 130,
    IdAlignRight = 131,
    IdFontYaheiUi = 132,
    IdFontOppo = 133,
    IdFontSegoe = 134,
    IdFontArial = 135,
    IdTabAppearance = 136,
    IdTabSources = 137,
};

enum class Pane {
    Appearance,
    Sources,
};

struct Theme {
    bool dark = false;
    Gdiplus::Color page;
    Gdiplus::Color surface;
    Gdiplus::Color raised;
    Gdiplus::Color controlFill;
    Gdiplus::Color track;
    Gdiplus::Color text;
    Gdiplus::Color secondary;
    Gdiplus::Color separator;
    Gdiplus::Color accent;
    Gdiplus::Color accentFill;
    Gdiplus::Color onAccent;
    Gdiplus::Color previewBackground;
    Gdiplus::Color previewBorder;
    Gdiplus::Color hover;
    Gdiplus::Color pressed;
    Gdiplus::Color success;
    Gdiplus::Color warning;
    Gdiplus::Color error;
    Gdiplus::Color focus;
};

constexpr std::array<int, 4> kLeftSliders = {IdFontSize, IdWidth, IdOpacity, IdOutline};
constexpr std::array<int, 4> kRightSliders = {IdEnglishScale, IdLineGap, IdHorizontal,
                                              IdVertical};
constexpr std::array<int, 3> kAppearanceSwitches = {IdEnglish, IdChannelLabels, IdBold};
constexpr std::array<int, 5> kSourceSwitches = {IdRadio, IdMusic, IdNpc, IdPolice, IdHooks};
constexpr std::array<int, 4> kFontButtons = {IdFontOppo, IdFontYaheiUi, IdFontSegoe,
                                             IdFontArial};

Gdiplus::Color Rgb(BYTE r, BYTE g, BYTE b, BYTE a = 255) {
    return Gdiplus::Color(a, r, g, b);
}

Gdiplus::Color WithAlpha(const Gdiplus::Color& color, BYTE alpha) {
    return Gdiplus::Color(alpha, color.GetR(), color.GetG(), color.GetB());
}

Gdiplus::Color Blend(const Gdiplus::Color& left, const Gdiplus::Color& right, float amount) {
    const float t = std::clamp(amount, 0.0f, 1.0f);
    const auto mix = [t](BYTE a, BYTE b) {
        return static_cast<BYTE>(std::lround(a + (b - a) * t));
    };
    return Gdiplus::Color(
        mix(left.GetA(), right.GetA()), mix(left.GetR(), right.GetR()),
        mix(left.GetG(), right.GetG()), mix(left.GetB(), right.GetB()));
}

Gdiplus::Color SystemColor(int index) {
    const COLORREF color = GetSysColor(index);
    return Rgb(GetRValue(color), GetGValue(color), GetBValue(color));
}

COLORREF ToColorRef(const Gdiplus::Color& color) {
    return RGB(color.GetR(), color.GetG(), color.GetB());
}

void FillClientColor(HDC dc, const RECT& rect, const Gdiplus::Color& color) {
    const HBRUSH brush = CreateSolidBrush(ToColorRef(color));
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

Theme MakeTheme(bool dark, bool highContrast) {
    Theme theme;
    theme.dark = dark;
    if (highContrast) {
        theme.page = SystemColor(COLOR_WINDOW);
        theme.surface = theme.page;
        theme.raised = SystemColor(COLOR_WINDOW);
        theme.controlFill = SystemColor(COLOR_BTNFACE);
        theme.track = SystemColor(COLOR_GRAYTEXT);
        theme.text = SystemColor(COLOR_WINDOWTEXT);
        theme.secondary = theme.text;
        theme.separator = SystemColor(COLOR_GRAYTEXT);
        theme.accent = SystemColor(COLOR_HIGHLIGHT);
        theme.accentFill = theme.accent;
        theme.onAccent = SystemColor(COLOR_HIGHLIGHTTEXT);
        theme.previewBackground = Rgb(0, 0, 0);
        theme.previewBorder = theme.text;
        theme.hover = Blend(theme.surface, theme.text, 0.12f);
        theme.pressed = Blend(theme.surface, theme.text, 0.22f);
        theme.success = theme.accent;
        theme.warning = theme.accent;
        theme.error = theme.accent;
        theme.focus = theme.accent;
        return theme;
    }

    if (dark) {
        theme.page = Rgb(13, 14, 17);
        theme.surface = Rgb(28, 28, 30);
        theme.raised = Rgb(72, 72, 74);
        theme.controlFill = Rgb(44, 44, 46);
        theme.track = Rgb(58, 58, 60);
        theme.text = Rgb(255, 255, 255);
        theme.secondary = Rgb(164, 164, 171);
        theme.separator = Rgb(56, 56, 58);
        theme.accent = Rgb(10, 132, 255);
        theme.accentFill = Rgb(9, 116, 223);
        theme.onAccent = Rgb(255, 255, 255);
        theme.previewBackground = Rgb(5, 6, 8);
        theme.previewBorder = Rgb(60, 63, 71);
        theme.hover = Blend(theme.surface, theme.text, 0.08f);
        theme.pressed = Blend(theme.surface, theme.text, 0.14f);
        theme.success = Rgb(48, 209, 88);
        theme.warning = Rgb(255, 159, 10);
        theme.error = Rgb(255, 69, 58);
        theme.focus = Rgb(108, 180, 255);
    } else {
        theme.page = Rgb(242, 242, 247);
        theme.surface = Rgb(255, 255, 255);
        theme.raised = Rgb(255, 255, 255);
        theme.controlFill = Rgb(229, 229, 234);
        theme.track = Rgb(216, 216, 223);
        theme.text = Rgb(28, 28, 30);
        theme.secondary = Rgb(94, 94, 100);
        theme.separator = Rgb(209, 209, 214);
        theme.accent = Rgb(0, 113, 236);
        theme.accentFill = Rgb(0, 113, 236);
        theme.onAccent = Rgb(255, 255, 255);
        theme.previewBackground = Rgb(9, 11, 16);
        theme.previewBorder = Rgb(58, 61, 70);
        theme.hover = Blend(theme.surface, theme.text, 0.05f);
        theme.pressed = Blend(theme.surface, theme.text, 0.10f);
        theme.success = Rgb(36, 138, 61);
        theme.warning = Rgb(178, 80, 0);
        theme.error = Rgb(196, 40, 28);
        theme.focus = Rgb(0, 113, 236);
    }
    return theme;
}

void AddRoundedRect(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& rect, float radius,
                    bool topLeft = true, bool topRight = true, bool bottomRight = true,
                    bool bottomLeft = true) {
    const float x = rect.X;
    const float y = rect.Y;
    const float right = rect.X + rect.Width;
    const float bottom = rect.Y + rect.Height;
    const float r = std::max(0.0f, std::min(radius, std::min(rect.Width, rect.Height) * 0.5f));

    path.StartFigure();
    if (r <= 0.01f) {
        path.AddRectangle(rect);
        path.CloseFigure();
        return;
    }

    path.AddLine(x + (topLeft ? r : 0.0f), y, right - (topRight ? r : 0.0f), y);
    if (topRight) {
        path.AddArc(right - r * 2.0f, y, r * 2.0f, r * 2.0f, 270.0f, 90.0f);
    }
    path.AddLine(right, y + (topRight ? r : 0.0f), right, bottom - (bottomRight ? r : 0.0f));
    if (bottomRight) {
        path.AddArc(right - r * 2.0f, bottom - r * 2.0f, r * 2.0f, r * 2.0f, 0.0f, 90.0f);
    }
    path.AddLine(right - (bottomRight ? r : 0.0f), bottom, x + (bottomLeft ? r : 0.0f), bottom);
    if (bottomLeft) {
        path.AddArc(x, bottom - r * 2.0f, r * 2.0f, r * 2.0f, 90.0f, 90.0f);
    }
    path.AddLine(x, bottom - (bottomLeft ? r : 0.0f), x, y + (topLeft ? r : 0.0f));
    if (topLeft) {
        path.AddArc(x, y, r * 2.0f, r * 2.0f, 180.0f, 90.0f);
    }
    path.CloseFigure();
}

void FillRoundedRect(Gdiplus::Graphics& graphics, const Gdiplus::RectF& rect, float radius,
                     const Gdiplus::Color& fill, const Gdiplus::Color& border = Gdiplus::Color(0),
                     float borderWidth = 1.0f, bool topLeft = true, bool topRight = true,
                     bool bottomRight = true, bool bottomLeft = true) {
    Gdiplus::GraphicsPath path;
    AddRoundedRect(path, rect, radius, topLeft, topRight, bottomRight, bottomLeft);
    if (fill.GetA() > 0) {
        Gdiplus::SolidBrush brush(fill);
        graphics.FillPath(&brush, &path);
    }
    if (border.GetA() > 0 && borderWidth > 0.0f) {
        Gdiplus::Pen pen(border, borderWidth);
        graphics.DrawPath(&pen, &path);
    }
}

void FillCircle(Gdiplus::Graphics& graphics, float centerX, float centerY, float radius,
                const Gdiplus::Color& fill, const Gdiplus::Color& border = Gdiplus::Color(0),
                float borderWidth = 1.0f) {
    const Gdiplus::RectF circle(centerX - radius, centerY - radius, radius * 2.0f, radius * 2.0f);
    FillRoundedRect(graphics, circle, radius, fill, border, borderWidth);
}

template <size_t N>
bool ContainsId(const std::array<int, N>& ids, int id) {
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

template <size_t N>
int IdIndex(const std::array<int, N>& ids, int id) {
    const auto it = std::find(ids.begin(), ids.end(), id);
    return it == ids.end() ? -1 : static_cast<int>(std::distance(ids.begin(), it));
}

const wchar_t* ControlLabel(int id) {
    switch (id) {
        case IdRadio:
            return L"电台 / 播客";
        case IdMusic:
            return L"音乐歌词";
        case IdNpc:
            return L"路人 / 电话";
        case IdPolice:
            return L"警用电台";
        case IdHooks:
            return L"游戏对白事件";
        case IdEnglish:
            return L"显示英文";
        case IdChannelLabels:
            return L"来源标签";
        case IdBold:
            return L"加粗中文";
        case IdAlignLeft:
            return L"左对齐";
        case IdAlignCenter:
            return L"居中";
        case IdAlignRight:
            return L"右对齐";
        case IdFontYaheiUi:
            return L"Microsoft YaHei UI";
        case IdFontOppo:
            return L"OPPO Sans";
        case IdFontSegoe:
            return L"Segoe UI";
        case IdFontArial:
            return L"Arial";
        case IdTabAppearance:
            return L"字幕";
        case IdTabSources:
            return L"来源";
        case IdApply:
            return L"保存更改";
        case IdClose:
            return L"关闭";
        case IdFontSize:
            return L"字号";
        case IdWidth:
            return L"对话区域宽度";
        case IdOpacity:
            return L"文字透明度";
        case IdOutline:
            return L"描边粗细";
        case IdEnglishScale:
            return L"英文大小";
        case IdLineGap:
            return L"中英文间距";
        case IdHorizontal:
            return L"侧栏高度";
        case IdVertical:
            return L"对话区域高度";
        default:
            return L"";
    }
}

Gdiplus::StringAlignment AlignmentFor(SubtitleAnchor anchor) {
    switch (anchor) {
        case SubtitleAnchor::Left:
            return Gdiplus::StringAlignmentNear;
        case SubtitleAnchor::Right:
            return Gdiplus::StringAlignmentFar;
        default:
            return Gdiplus::StringAlignmentCenter;
    }
}

}  // namespace

struct SettingsWindow::Impl {
    HINSTANCE instance = nullptr;
    HWND window = nullptr;
    UINT dpi = 96;
    Config config;
    ApplyCallback applyCallback;
    StatusProvider statusProvider;
    PreviewProvider previewProvider;
    Status status;
    bool hasStatus = false;
    Theme theme;
    bool darkMode = false;
    bool highContrast = false;
    bool gdiplusStarted = false;
    ULONG_PTR gdiplusToken = 0;
    Pane activePane = Pane::Appearance;
    uint64_t savedFeedbackUntil = 0;

    int S(int value) const {
        return MulDiv(value, static_cast<int>(dpi), 96);
    }

    float SF(float value) const {
        return value * static_cast<float>(dpi) / 96.0f;
    }

    Gdiplus::RectF SRect(float x, float y, float width, float height) const {
        return Gdiplus::RectF(SF(x), SF(y), SF(width), SF(height));
    }

    RECT SRectInt(int x, int y, int width, int height) const {
        return RECT{S(x), S(y), S(x + width), S(y + height)};
    }

    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        Impl* self = nullptr;
        if (message == WM_NCCREATE) {
            const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = static_cast<Impl*>(create->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->window = window;
        } else {
            self = reinterpret_cast<Impl*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        }
        return self != nullptr ? self->HandleMessage(message, wParam, lParam)
                               : DefWindowProcW(window, message, wParam, lParam);
    }

    static LRESULT CALLBACK ButtonSubclassProc(HWND hwnd, UINT message, WPARAM wParam,
                                               LPARAM lParam, UINT_PTR, DWORD_PTR refData) {
        auto* self = reinterpret_cast<Impl*>(refData);
        switch (message) {
            case WM_PAINT:
                if (self != nullptr) {
                    self->PaintButton(hwnd, GetDlgCtrlID(hwnd));
                    return 0;
                }
                break;
            case WM_ERASEBKGND:
                return 1;
            case WM_MOUSEMOVE:
                if (self != nullptr) {
                    self->TrackHover(hwnd);
                }
                break;
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
                DefSubclassProc(hwnd, message, wParam, lParam);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_MOUSELEAVE:
                RemovePropW(hwnd, kHoverProperty);
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            case WM_SETFOCUS:
            case WM_KILLFOCUS:
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            case WM_NCDESTROY:
                RemovePropW(hwnd, kHoverProperty);
                RemoveWindowSubclass(hwnd, &Impl::ButtonSubclassProc, kControlSubclassId);
                break;
            default:
                break;
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    static LRESULT CALLBACK SliderSubclassProc(HWND hwnd, UINT message, WPARAM wParam,
                                               LPARAM lParam, UINT_PTR, DWORD_PTR refData) {
        auto* self = reinterpret_cast<Impl*>(refData);
        switch (message) {
            case WM_PAINT:
                if (self != nullptr) {
                    self->PaintSlider(hwnd);
                    return 0;
                }
                break;
            case WM_ERASEBKGND:
                return 1;
            case WM_MOUSEMOVE:
                if (self != nullptr) {
                    self->TrackHover(hwnd);
                }
                DefSubclassProc(hwnd, message, wParam, lParam);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_KEYDOWN:
            case WM_KEYUP:
                DefSubclassProc(hwnd, message, wParam, lParam);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_MOUSELEAVE:
                RemovePropW(hwnd, kHoverProperty);
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            case WM_SETFOCUS:
            case WM_KILLFOCUS:
                InvalidateRect(hwnd, nullptr, FALSE);
                break;
            case WM_NCDESTROY:
                RemovePropW(hwnd, kHoverProperty);
                RemoveWindowSubclass(hwnd, &Impl::SliderSubclassProc, kControlSubclassId);
                break;
            default:
                break;
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    bool Create(HINSTANCE instanceHandle, const Config& initialConfig,
                ApplyCallback apply, StatusProvider statusProviderCallback,
                PreviewProvider previewProviderCallback, std::wstring& error) {
        instance = instanceHandle;
        config = initialConfig;
        applyCallback = std::move(apply);
        statusProvider = std::move(statusProviderCallback);
        previewProvider = std::move(previewProviderCallback);

        WNDCLASSEXW windowClass{};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.lpfnWndProc = &Impl::WindowProc;
        windowClass.hInstance = instance;
        windowClass.lpszClassName = kWindowClass;
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.hbrBackground = nullptr;
        if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            error = L"RegisterClassExW failed: " +
                    Utf8ToWide(FormatWindowsError(GetLastError()));
            return false;
        }

        Gdiplus::GdiplusStartupInput startupInput;
        if (Gdiplus::GdiplusStartup(&gdiplusToken, &startupInput, nullptr) != Gdiplus::Ok) {
            error = L"GDI+ startup failed";
            return false;
        }
        gdiplusStarted = true;
        InitializeSubtitleFonts(config.dataDirectory / "fonts");

        const HWND desktop = GetDesktopWindow();
        dpi = desktop != nullptr ? GetDpiForWindow(desktop) : 96;
        if (dpi == 0) {
            dpi = 96;
        }

        const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
        const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT;
        RECT windowRect{0, 0, S(kLogicalClientWidth), S(kLogicalClientHeight)};
        AdjustWindowRectEx(&windowRect, style, FALSE, exStyle);
        window = CreateWindowExW(exStyle, kWindowClass, L"GTA Native Subs", style, 0, 0,
                                 windowRect.right - windowRect.left,
                                 windowRect.bottom - windowRect.top, nullptr, nullptr, instance, this);
        if (window == nullptr) {
            error = L"CreateWindowExW failed for settings: " +
                    Utf8ToWide(FormatWindowsError(GetLastError()));
            return false;
        }
        const UINT windowDpi = GetDpiForWindow(window);
        if (windowDpi != 0) {
            dpi = windowDpi;
        }

        RefreshTheme();
        if (!CreateControls(error)) {
            return false;
        }
        LayoutControls();
        Populate(config);
        SetTimer(window, kStatusTimer, 500, nullptr);
        return true;
    }

    bool CreateControls(std::wstring& error) {
        const auto fail = [&](int id) {
            error = L"Failed to create settings control " + std::to_wstring(id);
            return false;
        };

        auto createButton = [&](int id, DWORD style, bool subclass) -> bool {
            const HWND control =
                CreateWindowExW(0, L"BUTTON", ControlLabel(id),
                                WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 1, 1, window,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance,
                                nullptr);
            if (control == nullptr) {
                return fail(id);
            }
            if (subclass &&
                !SetWindowSubclass(control, &Impl::ButtonSubclassProc, kControlSubclassId,
                                   reinterpret_cast<DWORD_PTR>(this))) {
                return fail(id);
            }
            return true;
        };

        auto createSlider = [&](int id, int minimum, int maximum, int page) -> bool {
            const HWND control = CreateWindowExW(
                0, TRACKBAR_CLASSW, ControlLabel(id),
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, 0, 0, 1, 1, window,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
            if (control == nullptr) {
                return fail(id);
            }
            SendMessageW(control, TBM_SETRANGE, TRUE, MAKELPARAM(minimum, maximum));
            SendMessageW(control, TBM_SETPAGESIZE, 0, page);
            if (!SetWindowSubclass(control, &Impl::SliderSubclassProc, kControlSubclassId,
                                   reinterpret_cast<DWORD_PTR>(this))) {
                return fail(id);
            }
            return true;
        };

        if (!createButton(IdTabAppearance, BS_PUSHBUTTON, true) ||
            !createButton(IdTabSources, BS_PUSHBUTTON, true)) {
            return false;
        }
        for (int id : kAppearanceSwitches) {
            if (!createButton(id, BS_AUTOCHECKBOX, true)) {
                return false;
            }
        }
        for (size_t i = 0; i < std::size(kFontButtons); ++i) {
            if (!createButton(kFontButtons[i],
                              BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP : 0), true)) {
                return false;
            }
        }
        if (!createSlider(IdFontSize, 14, 64, 2) || !createSlider(IdWidth, 320, 2400, 160) ||
            !createSlider(IdOpacity, 80, 255, 15) || !createSlider(IdOutline, 0, 10, 1) ||
            !createSlider(IdEnglishScale, 50, 110, 5) || !createSlider(IdLineGap, 0, 24, 2) ||
            !createSlider(IdHorizontal, 20, 65, 5) || !createSlider(IdVertical, 55, 96, 4)) {
            return false;
        }
        for (int id : kSourceSwitches) {
            if (!createButton(id, BS_AUTOCHECKBOX, true)) {
                return false;
            }
        }
        if (!createButton(IdApply, BS_DEFPUSHBUTTON, true) ||
            !createButton(IdClose, BS_PUSHBUTTON, true)) {
            return false;
        }
        return true;
    }

    void LayoutControls() {
        auto place = [&](int id, int x, int y, int width, int height) {
            if (const HWND control = GetDlgItem(window, id)) {
                SetWindowPos(control, nullptr, S(x), S(y), S(width), S(height),
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
        };

        place(IdTabAppearance, 616, 22, 120, 36);
        place(IdTabSources, 736, 22, 120, 36);

        place(IdEnglish, 436, 126, 404, 44);
        place(IdChannelLabels, 436, 182, 404, 44);
        place(IdBold, 436, 238, 404, 44);

        constexpr int fontWidths[] = {193, 193, 194, 194};
        int fontX = 82;
        for (size_t i = 0; i < kFontButtons.size(); ++i) {
            place(kFontButtons[i], fontX, 332, fontWidths[i], 34);
            fontX += fontWidths[i];
        }

        for (size_t i = 0; i < kLeftSliders.size(); ++i) {
            place(kLeftSliders[i], 36, 372 + static_cast<int>(i) * 45 + 19, 386, 24);
        }
        for (size_t i = 0; i < kRightSliders.size(); ++i) {
            place(kRightSliders[i], 458, 372 + static_cast<int>(i) * 45 + 19, 386, 24);
        }

        for (size_t i = 0; i < kSourceSwitches.size(); ++i) {
            place(kSourceSwitches[i], 28, 98 + static_cast<int>(i) * 52, 824, 52);
        }

        place(IdApply, 628, 586, 116, 36);
        place(IdClose, 752, 586, 104, 36);
    }

    void UpdateControlVisibility() {
        const bool appearance = activePane == Pane::Appearance;
        const auto show = [&](int id, bool visible) {
            if (const HWND control = GetDlgItem(window, id)) {
                ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
            }
        };
        for (int id : kAppearanceSwitches) {
            show(id, appearance);
        }
        for (int id : kFontButtons) {
            show(id, appearance);
        }
        for (int id : kLeftSliders) {
            show(id, appearance);
        }
        for (int id : kRightSliders) {
            show(id, appearance);
        }
        for (int id : kSourceSwitches) {
            show(id, !appearance);
        }
    }

    void UpdateWindowTitle() {
        if (window == nullptr) {
            return;
        }
        SetWindowTextW(window, activePane == Pane::Appearance ? L"GTA Native Subs - 字幕"
                                                              : L"GTA Native Subs - 来源");
    }

    bool IsChecked(int id) const {
        const HWND control = GetDlgItem(window, id);
        return control != nullptr && SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
    }

    void Check(int id, bool value) const {
        if (const HWND control = GetDlgItem(window, id)) {
            SendMessageW(control, BM_SETCHECK, value ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    }

    void SetTrack(int id, int value) const {
        if (const HWND control = GetDlgItem(window, id)) {
            SendMessageW(control, TBM_SETPOS, TRUE, value);
        }
    }

    int TrackValue(int id) const {
        const HWND control = GetDlgItem(window, id);
        return control == nullptr ? 0
                                  : static_cast<int>(SendMessageW(control, TBM_GETPOS, 0, 0));
    }

    template <size_t N>
    void CheckExclusive(const std::array<int, N>& ids, int selected) const {
        for (int id : ids) {
            Check(id, id == selected);
        }
    }

    int SelectedInGroup(const std::array<int, 3>& ids) const {
        for (int id : ids) {
            if (IsChecked(id)) {
                return id;
            }
        }
        return ids.front();
    }

    int SelectedInGroup(const std::array<int, 4>& ids) const {
        for (int id : ids) {
            if (IsChecked(id)) {
                return id;
            }
        }
        return ids.front();
    }

    void Populate(const Config& value) {
        config = value;
        Check(IdRadio, config.sources.radio);
        Check(IdMusic, config.sources.music);
        Check(IdNpc, config.sources.npc);
        Check(IdPolice, config.sources.police);
        Check(IdHooks, config.speechHooksEnabled);
        Check(IdEnglish, config.overlay.english);
        Check(IdChannelLabels, config.overlay.showChannelLabels);
        Check(IdBold, config.overlay.bold);

        SetTrack(IdFontSize, std::clamp(config.overlay.fontSize, 14, 64));
        SetTrack(IdWidth, std::clamp(config.overlay.width, 320, 2400));
        SetTrack(IdOpacity, std::clamp(config.overlay.opacity, 80, 255));
        SetTrack(IdOutline, std::clamp(config.overlay.outlineWidth, 0, 10));
        SetTrack(IdEnglishScale, std::clamp(config.overlay.englishScalePercent, 50, 110));
        SetTrack(IdLineGap, std::clamp(config.overlay.lineGap, 0, 24));
        SetTrack(IdHorizontal, std::clamp(config.overlay.sideVerticalPercent, 20, 65));
        SetTrack(IdVertical, std::clamp(config.overlay.verticalPercent, 55, 96));

        const std::string& fontName = config.overlay.fontFamily;
        const int fontId =
            fontName == "Microsoft YaHei UI" || fontName == "Microsoft YaHei"
                ? IdFontYaheiUi
                : fontName == "Segoe UI"
                      ? IdFontSegoe
                      : fontName == "Arial" ? IdFontArial : IdFontOppo;
        CheckExclusive(kFontButtons, fontId);

        UpdateWindowTitle();
        UpdateControlVisibility();
        UpdateStatus();
        InvalidateRect(window, nullptr, FALSE);
    }

    Config Read() const {
        Config result = config;
        result.sources.radio = IsChecked(IdRadio);
        result.sources.music = IsChecked(IdMusic);
        result.sources.npc = IsChecked(IdNpc);
        result.sources.police = IsChecked(IdPolice);
        result.speechHooksEnabled = IsChecked(IdHooks);
        result.overlay.english = IsChecked(IdEnglish);
        result.overlay.showChannelLabels = IsChecked(IdChannelLabels);
        result.overlay.bold = IsChecked(IdBold);
        result.overlay.fontSize = std::clamp(TrackValue(IdFontSize), 14, 64);
        result.overlay.width = std::clamp(TrackValue(IdWidth), 320, 2400);
        result.overlay.opacity = std::clamp(TrackValue(IdOpacity), 80, 255);
        result.overlay.outlineWidth = std::clamp(TrackValue(IdOutline), 0, 10);
        result.overlay.englishScalePercent = std::clamp(TrackValue(IdEnglishScale), 50, 110);
        result.overlay.lineGap = std::clamp(TrackValue(IdLineGap), 0, 24);
        result.overlay.sideVerticalPercent = std::clamp(TrackValue(IdHorizontal), 20, 65);
        result.overlay.verticalPercent = std::clamp(TrackValue(IdVertical), 55, 96);

        const int fontId = SelectedInGroup(kFontButtons);
        result.overlay.fontFamily =
            WideToUtf8(fontId == IdFontYaheiUi ? L"Microsoft YaHei UI"
                       : fontId == IdFontOppo     ? L"OPPO Sans"
                       : fontId == IdFontSegoe ? L"Segoe UI"
                       : fontId == IdFontArial ? L"Arial"
                                               : L"OPPO Sans");
        return result;
    }

    void UpdateValueLabels() {
        if (window != nullptr) {
            InvalidateRect(window, nullptr, FALSE);
        }
    }

    void UpdateStatus() {
        if (statusProvider == nullptr) {
            return;
        }
        Status next = statusProvider();
        if (!hasStatus || !(next == status)) {
            status = std::move(next);
            hasStatus = true;
            if (activePane == Pane::Sources) {
                const RECT panel = SRectInt(24, 382, 832, 186);
                InvalidateRect(window, &panel, FALSE);
            }
        }
    }

    bool ReadAppDarkMode() const {
        // Automation-only override; the shipped UI follows the system appearance.
        if (const wchar_t* testOverride = _wgetenv(L"GTASUBS_TEST_DARK_MODE");
            testOverride != nullptr && std::wstring_view(testOverride) == L"1") {
            return true;
        }
        DWORD lightTheme = 1;
        DWORD size = sizeof(lightTheme);
        const LSTATUS result = RegGetValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &lightTheme, &size);
        return result == ERROR_SUCCESS && lightTheme == 0;
    }

    bool ReadHighContrast() const {
        HIGHCONTRASTW highContrastInfo{};
        highContrastInfo.cbSize = sizeof(highContrastInfo);
        return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(highContrastInfo),
                                     &highContrastInfo, 0) != FALSE &&
               (highContrastInfo.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }

    void ApplyWindowTheme() {
        if (window == nullptr) {
            return;
        }
        const BOOL useDark = darkMode ? TRUE : FALSE;
        if (FAILED(DwmSetWindowAttribute(window, kImmersiveDarkModeAttribute, &useDark,
                                         sizeof(useDark)))) {
            DwmSetWindowAttribute(window, kImmersiveDarkModeLegacyAttribute, &useDark,
                                  sizeof(useDark));
        }
    }

    void RefreshTheme() {
        darkMode = ReadAppDarkMode();
        highContrast = ReadHighContrast();
        theme = MakeTheme(darkMode, highContrast);
        ApplyWindowTheme();
    }

    void SetActivePane(Pane pane) {
        if (activePane == pane) {
            return;
        }
        activePane = pane;
        UpdateWindowTitle();
        UpdateControlVisibility();
        if (activePane == Pane::Sources) {
            UpdateStatus();
        }
        RedrawWindow(window, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }

    void TrackHover(HWND child) {
        if (GetPropW(child, kHoverProperty) == nullptr) {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = child;
            if (TrackMouseEvent(&track)) {
                SetPropW(child, kHoverProperty, reinterpret_cast<HANDLE>(1));
            }
            InvalidateRect(child, nullptr, FALSE);
        }
    }

    void SelectGroupControl(const std::array<int, 3>& ids, int selected) {
        CheckExclusive(ids, selected);
        for (int id : ids) {
            if (const HWND control = GetDlgItem(window, id)) {
                InvalidateRect(control, nullptr, FALSE);
            }
        }
        InvalidateRect(window, nullptr, FALSE);
    }

    void SelectGroupControl(const std::array<int, 4>& ids, int selected) {
        CheckExclusive(ids, selected);
        for (int id : ids) {
            if (const HWND control = GetDlgItem(window, id)) {
                InvalidateRect(control, nullptr, FALSE);
            }
        }
        InvalidateRect(window, nullptr, FALSE);
    }

    bool HandleCommand(int id, int code, HWND control) {
        if (code != BN_CLICKED) {
            return false;
        }
        if (id == IdTabAppearance) {
            SetActivePane(Pane::Appearance);
            return true;
        }
        if (id == IdTabSources) {
            SetActivePane(Pane::Sources);
            return true;
        }
        if (id == IdApply) {
            config = Read();
            if (applyCallback) {
                applyCallback(config);
            }
            savedFeedbackUntil = GetTickCount64() + 1800;
            InvalidateRect(window, nullptr, FALSE);
            return true;
        }
        if (id == IdClose) {
            Hide();
            return true;
        }
        if (ContainsId(kFontButtons, id)) {
            SelectGroupControl(kFontButtons, id);
            return true;
        }
        if (ContainsId(kAppearanceSwitches, id) || ContainsId(kSourceSwitches, id)) {
            if (control != nullptr) {
                InvalidateRect(control, nullptr, FALSE);
            }
            InvalidateRect(window, nullptr, FALSE);
            return true;
        }
        return false;
    }

    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
        switch (message) {
            case WM_PAINT:
                Paint();
                return 0;
            case WM_ERASEBKGND:
                return 1;
            case WM_HSCROLL: {
                UpdateValueLabels();
                if (const HWND slider = reinterpret_cast<HWND>(lParam);
                    slider != nullptr && IsChild(window, slider)) {
                    InvalidateRect(slider, nullptr, FALSE);
                }
                return 0;
            }
            case WM_COMMAND:
                HandleCommand(LOWORD(wParam), HIWORD(wParam),
                              reinterpret_cast<HWND>(lParam));
                return 0;
            case WM_TIMER:
                if (wParam == kStatusTimer) {
                    UpdateStatus();
                    const uint64_t now = GetTickCount64();
                    if (savedFeedbackUntil != 0 && now >= savedFeedbackUntil) {
                        savedFeedbackUntil = 0;
                        InvalidateRect(window, nullptr, FALSE);
                    }
                    if (activePane == Pane::Appearance) {
                        const RECT preview = SRectInt(24, 88, 376, 230);
                        InvalidateRect(window, &preview, FALSE);
                    }
                }
                return 0;
            case WM_SETTINGCHANGE:
                RefreshTheme();
                RedrawWindow(window, nullptr, nullptr,
                             RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME | RDW_ERASE);
                return 0;
            case WM_DPICHANGED: {
                const UINT nextDpi = HIWORD(wParam);
                if (nextDpi != 0) {
                    dpi = nextDpi;
                }
                if (const auto* suggested = reinterpret_cast<const RECT*>(lParam);
                    suggested != nullptr) {
                    SetWindowPos(window, nullptr, suggested->left, suggested->top,
                                 suggested->right - suggested->left,
                                 suggested->bottom - suggested->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                LayoutControls();
                RedrawWindow(window, nullptr, nullptr,
                             RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
                return 0;
            }
            case WM_CLOSE:
                Hide();
                return 0;
            case WM_DESTROY:
                KillTimer(window, kStatusTimer);
                return 0;
            case WM_NCDESTROY: {
                const LRESULT result = DefWindowProcW(window, message, wParam, lParam);
                window = nullptr;
                return result;
            }
            default:
                return DefWindowProcW(window, message, wParam, lParam);
        }
    }

    void DrawText(Gdiplus::Graphics& graphics, const std::wstring& text, const Gdiplus::RectF& rect,
                  float fontSize, bool bold, const Gdiplus::Color& color,
                  Gdiplus::StringAlignment horizontal = Gdiplus::StringAlignmentNear,
                  Gdiplus::StringAlignment vertical = Gdiplus::StringAlignmentCenter,
                  bool wrap = false) const {
        if (text.empty()) {
            return;
        }
        Gdiplus::FontFamily named(kUiFontFamily);
        const Gdiplus::FontFamily* family =
            named.GetLastStatus() == Gdiplus::Ok ? &named : Gdiplus::FontFamily::GenericSansSerif();
        Gdiplus::Font font(family, fontSize, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                           Gdiplus::UnitPixel);
        std::unique_ptr<Gdiplus::StringFormat> format(
            Gdiplus::StringFormat::GenericDefault()->Clone());
        format->SetAlignment(horizontal);
        format->SetLineAlignment(vertical);
        if (wrap) {
            format->SetTrimming(Gdiplus::StringTrimmingNone);
            format->SetFormatFlags(Gdiplus::StringFormatFlags(0));
        } else {
            format->SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
            format->SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        }
        Gdiplus::SolidBrush brush(color);
        graphics.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, rect, format.get(),
                            &brush);
    }

    void DrawLine(Gdiplus::Graphics& graphics, float x1, float y1, float x2, float y2,
                  const Gdiplus::Color& color, float width = 1.0f) const {
        Gdiplus::Pen pen(color, width);
        graphics.DrawLine(&pen, x1, y1, x2, y2);
    }

    void DrawHeader(Gdiplus::Graphics& graphics, int width) const {
        DrawText(graphics, L"GTA Native Subs", SRect(24, 20, 540, 38), SF(21.0f), true, theme.text);
        DrawLine(graphics, SF(24.0f), SF(76.0f), static_cast<float>(width) - SF(24.0f), SF(76.0f),
                 WithAlpha(theme.separator, 170), SF(1.0f));
    }

    void DrawPreview(Gdiplus::Graphics& graphics) const {
        const Gdiplus::RectF stage = SRect(24, 88, 376, 230);
        const float radius = SF(14.0f);
        FillRoundedRect(graphics, stage, radius, theme.previewBackground, theme.previewBorder,
                        SF(1.0f));

        Gdiplus::GraphicsPath clipPath;
        AddRoundedRect(clipPath, stage, radius);
        const Gdiplus::GraphicsState clipState = graphics.Save();
        graphics.SetClip(&clipPath);

        const OverlayConfig overlay = Read().overlay;
        const auto sampleFor = [](Channel channel) {
            CaptionLine line;
            line.channel = channel;
            switch (channel) {
                case Channel::Music:
                    line.song = "Midnight Lines";
                    line.chinese = "我只是个卑贱的骗子";
                    line.english = "I am just a worthless liar.";
                    break;
                case Channel::Radio:
                    line.chinese = "欢迎收听今晚的本地新闻。";
                    line.english = "Welcome to tonight's local news.";
                    break;
                case Channel::Police:
                    line.chinese = "海滨大道发生车辆碰撞。";
                    line.english = "Collision reported on Ocean Drive.";
                    break;
                default:
                    line.chinese = "这附近最近不太太平。";
                    line.english = "It's not safe around here lately.";
                    break;
            }
            return line;
        };
        CaptionSnapshot live;
        if (previewProvider) {
            live = previewProvider();
        }
        const int64_t now = NowMicroseconds();
        const auto shortenUtf8 = [](const std::string& text, size_t limit) {
            std::wstring wide = Utf8ToWide(text);
            if (wide.size() <= limit) {
                return text;
            }
            if (limit > 1) {
                wide.resize(limit - 1);
            } else {
                wide.resize(limit);
            }
            wide.push_back(L'\u2026');
            return WideToUtf8(wide);
        };
        const auto lineFor = [&](Channel channel) {
            const auto& candidate = live.At(channel);
            if (candidate && candidate->untilUs > now && !candidate->chinese.empty()) {
                CaptionLine fitted = *candidate;
                fitted.chinese = shortenUtf8(fitted.chinese, 12);
                fitted.english = shortenUtf8(fitted.english, 34);
                fitted.song = shortenUtf8(fitted.song, 20);
                return fitted;
            }
            return sampleFor(channel);
        };

        const float previewFactor = SF(0.38f);
        const auto scaledStyle = [&](float zoneScale, SubtitleAnchor anchor) {
            SubtitleTextStyle style =
                MakeSubtitleTextStyle(overlay, zoneScale, anchor);
            style.chineseSize =
                std::clamp(style.chineseSize * previewFactor, SF(7.5f), SF(18.0f));
            style.englishSize =
                std::clamp(style.englishSize * previewFactor, SF(6.5f), SF(14.0f));
            style.labelSize =
                std::clamp(style.labelSize * previewFactor, SF(6.5f), SF(10.0f));
            style.lineGap = std::clamp(style.lineGap * previewFactor, SF(1.0f), SF(5.0f));
            style.outlineWidth =
                std::clamp(style.outlineWidth * previewFactor, 0.5f, SF(2.0f));
            return style;
        };
        const auto makeBlock = [&](const CaptionLine& line, const SubtitleTextStyle& style,
                                   const wchar_t* label, bool withTrack = false) {
            SubtitleBlock block;
            block.channel = line.channel;
            block.chinese = Utf8ToWide(line.chinese);
            block.english = style.showEnglish ? Utf8ToWide(line.english) : std::wstring();
            if (overlay.showChannelLabels) {
                block.channelLabel = label;
                if (withTrack && !line.song.empty()) {
                    block.trackTitle = Utf8ToWide(line.song);
                }
            }
            return block;
        };
        const auto fadeAccent = [&](Channel channel) {
            const Gdiplus::Color color = SubtitleChannelColor(channel);
            return Gdiplus::Color(
                static_cast<BYTE>(std::clamp(
                    static_cast<int>(std::lround(
                        static_cast<float>(overlay.opacity) * 0.90f)),
                    0, 255)),
                color.GetR(), color.GetG(), color.GetB());
        };

        const float sidePadX = SF(5.0f);
        const float sidePadY = SF(5.0f);
        const float accentWidth = SF(1.0f);
        const float accentGap = SF(4.0f);
        const float sideWidth = stage.Width * 0.285f;
        const float sideTextWidth =
            std::max(SF(54.0f), sideWidth - sidePadX * 2.0f - accentWidth - accentGap);
        const float sideCenterY =
            stage.Y + stage.Height * std::clamp(overlay.sideVerticalPercent, 20, 65) / 100.0f;

        SubtitleTextStyle mediaStyle = scaledStyle(0.84f, SubtitleAnchor::Left);
        std::vector<SubtitleBlock> mediaBlocks;
        mediaBlocks.push_back(makeBlock(lineFor(Channel::Music), mediaStyle, L"音乐", true));
        mediaBlocks.push_back(makeBlock(lineFor(Channel::Radio), mediaStyle, L"电台"));
        for (auto& block : mediaBlocks) {
            PrepareSubtitleBlock(graphics, block, mediaStyle, sideTextWidth);
        }
        float mediaHeight = sidePadY * 2.0f;
        for (const auto& block : mediaBlocks) {
            mediaHeight += static_cast<float>(block.totalHeight);
        }
        mediaHeight += SF(8.0f) * static_cast<float>(mediaBlocks.size() - 1);

        SubtitleTextStyle policeStyle = scaledStyle(0.82f, SubtitleAnchor::Right);
        SubtitleBlock policeBlock = makeBlock(lineFor(Channel::Police), policeStyle, L"警用电台");
        PrepareSubtitleBlock(graphics, policeBlock, policeStyle, sideTextWidth);
        const float policeHeight =
            sidePadY * 2.0f + static_cast<float>(policeBlock.totalHeight);

        SubtitleTextStyle npcStyle = scaledStyle(1.0f, SubtitleAnchor::Center);
        SubtitleBlock npcBlock = makeBlock(lineFor(Channel::Npc), npcStyle, L"路人对话");
        const float npcWidth = stage.Width * 0.64f;
        const float npcTextWidth = std::max(SF(120.0f), npcWidth - SF(18.0f));
        PrepareSubtitleBlock(graphics, npcBlock, npcStyle, npcTextWidth);
        const float npcAccentHeight = SF(1.0f);
        const float npcAccentGap = SF(5.0f);
        const float npcHeight = sidePadY * 2.0f + npcAccentHeight + npcAccentGap +
                                static_cast<float>(npcBlock.totalHeight);
        const float npcX = stage.X + (stage.Width - npcWidth) * 0.5f;
        const float npcAnchor =
            stage.Y + stage.Height * std::clamp(overlay.verticalPercent, 55, 96) / 100.0f;
        const float npcTop = std::clamp(
            npcAnchor - npcHeight, stage.Y + SF(8.0f),
            std::max(stage.Y + SF(8.0f),
                     stage.Y + stage.Height - SF(8.0f) - npcHeight));

        const auto sideTopFor = [&](float height) {
            const float minimumTop = stage.Y + SF(8.0f);
            const float maximumTop =
                std::max(minimumTop, std::min(stage.Y + stage.Height - SF(8.0f) - height,
                                              npcTop - SF(6.0f) - height));
            return std::clamp(sideCenterY - height * 0.5f, minimumTop, maximumTop);
        };

        const float mediaX = stage.X + SF(14.0f);
        const float mediaTop = sideTopFor(mediaHeight);
        float y = mediaTop + sidePadY;
        for (const auto& block : mediaBlocks) {
            Gdiplus::SolidBrush accent(fadeAccent(block.channel));
            graphics.FillRectangle(&accent, mediaX + sidePadX, y + SF(1.0f), accentWidth,
                                   std::max(SF(1.0f),
                                            static_cast<float>(block.totalHeight) - SF(2.0f)));
            DrawSubtitleBlock(graphics, block, mediaStyle,
                              mediaX + sidePadX + accentWidth + accentGap, y, sideTextWidth);
            y += static_cast<float>(block.totalHeight) + SF(8.0f);
        }

        const float policeX = stage.X + stage.Width - SF(14.0f) - sideWidth;
        const float policeTop = sideTopFor(policeHeight);
        {
            Gdiplus::SolidBrush accent(fadeAccent(policeBlock.channel));
            graphics.FillRectangle(
                &accent, policeX + sideWidth - sidePadX - accentWidth,
                policeTop + sidePadY + SF(1.0f), accentWidth,
                std::max(SF(1.0f), static_cast<float>(policeBlock.totalHeight) - SF(2.0f)));
        }
        DrawSubtitleBlock(graphics, policeBlock, policeStyle, policeX + sidePadX,
                          policeTop + sidePadY, sideTextWidth);

        {
            Gdiplus::SolidBrush accent(fadeAccent(npcBlock.channel));
            graphics.FillRectangle(
                &accent, npcX + (npcWidth - SF(24.0f)) * 0.5f, npcTop + sidePadY, SF(24.0f),
                npcAccentHeight);
        }
        DrawSubtitleBlock(graphics, npcBlock, npcStyle, npcX + SF(9.0f),
                          npcTop + sidePadY + npcAccentHeight + npcAccentGap, npcTextWidth);
        graphics.Restore(clipState);
    }

    void DrawSliderPanel(Gdiplus::Graphics& graphics, int x, const std::array<int, 4>& ids) const {
        FillRoundedRect(graphics, SRect(static_cast<float>(x), 372.0f, 410.0f, 180.0f), SF(12.0f),
                        theme.surface, WithAlpha(theme.separator, 150), SF(1.0f));
        for (size_t i = 0; i < ids.size(); ++i) {
            const int rowY = 372 + static_cast<int>(i) * 45;
            if (i > 0) {
                DrawLine(graphics, SF(static_cast<float>(x) + 14.0f), SF(static_cast<float>(rowY)),
                         SF(static_cast<float>(x) + 410.0f - 14.0f),
                         SF(static_cast<float>(rowY)), WithAlpha(theme.separator, 120), SF(1.0f));
            }
            const std::wstring label = ControlLabel(ids[i]);
            DrawText(graphics, label,
                     SRect(static_cast<float>(x + 14), static_cast<float>(rowY + 4), 220.0f, 18.0f),
                     SF(13.0f), false, theme.text);

            const int value = TrackValue(ids[i]);
            std::wstring valueText;
            if (ids[i] == IdFontSize || ids[i] == IdWidth || ids[i] == IdOutline) {
                valueText = std::to_wstring(value) + L" px";
            } else if (ids[i] == IdOpacity) {
                valueText = std::to_wstring(static_cast<int>(std::lround(value * 100.0 / 255.0))) +
                            L"%";
            } else {
                valueText = std::to_wstring(value) + L"%";
            }
            DrawText(graphics, valueText,
                     SRect(static_cast<float>(x + 410 - 14 - 120),
                           static_cast<float>(rowY + 4), 120.0f, 18.0f),
                     SF(12.0f), true, theme.secondary, Gdiplus::StringAlignmentFar);
        }
    }

    Gdiplus::Color ToneColor(StatusTone tone) const {
        switch (tone) {
            case StatusTone::Good:
                return theme.success;
            case StatusTone::Warning:
                return theme.warning;
            case StatusTone::Error:
                return theme.error;
            default:
                return theme.secondary;
        }
    }

    void DrawStatusRow(Gdiplus::Graphics& graphics, float y, const wchar_t* label,
                       const StatusLine& line, bool separator) const {
        const float centerY = y + SF(23.0f);
        FillCircle(graphics, SF(44.0f), centerY, SF(3.8f), ToneColor(line.tone));
        DrawText(graphics, label, SRect(54.0f, y, 126.0f, 46.0f), SF(12.5f), false,
                 theme.secondary);
        const std::wstring value =
            line.text.empty() ? L"未就绪" : Utf8ToWide(line.text);
        DrawText(graphics, value, SRect(182.0f, y, 650.0f, 46.0f), SF(12.5f), false, theme.text);
        if (separator) {
            DrawLine(graphics, SF(40.0f), SF(y + 46.0f), SF(840.0f), SF(y + 46.0f),
                     WithAlpha(theme.separator, 110), SF(1.0f));
        }
    }

    void DrawSources(Gdiplus::Graphics& graphics) const {
        FillRoundedRect(graphics, SRect(24.0f, 94.0f, 832.0f, 268.0f), SF(12.0f), theme.surface,
                        WithAlpha(theme.separator, 150), SF(1.0f));
        FillRoundedRect(graphics, SRect(24.0f, 382.0f, 832.0f, 186.0f), SF(12.0f), theme.surface,
                        WithAlpha(theme.separator, 150), SF(1.0f));
        DrawText(graphics, L"运行状态", SRect(40.0f, 392.0f, 160.0f, 18.0f), SF(12.0f), true,
                 theme.secondary);
        DrawLine(graphics, SF(40.0f), SF(416.0f), SF(840.0f), SF(416.0f),
                 WithAlpha(theme.separator, 110), SF(1.0f));

        DrawStatusRow(graphics, 420.0f, L"识别引擎", status.engine, true);
        DrawStatusRow(graphics, 466.0f, L"进程音频", status.audio, true);
        DrawStatusRow(graphics, 512.0f, L"语音事件", status.hooks, false);
    }

    void DrawAppearance(Gdiplus::Graphics& graphics) const {
        DrawPreview(graphics);
        FillRoundedRect(graphics, SRect(420.0f, 88.0f, 436.0f, 230.0f), SF(12.0f), theme.surface,
                        WithAlpha(theme.separator, 150), SF(1.0f));
        DrawText(graphics, L"字体", SRect(24.0f, 332.0f, 48.0f, 34.0f), SF(13.0f), false, theme.text);
        DrawSliderPanel(graphics, 24, kLeftSliders);
        DrawSliderPanel(graphics, 446, kRightSliders);
    }

    void DrawFooter(Gdiplus::Graphics& graphics) const {
        if (savedFeedbackUntil != 0 && GetTickCount64() < savedFeedbackUntil) {
            DrawText(graphics, L"已保存", SRect(480.0f, 586.0f, 136.0f, 36.0f), SF(12.5f), true,
                     theme.success, Gdiplus::StringAlignmentFar);
        }
    }

    void Paint() {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        RECT client{};
        GetClientRect(window, &client);
        const int width = client.right - client.left;
        const int height = client.bottom - client.top;
        if (width <= 0 || height <= 0) {
            EndPaint(window, &paint);
            return;
        }

        const HDC memory = CreateCompatibleDC(dc);
        const HBITMAP bitmap = CreateCompatibleBitmap(dc, width, height);
        const HGDIOBJ previous = SelectObject(memory, bitmap);
        {
            Gdiplus::Graphics graphics(memory);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
            graphics.Clear(theme.page);

            DrawHeader(graphics, width);
            if (activePane == Pane::Appearance) {
                DrawAppearance(graphics);
            } else {
                DrawSources(graphics);
            }
            DrawFooter(graphics);
        }
        BitBlt(dc, 0, 0, width, height, memory, 0, 0, SRCCOPY);
        SelectObject(memory, previous);
        DeleteObject(bitmap);
        DeleteDC(memory);
        EndPaint(window, &paint);
    }

    bool IsSelectedControl(int id) const {
        if (id == IdTabAppearance) {
            return activePane == Pane::Appearance;
        }
        if (id == IdTabSources) {
            return activePane == Pane::Sources;
        }
        if (ContainsId(kFontButtons, id)) {
            const HWND control = GetDlgItem(window, id);
            return control != nullptr && SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
        }
        return false;
    }

    void SegmentCorners(int id, bool& topLeft, bool& topRight, bool& bottomRight,
                        bool& bottomLeft) const {
        topLeft = topRight = bottomRight = bottomLeft = true;
        if (id == IdTabAppearance) {
            topRight = bottomRight = false;
        } else if (id == IdTabSources) {
            topLeft = bottomLeft = false;
        } else if (id == IdFontOppo) {
            topRight = bottomRight = false;
        } else if (id == IdFontYaheiUi || id == IdFontSegoe) {
            topLeft = bottomLeft = false;
            topRight = bottomRight = false;
        } else if (id == IdFontArial) {
            topLeft = bottomLeft = false;
        }
    }

    Gdiplus::Color RowBackgroundColor(HWND hwnd) const {
        const bool hovered = GetPropW(hwnd, kHoverProperty) != nullptr;
        const bool pressed =
            (GetKeyState(VK_LBUTTON) & 0x8000) != 0 && GetCapture() == hwnd;
        Gdiplus::Color background = theme.surface;
        if (pressed) {
            background = Blend(theme.surface, theme.text, 0.10f);
        } else if (hovered) {
            background = Blend(theme.surface, theme.text, 0.05f);
        }
        return background;
    }

    void PaintSwitchRow(HWND hwnd, int id) {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        const float width = static_cast<float>(client.right);
        const float height = static_cast<float>(client.bottom);
        FillClientColor(dc, client, RowBackgroundColor(hwnd));
        {
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

            DrawText(graphics, ControlLabel(id),
                     Gdiplus::RectF(SF(12.0f), 0.0f, width - SF(74.0f), height), SF(13.5f), false,
                     theme.text, Gdiplus::StringAlignmentNear, Gdiplus::StringAlignmentCenter);

            const bool checked = SendMessageW(hwnd, BM_GETCHECK, 0, 0) == BST_CHECKED;
            const bool hovered = GetPropW(hwnd, kHoverProperty) != nullptr;
            const bool pressed =
                (GetKeyState(VK_LBUTTON) & 0x8000) != 0 && GetCapture() == hwnd;
            const float switchWidth = SF(40.0f);
            const float switchHeight = SF(24.0f);
            const Gdiplus::RectF switchRect(width - SF(12.0f) - switchWidth,
                                            (height - switchHeight) * 0.5f, switchWidth,
                                            switchHeight);
            Gdiplus::Color fill = checked ? theme.accentFill : theme.track;
            if (pressed) {
                fill = Blend(fill, Rgb(0, 0, 0), 0.12f);
            } else if (hovered) {
                fill = Blend(fill, Rgb(255, 255, 255), theme.dark ? 0.14f : 0.08f);
            }
            FillRoundedRect(graphics, switchRect, switchHeight * 0.5f, fill);

            const float knobRadius = switchHeight * 0.5f - SF(2.5f);
            const float knobCenterX =
                checked ? switchRect.X + switchRect.Width - knobRadius - SF(2.5f)
                        : switchRect.X + knobRadius + SF(2.5f);
            const float knobCenterY = switchRect.Y + switchRect.Height * 0.5f;
            FillCircle(graphics, knobCenterX, knobCenterY + SF(0.8f), knobRadius,
                       Rgb(0, 0, 0, 38));
            FillCircle(graphics, knobCenterX, knobCenterY, knobRadius,
                       theme.dark ? Rgb(242, 242, 247) : Rgb(255, 255, 255),
                       WithAlpha(theme.separator, 150), SF(0.8f));

            if (GetFocus() == hwnd) {
                FillRoundedRect(graphics,
                                Gdiplus::RectF(switchRect.X - SF(3.0f),
                                               switchRect.Y - SF(3.0f),
                                               switchRect.Width + SF(6.0f),
                                               switchRect.Height + SF(6.0f)),
                                switchHeight * 0.5f + SF(3.0f), Gdiplus::Color(0), theme.focus,
                                SF(2.0f));
            }
        }
        if (id != IdBold && id != IdHooks) {
            RECT separator{S(12), client.bottom - S(1), client.right - S(12), client.bottom};
            FillClientColor(dc, separator, Blend(theme.surface, theme.separator, 0.47f));
        }
        EndPaint(hwnd, &paint);
    }

    void PaintSegmentButton(HWND hwnd, int id) {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        const float width = static_cast<float>(client.right);
        const float height = static_cast<float>(client.bottom);
        FillClientColor(dc, client, theme.page);
        {
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            const Gdiplus::RectF full(0, 0, width, height);

            bool topLeft = true;
            bool topRight = true;
            bool bottomRight = true;
            bool bottomLeft = true;
            SegmentCorners(id, topLeft, topRight, bottomRight, bottomLeft);
            const bool hovered = GetPropW(hwnd, kHoverProperty) != nullptr;
            const bool selected = IsSelectedControl(id);
            Gdiplus::Color trackFill = theme.controlFill;
            if (hovered && !selected) {
                trackFill = Blend(trackFill, theme.text, 0.05f);
            }
            const bool pressed =
                (GetKeyState(VK_LBUTTON) & 0x8000) != 0 && GetCapture() == hwnd;
            if (pressed) {
                trackFill = Blend(trackFill, Rgb(0, 0, 0), 0.12f);
            }
            FillRoundedRect(graphics, full, SF(8.0f), trackFill, Gdiplus::Color(0), 1.0f, topLeft,
                            topRight, bottomRight, bottomLeft);

            if (selected) {
                const Gdiplus::RectF pill(SF(2.0f), SF(2.0f), width - SF(4.0f), height - SF(4.0f));
                FillRoundedRect(graphics, pill, SF(7.0f), theme.raised,
                                WithAlpha(theme.separator, 130), SF(0.8f));
            }

            DrawText(graphics, ControlLabel(id), full, SF(13.0f), selected,
                     selected ? theme.text : theme.secondary, Gdiplus::StringAlignmentCenter,
                     Gdiplus::StringAlignmentCenter);
            if (GetFocus() == hwnd) {
                FillRoundedRect(graphics,
                                Gdiplus::RectF(SF(1.5f), SF(1.5f), width - SF(3.0f),
                                               height - SF(3.0f)),
                                SF(7.0f), Gdiplus::Color(0), theme.focus, SF(2.0f));
            }
        }
        EndPaint(hwnd, &paint);
    }

    void PaintActionButton(HWND hwnd, int id) {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        const float width = static_cast<float>(client.right);
        const float height = static_cast<float>(client.bottom);
        FillClientColor(dc, client, theme.page);
        {
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

            const bool hovered = GetPropW(hwnd, kHoverProperty) != nullptr;
            const bool pressed =
                (SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) != 0;
            const Gdiplus::RectF button(SF(1.0f), SF(1.0f), width - SF(2.0f), height - SF(2.0f));
            Gdiplus::Color fill = id == IdApply ? theme.accentFill : theme.surface;
            if (pressed) {
                fill = id == IdApply ? Blend(fill, Rgb(0, 0, 0), 0.14f)
                                     : theme.pressed;
            } else if (hovered) {
                fill = id == IdApply ? Blend(fill, Rgb(255, 255, 255), 0.09f) : theme.hover;
            }
            FillRoundedRect(graphics, button, SF(10.0f), fill,
                            id == IdApply ? WithAlpha(theme.accent, 190) : theme.separator, SF(1.0f));
            DrawText(graphics, ControlLabel(id), button, SF(13.5f), true,
                     id == IdApply ? theme.onAccent : theme.text, Gdiplus::StringAlignmentCenter,
                     Gdiplus::StringAlignmentCenter);
            if (GetFocus() == hwnd) {
                FillRoundedRect(graphics, button, SF(10.0f), Gdiplus::Color(0), theme.focus,
                                SF(2.0f));
            }
        }
        EndPaint(hwnd, &paint);
    }

    void PaintButton(HWND hwnd, int id) {
        if (id == IdRadio || id == IdMusic || id == IdNpc || id == IdPolice || id == IdEnglish ||
            id == IdChannelLabels || id == IdBold || id == IdHooks) {
            PaintSwitchRow(hwnd, id);
        } else if (id == IdTabAppearance || id == IdTabSources ||
                   ContainsId(kFontButtons, id)) {
            PaintSegmentButton(hwnd, id);
        } else if (id == IdApply || id == IdClose) {
            PaintActionButton(hwnd, id);
        }
    }

    void PaintSlider(HWND hwnd) {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(hwnd, &paint);
        RECT client{};
        GetClientRect(hwnd, &client);
        const float width = static_cast<float>(client.right);
        const float height = static_cast<float>(client.bottom);
        FillClientColor(dc, client, theme.surface);
        {
            Gdiplus::Graphics graphics(dc);
            graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

            const int minimum = static_cast<int>(SendMessageW(hwnd, TBM_GETRANGEMIN, 0, 0));
            const int maximum = static_cast<int>(SendMessageW(hwnd, TBM_GETRANGEMAX, 0, 0));
            const int position = static_cast<int>(SendMessageW(hwnd, TBM_GETPOS, 0, 0));
            const float ratio =
                maximum > minimum
                    ? std::clamp(static_cast<float>(position - minimum) /
                                     static_cast<float>(maximum - minimum),
                                 0.0f, 1.0f)
                    : 0.0f;

            const float trackLeft = SF(8.0f);
            const float trackRight = width - SF(8.0f);
            const float centerY = height * 0.5f;
            const float trackHeight = SF(4.0f);
            const float thumbRadius = SF(7.0f);
            const float thumbX = trackLeft + (trackRight - trackLeft) * ratio;

            FillRoundedRect(graphics,
                            Gdiplus::RectF(trackLeft, centerY - trackHeight * 0.5f,
                                           trackRight - trackLeft, trackHeight),
                            trackHeight * 0.5f, theme.track);
            if (thumbX > trackLeft) {
                FillRoundedRect(graphics,
                                Gdiplus::RectF(trackLeft, centerY - trackHeight * 0.5f,
                                               thumbX - trackLeft, trackHeight),
                                trackHeight * 0.5f, theme.accentFill);
            }

            const bool hovered = GetPropW(hwnd, kHoverProperty) != nullptr;
            const bool pressed =
                (GetKeyState(VK_LBUTTON) & 0x8000) != 0 && GetCapture() == hwnd;
            Gdiplus::Color thumbFill = theme.dark ? Rgb(242, 242, 247) : Rgb(255, 255, 255);
            if (pressed) {
                thumbFill = Blend(thumbFill, theme.accentFill, 0.08f);
            } else if (hovered) {
                thumbFill = Blend(thumbFill, theme.accentFill, 0.04f);
            }
            FillCircle(graphics, thumbX, centerY + SF(1.0f), thumbRadius + SF(0.5f),
                       Rgb(0, 0, 0, 34));
            FillCircle(graphics, thumbX, centerY, thumbRadius, thumbFill,
                       WithAlpha(theme.separator, 190), SF(1.0f));

            if (GetFocus() == hwnd) {
                FillRoundedRect(graphics,
                                Gdiplus::RectF(SF(2.0f), centerY - SF(10.5f),
                                               width - SF(4.0f), SF(21.0f)),
                                SF(10.0f), Gdiplus::Color(0), theme.focus, SF(2.0f));
            }
        }
        EndPaint(hwnd, &paint);
    }

    void Show() {
        if (window == nullptr) {
            return;
        }
        if (!IsWindowVisible(window)) {
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            RECT windowRect{};
            GetWindowRect(window, &windowRect);
            const int windowWidth = windowRect.right - windowRect.left;
            const int windowHeight = windowRect.bottom - windowRect.top;
            const int workWidth = static_cast<int>(work.right - work.left);
            const int workHeight = static_cast<int>(work.bottom - work.top);
            const int x = static_cast<int>(work.left) + std::max(0, (workWidth - windowWidth) / 2);
            const int y = static_cast<int>(work.top) + std::max(0, (workHeight - windowHeight) / 2);
            SetWindowPos(window, HWND_TOPMOST, x, y, 0, 0,
                         SWP_NOSIZE | SWP_SHOWWINDOW | SWP_NOACTIVATE);
        } else {
            ShowWindow(window, SW_SHOW);
        }
        SetForegroundWindow(window);
        UpdateStatus();
        RedrawWindow(window, nullptr, nullptr,
                     RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }

    void Hide() {
        if (window != nullptr) {
            ShowWindow(window, SW_HIDE);
        }
    }

    bool Visible() const {
        return window != nullptr && IsWindowVisible(window);
    }

    bool PreTranslate(MSG& message) {
        if (!Visible() || (message.hwnd != window && !IsChild(window, message.hwnd))) {
            return false;
        }
        if (message.message == WM_KEYDOWN) {
            if (message.wParam == VK_ESCAPE) {
                Hide();
                return true;
            }
            if (message.wParam == VK_LEFT || message.wParam == VK_RIGHT) {
                const HWND focused = GetFocus();
                const int id = focused != nullptr ? GetDlgCtrlID(focused) : 0;
                const int direction = message.wParam == VK_LEFT ? -1 : 1;
                if (ContainsId(kFontButtons, id)) {
                    const int index = IdIndex(kFontButtons, id);
                    const int next =
                        (index + direction + static_cast<int>(kFontButtons.size())) %
                        static_cast<int>(kFontButtons.size());
                    const int nextId = kFontButtons[static_cast<size_t>(next)];
                    SelectGroupControl(kFontButtons, nextId);
                    if (const HWND control = GetDlgItem(window, nextId)) {
                        SetFocus(control);
                    }
                    return true;
                }
                if (id == IdTabAppearance || id == IdTabSources) {
                    SetActivePane(id == IdTabAppearance ? Pane::Sources : Pane::Appearance);
                    const int nextId =
                        activePane == Pane::Appearance ? IdTabAppearance : IdTabSources;
                    if (const HWND control = GetDlgItem(window, nextId)) {
                        SetFocus(control);
                    }
                    return true;
                }
            }
        }
        return IsDialogMessageW(window, &message) != FALSE;
    }
};

SettingsWindow::SettingsWindow() : impl_(std::make_unique<Impl>()) {}

SettingsWindow::~SettingsWindow() {
    if (impl_ != nullptr) {
        if (impl_->window != nullptr) {
            DestroyWindow(impl_->window);
            impl_->window = nullptr;
        }
        if (impl_->gdiplusStarted) {
            Gdiplus::GdiplusShutdown(impl_->gdiplusToken);
            impl_->gdiplusStarted = false;
        }
    }
}

bool SettingsWindow::Create(HINSTANCE instance, const Config& config, ApplyCallback applyCallback,
                            StatusProvider statusProvider, PreviewProvider previewProvider,
                            std::wstring& error) {
    return impl_->Create(instance, config, std::move(applyCallback), std::move(statusProvider),
                         std::move(previewProvider), error);
}

void SettingsWindow::Toggle() {
    if (impl_->Visible()) {
        impl_->Hide();
    } else {
        impl_->Show();
    }
}

void SettingsWindow::Show() {
    impl_->Show();
}

void SettingsWindow::Hide() {
    impl_->Hide();
}

bool SettingsWindow::visible() const {
    return impl_->Visible();
}

bool SettingsWindow::PreTranslateMessage(MSG& message) {
    return impl_->PreTranslate(message);
}

}  // namespace gtasubs
