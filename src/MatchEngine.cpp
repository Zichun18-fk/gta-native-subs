#include "MatchEngine.h"

#include "Common.h"
#include "Logger.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace gtasubs {

namespace {

using Json = nlohmann::json;

struct UniqueHandle {
    HANDLE value = nullptr;

    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : value(handle) {}
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    UniqueHandle(UniqueHandle&& other) noexcept : value(other.value) {
        other.value = nullptr;
    }
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            Close();
            value = other.value;
            other.value = nullptr;
        }
        return *this;
    }
    ~UniqueHandle() {
        Close();
    }

    void Close() {
        if (value != nullptr && value != INVALID_HANDLE_VALUE) {
            CloseHandle(value);
        }
        value = nullptr;
    }

    explicit operator bool() const {
        return value != nullptr && value != INVALID_HANDLE_VALUE;
    }
};

constexpr uint32_t kFrameMagic = 0x52534156u;
constexpr int32_t kFrameConfig = 1;
constexpr int32_t kFrameAudio = 3;
constexpr int32_t kFrameQuit = 4;
constexpr int32_t kFrameGap = 5;
constexpr int64_t kRadioHoldUs = 2'000'000;
constexpr int64_t kRadioFadeUs = 300'000;

#pragma pack(push, 1)
struct FrameHeader {
    uint32_t magic;
    int32_t kind;
    uint64_t sequence;
    int64_t pts;
    int32_t length;
    uint32_t reserved;
};
#pragma pack(pop)
static_assert(sizeof(FrameHeader) == 32);

struct OutboundFrame {
    int32_t kind = 0;
    int64_t pts = 0;
    std::vector<uint8_t> payload;
};

std::wstring QuoteArgument(const std::wstring& value) {
    if (value.empty()) {
        return L"\"\"";
    }
    if (value.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return value;
    }

    std::wstring result;
    result.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t ch : value) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(L'"');
            backslashes = 0;
        } else {
            result.append(backslashes, L'\\');
            backslashes = 0;
            result.push_back(ch);
        }
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'"');
    return result;
}

std::string GetString(const Json& object, std::initializer_list<const char*> keys) {
    if (!object.is_object()) {
        return {};
    }
    for (const char* key : keys) {
        const auto iterator = object.find(key);
        if (iterator != object.end() && iterator->is_string()) {
            return iterator->get<std::string>();
        }
    }
    return {};
}

bool GetInt64(const Json& object, const char* key, int64_t& value) {
    if (!object.is_object()) {
        return false;
    }
    const auto iterator = object.find(key);
    if (iterator == object.end() || !iterator->is_number()) {
        return false;
    }
    value = iterator->get<int64_t>();
    return true;
}

bool GetInt(const Json& object, const char* key, int& value) {
    if (!object.is_object()) {
        return false;
    }
    const auto iterator = object.find(key);
    if (iterator == object.end() || !iterator->is_number()) {
        return false;
    }
    value = iterator->get<int>();
    return true;
}

bool GetBool(const Json& object, const char* key, bool fallback = false) {
    if (!object.is_object()) {
        return fallback;
    }
    const auto iterator = object.find(key);
    if (iterator == object.end() || !iterator->is_boolean()) {
        return fallback;
    }
    return iterator->get<bool>();
}

std::optional<Channel> ParseChannel(std::string name) {
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    if (name == "npc") {
        return Channel::Npc;
    }
    if (name == "radio" || name == "podcast") {
        return Channel::Radio;
    }
    if (name == "police" || name == "police_unified") {
        return Channel::Police;
    }
    if (name == "music") {
        return Channel::Music;
    }
    return std::nullopt;
}

std::optional<CueText> ParseCueText(const Json& object, const char* chineseKey, const char* englishKey) {
    const std::string chinese = GetString(object, {chineseKey});
    if (chinese.empty()) {
        return std::nullopt;
    }
    return CueText{chinese, GetString(object, {englishKey})};
}

const char* ChannelName(Channel channel) {
    switch (channel) {
        case Channel::Npc:
            return "npc";
        case Channel::Radio:
            return "radio";
        case Channel::Police:
            return "police";
        case Channel::Music:
            return "music";
        default:
            return "unknown";
    }
}

}  // namespace

struct MatchEngine::Impl {
    std::filesystem::path engineRoot;
    std::filesystem::path engineDirectory;
    std::filesystem::path manifestPath;
    SourceConfig sources;

    UniqueHandle process;
    DWORD processId = 0;
    UniqueHandle stdinWrite;
    UniqueHandle stdoutRead;
    UniqueHandle stderrRead;

    std::thread writerThread;
    std::thread stdoutThread;
    std::thread stderrThread;

    std::mutex queueMutex;
    std::condition_variable queueReady;
    std::deque<OutboundFrame> queue;
    bool writerStopped = false;
    bool gapPending = false;
    size_t digitalSilenceSamples = 0;

    std::atomic<bool> started{false};
    std::atomic<bool> stopping{false};

    mutable std::mutex snapshotMutex;
    CaptionSnapshot snapshot;

    mutable std::mutex statusMutex;
    std::string status = "GameSub: idle";
    int expectedResources = 0;
    int loadedResources = 0;

    void SetStatus(std::string next) {
        std::scoped_lock lock(statusMutex);
        if (status != next) {
            status = std::move(next);
            Logger::Instance().Info(status);
        }
    }

    bool BuildManifest(const Config& config, std::wstring& error) {
        const std::filesystem::path resourcesPath = engineDirectory / "resources.json";
        std::ifstream input(resourcesPath, std::ios::binary);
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
            error = L"Unsupported GameSub resources.json format";
            return false;
        }

        int enabledCount = 0;
        const std::filesystem::path coverage =
            engineRoot / "data" / "coverage" / "subtitles.zh-Hans.sqlite";
        std::error_code fsError;
        const bool hasCoverage = std::filesystem::is_regular_file(coverage, fsError);

        for (auto& item : root["resources"]) {
            if (!item.is_object()) {
                continue;
            }
            const std::string id = item.value("id", std::string());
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
            item["enabled"] = enabled;
            if (enabled) {
                ++enabledCount;
                if (mapped == "npc" && hasCoverage) {
                    item["subtitles"] = WideToUtf8(coverage.wstring());
                }
            }
        }

        if (enabledCount == 0) {
            error = L"At least one subtitle source must be enabled";
            return false;
        }

        expectedResources = enabledCount;
        const std::filesystem::path temporary = engineDirectory / "resources.gtasubsmod.json.tmp";
        manifestPath = engineDirectory / "resources.gtasubsmod.json";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output) {
                error = L"Cannot write GameSub mod manifest";
                return false;
            }
            const std::string text = root.dump(2) + "\n";
            output.write(text.data(), static_cast<std::streamsize>(text.size()));
        }

        std::filesystem::remove(manifestPath, fsError);
        std::filesystem::rename(temporary, manifestPath, fsError);
        if (fsError) {
            error = L"Cannot replace GameSub mod manifest: " + Utf8ToWide(fsError.message());
            return false;
        }
        return true;
    }

    bool SpawnWorker(std::wstring& error) {
        const std::filesystem::path python = engineDirectory / "runtime" / "python.exe";
        const std::filesystem::path bridge = engineRoot / "Bridge" / "worker.py";
        const std::filesystem::path workingDirectory = engineDirectory / "app";

        if (!std::filesystem::is_regular_file(python) || !std::filesystem::is_regular_file(bridge) ||
            !std::filesystem::is_directory(workingDirectory)) {
            error = L"GameSub runtime, worker.py, or app directory is missing";
            return false;
        }

        SECURITY_ATTRIBUTES security{};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;

        UniqueHandle stdinRead;
        UniqueHandle stdoutWrite;
        UniqueHandle stderrWrite;
        if (!CreatePipe(&stdinRead.value, &stdinWrite.value, &security, 0) ||
            !CreatePipe(&stdoutRead.value, &stdoutWrite.value, &security, 0) ||
            !CreatePipe(&stderrRead.value, &stderrWrite.value, &security, 0)) {
            error = L"CreatePipe failed: " + Utf8ToWide(FormatWindowsError(GetLastError()));
            return false;
        }

        SetHandleInformation(stdinWrite.value, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(stdoutRead.value, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(stderrRead.value, HANDLE_FLAG_INHERIT, 0);

        std::wstring commandLine = QuoteArgument(python.wstring()) + L" -X utf8 -u -B " +
                                   QuoteArgument(bridge.wstring()) + L" " +
                                   QuoteArgument(engineDirectory.wstring()) + L" " +
                                   QuoteArgument(manifestPath.wstring());
        std::vector<wchar_t> commandBuffer(commandLine.begin(), commandLine.end());
        commandBuffer.push_back(L'\0');

        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = stdinRead.value;
        startup.hStdOutput = stdoutWrite.value;
        startup.hStdError = stderrWrite.value;

        PROCESS_INFORMATION processInfo{};
        const BOOL created = CreateProcessW(
            nullptr, commandBuffer.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
            workingDirectory.c_str(), &startup, &processInfo);
        if (!created) {
            error = L"CreateProcessW failed: " + Utf8ToWide(FormatWindowsError(GetLastError()));
            return false;
        }

        processId = processInfo.dwProcessId;
        process.value = processInfo.hProcess;
        CloseHandle(processInfo.hThread);
        SetPriorityClass(process.value, BELOW_NORMAL_PRIORITY_CLASS);

        stdinRead.Close();
        stdoutWrite.Close();
        stderrWrite.Close();
        this->stdinWrite = std::move(stdinWrite);
        this->stdoutRead = std::move(stdoutRead);
        this->stderrRead = std::move(stderrRead);
        return true;
    }

    void QueueConfig(int offsetMs) {
        const Json config = {
            {"protocol", 2},
            {"sample_rate", 11025},
            {"channels", 1},
            {"channel_mask", 4},
            {"sample_format", "f32le"},
            {"npc_mode", "precision"},
            {"offset_ms", offsetMs},
        };
        const std::string text = config.dump();
        OutboundFrame frame;
        frame.kind = kFrameConfig;
        frame.pts = NowMicroseconds();
        frame.payload.assign(text.begin(), text.end());
        {
            std::scoped_lock lock(queueMutex);
            queue.push_back(std::move(frame));
        }
        queueReady.notify_one();
    }

    void WriterLoop() {
        for (;;) {
            OutboundFrame frame;
            {
                std::unique_lock lock(queueMutex);
                queueReady.wait(lock, [&] { return writerStopped || !queue.empty(); });
                if (queue.empty()) {
                    if (writerStopped) {
                        break;
                    }
                    continue;
                }
                frame = std::move(queue.front());
                queue.pop_front();
            }

            FrameHeader header{};
            header.magic = kFrameMagic;
            header.kind = frame.kind;
            header.sequence = 1;
            header.pts = frame.pts;
            header.length = static_cast<int32_t>(frame.payload.size());
            header.reserved = 0;

            if (!WriteAll(stdinWrite.value, &header, sizeof(header)) ||
                (!frame.payload.empty() &&
                 !WriteAll(stdinWrite.value, frame.payload.data(), frame.payload.size()))) {
                if (!stopping.load(std::memory_order_relaxed)) {
                    SetStatus("GameSub: pipe write failed");
                }
                break;
            }

            if (frame.kind == kFrameQuit) {
                break;
            }
        }
    }

    void ReadLines(HANDLE handle, const std::function<void(const std::string&)>& onLine) {
        std::string pending;
        char buffer[4096];
        for (;;) {
            DWORD read = 0;
            if (!ReadFile(handle, buffer, sizeof(buffer), &read, nullptr) || read == 0) {
                break;
            }
            pending.append(buffer, buffer + read);
            size_t start = 0;
            for (size_t i = 0; i < pending.size(); ++i) {
                if (pending[i] != '\n') {
                    continue;
                }
                size_t end = i;
                if (end > start && pending[end - 1] == '\r') {
                    --end;
                }
                onLine(pending.substr(start, end - start));
                start = i + 1;
            }
            pending.erase(0, start);
        }
        if (!pending.empty()) {
            onLine(pending);
        }
    }

    std::optional<CaptionLine> ParseSingleCaption(const Json& object, bool bundled, int64_t now);
    void HandleCaptionEvent(const Json& root, int64_t now);
    void HandleMusicEvent(const Json& root, int64_t now);
    void HandleOutputLine(const std::string& line);

    void StartReaderThreads() {
        stdoutThread = std::thread([this] {
            ReadLines(stdoutRead.value, [this](const std::string& line) { HandleOutputLine(line); });
            if (!stopping.load(std::memory_order_relaxed)) {
                SetStatus("GameSub: worker exited");
            }
        });

        stderrThread = std::thread([this] {
            ReadLines(stderrRead.value, [this](const std::string& line) {
                if (!line.empty()) {
                    Logger::Instance().Warn("GameSub stderr: " + line);
                }
            });
        });
    }
};

std::optional<CaptionLine> MatchEngine::Impl::ParseSingleCaption(const Json& object, bool bundled,
                                                                  int64_t now) {
    (void)now;
    if (!object.is_object()) {
        return std::nullopt;
    }

    const std::string id = GetString(object, {"audio_id"});
    if (id.empty() || id.find("npc-prediction:") != std::string::npos) {
        return std::nullopt;
    }

    std::string channelName = GetString(object, {"channel"});
    if (channelName.empty()) {
        channelName = GetString(object, {"source_kind"});
    }
    const auto channel = ParseChannel(channelName);
    if (!channel || *channel == Channel::Music) {
        return std::nullopt;
    }

    if (*channel == Channel::Npc) {
        if (!id.empty() && (id[0] == '[' || id[0] == '{')) {
            return std::nullopt;
        }
        if (!object.contains("conversation") || !object["conversation"].is_object()) {
            return std::nullopt;
        }
        const auto& conversation = object["conversation"];
        const std::string mode = GetString(conversation, {"mode"});
        const std::string anchor = GetString(conversation, {"anchor_audio_id"});
        if ((mode != "matched" && mode != "context") || anchor != id) {
            return std::nullopt;
        }
        if (conversation.contains("clarity") && conversation["clarity"].is_object() &&
            conversation["clarity"].contains("accepted") &&
            conversation["clarity"]["accepted"].is_boolean() &&
            !conversation["clarity"]["accepted"].get<bool>()) {
            return std::nullopt;
        }
        if (conversation.contains("audibility") && conversation["audibility"].is_object() &&
            conversation["audibility"].contains("accepted") &&
            conversation["audibility"]["accepted"].is_boolean() &&
            !conversation["audibility"]["accepted"].get<bool>()) {
            return std::nullopt;
        }
    }

    const std::string chinese =
        GetString(object, bundled ? std::initializer_list<const char*>{"translated_text"}
                                 : std::initializer_list<const char*>{"translation", "translated_text"});
    const std::string english =
        GetString(object, bundled ? std::initializer_list<const char*>{"source_text"}
                                 : std::initializer_list<const char*>{"source", "source_text"});
    if (chinese.empty()) {
        return std::nullopt;
    }

    int64_t until = 0;
    if (!GetInt64(object, "valid_until_us", until)) {
        return std::nullopt;
    }

    CaptionLine line;
    line.channel = *channel;
    line.id = id;
    line.chinese = chinese;
    line.english = english;
    line.untilUs = until;

    if (*channel == Channel::Radio) {
        int64_t match = 0;
        if (!GetInt64(object, "radio_match_us", match) || match < 0) {
            return std::nullopt;
        }
        line.fadeAtUs = match + kRadioHoldUs;
        line.untilUs = std::min(until, line.fadeAtUs + kRadioFadeUs);
    }

    line.previous =
        ParseCueText(object, "previous_translated_text", "previous_source_text");
    line.next = ParseCueText(object, "next_translated_text", "next_source_text");
    return line;
}

void MatchEngine::Impl::HandleCaptionEvent(const Json& root, int64_t now) {
    const std::string reason = GetString(root, {"reason"});
    std::scoped_lock lock(snapshotMutex);

    if (reason == "lost") {
        snapshot.At(Channel::Npc).reset();
        snapshot.At(Channel::Radio).reset();
        snapshot.At(Channel::Police).reset();
        return;
    }
    if (!reason.empty() && reason != "update") {
        snapshot.At(Channel::Npc).reset();
        snapshot.At(Channel::Radio).reset();
        snapshot.At(Channel::Police).reset();
        return;
    }

    if (root.contains("channels") && root["channels"].is_array()) {
        for (const auto& channelObject : root["channels"]) {
            auto line = ParseSingleCaption(channelObject, true, now);
            if (line) {
                snapshot.At(line->channel) = std::move(line);
            }
        }
    } else {
        auto line = ParseSingleCaption(root, false, now);
        if (line) {
            snapshot.At(line->channel) = std::move(line);
        }
    }
}

void MatchEngine::Impl::HandleMusicEvent(const Json& root, int64_t now) {
    (void)now;
    const std::string reason = GetString(root, {"reason"});
    std::scoped_lock lock(snapshotMutex);
    if (reason == "lost" || !root.contains("music") || !root["music"].is_object()) {
        snapshot.At(Channel::Music).reset();
        return;
    }

    const auto& song = root["music"];
    int64_t until = 0;
    int64_t match = 0;
    int currentIndex = -1;
    if (!GetInt64(song, "valid_until_us", until) || !GetInt64(song, "music_match_us", match) ||
        match < 0 || !GetInt(song, "current_index", currentIndex)) {
        return;
    }

    const std::string audioId = GetString(song, {"audio_id"});
    const std::string title = GetString(song, {"title"});
    const std::string artist = GetString(song, {"artist"});
    if (audioId.empty() || title.empty() || !song.contains("cues") || !song["cues"].is_array()) {
        return;
    }

    std::string description = title;
    if (!artist.empty()) {
        description += " · " + artist;
    }

    CaptionLine line;
    line.channel = Channel::Music;
    line.id = audioId;
    line.song = description;
    line.untilUs = std::min(until, match + kRadioHoldUs + kRadioFadeUs);
    line.fadeAtUs = match + kRadioHoldUs;

    const bool instrumental = GetBool(song, "instrumental", false);
    if (currentIndex < 0 || instrumental) {
        line.chinese = description;
        snapshot.At(Channel::Music) = std::move(line);
        return;
    }

    bool found = false;
    for (const auto& cue : song["cues"]) {
        if (!cue.is_object()) {
            continue;
        }
        int index = -1;
        if (!GetInt(cue, "index", index) || index < 0) {
            continue;
        }

        const std::string original = GetString(cue, {"original"});
        std::string translated = GetString(cue, {"translation"});
        if (translated.empty()) {
            translated = original;
        }
        if (translated.empty()) {
            continue;
        }
        if (index == currentIndex - 1) {
            line.previous = CueText{translated, original};
        } else if (index == currentIndex + 1) {
            line.next = CueText{translated, original};
        } else if (index == currentIndex) {
            line.chinese = translated;
            line.english = original;
            found = true;
        }
    }

    if (!found) {
        return;
    }
    snapshot.At(Channel::Music) = std::move(line);
}

void MatchEngine::Impl::HandleOutputLine(const std::string& line) {
    if (line.empty()) {
        return;
    }

    Json root = Json::parse(line, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        Logger::Instance().Warn("Unparsed GameSub output: " + line);
        return;
    }

    const std::string event = GetString(root, {"event"});
    if (event == "resource_status") {
        int loaded = 0;
        GetInt(root, "loaded", loaded);
        loadedResources = loaded;
        if (root.contains("issues") && root["issues"].is_array() && !root["issues"].empty()) {
            SetStatus("GameSub: resource issue");
        } else if (loadedResources >= expectedResources) {
            SetStatus("GameSub: ready (" + std::to_string(loadedResources) + "/" +
                      std::to_string(expectedResources) + ")");
        } else {
            SetStatus("GameSub: loading (" + std::to_string(loadedResources) + "/" +
                      std::to_string(expectedResources) + ")");
        }
        return;
    }

    if (event == "resource_error" || event == "error") {
        const std::string message = GetString(root, {"message", "error"});
        SetStatus("GameSub: error - " + (message.empty() ? "unknown" : message));
        return;
    }

    const int64_t now = NowMicroseconds();
    if (event == "caption") {
        HandleCaptionEvent(root, now);
    } else if (event == "music") {
        HandleMusicEvent(root, now);
    }
}

MatchEngine::MatchEngine() : impl_(std::make_unique<Impl>()) {}

MatchEngine::~MatchEngine() {
    Shutdown();
}

bool MatchEngine::Start(const std::filesystem::path& engineRoot, const Config& config,
                        std::wstring& error) {
    Shutdown();
    impl_->engineRoot = engineRoot;
    impl_->engineDirectory = engineRoot / "GameSub";
    impl_->sources = config.sources;
    impl_->stopping.store(false, std::memory_order_relaxed);
    impl_->writerStopped = false;
    impl_->gapPending = false;
    impl_->digitalSilenceSamples = 0;
    impl_->loadedResources = 0;
    impl_->expectedResources = config.sources.Count();
    {
        std::scoped_lock lock(impl_->queueMutex);
        impl_->queue.clear();
    }
    {
        std::scoped_lock lock(impl_->snapshotMutex);
        impl_->snapshot = {};
    }

    if (!impl_->BuildManifest(config, error) || !impl_->SpawnWorker(error)) {
        return false;
    }

    impl_->started.store(true, std::memory_order_relaxed);
    impl_->QueueConfig(config.offsetMs);
    impl_->writerThread = std::thread([this] { impl_->WriterLoop(); });
    impl_->StartReaderThreads();
    impl_->SetStatus("GameSub: starting worker");
    Logger::Instance().Info("Started GameSub worker pid=" + std::to_string(impl_->processId) +
                            " manifest=" + WideToUtf8(impl_->manifestPath.wstring()));
    return true;
}

void MatchEngine::Shutdown() {
    if (!impl_ || !impl_->started.exchange(false)) {
        return;
    }

    impl_->stopping.store(true, std::memory_order_relaxed);
    {
        std::scoped_lock lock(impl_->queueMutex);
        impl_->queue.clear();
        OutboundFrame quit;
        quit.kind = kFrameQuit;
        quit.pts = NowMicroseconds();
        impl_->queue.push_back(std::move(quit));
        impl_->writerStopped = true;
    }
    impl_->queueReady.notify_all();

    if (impl_->writerThread.joinable()) {
        impl_->writerThread.join();
    }
    impl_->stdinWrite.Close();

    if (impl_->process.value != nullptr) {
        const DWORD wait = WaitForSingleObject(impl_->process.value, 5'000);
        if (wait == WAIT_TIMEOUT) {
            TerminateProcess(impl_->process.value, 0);
            WaitForSingleObject(impl_->process.value, 2'000);
        }
    }

    if (impl_->stdoutThread.joinable()) {
        impl_->stdoutThread.join();
    }
    if (impl_->stderrThread.joinable()) {
        impl_->stderrThread.join();
    }

    impl_->stdoutRead.Close();
    impl_->stderrRead.Close();
    impl_->process.Close();
    impl_->SetStatus("GameSub: stopped");
}

void MatchEngine::PushAudio(const float* samples, size_t count) {
    if (!impl_->started.load(std::memory_order_relaxed) || samples == nullptr || count == 0) {
        return;
    }

    bool nonZero = false;
    for (size_t i = 0; i < count; ++i) {
        if (samples[i] != 0.0f) {
            nonZero = true;
            break;
        }
    }
    if (nonZero) {
        impl_->digitalSilenceSamples = 0;
    } else {
        if (impl_->digitalSilenceSamples >= 16'000) {
            return;
        }
        impl_->digitalSilenceSamples += count;
    }

    const int64_t capturedAt = NowMicroseconds();
    constexpr size_t kMaxBlockSamples = 4096;
    size_t offset = 0;
    std::vector<OutboundFrame> frames;
    while (offset < count) {
        const size_t chunk = std::min(kMaxBlockSamples, count - offset);
        OutboundFrame frame;
        frame.kind = kFrameAudio;
        const size_t remainingSamples = count - offset;
        frame.pts = capturedAt - static_cast<int64_t>((remainingSamples * 1'000'000ULL) / 16'000ULL);
        frame.payload.resize(chunk * sizeof(float));
        std::memcpy(frame.payload.data(), samples + offset, chunk * sizeof(float));
        frames.push_back(std::move(frame));
        offset += chunk;
    }

    {
        std::scoped_lock lock(impl_->queueMutex);
        if (impl_->queue.size() > 32) {
            while (impl_->queue.size() > 16) {
                impl_->queue.pop_front();
            }
            impl_->gapPending = true;
        }
        if (impl_->gapPending) {
            OutboundFrame gap;
            gap.kind = kFrameGap;
            gap.pts = capturedAt;
            impl_->queue.push_back(std::move(gap));
            impl_->gapPending = false;
        }
        for (auto& frame : frames) {
            impl_->queue.push_back(std::move(frame));
        }
    }
    impl_->queueReady.notify_one();
}

CaptionSnapshot MatchEngine::Snapshot() const {
    std::scoped_lock lock(impl_->snapshotMutex);
    return impl_->snapshot;
}

std::string MatchEngine::Status() const {
    std::scoped_lock lock(impl_->statusMutex);
    return impl_->status;
}

bool MatchEngine::Running() const {
    return impl_->started.load(std::memory_order_relaxed) &&
           !impl_->stopping.load(std::memory_order_relaxed);
}

}  // namespace gtasubs

