#pragma once

#include "MatchEngine.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace gtasubs {

struct WaveCandidate {
    Channel channel = Channel::Npc;
    std::string audioId;
};

struct WaveSlotObservation {
    uint32_t slot = 0;
    double positionSeconds = 0.0;
    double durationSeconds = 0.0;
    std::vector<WaveCandidate> candidates;
};

class WaveAudioTracker final {
public:
    WaveAudioTracker();
    ~WaveAudioTracker();

    bool Load(const std::filesystem::path& mapPath, std::wstring& error);
    void Shutdown();
    bool Loaded() const;
    std::vector<WaveSlotObservation> Poll();
    std::string Status() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gtasubs
