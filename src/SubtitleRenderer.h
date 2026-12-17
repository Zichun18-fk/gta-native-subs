#pragma once

#include "Config.h"
#include "MatchEngine.h"

#include <windows.h>

#include <memory>
#include <string>

#include <objidl.h>
namespace Gdiplus {
using std::max;
using std::min;
}
#include <gdiplus.h>

namespace gtasubs {

enum class SubtitleAnchor {
    Left,
    Center,
    Right,
};

struct SubtitleTextStyle {
    std::wstring fontFamily = L"Microsoft YaHei UI";
    float labelSize = 12.0f;
    float chineseSize = 28.0f;
    float englishSize = 18.0f;
    float lineGap = 4.0f;
    float outlineWidth = 3.0f;
    BYTE opacity = 244;
    bool bold = true;
    bool showEnglish = true;
    SubtitleAnchor anchor = SubtitleAnchor::Center;
};

struct SubtitleBlock {
    Channel channel = Channel::Radio;
    std::wstring channelLabel;
    std::wstring trackTitle;
    std::wstring chinese;
    std::wstring english;
    float fade = 1.0f;
    int labelHeight = 0;
    int trackHeight = 0;
    int chineseHeight = 0;
    int englishHeight = 0;
    int totalHeight = 0;
};

SubtitleAnchor ParseSubtitleAnchor(const std::string& alignment);
SubtitleTextStyle MakeSubtitleTextStyle(const OverlayConfig& config);

int MeasureSubtitleText(Gdiplus::Graphics& graphics, const std::wstring& text,
                        const SubtitleTextStyle& style, float fontSize, bool bold, float width);
void PrepareSubtitleBlock(Gdiplus::Graphics& graphics, SubtitleBlock& block,
                          const SubtitleTextStyle& style, float width);
void DrawSubtitleBlock(Gdiplus::Graphics& graphics, const SubtitleBlock& block,
                       const SubtitleTextStyle& style, float left, float top, float width);

}  // namespace gtasubs
