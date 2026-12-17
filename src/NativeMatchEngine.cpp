#include "NativeMatchEngine.h"

#include "Common.h"
#include "Logger.h"
#include "WaveAudioTracker.h"
#include "native/CompactMatcher.h"
#include "native/GameSubCompat.h"
#include "native/PoliceNativeMatcher.h"

#include <nlohmann/json.hpp>
#include <winsqlite/winsqlite3.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <fstream>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>

namespace gtasubs {

namespace {

using Json = nlohmann::json;

struct SubtitleCue {
    double begin = 0.0;
    double end = 0.0;
    std::string source;
    std::string chinese;
};

Channel ParseChannel(const std::string& id) {
    if (id == "radio") {
        return Channel::Radio;
    }
    if (id == "music") {
        return Channel::Music;
    }
    if (id == "police" || id == "police_unified") {
        return Channel::Police;
    }
    return Channel::Npc;
}

const char* ChannelKey(Channel channel) {
    switch (channel) {
        case Channel::Radio:
            return "radio";
        case Channel::Music:
            return "music";
        case Channel::Police:
            return "police";
        case Channel::Npc:
        default:
            return "npc";
    }
}

std::string ReadSubtitlePath(const Json& row, const std::filesystem::path& engineRoot,
                             bool hasCoverage) {
    if (row.value("id", std::string()) == "npc" && hasCoverage) {
        return WideToUtf8((engineRoot / "data" / "coverage" / "subtitles.zh-Hans.sqlite").wstring());
    }
    if (!row.contains("subtitles")) {
        return {};
    }
    if (row["subtitles"].is_string()) {
        return row["subtitles"].get<std::string>();
    }
    if (row["subtitles"].is_object()) {
        if (row["subtitles"].contains("zh-Hans") && row["subtitles"]["zh-Hans"].is_string()) {
            return row["subtitles"]["zh-Hans"].get<std::string>();
        }
        if (row["subtitles"].contains("default") && row["subtitles"]["default"].is_string()) {
            return row["subtitles"]["default"].get<std::string>();
        }
    }
    return {};
}

}  // namespace

struct NativeMatchEngine::Impl {
    struct SourceState {
        Channel channel = Channel::Radio;
        std::unique_ptr<native::CompactMatcher> matcher;
        std::unique_ptr<native::PoliceNativeMatcher> police;
        native::MatcherConfig config;
        sqlite3* subtitleDb = nullptr;
        std::string loadedTrackId;
        native::TrackInfo loadedTrack;
        std::vector<SubtitleCue> cues;

        bool locked = false;
        std::string lockedId;
        double lockedPosition = 0.0;
        double lockedStamp = 0.0;
        double lockedExpires = 0.0;
        double lockedDuration = 0.0;
        double waveHoldUntil = 0.0;
        int lockedVotes = 0;
        double lockedConfidence = 0.0;

        std::string candidateId;
        double candidatePosition = 0.0;
        double candidateStamp = 0.0;
        int candidateHits = 0;
        double silenceSince = 0.0;
        int64_t lastQueryUs = 0;
    };

    std::filesystem::path engineRoot;
    native::GameSubCompat compat;
    WaveAudioTracker wave;
    std::vector<std::unique_ptr<SourceState>> sources;
    double offsetSeconds = 0.0;

    std::atomic<bool> running{false};
    std::atomic<bool> stopRequested{false};
    bool traceEnabled = false;
    int64_t lastTraceUs = 0;
    int64_t lastWavePollUs = 0;
    std::array<bool, static_cast<size_t>(Channel::Count)> lastWaveActive{};
    std::thread worker;

    mutable std::mutex audioMutex;
    std::condition_variable audioReady;
    std::deque<float> history;
    size_t historyMaximumSamples = 0;
    uint64_t latestSequence = 0;
    int64_t latestEndUs = 0;

    mutable std::mutex statusMutex;
    std::string status = "Native: idle";

    mutable std::mutex snapshotMutex;
    CaptionSnapshot snapshot;

    void SetStatus(std::string next) {
        std::scoped_lock lock(statusMutex);
        if (status != next) {
            status = std::move(next);
            Logger::Instance().Info(status);
        }
    }

    bool LoadCues(SourceState& source) {
        source.cues.clear();
        if (source.subtitleDb == nullptr || source.lockedId.empty()) {
            source.loadedTrackId.clear();
            return false;
        }
        if (!source.police) {
            const auto track = source.matcher->TrackById(source.lockedId);
            if (!track) {
                return false;
            }
            source.loadedTrack = *track;
        }
        source.loadedTrackId = source.lockedId;

        auto queryCues = [&](const std::string& subtitleId) {
            source.cues.clear();
            sqlite3_stmt* statement = nullptr;
            constexpr const char* kSql =
                "SELECT a,b,src,zh FROM subtitle_cue WHERE audio_id=? ORDER BY a";
            if (sqlite3_prepare_v2(source.subtitleDb, kSql, -1, &statement, nullptr) != SQLITE_OK) {
                return false;
            }
            sqlite3_bind_text(statement, 1, subtitleId.c_str(), -1, SQLITE_TRANSIENT);
            while (sqlite3_step(statement) == SQLITE_ROW) {
                SubtitleCue cue;
                cue.begin = sqlite3_column_double(statement, 0);
                cue.end = sqlite3_column_double(statement, 1);
                const auto* sourceText = sqlite3_column_text(statement, 2);
                const auto* chinese = sqlite3_column_text(statement, 3);
                cue.source = sourceText != nullptr ? reinterpret_cast<const char*>(sourceText) : "";
                cue.chinese = chinese != nullptr ? reinterpret_cast<const char*>(chinese) : "";
                source.cues.push_back(std::move(cue));
            }
            sqlite3_finalize(statement);
            return !source.cues.empty();
        };

        if (!source.police) {
            return queryCues(source.lockedId);
        }

        std::string preferred;
        sqlite3_stmt* preferredStatement = nullptr;
        if (sqlite3_prepare_v2(
                source.subtitleDb,
                "SELECT source_asset_id FROM subtitle_sources WHERE canonical_source_id=?", -1,
                &preferredStatement, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(preferredStatement, 1, source.lockedId.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(preferredStatement) == SQLITE_ROW) {
                if (const auto* value = sqlite3_column_text(preferredStatement, 0); value != nullptr) {
                    preferred = reinterpret_cast<const char*>(value);
                }
            }
            sqlite3_finalize(preferredStatement);
        }
        if (!preferred.empty() && queryCues(preferred)) {
            return true;
        }
        return queryCues(source.lockedId);
    }

    bool LoadSources(const Config& config, std::wstring& error) {
        const std::filesystem::path engine = engineRoot / "GameSub";
        const std::filesystem::path compatPath =
            engine / "app" / "gamesub" / "gamesub_compat.dll";
        if (!compat.Load(compatPath, error)) {
            return false;
        }

        std::ifstream input(engine / "resources.json", std::ios::binary);
        if (!input) {
            error = L"Cannot open GameSub resources.json";
            return false;
        }
        Json root;
        try {
            input >> root;
        } catch (const std::exception& exception) {
            error = L"Cannot parse GameSub resources.json: " + Utf8ToWide(exception.what());
            return false;
        }
        if (!root.is_object() || !root.contains("resources") || !root["resources"].is_array()) {
            error = L"Unsupported GameSub resource manifest";
            return false;
        }

        std::error_code fsError;
        const bool hasCoverage =
            std::filesystem::is_regular_file(engineRoot / "data" / "coverage" / "subtitles.zh-Hans.sqlite",
                                             fsError);
        int enabledCount = 0;
        for (const auto& row : root["resources"]) {
            if (!row.is_object()) {
                continue;
            }
            const std::string id = row.value("id", std::string());
            const std::string mapped = id == "police_unified" ? "police" : id;
            bool enabled = false;
            if (mapped == "radio") {
                enabled = config.sources.radio;
            } else if (mapped == "music") {
                enabled = config.sources.music;
            } else if (mapped == "npc") {
                enabled = config.sources.npc;
            } else if (mapped == "police") {
                enabled = config.sources.police;
            }
            if (!enabled) {
                continue;
            }
            auto source = std::make_unique<SourceState>();
            source->channel = ParseChannel(mapped);
            const auto database = engine / row.at("database").get<std::string>();
            const auto sourceConfig = engine / row.at("config").get<std::string>();
            const std::string backend = row.value("backend", std::string());
            if (mapped == "police") {
                if (backend != "police_unified") {
                    error = L"Police resource must use the police_unified backend";
                    return false;
                }
                source->police = std::make_unique<native::PoliceNativeMatcher>();
                const auto index = engine / row.at("index").get<std::string>();
                const auto waveformTemplates = engine / row.at("templates").get<std::string>();
                if (!source->police->Load(compat, database, sourceConfig, index, waveformTemplates,
                                          error)) {
                    return false;
                }
                source->config = source->police->config();
            } else {
                if (backend != "compact") {
                    error = L"Enabled source is not a compact landmark library";
                    return false;
                }
                source->matcher = std::make_unique<native::CompactMatcher>();
                const auto index = engine / row.at("index").get<std::string>();
                if (!source->matcher->Load(compat, index, database, sourceConfig, error)) {
                    return false;
                }
                source->config = source->matcher->config();
            }
            if (source->channel == Channel::Music) {
                source->config.warmup = std::max(source->config.interval,
                                                 std::min(source->config.warmup, 1.0));
                // Keep the predicted track position through long low-landmark sections.
                source->config.coast = std::max(source->config.coast, 10.0);
            } else if (source->channel == Channel::Radio) {
                source->config.coast = std::max(source->config.coast, 4.0);
            } else if (source->channel == Channel::Npc) {
                source->config.adaptiveVotes = true;
                source->config.guardShortClips = true;
                source->matcher->SetAdmissionOptions(true, true);
                source->config.coast = std::max(source->config.coast, 3.0);
            } else {
                source->config.coast = std::max(source->config.coast, 3.0);
            }

            const std::string subtitleRelative = ReadSubtitlePath(row, engineRoot, hasCoverage);
            if (subtitleRelative.empty()) {
                error = L"Enabled source has no zh-Hans subtitle database";
                return false;
            }
            const std::filesystem::path subtitlePath =
                std::filesystem::path(subtitleRelative).is_absolute()
                    ? std::filesystem::path(subtitleRelative)
                    : engine / subtitleRelative;
            const std::string subtitleUtf8 = WideToUtf8(subtitlePath.wstring());
            if (sqlite3_open_v2(subtitleUtf8.c_str(), &source->subtitleDb,
                                SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
                error = L"Cannot open subtitle database: " + subtitlePath.wstring();
                return false;
            }

            historyMaximumSamples = std::max(
                historyMaximumSamples,
                static_cast<size_t>(std::ceil(source->config.window * source->config.rate)) +
                    static_cast<size_t>(source->config.rate));
            sources.push_back(std::move(source));
            ++enabledCount;
        }
        if (enabledCount == 0) {
            error = L"No compact native sources are enabled";
            return false;
        }
        return true;
    }

    void RefreshLock(SourceState& source, const native::MatchResult& match, double position,
                     double nowSeconds) {
        const bool changedTrack = !source.locked || source.lockedId != match.audioId;
        const std::string previousId = source.lockedId;
        source.locked = true;
        source.lockedId = match.audioId;
        source.lockedPosition = position;
        source.lockedStamp = nowSeconds;
        source.lockedExpires = nowSeconds + std::max(0.25, source.config.coast - match.evidenceAge);
        source.lockedDuration = match.duration;
        source.lockedVotes = match.matchedHashCount;
        source.lockedConfidence = match.confidence;
        source.candidateHits = 0;
        if (source.loadedTrackId != source.lockedId) {
            LoadCues(source);
        }
        if (changedTrack) {
            Logger::Instance().Info(
                std::string("Native lock channel=") + ChannelKey(source.channel) +
                " audio_id=" + match.audioId +
                (previousId.empty() ? "" : " previous=" + previousId) + " offset=" +
                std::to_string(match.offsetSeconds) + " votes=" +
                std::to_string(match.matchedHashCount));
        }
    }

    bool RefreshWaveLock(SourceState& source, const std::string& audioId, double position,
                         double duration, double nowSeconds, uint32_t slot) {
        if (audioId.empty()) {
            return false;
        }
        const bool wasLocked = source.locked;
        const std::string previousId = source.lockedId;
        if (source.loadedTrackId != audioId) {
            source.lockedId = audioId;
            const bool hasCues = LoadCues(source);
            const bool hasTrack =
                source.loadedTrackId == audioId &&
                (source.channel == Channel::Music || hasCues);
            if (!hasTrack) {
                source.lockedId = previousId;
                source.loadedTrackId.clear();
                if (wasLocked && !previousId.empty()) {
                    LoadCues(source);
                }
                return false;
            }
        }
        const bool changed = !wasLocked || previousId != audioId;
        source.locked = true;
        source.lockedId = audioId;
        source.lockedPosition = std::clamp(position, 0.0, duration);
        source.lockedStamp = nowSeconds;
        source.lockedExpires = nowSeconds + 1.25;
        source.lockedDuration = duration;
        source.waveHoldUntil = nowSeconds + 1.0;
        source.lockedVotes = 0;
        source.lockedConfidence = 1.0;
        source.candidateHits = 0;
        if (changed) {
            Logger::Instance().Info(
                std::string("Native wave lock channel=") + ChannelKey(source.channel) +
                " audio_id=" + audioId +
                (previousId.empty() ? "" : " previous=" + previousId) + " offset=" +
                std::to_string(source.lockedPosition) + " duration=" +
                std::to_string(duration) + " slot=" + std::to_string(slot));
        }
        return true;
    }

    std::array<bool, static_cast<size_t>(Channel::Count)> ApplyWave(int64_t nowUs) {
        std::array<bool, static_cast<size_t>(Channel::Count)> active{};
        const auto observations = wave.Poll();
        if (observations.empty()) {
            return active;
        }
        std::array<std::vector<const WaveSlotObservation*>,
                   static_cast<size_t>(Channel::Count)>
            byChannel;
        for (const auto& observation : observations) {
            std::array<bool, static_cast<size_t>(Channel::Count)> present{};
            for (const auto& candidate : observation.candidates) {
                present[static_cast<size_t>(candidate.channel)] = true;
            }
            for (size_t index = 0; index < present.size(); ++index) {
                if (present[index]) {
                    byChannel[index].push_back(&observation);
                }
            }
        }
        const double nowSeconds = static_cast<double>(nowUs) / 1'000'000.0;
        for (auto& sourcePtr : sources) {
            SourceState& source = *sourcePtr;
            const auto& slots = byChannel[static_cast<size_t>(source.channel)];
            if (slots.empty()) {
                continue;
            }

            const WaveSlotObservation* best = nullptr;
            std::string bestId;
            double expected = source.lockedPosition + (nowSeconds - source.lockedStamp);
            double bestError = 1e9;
            if (source.locked) {
                for (const WaveSlotObservation* observation : slots) {
                    for (const auto& candidate : observation->candidates) {
                        if (candidate.channel != source.channel ||
                            candidate.audioId != source.lockedId) {
                            continue;
                        }
                        const double error =
                            std::abs(observation->positionSeconds - expected);
                        if (best == nullptr || error < bestError) {
                            best = observation;
                            bestId = candidate.audioId;
                            bestError = error;
                        }
                    }
                }
            }
            if (best != nullptr) {
                if (RefreshWaveLock(source, bestId, best->positionSeconds,
                                    best->durationSeconds, nowSeconds, best->slot)) {
                    active[static_cast<size_t>(source.channel)] = true;
                    continue;
                }
            }
            if (source.locked && nowSeconds < source.waveHoldUntil) {
                continue;
            }

            std::vector<std::pair<std::string, const WaveSlotObservation*>> unique;
            for (const WaveSlotObservation* observation : slots) {
                const WaveCandidate* only = nullptr;
                bool ambiguous = false;
                for (const auto& candidate : observation->candidates) {
                    if (only == nullptr) {
                        only = &candidate;
                    } else if (only->channel != candidate.channel ||
                               only->audioId != candidate.audioId) {
                        ambiguous = true;
                        break;
                    }
                }
                if (only == nullptr || ambiguous || only->channel != source.channel) {
                    continue;
                }
                bool duplicate = false;
                for (const auto& existing : unique) {
                    if (existing.first == only->audioId) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate) {
                    unique.emplace_back(only->audioId, observation);
                }
            }
            if (unique.size() == 1 &&
                RefreshWaveLock(source, unique.front().first,
                                unique.front().second->positionSeconds,
                                unique.front().second->durationSeconds, nowSeconds,
                                unique.front().second->slot)) {
                active[static_cast<size_t>(source.channel)] = true;
            }
        }
        return active;
    }

    const std::array<bool, static_cast<size_t>(Channel::Count)>& PollWave(
        int64_t nowUs) {
        if (lastWavePollUs == 0 || nowUs - lastWavePollUs >= 40'000 ||
            nowUs < lastWavePollUs) {
            lastWaveActive = ApplyWave(nowUs);
            lastWavePollUs = nowUs;
        }
        return lastWaveActive;
    }

    void ResetTracker(SourceState& source) {
        source.locked = false;
        source.candidateHits = 0;
    }

    void UpdateTracker(SourceState& source, const std::optional<native::MatchResult>& match,
                       bool silent, double nowSeconds) {
        if (silent) {
            ResetTracker(source);
            source.silenceSince = 0.0;
            return;
        }
        if (source.locked && nowSeconds >= source.lockedExpires) {
            source.locked = false;
        }
        if (!match) {
            return;
        }

        if (source.locked) {
            const double expected = source.lockedPosition + (nowSeconds - source.lockedStamp);
            if (match->audioId == source.lockedId &&
                std::abs(match->offsetSeconds - expected) < source.config.jump) {
                const double error = match->offsetSeconds - expected;
                const double corrected =
                    expected + std::clamp(error * 0.45, -source.config.slew, source.config.slew);
                RefreshLock(source, *match, corrected, nowSeconds);
                return;
            }
        }

        if (source.channel == Channel::Radio &&
            match->matchedHashCount >= std::max(16, source.config.minVotes * 2)) {
            RefreshLock(source, *match, match->offsetSeconds, nowSeconds);
            return;
        }

        const bool consistent =
            source.candidateHits > 0 && source.candidateId == match->audioId &&
            nowSeconds - source.candidateStamp <= 1.6 * source.config.interval &&
            std::abs(match->offsetSeconds -
                     (source.candidatePosition + nowSeconds - source.candidateStamp)) <
                source.config.jump / 2.0;
        if (consistent) {
            ++source.candidateHits;
        } else {
            source.candidateId = match->audioId;
            source.candidatePosition = match->offsetSeconds;
            source.candidateStamp = nowSeconds;
            source.candidateHits = 1;
        }

        if (source.candidateHits >= source.config.confirm) {
            source.candidateHits = 0;
            RefreshLock(source, *match, match->offsetSeconds, nowSeconds);
        }
    }

    std::optional<CaptionLine> BuildLine(SourceState& source, int64_t nowUs) const {
        if (!source.locked) {
            return std::nullopt;
        }
        const double nowSeconds = static_cast<double>(nowUs) / 1'000'000.0;
        if (nowSeconds >= source.lockedExpires) {
            return std::nullopt;
        }
        const double position = source.lockedPosition + (nowSeconds - source.lockedStamp);
        if (position < 0.0 || position > source.lockedDuration + 0.25) {
            return std::nullopt;
        }
        const double at = position + offsetSeconds;

        std::optional<SubtitleCue> cue;
        int cueIndex = -1;
        for (size_t index = 0; index < source.cues.size(); ++index) {
            if (source.cues[index].begin <= at && at < source.cues[index].end) {
                cue = source.cues[index];
                cueIndex = static_cast<int>(index);
                break;
            }
        }
        if (!cue && !source.cues.empty()) {
            const bool vocalMusic =
                source.channel == Channel::Music && !source.loadedTrack.instrumental;
            const double holdAfterEnd = source.channel == Channel::Music ? 0.28 : 0.6;
            if (source.channel != Channel::Music || vocalMusic) {
                for (int index = 0; index < static_cast<int>(source.cues.size()); ++index) {
                    if (source.cues[index].end <= at &&
                        at < source.cues[index].end + holdAfterEnd) {
                        cue = source.cues[index];
                        cueIndex = index;
                        break;
                    }
                }
            }
        }

        CaptionLine line;
        line.channel = source.channel;
        line.id = source.lockedId;
        const int64_t expiryUs = static_cast<int64_t>(source.lockedExpires * 1'000'000.0);
        line.untilUs = expiryUs;

        if (source.channel == Channel::Music) {
            std::string description = source.loadedTrack.title;
            if (!source.loadedTrack.artist.empty()) {
                description += " - " + source.loadedTrack.artist;
            }
            line.song = description;
            if (source.loadedTrack.instrumental) {
                line.chinese = description;
                return line;
            }
            if (!cue) {
                return std::nullopt;
            }
        } else if (!cue) {
            return std::nullopt;
        }

        line.chinese = cue->chinese.empty() ? cue->source : cue->chinese;
        line.english = cue->source;
        if (cueIndex > 0) {
            const auto& previous = source.cues[static_cast<size_t>(cueIndex - 1)];
            line.previous = CueText{previous.chinese.empty() ? previous.source : previous.chinese,
                                    previous.source};
        }
        if (cueIndex >= 0 && cueIndex + 1 < static_cast<int>(source.cues.size())) {
            const auto& next = source.cues[static_cast<size_t>(cueIndex + 1)];
            line.next = CueText{next.chinese.empty() ? next.source : next.chinese, next.source};
        }

        if (cue) {
            const int64_t cueEndUs =
                nowUs + static_cast<int64_t>(std::max(0.0, cue->end - at) * 1'000'000.0);
            line.untilUs = std::min(expiryUs, cueEndUs + 50'000);
        }
        return line;
    }

    void Process(const std::vector<float>& samples, int64_t endUs) {
        CaptionSnapshot nextSnapshot;
        const double nowSeconds = static_cast<double>(endUs) / 1'000'000.0;
        const auto& waveActive = PollWave(endUs);
        double blockLevelDb = -100.0;
        if (!samples.empty()) {
            const size_t count = std::min(samples.size(), static_cast<size_t>(3859));
            double energy = 0.0;
            for (size_t index = samples.size() - count; index < samples.size(); ++index) {
                energy += static_cast<double>(samples[index]) * samples[index];
            }
            blockLevelDb =
                20.0 * std::log10(std::max(1e-5, std::sqrt(energy / static_cast<double>(count))));
        }
        for (auto& sourcePtr : sources) {
            SourceState& source = *sourcePtr;
            const size_t warmupSamples =
                static_cast<size_t>(std::ceil(source.config.warmup * source.config.rate));
            const bool waveChannel = waveActive[static_cast<size_t>(source.channel)];
            if (!waveChannel && samples.size() >= warmupSamples) {

            const size_t energyCount = std::min(
                samples.size(),
                static_cast<size_t>(std::ceil(std::min(0.35, source.config.interval) *
                                              source.config.rate)));
            double energy = 0.0;
            for (size_t index = samples.size() - energyCount; index < samples.size(); ++index) {
                energy += static_cast<double>(samples[index]) * samples[index];
            }
            const double levelDb =
                20.0 * std::log10(std::max(1e-5, std::sqrt(energy / std::max<size_t>(1, energyCount))));
            const bool silent = levelDb < source.config.silenceDb;
            bool effectiveSilent = silent;
            if (source.channel == Channel::Music && silent && source.locked) {
                if (source.silenceSince == 0.0) {
                    source.silenceSince = nowSeconds;
                }
                if (nowSeconds - source.silenceSince < 1.5) {
                    effectiveSilent = false;
                }
            } else if (!silent) {
                source.silenceSince = 0.0;
            }

            const bool queryDue =
                source.lastQueryUs == 0 ||
                static_cast<double>(endUs - source.lastQueryUs) / 1'000'000.0 >=
                    source.config.interval - 1e-5;
            if (queryDue) {
                source.lastQueryUs = endUs;
                if (effectiveSilent) {
                    UpdateTracker(source, std::nullopt, true, nowSeconds);
                } else {
                    const size_t windowCount = std::min(
                        samples.size(),
                        static_cast<size_t>(std::round(source.config.window * source.config.rate)));
                    std::vector<float> window(samples.end() - static_cast<ptrdiff_t>(windowCount),
                                              samples.end());
                    std::optional<native::MatchResult> match;
                    if (source.police) {
                        const auto policeMatch = source.police->MatchWindow(window);
                        if (policeMatch) {
                            match = native::MatchResult{
                                policeMatch->publicId,       policeMatch->offsetSeconds,
                                policeMatch->confidence,     policeMatch->matchedHashCount,
                                policeMatch->runnerUp,       policeMatch->evidenceAge,
                                policeMatch->duration,
                            };
                        }
                    } else if (source.channel == Channel::Music && !source.locked) {
                        const size_t quickCount = std::min(
                            window.size(),
                            static_cast<size_t>(std::round(1.2 * source.config.rate)));
                        std::vector<float> quick(window.end() - static_cast<ptrdiff_t>(quickCount),
                                                 window.end());
                        match = source.matcher->MatchWindow(quick);
                    }
                    if (!match && source.matcher) {
                        match = source.matcher->MatchWindow(window);
                    }
                    bool matchedViaContinuation = false;
                    if (!match && source.locked && source.matcher) {
                        const double expected =
                            source.lockedPosition + (nowSeconds - source.lockedStamp);
                        match = source.matcher->MatchWindowContinuation(
                            window, source.lockedId, expected);
                        matchedViaContinuation = match.has_value();
                    }
                    if (matchedViaContinuation && traceEnabled) {
                        Logger::Instance().Info(
                            "Native continuation channel=" +
                            std::to_string(static_cast<int>(source.channel)) + " audio_id=" +
                            match->audioId + " offset=" + std::to_string(match->offsetSeconds) +
                            " votes=" + std::to_string(match->matchedHashCount));
                    }
                    UpdateTracker(source, match, false, nowSeconds);
                }
            }
            }

            if (auto line = BuildLine(source, endUs)) {
                nextSnapshot.At(source.channel) = std::move(*line);
            }
        }
        {
            std::scoped_lock lock(snapshotMutex);
            snapshot = std::move(nextSnapshot);
        }
        if (traceEnabled && endUs - lastTraceUs >= 3'000'000) {
            lastTraceUs = endUs;
            int locked = 0;
            for (const auto& source : sources) {
                locked += source->locked ? 1 : 0;
            }
            Logger::Instance().Info(
                "Native trace history_ms=" +
                std::to_string(samples.size() * 1000 / 11025) + " level_db=" +
                std::to_string(blockLevelDb) + " locked=" + std::to_string(locked) + "/" +
                std::to_string(sources.size()));
        }
    }

    void ProcessWaveOnly(int64_t nowUs) {
        PollWave(nowUs);
        CaptionSnapshot nextSnapshot;
        for (auto& sourcePtr : sources) {
            if (auto line = BuildLine(*sourcePtr, nowUs)) {
                nextSnapshot.At(sourcePtr->channel) = std::move(*line);
            }
        }
        std::scoped_lock lock(snapshotMutex);
        snapshot = std::move(nextSnapshot);
    }

    void WorkerLoop() {
        uint64_t processed = 0;
        std::unique_lock lock(audioMutex);
        while (!stopRequested.load(std::memory_order_relaxed)) {
            audioReady.wait_for(lock, std::chrono::milliseconds(50), [&] {
                return stopRequested.load(std::memory_order_relaxed) ||
                       latestSequence != processed;
            });
            if (stopRequested.load(std::memory_order_relaxed)) {
                break;
            }
            if (latestSequence != processed) {
                processed = latestSequence;
                const std::vector<float> samples(history.begin(), history.end());
                const int64_t endUs = latestEndUs;
                lock.unlock();
                Process(samples, endUs);
                lock.lock();
            } else {
                lock.unlock();
                ProcessWaveOnly(NowMicroseconds());
                lock.lock();
            }
        }
    }
};

NativeMatchEngine::NativeMatchEngine() : impl_(std::make_unique<Impl>()) {}

NativeMatchEngine::~NativeMatchEngine() {
    Shutdown();
}

bool NativeMatchEngine::Start(const std::filesystem::path& engineRoot, const Config& config,
                              std::wstring& error) {
    Shutdown();
    impl_->engineRoot = engineRoot;
    impl_->offsetSeconds = static_cast<double>(config.offsetMs) / 1000.0;
    impl_->history.clear();
    impl_->historyMaximumSamples = 0;
    impl_->latestSequence = 0;
    impl_->latestEndUs = 0;
    impl_->stopRequested.store(false, std::memory_order_relaxed);
    impl_->lastWavePollUs = 0;
    impl_->lastWaveActive = {};
    wchar_t trace[16]{};
    const DWORD traceLength =
        GetEnvironmentVariableW(L"GTASUBS_NATIVE_TRACE", trace, static_cast<DWORD>(std::size(trace)));
    impl_->traceEnabled = traceLength > 0 && traceLength < std::size(trace) && trace[0] != L'0';
    impl_->lastTraceUs = 0;
    impl_->snapshot = {};
    impl_->SetStatus("Native: loading compact libraries");
    if (!impl_->LoadSources(config, error)) {
        impl_->SetStatus("Native: load failed");
        return false;
    }
    if (!config.dataDirectory.empty()) {
        std::wstring waveError;
        const std::filesystem::path wavePath =
            config.dataDirectory / "wave-map.sqlite";
        if (impl_->wave.Load(wavePath, waveError)) {
            Logger::Instance().Info("Native wave map loaded: " +
                                    WideToUtf8(wavePath.wstring()));
        } else {
            Logger::Instance().Warn("Native wave map unavailable: " +
                                    WideToUtf8(waveError));
        }
    }
    impl_->running.store(true, std::memory_order_relaxed);
    impl_->SetStatus("Native: ready (" + std::to_string(impl_->sources.size()) + " sources)");
    Logger::Instance().Info("Native matcher loaded " + std::to_string(impl_->sources.size()) +
                            " native sources");
    impl_->worker = std::thread([this] { impl_->WorkerLoop(); });
    return true;
}

void NativeMatchEngine::Shutdown() {
    if (!impl_) {
        return;
    }
    const bool wasRunning = impl_->running.exchange(false, std::memory_order_relaxed);
    impl_->stopRequested.store(true, std::memory_order_relaxed);
    impl_->audioReady.notify_all();
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
    impl_->wave.Shutdown();
    for (auto& source : impl_->sources) {
        if (source->subtitleDb != nullptr) {
            sqlite3_close(source->subtitleDb);
            source->subtitleDb = nullptr;
        }
    }
    impl_->sources.clear();
    impl_->compat.Close();
    if (wasRunning) {
        impl_->SetStatus("Native: stopped");
    }
}

void NativeMatchEngine::PushAudio(const float* samples, size_t count) {
    if (!impl_->running.load(std::memory_order_relaxed) || samples == nullptr || count == 0) {
        return;
    }
    {
        std::scoped_lock lock(impl_->audioMutex);
        if (count >= impl_->historyMaximumSamples) {
            impl_->history.assign(samples + count - impl_->historyMaximumSamples, samples + count);
        } else {
            while (impl_->history.size() + count > impl_->historyMaximumSamples) {
                impl_->history.pop_front();
            }
            impl_->history.insert(impl_->history.end(), samples, samples + count);
        }
        impl_->latestEndUs = NowMicroseconds();
        ++impl_->latestSequence;
    }
    impl_->audioReady.notify_one();
}

CaptionSnapshot NativeMatchEngine::Snapshot() const {
    std::scoped_lock lock(impl_->snapshotMutex);
    return impl_->snapshot;
}

std::string NativeMatchEngine::Status() const {
    std::scoped_lock lock(impl_->statusMutex);
    return impl_->status;
}

bool NativeMatchEngine::Running() const {
    return impl_->running.load(std::memory_order_relaxed);
}

}  // namespace gtasubs

