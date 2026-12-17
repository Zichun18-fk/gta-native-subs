#pragma once

#include "Config.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace gtasubs {

enum class Channel : size_t {
    Npc = 0,
    Radio = 1,
    Police = 2,
    Music = 3,
    Count = 4,
};

struct CueText {
    std::string chinese;
    std::string english;
};

struct CaptionLine {
    Channel channel = Channel::Radio;
    std::string id;
    std::string chinese;
    std::string english;
    std::string song;
    std::optional<CueText> previous;
    std::optional<CueText> next;
    int64_t untilUs = 0;
    int64_t fadeAtUs = 0;
};

struct CaptionSnapshot {
    std::array<std::optional<CaptionLine>, static_cast<size_t>(Channel::Count)> lines;

    const std::optional<CaptionLine>& At(Channel channel) const {
        return lines[static_cast<size_t>(channel)];
    }
    std::optional<CaptionLine>& At(Channel channel) {
        return lines[static_cast<size_t>(channel)];
    }
};

class MatchEngine final {
public:
    MatchEngine();
    ~MatchEngine();

    bool Start(const std::filesystem::path& engineRoot, const Config& config, std::wstring& error);
    void Shutdown();

    void PushAudio(const float* samples, size_t count);
    CaptionSnapshot Snapshot() const;
    std::string Status() const;
    bool Running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gtasubs

