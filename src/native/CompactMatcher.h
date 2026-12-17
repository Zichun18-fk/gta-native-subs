#pragma once

#include "native/Fingerprint.h"
#include "native/GameSubCompat.h"
#include "native/NpyArray.h"

#include <optional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

struct sqlite3;

namespace gtasubs::native {

struct MatcherConfig {
    int rate = 11025;
    double density = 70.0;
    double window = 2.35;
    double interval = 0.5;
    double warmup = 1.5;
    int minVotes = 9;
    double margin = 1.55;
    int maxPostings = 240;
    double fresh = 0.6;
    double coast = 0.8;
    double silenceDb = -65.0;
    int confirm = 2;
    double jump = 0.65;
    double slew = 0.07;
    double trackMemory = 2.0;
    bool adaptiveVotes = false;
    bool guardShortClips = false;
};

struct TrackInfo {
    int number = 0;
    std::string id;
    std::string title;
    std::string artist;
    std::string info;
    bool instrumental = false;
    double duration = 0.0;
};

struct MatchResult {
    std::string audioId;
    double offsetSeconds = 0.0;
    double confidence = 0.0;
    int matchedHashCount = 0;
    int runnerUp = 0;
    double evidenceAge = 0.0;
    double duration = 0.0;
};

class CompactMatcher final {
public:
    CompactMatcher() = default;
    ~CompactMatcher();

    bool Load(const GameSubCompat& compat, const std::filesystem::path& indexManifest,
              const std::filesystem::path& trackDatabase,
              const std::filesystem::path& configPath, std::wstring& error);
    void Close();

    const MatcherConfig& config() const {
        return config_;
    }
    void SetAdmissionOptions(bool adaptiveVotes, bool guardShortClips) {
        config_.adaptiveVotes = adaptiveVotes;
        config_.guardShortClips = guardShortClips;
    }
    std::optional<MatchResult> MatchWindow(const std::vector<float>& samples) const;
    std::optional<MatchResult> MatchWindowContinuation(const std::vector<float>& samples,
                                                       const std::string& audioId,
                                                       double expectedPosition) const;
    std::optional<TrackInfo> TrackByNumber(int number) const;
    std::optional<TrackInfo> TrackById(const std::string& id) const;

private:
    std::optional<MatchResult> MatchWindowInternal(const std::vector<float>& samples,
                                                   const std::string* preferredAudioId,
                                                   double expectedPosition) const;

    const GameSubCompat* compat_ = nullptr;
    MatcherConfig config_;
    NpyArray counts_;
    NpyArray offsets_;
    NpyArray packed_;
    uint32_t frameBits_ = 0;
    uint32_t frameMask_ = 0;
    uint32_t cap_ = 0;
    std::unordered_map<int, TrackInfo> tracks_;
    std::unordered_map<std::string, int> ids_;
    sqlite3* database_ = nullptr;
    mutable std::mutex cacheMutex_;
    mutable std::unordered_map<int, TrackInfo> trackCache_;
    int maximumTrack_ = 0;
};

}  // namespace gtasubs::native

