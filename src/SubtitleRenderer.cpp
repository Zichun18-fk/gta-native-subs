#include "SubtitleRenderer.h"

#include "Common.h"
#include "Logger.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace gtasubs {

namespace {

constexpr int kChannelLabelGap = 2;
constexpr int kMetadataGap = 4;
constexpr int kEnglishGap = 2;

Gdiplus::PrivateFontCollection* g_privateFonts = nullptr;
Gdiplus::FontFamily* g_oppoFontFamily = nullptr;
bool g_fontInitializationAttempted = false;

std::unique_ptr<Gdiplus::StringFormat> MakeTextFormat(SubtitleAnchor anchor, bool singleLine) {
    std::unique_ptr<Gdiplus::StringFormat> format(
        Gdiplus::StringFormat::GenericDefault()->Clone());
    const Gdiplus::StringAlignment alignment =
        anchor == SubtitleAnchor::Left
            ? Gdiplus::StringAlignmentNear
            : anchor == SubtitleAnchor::Right ? Gdiplus::StringAlignmentFar
                                              : Gdiplus::StringAlignmentCenter;
    format->SetAlignment(alignment);
    format->SetLineAlignment(Gdiplus::StringAlignmentNear);
    format->SetTrimming(singleLine ? Gdiplus::StringTrimmingEllipsisCharacter
                                   : Gdiplus::StringTrimmingNone);
    format->SetFormatFlags(singleLine ? Gdiplus::StringFormatFlagsLineLimit
                                      : Gdiplus::StringFormatFlags(0));
    return format;
}

const Gdiplus::FontFamily* ResolveFontFamily(
    const std::wstring& familyName, std::unique_ptr<Gdiplus::FontFamily>& owned) {
    if (familyName == L"OPPO Sans" && g_oppoFontFamily != nullptr) {
        return g_oppoFontFamily;
    }

    owned = std::make_unique<Gdiplus::FontFamily>(familyName.c_str());
    if (owned->GetLastStatus() == Gdiplus::Ok) {
        return owned.get();
    }

    if (familyName != L"Microsoft YaHei UI") {
        owned = std::make_unique<Gdiplus::FontFamily>(L"Microsoft YaHei UI");
        if (owned->GetLastStatus() == Gdiplus::Ok) {
            return owned.get();
        }
    }
    return Gdiplus::FontFamily::GenericSansSerif();
}

Gdiplus::Color WithAlpha(const Gdiplus::Color& color, BYTE alpha) {
    return Gdiplus::Color(alpha, color.GetR(), color.GetG(), color.GetB());
}

void DrawOutlinedText(Gdiplus::Graphics& graphics, const std::wstring& text,
                      const Gdiplus::RectF& rectangle, const SubtitleTextStyle& style,
                      float fontSize, bool bold, BYTE alpha, const Gdiplus::Color& fill,
                      float outlineWidth) {
    if (text.empty() || alpha == 0 || fontSize <= 0.0f) {
        return;
    }

    std::unique_ptr<Gdiplus::FontFamily> ownedFamily;
    const Gdiplus::FontFamily* family = ResolveFontFamily(style.fontFamily, ownedFamily);
    const auto format = MakeTextFormat(style.anchor, false);
    Gdiplus::GraphicsPath path;
    const INT fontStyle = bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
    if (path.AddString(text.c_str(), static_cast<INT>(text.size()), family,
                       fontStyle, fontSize, rectangle, format.get()) != Gdiplus::Ok) {
        return;
    }

    if (outlineWidth > 0.01f) {
        const float softWidth = outlineWidth * 2.2f + 1.5f;
        const float softOffset = std::max(1.5f, outlineWidth * 0.55f);
        const Gdiplus::Color softColor(static_cast<BYTE>(alpha * 0.16f), 0, 0, 0);
        Gdiplus::Pen softPen(softColor, softWidth);
        softPen.SetLineJoin(Gdiplus::LineJoinRound);
        const Gdiplus::GraphicsState softState = graphics.Save();
        graphics.TranslateTransform(0.0f, softOffset);
        graphics.DrawPath(&softPen, &path);
        graphics.Restore(softState);

        const Gdiplus::Color midColor(static_cast<BYTE>(alpha * 0.32f), 0, 0, 0);
        Gdiplus::Pen midPen(midColor, outlineWidth * 1.45f + 0.5f);
        midPen.SetLineJoin(Gdiplus::LineJoinRound);
        const Gdiplus::GraphicsState midState = graphics.Save();
        graphics.TranslateTransform(0.0f, std::max(0.8f, outlineWidth * 0.25f));
        graphics.DrawPath(&midPen, &path);
        graphics.Restore(midState);

        Gdiplus::Pen outline(Gdiplus::Color(alpha, 0, 0, 0), outlineWidth);
        outline.SetLineJoin(Gdiplus::LineJoinRound);
        graphics.DrawPath(&outline, &path);
    }

    Gdiplus::SolidBrush brush(WithAlpha(fill, alpha));
    graphics.FillPath(&brush, &path);
}

}  // namespace

void InitializeSubtitleFonts(const std::filesystem::path& fontDirectory) {
    if (g_fontInitializationAttempted) {
        return;
    }
    g_fontInitializationAttempted = true;

    std::error_code error;
    if (!std::filesystem::is_directory(fontDirectory, error)) {
        Logger::Instance().Warn("OPPO Sans font directory not found; using sans-serif fallback");
        return;
    }

    auto* collection = new Gdiplus::PrivateFontCollection();
    int loaded = 0;
    for (const wchar_t* name : {L"OPPOSans-Regular.ttf", L"OPPOSans-Medium.ttf",
                                L"OPPOSans-Bold.ttf"}) {
        const std::filesystem::path file = fontDirectory / name;
        if (!std::filesystem::is_regular_file(file, error)) {
            continue;
        }
        if (collection->AddFontFile(file.c_str()) == Gdiplus::Ok) {
            ++loaded;
        }
    }
    if (loaded == 0) {
        delete collection;
        Logger::Instance().Warn("OPPO Sans files not loaded; using sans-serif fallback");
        return;
    }

    g_privateFonts = collection;
    const INT familyCount = collection->GetFamilyCount();
    std::unique_ptr<Gdiplus::FontFamily[]> directFamilies(
        familyCount > 0 ? new Gdiplus::FontFamily[static_cast<size_t>(familyCount)] : nullptr);
    INT directFound = 0;
    if (familyCount > 0) {
        collection->GetFamilies(familyCount, directFamilies.get(), &directFound);
    }
    for (INT index = 0; index < directFound; ++index) {
        WCHAR familyName[LF_FACESIZE]{};
        if (directFamilies[static_cast<size_t>(index)].GetFamilyName(familyName) == Gdiplus::Ok &&
            std::wstring_view(familyName) == L"OPPO Sans") {
            g_oppoFontFamily = new Gdiplus::FontFamily(L"OPPO Sans", collection);
            break;
        }
    }

    if (g_oppoFontFamily != nullptr &&
        g_oppoFontFamily->GetLastStatus() == Gdiplus::Ok) {
        Logger::Instance().Info("Loaded private font family: OPPO Sans");
    } else {
        delete g_oppoFontFamily;
        g_oppoFontFamily = nullptr;
        delete collection;
        g_privateFonts = nullptr;
        Logger::Instance().Warn("OPPO Sans family unavailable; using sans-serif fallback");
    }
}

SubtitleAnchor ParseSubtitleAnchor(const std::string& alignment) {
    if (alignment == "left") {
        return SubtitleAnchor::Left;
    }
    if (alignment == "right") {
        return SubtitleAnchor::Right;
    }
    return SubtitleAnchor::Center;
}

SubtitleTextStyle MakeSubtitleTextStyle(const OverlayConfig& config, float scale,
                                        SubtitleAnchor anchor) {
    const float clampedScale = std::clamp(scale, 0.55f, 1.25f);
    SubtitleTextStyle style;
    style.fontFamily = config.fontFamily.empty() ? L"OPPO Sans" : Utf8ToWide(config.fontFamily);
    style.chineseSize = std::max(10.0f, static_cast<float>(config.fontSize) * clampedScale);
    style.labelSize = std::max(11.0f, style.chineseSize * 0.46f);
    style.englishSize =
        std::max(11.0f, style.chineseSize * static_cast<float>(config.englishScalePercent) / 100.0f);
    style.lineGap = std::max(2.0f, static_cast<float>(config.lineGap) * clampedScale);
    style.outlineWidth =
        static_cast<float>(config.outlineWidth) * std::clamp(clampedScale, 0.86f, 1.0f);
    style.opacity = static_cast<BYTE>(std::clamp(config.opacity, 0, 255));
    style.bold = config.bold;
    style.showEnglish = config.english;
    style.anchor = anchor;
    return style;
}

SubtitleTextStyle MakeSubtitleTextStyle(const OverlayConfig& config) {
    return MakeSubtitleTextStyle(config, 1.0f, ParseSubtitleAnchor(config.horizontalAlign));
}

Gdiplus::Color SubtitleChannelColor(Channel channel) {
    switch (channel) {
        case Channel::Npc:
            return Gdiplus::Color(255, 184, 241, 216);
        case Channel::Radio:
            return Gdiplus::Color(255, 255, 208, 138);
        case Channel::Police:
            return Gdiplus::Color(255, 157, 200, 255);
        case Channel::Music:
            return Gdiplus::Color(255, 255, 189, 210);
        default:
            return Gdiplus::Color(255, 235, 235, 240);
    }
}

int MeasureSubtitleText(Gdiplus::Graphics& graphics, const std::wstring& text,
                        const SubtitleTextStyle& style, float fontSize, bool bold, float width) {
    if (text.empty() || fontSize <= 0.0f || width <= 0.0f) {
        return 0;
    }

    std::unique_ptr<Gdiplus::FontFamily> ownedFamily;
    const Gdiplus::FontFamily* family = ResolveFontFamily(style.fontFamily, ownedFamily);
    Gdiplus::Font font(family, fontSize,
                       bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular,
                       Gdiplus::UnitPixel);
    const auto format = MakeTextFormat(style.anchor, false);
    Gdiplus::RectF layout(0.0f, 0.0f, width, 10000.0f);
    Gdiplus::RectF bounds;
    graphics.MeasureString(text.c_str(), static_cast<INT>(text.size()), &font, layout, format.get(),
                           &bounds);
    return static_cast<int>(std::ceil(bounds.Height)) + 1;
}

void PrepareSubtitleBlock(Gdiplus::Graphics& graphics, SubtitleBlock& block,
                          const SubtitleTextStyle& style, float width) {
    block.labelHeight = block.channelLabel.empty()
                            ? 0
                            : MeasureSubtitleText(graphics, block.channelLabel, style,
                                                  style.labelSize, true, width);
    const float trackSize = std::max(10.0f, style.labelSize * 0.86f);
    block.trackHeight = block.trackTitle.empty()
                            ? 0
                            : MeasureSubtitleText(graphics, block.trackTitle, style, trackSize,
                                                  false, width);
    block.chineseHeight =
        MeasureSubtitleText(graphics, block.chinese, style, style.chineseSize, style.bold, width);
    block.englishHeight =
        block.english.empty()
            ? 0
            : MeasureSubtitleText(graphics, block.english, style, style.englishSize, false, width);

    int height = block.labelHeight + block.trackHeight + block.chineseHeight +
                 block.englishHeight;
    if (block.labelHeight > 0) {
        height += block.trackHeight > 0 ? kChannelLabelGap : kMetadataGap;
    }
    if (block.trackHeight > 0) {
        height += kMetadataGap;
    }
    if (block.englishHeight > 0) {
        height += static_cast<int>(std::lround(style.lineGap)) + kEnglishGap;
    }
    block.totalHeight = height;
}

void DrawSubtitleBlock(Gdiplus::Graphics& graphics, const SubtitleBlock& block,
                       const SubtitleTextStyle& style, float left, float top, float width) {
    if (block.totalHeight <= 0) {
        return;
    }

    const int alpha =
        std::clamp(static_cast<int>(std::lround(style.opacity * block.fade)), 0, 255);
    if (alpha <= 0) {
        return;
    }

    float y = top;
    const float trackSize = std::max(10.0f, style.labelSize * 0.86f);
    const auto outlineFor = [&](float fontSize) {
        return style.outlineWidth * std::clamp(fontSize / std::max(1.0f, style.chineseSize), 0.55f,
                                               1.15f);
    };

    if (block.labelHeight > 0) {
        DrawOutlinedText(
            graphics, block.channelLabel,
            Gdiplus::RectF(left, y, width, static_cast<float>(block.labelHeight)), style,
            style.labelSize, true, static_cast<BYTE>(alpha), SubtitleChannelColor(block.channel),
            outlineFor(style.labelSize));
        y += static_cast<float>(block.labelHeight);
        if (block.trackHeight > 0) {
            y += kChannelLabelGap;
        } else {
            y += kMetadataGap;
        }
    }
    if (block.trackHeight > 0) {
        DrawOutlinedText(
            graphics, block.trackTitle,
            Gdiplus::RectF(left, y, width, static_cast<float>(block.trackHeight)), style, trackSize,
            false, static_cast<BYTE>(alpha), Gdiplus::Color(255, 203, 207, 218),
            outlineFor(trackSize));
        y += static_cast<float>(block.trackHeight) + kMetadataGap;
    }

    DrawOutlinedText(
        graphics, block.chinese,
        Gdiplus::RectF(left, y, width, static_cast<float>(block.chineseHeight)), style,
        style.chineseSize, style.bold, static_cast<BYTE>(alpha),
        Gdiplus::Color(255, 255, 255, 255), outlineFor(style.chineseSize));
    y += static_cast<float>(block.chineseHeight);

    if (block.englishHeight > 0) {
        y += style.lineGap + kEnglishGap;
        DrawOutlinedText(
            graphics, block.english,
            Gdiplus::RectF(left, y, width, static_cast<float>(block.englishHeight)), style,
            style.englishSize, false, static_cast<BYTE>(alpha),
            Gdiplus::Color(255, 229, 232, 240), outlineFor(style.englishSize));
    }
}

}  // namespace gtasubs
