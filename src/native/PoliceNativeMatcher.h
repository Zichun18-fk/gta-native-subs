#pragma once

#include "native/CompactMatcher.h"
#include "native/GameSubCompat.h"
#include "native/NpyArray.h"
#include "native/WaveformTemplates.h"
#include "native/WaveformVerifier.h"

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gtasubs::native {

struct PoliceMatch {
    std::string publicId;
    double offsetSeconds = 0.0;
    double confidence = 0.0;
    int matchedHashCount = 0;
    int runnerUp = 0;
    double evidenceAge = 0.0;
    double duration = 0.0;
};

class PoliceNativeMatcher final {
public:
    PoliceNativeMatcher() = default;
    ~PoliceNativeMatcher();
    PoliceNativeMatcher(const PoliceNativeMatcher&) = delete;
    PoliceNativeMatcher& operator=(const PoliceNativeMatcher&) = delete;

    bool Load(const GameSubCompat& compat, const std::filesystem::path& database,
              const std::filesystem::path& configPath,
              const std::filesystem::path& indexManifest,
              const std::filesystem::path& waveformManifest, std::wstring& error);
    void Close();

    const MatcherConfig& config() const {
        return config_;
    }
    std::optional<PoliceMatch> MatchWindow(const std::vector<float>& samples) const;

private:
    struct QueryHash {
        int32_t hash = 0;
        std::vector<int32_t> times;
        std::unordered_set<int32_t> seen;
    };

    struct Candidate {
        int number = 0;
        int count = 0;
        double score = 0.0;
        double position = 0.0;
        double age = 0.0;
        std::string publicId;
        double duration = 0.0;
    };

    void AddAnalyzer(std::vector<QueryHash>& query, std::unordered_map<int32_t, size_t>& index,
                     const std::vector<float>& samples, double density, int shift) const;
    std::vector<Candidate> FindCandidates(std::vector<QueryHash>& query,
                                          double duration) const;
    std::optional<PoliceMatch> VerifyCandidates(const std::vector<float>& samples,
                                                const std::vector<Candidate>& candidates) const;
    std::optional<TrackInfo> TrackByNumber(int number) const;
    std::optional<std::string> PublicIdFor(int number) const;
    const std::vector<float>* ReferenceFor(int number, double duration) const;

    const GameSubCompat* compat_ = nullptr;
    MatcherConfig config_;
    NpyArray counts_;
    NpyArray offsets_;
    NpyArray packed_;
    uint32_t frameBits_ = 0;
    uint32_t frameMask_ = 0;
    uint32_t cap_ = 0;
    WaveformTemplateBank templates_;
    WaveformVerifier verifier_;
    sqlite3* database_ = nullptr;
    mutable std::mutex dbMutex_;
    mutable std::mutex cacheMutex_;
    mutable std::unordered_map<int, std::vector<float>> referenceCache_;
    mutable std::vector<int> referenceOrder_;
};

}  // namespace gtasubs::native

