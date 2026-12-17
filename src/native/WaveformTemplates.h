#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gtasubs::native {

class WaveformTemplateBank final {
public:
    WaveformTemplateBank() = default;
    ~WaveformTemplateBank();
    WaveformTemplateBank(const WaveformTemplateBank&) = delete;
    WaveformTemplateBank& operator=(const WaveformTemplateBank&) = delete;

    bool Load(const std::filesystem::path& manifest, int rate, std::wstring& error);
    void Close();

    bool Decode(int trackNumber, double duration, std::vector<float>& output,
                std::wstring& error) const;

    int trackCount() const {
        return trackCount_;
    }
    int maximumTrack() const {
        return maximumTrack_;
    }

private:
    HANDLE entriesFile_ = INVALID_HANDLE_VALUE;
    HANDLE entriesMapping_ = nullptr;
    const uint8_t* entriesView_ = nullptr;
    const uint8_t* entriesData_ = nullptr;
    size_t entriesSize_ = 0;

    HANDLE packetsFile_ = INVALID_HANDLE_VALUE;
    HANDLE packetsMapping_ = nullptr;
    const uint8_t* packetsView_ = nullptr;
    size_t packetsSize_ = 0;

    uint64_t packetBytes_ = 0;
    int trackCount_ = 0;
    int maximumTrack_ = 0;
};

}  // namespace gtasubs::native

