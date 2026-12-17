#include "SubtitleRenderer.h"

#include "Common.h"

#include <algorithm>
#include <cmath>

namespace gtasubs {

namespace {

constexpr int kChannelLabelGap = 2;
constexpr int kMetadataGap = 4;
constexpr int kEnglishGap = 2;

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

const Gdiplus::FontFamily* ResolveFontFamily(const Gdiplus::FontFamily& named) {
    return named.GetLastStatus() == Gdiplus::Ok ? &named : Gdiplus::FontFamily::GenericSansSerif();
}

Gdiplus::Color ChannelColor(Channel channel) {
    switch (channel) {
        case Channel::Npc:
            return Gdiplus::Color(255, 186, 244, 221);
        case Channel::Radio:
            return Gdiplus::Color(255, 255, 213, 149);
        case Channel::Police:
            return Gdiplus::Color(255, 172, 211, 255);
        case Channel::Music:
            return Gdiplus::Color(255, 245, 194, 222);
        default:
            return Gdiplus::Color(255, 235, 235, 240);
    }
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

    Gdiplus::FontFamily named(style.fontFamily.c_str());
    const auto format = MakeTextFormat(style.anchor, false);
    Gdiplus::GraphicsPath path;
    const INT fontStyle = bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular;
    if (path.AddString(text.c_str(), static_cast<INT>(text.size()), ResolveFontFamily(named),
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

SubtitleAnchor ParseSubtitleAnchor(const std::string& alignment) {
    if (alignment == "left") {
        return SubtitleAnchor::Left;
    }
    if (alignment == "right") {
        return SubtitleAnchor::Right;
    }
    return SubtitleAnchor::Center;
}

SubtitleTextStyle MakeSubtitleTextStyle(const OverlayConfig& config) {
    SubtitleTextStyle style;
    style.fontFamily =
        config.fontFamily.empty() ? L"Microsoft YaHei UI" : Utf8ToWide(config.fontFamily);
    style.chineseSize = static_cast<float>(config.fontSize);
    style.labelSize = std::max(11.0f, style.chineseSize * 0.42f);
    style.englishSize =
        std::max(12.0f, style.chineseSize * static_cast<float>(config.englishScalePercent) / 100.0f);
    style.lineGap = static_cast<float>(config.lineGap);
    style.outlineWidth = static_cast<float>(config.outlineWidth);
    style.opacity = static_cast<BYTE>(std::clamp(config.opacity, 0, 255));
    style.bold = config.bold;
    style.showEnglish = config.english;
    style.anchor = ParseSubtitleAnchor(config.horizontalAlign);
    return style;
}

int MeasureSubtitleText(Gdiplus::Graphics& graphics, const std::wstring& text,
                        const SubtitleTextStyle& style, float fontSize, bool bold, float width) {
    if (text.empty() || fontSize <= 0.0f || width <= 0.0f) {
        return 0;
    }

    Gdiplus::FontFamily named(style.fontFamily.c_str());
    Gdiplus::Font font(ResolveFontFamily(named), fontSize,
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
            style.labelSize, true, static_cast<BYTE>(alpha), ChannelColor(block.channel),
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
