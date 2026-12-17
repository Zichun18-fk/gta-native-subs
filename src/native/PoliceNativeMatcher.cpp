#include "native/PoliceNativeMatcher.h"

#include "Common.h"

#include <nlohmann/json.hpp>
#include <winsqlite/winsqlite3.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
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

std::filesystem::path PostingPath(const std::filesystem::path& manifest, const char* suffix) {
    std::string name = manifest.filename().string();
    const std::string marker = ".index.json";
    if (name == "index.json") {
        return manifest.parent_path() / (suffix + 1);
    } else if (name.size() > marker.size() &&
        name.compare(name.size() - marker.size(), marker.size(), marker) == 0) {
        name.resize(name.size() - marker.size());
    } else {
        name = "unified.postings";
    }
    return manifest.parent_path() / (name + suffix);
}

}  // namespace

PoliceNativeMatcher::~PoliceNativeMatcher() {
    Close();
}

void PoliceNativeMatcher::Close() {
    counts_.Close();
    offsets_.Close();
    packed_.Close();
    templates_.Close();
    if (database_ != nullptr) {
        sqlite3_close(database_);
        database_ = nullptr;
    }
    referenceCache_.clear();
    referenceOrder_.clear();
    compat_ = nullptr;
}

bool PoliceNativeMatcher::Load(const GameSubCompat& compat,
                               const std::filesystem::path& database,
                               const std::filesystem::path& configPath,
                               const std::filesystem::path& indexManifest,
                               const std::filesystem::path& waveformManifest,
                               std::wstring& error) {
    Close();
    compat_ = &compat;
    if (!compat.loaded()) {
        error = L"GameSub compatibility library is not loaded";
        return false;
    }

    std::ifstream configInput(configPath, std::ios::binary);
    Json configJson;
    try {
        configInput >> configJson;
    } catch (const std::exception& exception) {
        error = L"Invalid police config: " + Utf8ToWide(exception.what());
        return false;
    }
    config_.rate = ReadInt(configJson, "rate", 11025);
    config_.density = ReadNumber(configJson, "density", 70.0);
    config_.window = ReadNumber(configJson, "window", 2.35);
    config_.interval = ReadNumber(configJson, "interval", 0.25);
    config_.warmup = ReadNumber(configJson, "warmup", 1.5);
    config_.minVotes = ReadInt(configJson, "min_votes", 9);
    config_.margin = ReadNumber(configJson, "margin", 1.55);
    config_.maxPostings = ReadInt(configJson, "max_postings", 1000);
    config_.fresh = ReadNumber(configJson, "fresh", 0.6);
    config_.coast = ReadNumber(configJson, "coast", 0.8);
    config_.silenceDb = ReadNumber(configJson, "silence_db", -65.0);
    config_.confirm = ReadInt(configJson, "confirm", 2);
    config_.jump = ReadNumber(configJson, "jump", 0.65);
    config_.slew = ReadNumber(configJson, "slew", 0.07);
    config_.trackMemory = ReadNumber(configJson, "track_memory", 2.0);

    std::ifstream metaInput(indexManifest, std::ios::binary);
    Json meta;
    try {
        metaInput >> meta;
    } catch (const std::exception& exception) {
        error = L"Invalid police postings manifest: " + Utf8ToWide(exception.what());
        return false;
    }
    if (meta.value("storage", std::string()) != "packed32" ||
        meta.value("cap", 0) != config_.maxPostings) {
        error = L"Police postings storage or cap mismatch";
        return false;
    }
    frameBits_ = meta.value("frame_bits", 0u);
    if (frameBits_ == 0 || frameBits_ > 31) {
        error = L"Invalid Police postings frame_bits";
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
        error = L"Police postings arrays have inconsistent sizes";
        return false;
    }

    const std::string databaseUtf8 = WideToUtf8(database.wstring());
    if (sqlite3_open_v2(databaseUtf8.c_str(), &database_,
                        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
        error = L"Cannot open Police track database";
        Close();
        return false;
    }
    if (!templates_.Load(waveformManifest, config_.rate, error)) {
        Close();
        return false;
    }
    verifier_ = WaveformVerifier(config_.rate);
    return true;
}

void PoliceNativeMatcher::AddAnalyzer(std::vector<QueryHash>& query,
                                      std::unordered_map<int32_t, size_t>& index,
                                      const std::vector<float>& samples, double density,
                                      int shift) const {
    if (static_cast<size_t>(shift) >= samples.size()) {
        return;
    }
    std::vector<float> slice(samples.begin() + shift, samples.end());
    const auto hashes = AnalyzeFingerprint(slice, *compat_, density);
    for (const auto& point : hashes) {
        auto [iterator, inserted] = index.emplace(point.hash, query.size());
        if (inserted) {
            query.push_back(QueryHash{point.hash, {}, {}});
        }
        QueryHash& entry = query[iterator->second];
        if (entry.seen.insert(point.time).second) {
            entry.times.push_back(point.time);
        }
    }
}

std::optional<TrackInfo> PoliceNativeMatcher::TrackByNumber(int number) const {
    std::scoped_lock lock(dbMutex_);
    if (database_ == nullptr) {
        return std::nullopt;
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
        TrackInfo track;
        track.number = sqlite3_column_int(statement, 0);
        const auto* id = sqlite3_column_text(statement, 1);
        const auto* title = sqlite3_column_text(statement, 2);
        track.id = id != nullptr ? reinterpret_cast<const char*>(id) : "";
        track.title = title != nullptr ? reinterpret_cast<const char*>(title) : "";
        track.duration = sqlite3_column_double(statement, 3);
        result = std::move(track);
    }
    sqlite3_finalize(statement);
    return result;
}

std::optional<std::string> PoliceNativeMatcher::PublicIdFor(int number) const {
    std::scoped_lock lock(dbMutex_);
    if (database_ == nullptr) {
        return std::nullopt;
    }
    sqlite3_stmt* statement = nullptr;
    if (sqlite3_prepare_v2(database_,
                           "SELECT canonical_source_id FROM reference_sources WHERE n=?", -1,
                           &statement, nullptr) != SQLITE_OK) {
        return std::nullopt;
    }
    sqlite3_bind_int(statement, 1, number);
    std::optional<std::string> result;
    if (sqlite3_step(statement) == SQLITE_ROW) {
        if (const auto* value = sqlite3_column_text(statement, 0); value != nullptr) {
            result = reinterpret_cast<const char*>(value);
        }
    }
    sqlite3_finalize(statement);
    return result;
}

std::vector<PoliceNativeMatcher::Candidate> PoliceNativeMatcher::FindCandidates(
    std::vector<QueryHash>& query, double duration) const {
    std::vector<Candidate> candidates;
    if (query.empty()) {
        return candidates;
    }
    std::vector<int64_t> hashes;
    std::vector<uint64_t> starts{0};
    std::vector<int64_t> times;
    hashes.reserve(query.size());
    for (auto& entry : query) {
        hashes.push_back(entry.hash);
        std::sort(entry.times.begin(), entry.times.end());
        for (int32_t time : entry.times) {
            times.push_back(time);
        }
        starts.push_back(times.size());
    }

    std::vector<GameSubCompat::CandidateHits> hits;
    if (!compat_->TargetCandidates(
            counts_.data(), counts_.width(), counts_.size(), offsets_.data(), offsets_.width(),
            offsets_.size(), packed_.data(), packed_.size(), frameBits_, cap_, hashes.data(),
            starts.data(), hashes.size(), times.data(), times.size(), 6, 256, hits)) {
        return candidates;
    }

    const double frame = 256.0 / config_.rate;
    std::vector<double> weights;
    weights.reserve(hashes.size());
    const double logCap = std::log1p(static_cast<double>(cap_));
    for (int64_t hash : hashes) {
        const uint64_t count =
            hash >= 0 && static_cast<uint64_t>(hash) < counts_.size() ? counts_.Value(hash) : 0;
        weights.push_back(1.0 + std::log1p(static_cast<double>(cap_) /
                                         (1.0 + static_cast<double>(count))) /
                                    logCap);
    }
    std::unordered_map<int64_t, double> weightByHash;
    for (size_t i = 0; i < hashes.size(); ++i) {
        weightByHash.emplace(hashes[i], static_cast<double>(weights[i]));
    }

    std::vector<std::pair<int, int64_t>> seenCenters;
    for (const auto& centerHits : hits) {
        const int number = static_cast<int>(centerHits.center >> 32);
        const int64_t delta =
            static_cast<int64_t>(centerHits.center & 0xffffffffULL) - (1LL << 31);
        if (std::any_of(seenCenters.begin(), seenCenters.end(), [&](const auto& existing) {
                return existing.first == number && std::llabs(existing.second - delta) <= 4;
            })) {
            continue;
        }
        std::unordered_set<int64_t> unique;
        std::unordered_set<int64_t> ends;
        int64_t minimumTime = std::numeric_limits<int64_t>::max();
        int64_t maximumTime = std::numeric_limits<int64_t>::min();
        for (const auto& [hash, queryTime] : centerHits.hits) {
            unique.insert(hash);
            minimumTime = std::min(minimumTime, queryTime);
            maximumTime = std::max(maximumTime, queryTime);
            const int64_t end = queryTime + (hash & 63);
            if (static_cast<double>(end) * frame >= duration - config_.fresh) {
                ends.insert(end);
            }
        }
        if (unique.size() < 6 || ends.size() < 2 ||
            static_cast<double>(maximumTime - minimumTime) * frame < 0.5) {
            continue;
        }
        seenCenters.emplace_back(number, delta);
        const auto track = TrackByNumber(number);
        if (!track) {
            continue;
        }
        const double position = static_cast<double>(delta) * frame + duration;
        if (position < 0.0 || position > track->duration + 0.12) {
            continue;
        }
        const auto publicId = PublicIdFor(number);
        if (!publicId) {
            continue;
        }
        double score = 0.0;
        for (int64_t hash : unique) {
            score += weightByHash[hash];
        }
        const double age =
            std::max(0.0, duration - static_cast<double>(*std::max_element(ends.begin(), ends.end())) *
                                      frame);
        candidates.push_back(Candidate{number, static_cast<int>(unique.size()), score, position,
                                       age, *publicId, track->duration});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& left, const Candidate& right) {
        if (left.score != right.score) {
            return left.score > right.score;
        }
        return left.count > right.count;
    });

    std::unordered_set<std::string> publicIds;
    for (const Candidate& candidate : candidates) {
        if (publicIds.size() < 3) {
            publicIds.insert(candidate.publicId);
        }
    }
    std::vector<Candidate> limited;
    for (const Candidate& candidate : candidates) {
        if (publicIds.contains(candidate.publicId) && limited.size() < 6) {
            limited.push_back(candidate);
        }
    }
    return limited;
}

const std::vector<float>* PoliceNativeMatcher::ReferenceFor(int number, double duration) const {
    std::scoped_lock lock(cacheMutex_);
    const auto found = referenceCache_.find(number);
    if (found != referenceCache_.end()) {
        return &found->second;
    }
    std::vector<float> reference;
    std::wstring error;
    if (!templates_.Decode(number, duration, reference, error)) {
        return nullptr;
    }
    if (referenceCache_.size() >= 16) {
        const int oldest = referenceOrder_.front();
        referenceOrder_.erase(referenceOrder_.begin());
        referenceCache_.erase(oldest);
    }
    auto [iterator, inserted] = referenceCache_.emplace(number, std::move(reference));
    referenceOrder_.push_back(number);
    return &iterator->second;
}

std::optional<PoliceMatch> PoliceNativeMatcher::VerifyCandidates(
    const std::vector<float>& samples, const std::vector<Candidate>& candidates) const {
    if (candidates.empty()) {
        return std::nullopt;
    }
    const std::vector<double> filteredQuery = verifier_.Filter(samples);
    struct Verified {
        Candidate candidate;
        WaveformVerifyResult verification;
    };
    std::vector<Verified> verified;
    for (const Candidate& candidate : candidates) {
        const auto* reference = ReferenceFor(candidate.number, candidate.duration);
        if (reference == nullptr) {
            continue;
        }
        const auto result =
            verifier_.Verify(samples, *reference, candidate.position, &filteredQuery);
        if (result && (!result->shortReference || candidate.count >= config_.minVotes)) {
            verified.push_back(Verified{candidate, *result});
        }
    }
    if (verified.empty()) {
        return std::nullopt;
    }
    std::sort(verified.begin(), verified.end(), [](const Verified& left, const Verified& right) {
        if (left.candidate.score != right.candidate.score) {
            return left.candidate.score > right.candidate.score;
        }
        if (left.candidate.count != right.candidate.count) {
            return left.candidate.count > right.candidate.count;
        }
        return left.verification.correlation > right.verification.correlation;
    });

    std::vector<Verified> grouped;
    for (const Verified& item : verified) {
        const bool duplicate = std::any_of(grouped.begin(), grouped.end(), [&](const Verified& other) {
            return other.candidate.publicId == item.candidate.publicId &&
                   std::abs(other.verification.position - item.verification.position) <= 0.24;
        });
        if (!duplicate) {
            grouped.push_back(item);
        }
    }
    if (grouped.empty()) {
        return std::nullopt;
    }
    const Verified& best = grouped[0];
    const Verified* runner = grouped.size() > 1 ? &grouped[1] : nullptr;
    if (runner != nullptr && best.candidate.score < config_.margin * runner->candidate.score) {
        return std::nullopt;
    }
    PoliceMatch match;
    match.publicId = best.candidate.publicId;
    match.offsetSeconds =
        std::min(best.verification.position, best.candidate.duration);
    match.confidence = std::min(1.0, 2.0 * best.verification.correlation);
    match.matchedHashCount = best.candidate.count;
    match.runnerUp = runner != nullptr ? runner->candidate.count : 0;
    match.evidenceAge = best.candidate.age;
    match.duration = best.candidate.duration;
    return match;
}

std::optional<PoliceMatch> PoliceNativeMatcher::MatchWindow(
    const std::vector<float>& samples) const {
    if (compat_ == nullptr || samples.size() < static_cast<size_t>(config_.rate * config_.warmup)) {
        return std::nullopt;
    }
    std::vector<QueryHash> query;
    std::unordered_map<int32_t, size_t> queryIndex;
    AddAnalyzer(query, queryIndex, samples, config_.density, 0);
    AddAnalyzer(query, queryIndex, samples, config_.density, 128);
    const double duration = static_cast<double>(samples.size()) / config_.rate;
    auto candidates = FindCandidates(query, duration);
    if (auto match = VerifyCandidates(samples, candidates)) {
        return match;
    }

    AddAnalyzer(query, queryIndex, samples, config_.density, 64);
    AddAnalyzer(query, queryIndex, samples, config_.density, 192);
    AddAnalyzer(query, queryIndex, samples, 140.0, 0);
    AddAnalyzer(query, queryIndex, samples, 140.0, 128);
    candidates = FindCandidates(query, duration);
    return VerifyCandidates(samples, candidates);
}

}  // namespace gtasubs::native

