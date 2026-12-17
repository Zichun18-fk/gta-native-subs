#include "WaveAudioTracker.h"

#include "Common.h"
#include "Logger.h"

#include <winsqlite/winsqlite3.h>
#include <psapi.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace gtasubs {

namespace {

constexpr uintptr_t kTitleSizeOfImage = 0x0B06D000;
constexpr uintptr_t kWavePoolRva = 0x09AF29F8;
constexpr uintptr_t kActiveMaskRva = 0x09AEB630;
constexpr uintptr_t kCursorsRva = kActiveMaskRva + 0x23A8;
constexpr uintptr_t kBankPoolRva = 0x0A9246E8;
constexpr uint32_t kMaxWaveSlots = 1280;
constexpr uintptr_t kBankStride = 0x868;
constexpr uint32_t kStreamMask = 0x1FFFFFFF;
constexpr uint32_t kAdatMagic = 0x54414441;
constexpr uint32_t kSpeechFlags = 0xFF020001;
constexpr uint32_t kStemFlags = 0xFF250001;
constexpr int kDurationToleranceMs = 4;
constexpr size_t kMaxCandidatesPerSlot = 16;

struct WavePool {
    uintptr_t objects = 0;
    uint32_t capacity = 0;
    uint32_t stride = 0;
};

template <typename T>
bool SafeReadValue(uintptr_t address, T& value) {
    if (address == 0 || IsBadReadPtr(reinterpret_cast<const void*>(address), sizeof(T))) {
        return false;
    }
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
    return true;
}

bool SafeReadBytes(uintptr_t address, void* output, size_t size) {
    if (address == 0 || output == nullptr || size == 0 ||
        IsBadReadPtr(reinterpret_cast<const void*>(address), size)) {
        return false;
    }
    std::memcpy(output, reinterpret_cast<const void*>(address), size);
    return true;
}

uintptr_t FindTitleImageBase() {
    const HANDLE process = GetCurrentProcess();
    std::array<HMODULE, 1024> modules{};
    DWORD needed = 0;
    if (!EnumProcessModules(process, modules.data(),
                            static_cast<DWORD>(modules.size() * sizeof(HMODULE)), &needed)) {
        return 0;
    }
    const size_t count = std::min<size_t>(modules.size(), needed / sizeof(HMODULE));
    for (size_t index = 0; index < count; ++index) {
        MODULEINFO info{};
        if (!GetModuleInformation(process, modules[index], &info, sizeof(info)) ||
            info.SizeOfImage != kTitleSizeOfImage) {
            continue;
        }
        wchar_t name[MAX_PATH]{};
        if (GetModuleBaseNameW(process, modules[index], name, MAX_PATH) == 0) {
            continue;
        }
        const bool titleImage =
            wcsncmp(name, L"clancy-image-", 13) == 0 ||
            wcsncmp(name, L"larp-image-", 11) == 0 ||
            wcsncmp(name, L"victory-image-", 14) == 0 ||
            wcsncmp(name, L"darner-image-", 13) == 0 ||
            wcsncmp(name, L"vodka-image-", 12) == 0;
        if (titleImage) {
            return reinterpret_cast<uintptr_t>(info.lpBaseOfDll);
        }
    }
    return 0;
}

}  // namespace

struct WaveAudioTracker::Impl {
    std::filesystem::path mapPath;
    sqlite3* database = nullptr;
    sqlite3_stmt* stemQuery = nullptr;
    sqlite3_stmt* speechQuery = nullptr;
    std::atomic<bool> loaded{false};

    mutable std::mutex statusMutex;
    std::string status = "Wave: idle";

    uintptr_t titleBase = 0;
    int64_t nextTitleSearchUs = 0;

    ~Impl() {
        Shutdown();
    }

    void SetStatus(std::string next, bool log) {
        std::scoped_lock lock(statusMutex);
        const bool changed = status != next;
        status = std::move(next);
        if (changed && log) {
            Logger::Instance().Info(status);
        }
    }

    std::string Status() const {
        std::scoped_lock lock(statusMutex);
        return status;
    }

    bool Load(const std::filesystem::path& path, std::wstring& error) {
        Shutdown();
        mapPath = path;
        std::error_code fsError;
        if (!std::filesystem::is_regular_file(path, fsError)) {
            error = L"Wave map not found: " + path.wstring();
            SetStatus("Wave: map not found", false);
            return false;
        }
        const std::string utf8 = WideToUtf8(path.wstring());
        const int openResult = sqlite3_open_v2(
            utf8.c_str(), &database, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
        if (openResult != SQLITE_OK || database == nullptr) {
            const std::string detail =
                database != nullptr ? sqlite3_errmsg(database) : "open failed";
            if (database != nullptr) {
                sqlite3_close(database);
                database = nullptr;
            }
            error = L"Cannot open wave map: " + Utf8ToWide(detail);
            SetStatus("Wave: map open failed", false);
            return false;
        }
        sqlite3_busy_timeout(database, 250);
        const int stemResult = sqlite3_prepare_v2(
            database,
            "SELECT t.channel,t.audio_id FROM wave_tracks w "
            "JOIN tracks t ON t.id=w.track_id "
            "WHERE w.mode=0 AND w.stream_index=0 AND w.stream_id=? "
            "AND w.duration_ms BETWEEN ? AND ? LIMIT 16",
            -1, &stemQuery, nullptr);
        const int speechResult = sqlite3_prepare_v2(
            database,
            "SELECT t.channel,t.audio_id FROM wave_tracks w "
            "JOIN tracks t ON t.id=w.track_id "
            "WHERE w.mode=1 AND w.stream_index IN (?, -1) AND w.stream_id=? "
            "AND w.duration_ms BETWEEN ? AND ? LIMIT 16",
            -1, &speechQuery, nullptr);
        if (stemResult != SQLITE_OK || speechResult != SQLITE_OK) {
            error = L"Invalid wave map schema";
            Shutdown();
            SetStatus("Wave: invalid map schema", false);
            return false;
        }
        loaded.store(true, std::memory_order_relaxed);
        SetStatus("Wave: ready", true);
        return true;
    }

    void Shutdown() {
        loaded.store(false, std::memory_order_relaxed);
        if (stemQuery != nullptr) {
            sqlite3_finalize(stemQuery);
            stemQuery = nullptr;
        }
        if (speechQuery != nullptr) {
            sqlite3_finalize(speechQuery);
            speechQuery = nullptr;
        }
        if (database != nullptr) {
            sqlite3_close(database);
            database = nullptr;
        }
        titleBase = 0;
        nextTitleSearchUs = 0;
    }

    uintptr_t TitleBase() {
        if (titleBase != 0) {
            return titleBase;
        }
        const int64_t now = NowMicroseconds();
        if (now < nextTitleSearchUs) {
            return 0;
        }
        nextTitleSearchUs = now + 500'000;
        titleBase = FindTitleImageBase();
        if (titleBase != 0) {
            Logger::Instance().Info("Wave: located title image");
        }
        return titleBase;
    }

    std::vector<WaveSlotObservation> Poll() {
        std::vector<WaveSlotObservation> observations;
        if (!loaded.load(std::memory_order_relaxed) || database == nullptr) {
            return observations;
        }
        const uintptr_t base = TitleBase();
        if (base == 0) {
            return observations;
        }

        WavePool pool{};
        if (!SafeReadValue(base + kWavePoolRva, pool) || pool.objects == 0 ||
            pool.capacity == 0 || pool.capacity > kMaxWaveSlots ||
            pool.stride < 0xC0 || pool.stride > 0x10000) {
            return observations;
        }
        std::array<uint8_t, kMaxWaveSlots / 8> active{};
        const size_t maskBytes = (pool.capacity + 7) / 8;
        if (!SafeReadBytes(base + kActiveMaskRva, active.data(), maskBytes)) {
            return observations;
        }
        uintptr_t banks = 0;
        if (!SafeReadValue(base + kBankPoolRva, banks) || banks == 0) {
            return observations;
        }

        for (uint32_t slot = 0; slot < pool.capacity; ++slot) {
            if ((active[slot / 8] & (1u << (slot % 8))) == 0) {
                continue;
            }
            uint32_t cursor[4]{};
            if (!SafeReadBytes(base + kCursorsRva + static_cast<uintptr_t>(slot) * 16,
                               cursor, sizeof(cursor))) {
                continue;
            }
            const uint32_t totalSamples = cursor[0];
            const uint32_t currentSamples = cursor[1];
            const uint32_t format = cursor[3];
            const uint32_t rate = format & 0xFFFF;
            const uint32_t channels = (format >> 16) & 3;
            if ((format & (1u << 19)) == 0 || totalSamples == 0 ||
                totalSamples == 0xFFFFFFFF || currentSamples == 0xFFFFFFFF ||
                rate < 8000 || channels == 0 || channels > 2) {
                continue;
            }
            const uint64_t samplesPerSecond =
                static_cast<uint64_t>(rate) * static_cast<uint64_t>(channels);
            if (static_cast<uint64_t>(currentSamples) >
                static_cast<uint64_t>(totalSamples) + samplesPerSecond) {
                continue;
            }
            const int durationMs = static_cast<int>(
                std::llround(static_cast<double>(totalSamples) * 1000.0 /
                             static_cast<double>(samplesPerSecond)));
            int positionMs = static_cast<int>(
                std::llround(static_cast<double>(currentSamples) * 1000.0 /
                             static_cast<double>(samplesPerSecond)));
            if (durationMs <= 0) {
                continue;
            }
            positionMs = std::max(0, std::min(positionMs, durationMs));

            uint16_t pair[2]{};
            if (!SafeReadBytes(pool.objects + static_cast<uintptr_t>(slot) * pool.stride + 0x68,
                               pair, sizeof(pair))) {
                continue;
            }
            const uint32_t bankSlot = pair[0];
            const uint32_t streamIndex = pair[1];
            if (bankSlot > 0x7FFF || streamIndex == 0xFFFF) {
                continue;
            }
            uintptr_t resource = 0;
            if (!SafeReadValue(banks + static_cast<uintptr_t>(bankSlot) * kBankStride + 8,
                               resource) || resource == 0) {
                continue;
            }
            uintptr_t directory = 0;
            if (!SafeReadValue(resource + 0x30, directory) || directory == 0) {
                continue;
            }
            uint32_t header16[4]{};
            if (!SafeReadBytes(directory, header16, sizeof(header16)) ||
                header16[0] != kAdatMagic) {
                continue;
            }
            const uint32_t flags = header16[1];
            const uint32_t count = header16[2];
            uint32_t mode = 0;
            uint32_t streamId = 0;
            uint32_t queryIndex = 0;
            if (flags == kSpeechFlags) {
                if (streamIndex >= count) {
                    continue;
                }
                uint32_t entry = 0;
                if (!SafeReadValue(directory + 16 + static_cast<uintptr_t>(streamIndex) * 4,
                                   entry)) {
                    continue;
                }
                streamId = entry & kStreamMask;
                mode = 1;
                queryIndex = streamIndex;
            } else if (flags == kStemFlags) {
                uint32_t header[16]{};
                if (!SafeReadBytes(directory, header, sizeof(header)) ||
                    (header[3] != 64 && header[3] != 72) ||
                    (header[11] >> 24) != 0x48 || (header[13] >> 24) != 0x55) {
                    continue;
                }
                streamId = header[9] & kStreamMask;
                mode = 0;
                queryIndex = 0;
            } else {
                continue;
            }
            if (streamId == 0) {
                continue;
            }

            sqlite3_stmt* statement = mode == 0 ? stemQuery : speechQuery;
            if (statement == nullptr) {
                continue;
            }
            sqlite3_reset(statement);
            sqlite3_clear_bindings(statement);
            if (mode == 0) {
                sqlite3_bind_int64(statement, 1, static_cast<sqlite3_int64>(streamId));
                sqlite3_bind_int(statement, 2, durationMs - kDurationToleranceMs);
                sqlite3_bind_int(statement, 3, durationMs + kDurationToleranceMs);
            } else {
                sqlite3_bind_int(statement, 1, static_cast<int>(queryIndex));
                sqlite3_bind_int64(statement, 2, static_cast<sqlite3_int64>(streamId));
                sqlite3_bind_int(statement, 3, durationMs - kDurationToleranceMs);
                sqlite3_bind_int(statement, 4, durationMs + kDurationToleranceMs);
            }

            std::vector<WaveCandidate> candidates;
            while (candidates.size() < kMaxCandidatesPerSlot &&
                   sqlite3_step(statement) == SQLITE_ROW) {
                const auto* audioText =
                    reinterpret_cast<const char*>(sqlite3_column_text(statement, 1));
                const int channelCode = sqlite3_column_int(statement, 0);
                if (audioText == nullptr || channelCode < 0 ||
                    channelCode >= static_cast<int>(Channel::Count)) {
                    continue;
                }
                const Channel channel = static_cast<Channel>(channelCode);
                std::string audioId(audioText);
                bool duplicate = false;
                for (const auto& existing : candidates) {
                    if (existing.channel == channel && existing.audioId == audioId) {
                        duplicate = true;
                        break;
                    }
                }
                if (!duplicate) {
                    candidates.push_back(WaveCandidate{channel, std::move(audioId)});
                }
            }
            sqlite3_reset(statement);
            if (candidates.empty()) {
                continue;
            }
            observations.push_back(WaveSlotObservation{
                slot,
                static_cast<double>(positionMs) / 1000.0,
                static_cast<double>(durationMs) / 1000.0,
                std::move(candidates),
            });
        }
        return observations;
    }
};

WaveAudioTracker::WaveAudioTracker() : impl_(std::make_unique<Impl>()) {}

WaveAudioTracker::~WaveAudioTracker() {
    Shutdown();
}

bool WaveAudioTracker::Load(const std::filesystem::path& mapPath, std::wstring& error) {
    return impl_->Load(mapPath, error);
}

void WaveAudioTracker::Shutdown() {
    if (impl_) {
        impl_->Shutdown();
    }
}

bool WaveAudioTracker::Loaded() const {
    return impl_->loaded.load(std::memory_order_relaxed);
}

std::vector<WaveSlotObservation> WaveAudioTracker::Poll() {
    return impl_->Poll();
}

std::string WaveAudioTracker::Status() const {
    return impl_->Status();
}

}  // namespace gtasubs
