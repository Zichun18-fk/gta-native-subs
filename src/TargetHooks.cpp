#include "TargetHooks.h"

#include "Common.h"
#include "Logger.h"

#include <MinHook.h>
#include <winsqlite/winsqlite3.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

namespace gtasubs {

namespace {

using LinePlayFn = std::uint64_t(__fastcall*)(std::uintptr_t line, std::uintptr_t params);

constexpr std::uintptr_t kTitleSizeOfImage = 0x0B06D000;
constexpr std::uintptr_t kSpeechLinePlayRva = 0x1AA9BB0;
constexpr std::uint8_t kSpeechLinePlayEntry[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55};

struct Cue {
    double begin = 0.0;
    double end = 0.0;
    std::string source;
    std::string chinese;
};

struct TrackEntry {
    Channel channel = Channel::Npc;
    std::string title;
    double duration = 0.0;
    std::vector<Cue> cues;
};

std::string LowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    const auto begin = std::find_if_not(value.begin(), value.end(),
                                        [](unsigned char ch) { return std::isspace(ch) != 0; });
    const auto end = std::find_if_not(value.rbegin(), value.rend(),
                                      [](unsigned char ch) { return std::isspace(ch) != 0; })
                         .base();
    if (begin >= end) {
        return {};
    }
    return std::string(begin, end);
}

std::string SafeStringAt(std::uintptr_t address, size_t limit = 256) {
    if (address == 0 || IsBadReadPtr(reinterpret_cast<const void*>(address), 1)) {
        return {};
    }
    std::string result;
    result.reserve(std::min<size_t>(limit, 64));
    for (size_t i = 0; i < limit; ++i) {
        const auto* pointer = reinterpret_cast<const unsigned char*>(address + i);
        if (IsBadReadPtr(pointer, 1)) {
            break;
        }
        const unsigned char value = *pointer;
        if (value == 0) {
            break;
        }
        result.push_back(value >= 0x20 && value < 0x7f ? static_cast<char>(value) : '?');
    }
    return result;
}

template <typename T>
T SafeValueAt(std::uintptr_t address, T fallback = {}) {
    if (address == 0 || IsBadReadPtr(reinterpret_cast<const void*>(address), sizeof(T))) {
        return fallback;
    }
    return *reinterpret_cast<const T*>(address);
}

Channel ParseChannel(const std::string& value) {
    if (value == "radio") {
        return Channel::Radio;
    }
    if (value == "music") {
        return Channel::Music;
    }
    if (value == "police") {
        return Channel::Police;
    }
    return Channel::Npc;
}

class EventIndex final {
public:
    ~EventIndex() {
        Close();
    }

    bool Load(const std::filesystem::path& path) {
        Close();
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error)) {
            return false;
        }

        const std::string utf8 = WideToUtf8(path.wstring());
        sqlite3* database = nullptr;
        const int openResult = sqlite3_open_v2(
            utf8.c_str(), &database, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
        if (openResult != SQLITE_OK || database == nullptr) {
            if (database != nullptr) {
                sqlite3_close(database);
            }
            Logger::Instance().Warn("Ignoring invalid event map: " + WideToUtf8(path.wstring()));
            return false;
        }

        sqlite3_stmt* statement = nullptr;
        if (sqlite3_prepare_v2(database, "SELECT count(*) FROM tracks", -1, &statement, nullptr) != SQLITE_OK ||
            sqlite3_step(statement) != SQLITE_ROW) {
            sqlite3_finalize(statement);
            sqlite3_close(database);
            Logger::Instance().Warn("Event map schema is invalid: " + WideToUtf8(path.wstring()));
            return false;
        }
        const int trackCount = sqlite3_column_int(statement, 0);
        sqlite3_finalize(statement);
        db_ = database;
        Logger::Instance().Info("Opened event map SQLite: " + std::to_string(trackCount) + " tracks");
        return trackCount > 0;
    }

    std::string Resolve(const std::string& context, const std::string& other) const {
        const std::string first = LowerAscii(context);
        const std::string second = LowerAscii(other);
        if (!first.empty() && !second.empty()) {
            if (const auto found = QueryId(
                    "SELECT audio_id FROM pairs WHERE key=? ORDER BY rank LIMIT 1",
                    first + "|" + second);
                !found.empty()) {
                return found;
            }
            if (const auto found = QueryId(
                    "SELECT audio_id FROM pairs WHERE key=? ORDER BY rank LIMIT 1",
                    second + "|" + first);
                !found.empty()) {
                return found;
            }
        }
        if (const auto found =
                QueryId("SELECT audio_id FROM keys WHERE key=? ORDER BY rank LIMIT 1", first);
            !found.empty()) {
            return found;
        }
        return QueryId("SELECT audio_id FROM keys WHERE key=? ORDER BY rank LIMIT 1", second);
    }

    std::optional<TrackEntry> Track(const std::string& id) const {
        std::scoped_lock lock(dbMutex_);
        if (db_ == nullptr || id.empty()) {
            return std::nullopt;
        }

        sqlite3_stmt* trackStatement = nullptr;
        constexpr const char* kTrackSql =
            "SELECT channel,title,duration FROM tracks WHERE audio_id=?";
        if (sqlite3_prepare_v2(db_, kTrackSql, -1, &trackStatement, nullptr) != SQLITE_OK) {
            return std::nullopt;
        }
        sqlite3_bind_text(trackStatement, 1, id.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(trackStatement) != SQLITE_ROW) {
            sqlite3_finalize(trackStatement);
            return std::nullopt;
        }

        TrackEntry entry;
        const auto* channel = sqlite3_column_text(trackStatement, 0);
        const auto* title = sqlite3_column_text(trackStatement, 1);
        entry.channel = ParseChannel(channel != nullptr ? reinterpret_cast<const char*>(channel) : "");
        entry.title = title != nullptr ? reinterpret_cast<const char*>(title) : "";
        entry.duration = sqlite3_column_double(trackStatement, 2);
        sqlite3_finalize(trackStatement);

        sqlite3_stmt* cueStatement = nullptr;
        constexpr const char* kCueSql =
            "SELECT a,b,src,zh FROM cues WHERE audio_id=? ORDER BY a";
        if (sqlite3_prepare_v2(db_, kCueSql, -1, &cueStatement, nullptr) != SQLITE_OK) {
            return std::nullopt;
        }
        sqlite3_bind_text(cueStatement, 1, id.c_str(), -1, SQLITE_TRANSIENT);
        while (sqlite3_step(cueStatement) == SQLITE_ROW) {
            Cue cue;
            cue.begin = sqlite3_column_double(cueStatement, 0);
            cue.end = sqlite3_column_double(cueStatement, 1);
            const auto* source = sqlite3_column_text(cueStatement, 2);
            const auto* chinese = sqlite3_column_text(cueStatement, 3);
            cue.source = source != nullptr ? reinterpret_cast<const char*>(source) : "";
            cue.chinese = chinese != nullptr ? reinterpret_cast<const char*>(chinese) : "";
            entry.cues.push_back(std::move(cue));
        }
        sqlite3_finalize(cueStatement);
        return entry.cues.empty() ? std::nullopt : std::optional<TrackEntry>(std::move(entry));
    }

private:
    void Close() {
        std::scoped_lock lock(dbMutex_);
        if (db_ != nullptr) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
    }

    std::string QueryId(const char* sql, const std::string& key) const {
        if (key.empty()) {
            return {};
        }
        std::scoped_lock lock(dbMutex_);
        if (db_ == nullptr) {
            return {};
        }
        sqlite3_stmt* statement = nullptr;
        if (sqlite3_prepare_v2(db_, sql, -1, &statement, nullptr) != SQLITE_OK) {
            return {};
        }
        sqlite3_bind_text(statement, 1, key.c_str(), -1, SQLITE_TRANSIENT);
        std::string result;
        if (sqlite3_step(statement) == SQLITE_ROW) {
            if (const auto* value = sqlite3_column_text(statement, 0); value != nullptr) {
                result = reinterpret_cast<const char*>(value);
            }
        }
        sqlite3_finalize(statement);
        return result;
    }

    mutable std::mutex dbMutex_;
    sqlite3* db_ = nullptr;
};

}  // namespace

struct TargetHooks::Impl {
    struct ActiveEvent {
        std::string trackId;
        int64_t startedUs = 0;
    };

    std::atomic<bool> stopRequested{false};
    std::thread worker;
    std::filesystem::path moduleDirectory;

    mutable std::mutex mutex;
    std::string status = "Hooks: disabled";
    ActiveEvent active;
    EventIndex index;

    std::uintptr_t titleBase = 0;
    bool hookCreated = false;
    LinePlayFn originalLinePlay = nullptr;

    void SetStatus(std::string next) {
        std::scoped_lock lock(mutex);
        if (status != next) {
            status = std::move(next);
            Logger::Instance().Info(status);
        }
    }

    std::string GetStatus() const {
        std::scoped_lock lock(mutex);
        return status;
    }

    static std::uintptr_t FindTitleModule() {
        const HANDLE process = GetCurrentProcess();
        std::vector<HMODULE> modules(1024);
        DWORD needed = 0;
        if (!EnumProcessModules(process, modules.data(), static_cast<DWORD>(modules.size() * sizeof(HMODULE)),
                                &needed)) {
            return 0;
        }
        const size_t count = std::min<size_t>(modules.size(), needed / sizeof(HMODULE));
        for (size_t i = 0; i < count; ++i) {
            MODULEINFO info{};
            if (!GetModuleInformation(process, modules[i], &info, sizeof(info))) {
                continue;
            }
            if (info.SizeOfImage != kTitleSizeOfImage) {
                continue;
            }
            wchar_t name[MAX_PATH]{};
            if (GetModuleBaseNameW(process, modules[i], name, MAX_PATH) == 0) {
                continue;
            }
            const bool titleImage =
                wcsncmp(name, L"clancy-image-", 13) == 0 ||
                wcsncmp(name, L"larp-image-", 11) == 0 ||
                wcsncmp(name, L"victory-image-", 14) == 0 ||
                wcsncmp(name, L"darner-image-", 13) == 0 ||
                wcsncmp(name, L"vodka-image-", 12) == 0;
            if (titleImage) {
                Logger::Instance().Info("Located title module: " + WideToUtf8(name));
                return reinterpret_cast<std::uintptr_t>(info.lpBaseOfDll);
            }
        }
        return 0;
    }

    static std::uint64_t __fastcall LinePlayDetour(std::uintptr_t line, std::uintptr_t params);

    void OnSpeechLine(std::uintptr_t line, std::uintptr_t params, std::uint64_t result) {
        const std::uintptr_t description = SafeValueAt<std::uintptr_t>(line + 48);
        const std::string context =
            description == 0 ? std::string() : SafeStringAt(SafeValueAt<std::uintptr_t>(description));
        const std::string other =
            description == 0 ? std::string() : SafeStringAt(SafeValueAt<std::uintptr_t>(description + 8));
        const std::uint32_t volumeType =
            description == 0 ? 0 : SafeValueAt<std::uint32_t>(description + 16);
        const std::uint32_t route = SafeValueAt<std::uint32_t>(params + 96);
        const std::uint8_t player = SafeValueAt<std::uint8_t>(params + 404);
        const std::uintptr_t sound = SafeValueAt<std::uintptr_t>(line + 24);
        const std::uint32_t soundState = SafeValueAt<std::uint32_t>(sound + 532, 6);
        const std::uintptr_t owner =
            sound != 0 && soundState != 6 ? SafeValueAt<std::uintptr_t>(sound + 456) : 0;

        Logger::Instance().Info(
            "Speech event context=\"" + context + "\" other=\"" + other + "\" volume_type=" +
            std::to_string(volumeType) + " route=0x" + [&] {
                char buffer[16]{};
                snprintf(buffer, sizeof(buffer), "%08X", route);
                return std::string(buffer);
            }() +
            " player=" + std::to_string(player) + " played=" + std::to_string(result & 0xff) +
            " sound=" + [&] {
                char buffer[32]{};
                snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(sound));
                return std::string(buffer);
            }() + " owner=" + [&] {
                char buffer[32]{};
                snprintf(buffer, sizeof(buffer), "0x%llX", static_cast<unsigned long long>(owner));
                return std::string(buffer);
            }());

        if ((result & 0xff) == 0 || owner == 0) {
            return;
        }
        const std::string trackId = index.Resolve(context, other);
        if (!trackId.empty() && index.Track(trackId).has_value()) {
            std::scoped_lock lock(mutex);
            active.trackId = trackId;
            active.startedUs = NowMicroseconds();
            Logger::Instance().Info("Speech event mapped to audio_id=" + trackId);
        }
    }

    bool InstallHook() {
        const std::uintptr_t address = titleBase + kSpeechLinePlayRva;
        if (IsBadReadPtr(reinterpret_cast<const void*>(address), sizeof(kSpeechLinePlayEntry)) ||
            memcmp(reinterpret_cast<const void*>(address), kSpeechLinePlayEntry,
                   sizeof(kSpeechLinePlayEntry)) != 0) {
            SetStatus("Hooks: title signature mismatch");
            return false;
        }

        const MH_STATUS initialized = MH_Initialize();
        if (initialized != MH_OK && initialized != MH_ERROR_ALREADY_INITIALIZED) {
            SetStatus("Hooks: MinHook initialize failed " + std::to_string(initialized));
            return false;
        }
        const MH_STATUS created =
            MH_CreateHook(reinterpret_cast<LPVOID>(address), reinterpret_cast<LPVOID>(&LinePlayDetour),
                          reinterpret_cast<LPVOID*>(&originalLinePlay));
        if (created != MH_OK) {
            SetStatus("Hooks: create failed " + std::to_string(created));
            return false;
        }
        const MH_STATUS enabled = MH_EnableHook(reinterpret_cast<LPVOID>(address));
        if (enabled != MH_OK) {
            MH_RemoveHook(reinterpret_cast<LPVOID>(address));
            SetStatus("Hooks: enable failed " + std::to_string(enabled));
            return false;
        }
        hookCreated = true;
        SetStatus("Hooks: speech line active");
        return true;
    }

    void WorkerLoop() {
        while (!stopRequested.load(std::memory_order_relaxed)) {
            const std::uintptr_t module = FindTitleModule();
            if (module != 0) {
                titleBase = module;
                Logger::Instance().Info("Located title image at 0x" + [&] {
                    char buffer[32]{};
                    snprintf(buffer, sizeof(buffer), "%llX", static_cast<unsigned long long>(module));
                    return std::string(buffer);
                }());
                const std::filesystem::path eventMap = moduleDirectory / "gtasubs-data" / "event-map.sqlite";
                if (index.Load(eventMap)) {
                    Logger::Instance().Info("Using event map: " + WideToUtf8(eventMap.wstring()));
                }
                InstallHook();
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }
};

namespace {

TargetHooks::Impl* g_instance = nullptr;

}  // namespace

std::uint64_t __fastcall TargetHooks::Impl::LinePlayDetour(std::uintptr_t line, std::uintptr_t params) {
    Impl* instance = g_instance;
    LinePlayFn original = instance != nullptr ? instance->originalLinePlay : nullptr;
    if (original == nullptr) {
        return 0;
    }
    const std::uint64_t result = original(line, params);
    if (instance != nullptr) {
        instance->OnSpeechLine(line, params, result);
    }
    return result;
}

TargetHooks::TargetHooks() : impl_(std::make_unique<Impl>()) {}

TargetHooks::~TargetHooks() {
    Stop();
}

void TargetHooks::Start(const std::filesystem::path& moduleDirectory, bool enabled) {
    Stop();
    impl_->moduleDirectory = moduleDirectory;
    impl_->stopRequested.store(false, std::memory_order_relaxed);
    if (!enabled) {
        impl_->SetStatus("Hooks: disabled");
        return;
    }
    g_instance = impl_.get();
    impl_->SetStatus("Hooks: waiting for title image");
    impl_->worker = std::thread([this] { impl_->WorkerLoop(); });
}

void TargetHooks::Stop() {
    if (!impl_) {
        return;
    }
    impl_->stopRequested.store(true, std::memory_order_relaxed);
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
    if (g_instance == impl_.get()) {
        g_instance = nullptr;
    }
    if (impl_->hookCreated && impl_->titleBase != 0) {
        const std::uintptr_t address = impl_->titleBase + kSpeechLinePlayRva;
        MH_DisableHook(reinterpret_cast<LPVOID>(address));
        MH_RemoveHook(reinterpret_cast<LPVOID>(address));
        impl_->hookCreated = false;
    }
}

std::optional<CaptionLine> TargetHooks::CurrentCaption() const {
    std::scoped_lock lock(impl_->mutex);
    if (impl_->active.trackId.empty()) {
        return std::nullopt;
    }

    const auto track = impl_->index.Track(impl_->active.trackId);
    if (!track || track->cues.empty()) {
        impl_->active = {};
        return std::nullopt;
    }

    const double elapsed =
        static_cast<double>(NowMicroseconds() - impl_->active.startedUs) / 1'000'000.0;
    if (elapsed > track->cues.back().end + 0.75) {
        impl_->active = {};
        return std::nullopt;
    }

    for (size_t i = 0; i < track->cues.size(); ++i) {
        const Cue& cue = track->cues[i];
        if (elapsed < cue.begin || elapsed >= cue.end) {
            continue;
        }
        CaptionLine line;
        line.channel = Channel::Npc;
        line.id = impl_->active.trackId;
        line.chinese = cue.chinese.empty() ? cue.source : cue.chinese;
        line.english = cue.source;
        line.song = track->title;
        line.untilUs = impl_->active.startedUs + static_cast<int64_t>((cue.end + 0.5) * 1'000'000.0);
        if (i > 0) {
            line.previous = CueText{track->cues[i - 1].chinese.empty() ? track->cues[i - 1].source
                                                                     : track->cues[i - 1].chinese,
                                    track->cues[i - 1].source};
        }
        if (i + 1 < track->cues.size()) {
            line.next = CueText{track->cues[i + 1].chinese.empty() ? track->cues[i + 1].source
                                                                  : track->cues[i + 1].chinese,
                                track->cues[i + 1].source};
        }
        return line;
    }
    return std::nullopt;
}

std::string TargetHooks::Status() const {
    return impl_->GetStatus();
}

}  // namespace gtasubs

