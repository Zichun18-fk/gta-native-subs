#include "native/CompactMatcher.h"

#include "Common.h"

#include <nlohmann/json.hpp>
#include <winsqlite/winsqlite3.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <set>
#include <unordered_set>

namespace gtasubs::native {

namespace {

using Json = nlohmann::json;

double ReadNumber(const Json& object, const char* key, double fallback) {
    return object.contains(key) && object[key].is_number() ? object[key].get<double>() : fallback;
}

int ReadInt(const Json& object, const char* key, int fallback) {
    return object.contains(key) && object[key].is_number() ? object[key].get<int>() : fallback;
}

TrackInfo ParseTrackRow(sqlite3_stmt* statement) {
    TrackInfo track;
    track.number = sqlite3_column_int(statement, 0);
    const auto* id = sqlite3_column_text(statement, 1);
    const auto* title = sqlite3_column_text(statement, 2);
    track.id = id != nullptr ? reinterpret_cast<const char*>(id) : "";
    track.title = title != nullptr ? reinterpret_cast<const char*>(title) : "";
    track.duration = sqlite3_column_double(statement, 3);
    const auto* info = sqlite3_column_text(statement, 4);
    track.info = info != nullptr ? reinterpret_cast<const char*>(info) : "";
    if (!track.info.empty()) {
        Json metadata = Json::parse(track.info, nullptr, false);
        if (!metadata.is_discarded() && metadata.is_object()) {
            track.artist = metadata.value("artist", std::string());
            track.instrumental = metadata.value("instrumental", false);
        }
    }
    return track;
}

std::filesystem::path PostingPath(const std::filesystem::path& manifest, const char* suffix) {
    std::string name = manifest.filename().string();
    const std::string marker = ".index.json";
    if (name == "index.json") {
        return manifest.parent_path() / std::string(suffix + 1);
    } else if (name.size() > marker.size() &&
        name.compare(name.size() - marker.size(), marker.size(), marker) == 0) {
        name.resize(name.size() - marker.size());
    } else {
        name = "postings";
    }
    return manifest.parent_path() / (name + suffix);
}

struct Candidate {
    int count = 0;
    int number = 0;
    int64_t delta = 0;
    double age = 0.0;
    double position = 0.0;
};

struct QueryHash {
    int32_t hash = 0;
    std::vector<int32_t> times;
    std::unordered_set<int32_t> seen;
};

}  // namespace

CompactMatcher::~CompactMatcher() {
    Close();
}

bool CompactMatcher::Load(const GameSubCompat& compat,
                          const std::filesystem::path& indexManifest,
                          const std::filesystem::path& trackDatabase,
                          const std::filesystem::path& configPath, std::wstring& error) {
    Close();
    compat_ = &compat;
    if (!compat.loaded()) {
        error = L"GameSub compatibility library is not loaded";
        return false;
    }

    std::ifstream configInput(configPath, std::ios::binary);
    if (!configInput) {
        error = L"Cannot open matcher config: " + configPath.wstring();
        return false;
    }
    Json configJson;
    try {
        configInput >> configJson;
    } catch (const std::exception& exception) {
        error = L"Invalid matcher config: " + Utf8ToWide(exception.what());
        return false;
    }
    config_.rate = ReadInt(configJson, "rate", config_.rate);
    config_.density = ReadNumber(configJson, "density", config_.density);
    config_.window = ReadNumber(configJson, "window", config_.window);
    config_.interval = ReadNumber(configJson, "interval", config_.interval);
    config_.warmup = ReadNumber(configJson, "warmup", config_.warmup);
    config_.minVotes = ReadInt(configJson, "min_votes", config_.minVotes);
    config_.margin = ReadNumber(configJson, "margin", config_.margin);
    config_.maxPostings = ReadInt(configJson, "max_postings", config_.maxPostings);
    config_.fresh = ReadNumber(configJson, "fresh", config_.fresh);
    config_.coast = ReadNumber(configJson, "coast", config_.coast);
    config_.silenceDb = ReadNumber(configJson, "silence_db", config_.silenceDb);
    config_.confirm = ReadInt(configJson, "confirm", config_.confirm);
    config_.jump = ReadNumber(configJson, "jump", config_.jump);
    config_.slew = ReadNumber(configJson, "slew", config_.slew);

    std::ifstream metaInput(indexManifest, std::ios::binary);
    if (!metaInput) {
        error = L"Cannot open postings manifest: " + indexManifest.wstring();
        return false;
    }
    Json meta;
    try {
        metaInput >> meta;
    } catch (const std::exception& exception) {
        error = L"Invalid postings manifest: " + Utf8ToWide(exception.what());
        return false;
    }
    if (meta.value("storage", std::string()) != "packed32" ||
        meta.value("cap", 0) != config_.maxPostings) {
        error = L"Posting storage or cap mismatch";
        return false;
    }
    frameBits_ = meta.value("frame_bits", 0u);
    if (frameBits_ == 0 || frameBits_ > 31) {
        error = L"Invalid posting frame_bits";
        return false;
    }
    frameMask_ = (1u << frameBits_) - 1u;
    cap_ = static_cast<uint32_t>(config_.maxPostings);

    if (!counts_.Load(PostingPath(indexManifest, ".counts.npy"), error) ||
        !offsets_.Load(PostingPath(indexManifest, ".offsets.npy"), error) ||
        !packed_.Load(PostingPath(indexManifest, ".packed.npy"), error)) {
        return false;
    }
    if (counts_.size() != (1u << 20) || offsets_.size() != counts_.size() + 1 ||
        offsets_.Value(offsets_.size() - 1) != packed_.size()) {
        error = L"Posting arrays have inconsistent sizes";
        return false;
    }

    sqlite3* database = nullptr;
    const std::string databaseUtf8 = WideToUtf8(trackDatabase.wstring());
    if (sqlite3_open_v2(databaseUtf8.c_str(), &database, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX,
                        nullptr) != SQLITE_OK) {
        if (database != nullptr) {
            sqlite3_close(database);
        }
        error = L"Cannot open track database: " + trackDatabase.wstring();
        return false;
    }
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database, "SELECT count(*) FROM tracks", -1, &statement, nullptr) !=
            SQLITE_OK ||
        sqlite3_step(statement) != SQLITE_ROW) {
        sqlite3_close(database);
        error = L"Cannot count tracks table";
        return false;
    }
    const int trackCount = sqlite3_column_int(statement, 0);
    sqlite3_finalize(statement);
    if (trackCount > 200'000) {
        database_ = database;
        maximumTrack_ = trackCount;
        return true;
    }
    if (sqlite3_prepare_v2(database, "SELECT n,id,title,duration,info FROM tracks", -1, &statement,
                           nullptr) != SQLITE_OK) {
        sqlite3_close(database);
        error = L"Cannot read tracks table";
        return false;
    }
    while (sqlite3_step(statement) == SQLITE_ROW) {
        TrackInfo track = ParseTrackRow(statement);
        maximumTrack_ = std::max(maximumTrack_, track.number);
        ids_.emplace(track.id, track.number);
        tracks_.emplace(track.number, std::move(track));
    }
    sqlite3_finalize(statement);
    sqlite3_close(database);
    return !tracks_.empty();
}

void CompactMatcher::Close() {
    compat_ = nullptr;
    tracks_.clear();
    ids_.clear();
    trackCache_.clear();
    if (database_ != nullptr) {
        sqlite3_close(database_);
        database_ = nullptr;
    }
    maximumTrack_ = 0;
}

std::optional<TrackInfo> CompactMatcher::TrackByNumber(int number) const {
    auto found = tracks_.find(number);
    if (found != tracks_.end()) {
        return found->second;
    }
    if (database_ == nullptr) {
        return std::nullopt;
    }
    std::scoped_lock lock(cacheMutex_);
    found = trackCache_.find(number);
    if (found != trackCache_.end()) {
        return found->second;
    }
    sqlite3_stmt* statement = nullptr;
    constexpr const char* kSql =
        "SELECT n,id,title,duration,info FROM tracks WHERE n=?";
    if (sqlite3_prepare_v2(database_, kSql, -1, &statement, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_int(statement, 1, number);
    std::optional<TrackInfo> result;
    if (sqlite3_step(statement) == SQLITE_ROW) {
        result = ParseTrackRow(statement);
    }
    sqlite3_finalize(statement);
    if (result) {
        if (trackCache_.size() >= 4096) {
            trackCache_.clear();
        }
        trackCache_.emplace(number, *result);
    }
    return result;
}

std::optional<TrackInfo> CompactMatcher::TrackById(const std::string& id) const {
    const auto found = ids_.find(id);
    if (found != ids_.end()) {
        return TrackByNumber(found->second);
    }
    if (database_ == nullptr) {
        return std::nullopt;
    }
    std::scoped_lock lock(cacheMutex_);
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database_, "SELECT n FROM tracks WHERE id=?", -1, &statement, nullptr) !=
        SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_text(statement, 1, id.c_str(), -1, SQLITE_TRANSIENT);
    int number = 0;
    const bool foundRow = sqlite3_step(statement) == SQLITE_ROW;
    if (foundRow) {
        number = sqlite3_column_int(statement, 0);
    }
    sqlite3_finalize(statement);
    if (!foundRow) {
        return std::nullopt;
    }
    sqlite3_stmt* trackStatement = nullptr;
    constexpr const char* kSql =
        "SELECT n,id,title,duration,info FROM tracks WHERE n=?";
    if (sqlite3_prepare_v2(database_, kSql, -1, &trackStatement, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_int(trackStatement, 1, number);
    std::optional<TrackInfo> result;
    if (sqlite3_step(trackStatement) == SQLITE_ROW) {
        result = ParseTrackRow(trackStatement);
    }
    sqlite3_finalize(trackStatement);
    return result;
}

std::optional<MatchResult> CompactMatcher::MatchWindow(const std::vector<float>& samples) const {
    return MatchWindowInternal(samples, nullptr, 0.0);
}

std::optional<MatchResult> CompactMatcher::MatchWindowContinuation(
    const std::vector<float>& samples, const std::string& audioId, double expectedPosition) const {
    if (audioId.empty()) {
        return std::nullopt;
    }
    return MatchWindowInternal(samples, &audioId, expectedPosition);
}

std::optional<MatchResult> CompactMatcher::MatchWindowInternal(
    const std::vector<float>& samples, const std::string* preferredAudioId,
    double expectedPosition) const {
    if (compat_ == nullptr || samples.size() < static_cast<size_t>(config_.rate * config_.warmup)) {
        return std::nullopt;
    }
    const bool continuation = preferredAudioId != nullptr;

    std::vector<QueryHash> query;
    std::unordered_map<int32_t, size_t> queryIndex;
    auto addHashes = [&](const std::vector<FingerprintPoint>& points) {
        for (const auto& point : points) {
            auto [iterator, inserted] = queryIndex.emplace(point.hash, query.size());
            if (inserted) {
                query.push_back(QueryHash{point.hash, {}, {}});
            }
            QueryHash& entry = query[iterator->second];
            if (entry.seen.insert(point.time).second) {
                entry.times.push_back(point.time);
            }
        }
    };

    addHashes(AnalyzeFingerprint(samples, *compat_, config_.density));
    if (samples.size() > 128) {
        std::vector<float> shifted(samples.begin() + 128, samples.end());
        addHashes(AnalyzeFingerprint(shifted, *compat_, config_.density));
    }
    if (query.empty()) {
        return std::nullopt;
    }

    std::vector<int64_t> hashes;
    std::vector<uint64_t> starts;
    std::vector<int64_t> times;
    hashes.reserve(query.size());
    starts.reserve(query.size() + 1);
    starts.push_back(0);
    for (auto& entry : query) {
        hashes.push_back(entry.hash);
        std::sort(entry.times.begin(), entry.times.end());
        for (int32_t time : entry.times) {
            times.push_back(time);
        }
        starts.push_back(times.size());
    }

    std::vector<GameSubCompat::CandidateHits> candidateHits;
    const uint32_t minimumVotes =
        static_cast<uint32_t>(std::max(3, config_.minVotes / 2));
    if (!compat_->TargetCandidates(
            counts_.data(), counts_.width(), counts_.size(), offsets_.data(), offsets_.width(),
            offsets_.size(), packed_.data(), packed_.size(), frameBits_, cap_, hashes.data(),
            starts.data(), hashes.size(), times.data(), times.size(), minimumVotes, 256,
            candidateHits)) {
        return std::nullopt;
    }

    const double frame = 256.0 / static_cast<double>(config_.rate);
    const double duration = static_cast<double>(samples.size()) / config_.rate;
    const double freshFrame = (duration - config_.fresh) / frame;
    std::vector<Candidate> ranked;

    for (const auto& centerHits : candidateHits) {
        const int number = static_cast<int>(centerHits.center >> 32);
        const int64_t low =
            static_cast<int64_t>(centerHits.center & 0xffffffffULL) - (1LL << 31);
        const auto track = TrackByNumber(number);
        if (!track) {
            continue;
        }
        if (continuation && track->id != *preferredAudioId) {
            continue;
        }
        if (std::any_of(ranked.begin(), ranked.end(), [&](const Candidate& existing) {
                return existing.number == number && std::llabs(existing.delta - low) <= 4;
            })) {
            continue;
        }

        const double position = static_cast<double>(low) * frame + duration;
        if (position < 0.0 || position > track->duration + 0.12 || centerHits.hits.empty()) {
            continue;
        }
        if (continuation && std::abs(position - expectedPosition) > config_.jump) {
            continue;
        }

        int64_t minimumTime = std::numeric_limits<int64_t>::max();
        int64_t maximumTime = std::numeric_limits<int64_t>::min();
        std::unordered_set<int64_t> distinctHashes;
        std::unordered_set<int64_t> ends;
        for (const auto& [hash, queryTime] : centerHits.hits) {
            minimumTime = std::min(minimumTime, queryTime);
            maximumTime = std::max(maximumTime, queryTime);
            distinctHashes.insert(hash);
            const int64_t end = queryTime + (hash & 63);
            if (static_cast<double>(end) >= freshFrame) {
                ends.insert(end);
            }
        }
        if (static_cast<double>(maximumTime - minimumTime) * frame < 0.22 || ends.size() < 2) {
            continue;
        }
        const int count = static_cast<int>(distinctHashes.size());
        double age = duration - static_cast<double>(*std::max_element(ends.begin(), ends.end())) * frame;
        age = std::max(0.0, age);
        ranked.push_back(Candidate{count, number, low, age, position});
    }

    if (ranked.empty()) {
        return std::nullopt;
    }
    std::sort(ranked.begin(), ranked.end(), [](const Candidate& left, const Candidate& right) {
        if (left.count != right.count) {
            return left.count > right.count;
        }
        if (left.number != right.number) {
            return left.number > right.number;
        }
        return left.delta > right.delta;
    });

    if (!continuation && config_.guardShortClips) {
        ranked.erase(
            std::remove_if(ranked.begin(), ranked.end(), [&](const Candidate& row) {
                const TrackInfo track = *TrackByNumber(row.number);
                const double length = track.duration;
                if (length <= 0.0 || row.count >= 2 * config_.minVotes) {
                    return false;
                }
                if (length < 3.0 && row.count < config_.minVotes + 2) {
                    return true;
                }
                return length >= 1.5 &&
                       row.position > length - std::max(0.5, 0.12 * length);
            }),
            ranked.end());
    }
    if (ranked.empty()) {
        return std::nullopt;
    }
    const int best = ranked[0].count;
    const int second = ranked.size() > 1 ? ranked[1].count : 0;
    int requiredVotes = config_.minVotes;
    if (continuation) {
        requiredVotes = std::max(3, config_.minVotes / 2);
    }
    if (!continuation && config_.adaptiveVotes) {
        const double length = TrackByNumber(ranked[0].number)->duration;
        if (length >= 4.0) {
            requiredVotes = std::max(4, config_.minVotes - 2);
        } else if (length >= 2.6) {
            requiredVotes = std::max(4, config_.minVotes - 1);
        }
    }
    if (best < requiredVotes ||
        (!continuation && best < config_.margin * static_cast<double>(std::max(1, second)))) {
        return std::nullopt;
    }

    const TrackInfo track = *TrackByNumber(ranked[0].number);
    MatchResult result;
    result.audioId = track.id;
    result.offsetSeconds = std::min(ranked[0].position, track.duration);
    result.confidence =
        std::min(1.0, static_cast<double>(best) / (2.0 * static_cast<double>(config_.minVotes)));
    result.matchedHashCount = best;
    result.runnerUp = second;
    result.evidenceAge = ranked[0].age;
    result.duration = track.duration;
    return result;
}

}  // namespace gtasubs::native

