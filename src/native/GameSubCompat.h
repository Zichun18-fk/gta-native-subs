#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace gtasubs::native {

struct CompatResultView {
    uint32_t abiVersion = 0;
    uint32_t reserved = 0;
    uint64_t centerCount = 0;
    uint64_t hitCount = 0;
    const uint64_t* centers = nullptr;
    const uint64_t* hitOffsets = nullptr;
    const int64_t* hitPairs = nullptr;
};

class GameSubCompat final {
public:
    using PeakPruneFn = int(__cdecl*)(uint32_t rows, uint32_t columns, double* spectrogram,
                                      double* threshold, double* gaussian, double decay,
                                      uint32_t maxPeaks, uint32_t reverse, double* peaks);
    using PeakPairFn = int64_t(__cdecl*)(const int64_t* points, uint64_t pointCount,
                                         uint32_t minimumDt, uint32_t targetDt,
                                         uint32_t targetDf, uint32_t fanout, int64_t* output,
                                         uint64_t outputCapacity);
    using TargetCandidatesFn = int(__cdecl*)(
        const void* counts, uint32_t countsWidth, uint64_t countsLength, const void* offsets,
        uint32_t offsetsWidth, uint64_t offsetsLength, const void* packed, uint64_t packedLength,
        uint32_t frameBits, uint32_t capacity, const int64_t* hashes, const uint64_t* starts,
        uint64_t hashCount, const int64_t* times, uint64_t timeCount, uint32_t minimumVotes,
        uint32_t offsetLimit, void** result);
    using ResultViewFn = int(__cdecl*)(const void* result, CompatResultView* view);
    using ResultFreeFn = void(__cdecl*)(void* result);

    GameSubCompat() = default;
    ~GameSubCompat();

    bool Load(const std::filesystem::path& path, std::wstring& error);
    void Close();
    bool loaded() const;

    int PeakPrune(uint32_t rows, uint32_t columns, double* spectrogram, double* threshold,
                  double* gaussian, double decay, uint32_t maxPeaks, bool reverse,
                  double* peaks) const;
    int64_t PeakPair(const int64_t* points, uint64_t pointCount, int64_t* output,
                     uint64_t outputCapacity) const;

    struct CandidateHits {
        uint64_t center = 0;
        std::vector<std::pair<int64_t, int64_t>> hits;
    };

    bool TargetCandidates(const void* counts, uint32_t countsWidth, uint64_t countsLength,
                          const void* offsets, uint32_t offsetsWidth, uint64_t offsetsLength,
                          const void* packed, uint64_t packedLength, uint32_t frameBits,
                          uint32_t capacity, const int64_t* hashes, const uint64_t* starts,
                          uint64_t hashCount, const int64_t* times, uint64_t timeCount,
                          uint32_t minimumVotes, uint32_t offsetLimit,
                          std::vector<CandidateHits>& output) const;

private:
    HMODULE module_ = nullptr;
    PeakPruneFn peakPrune_ = nullptr;
    PeakPairFn peakPair_ = nullptr;
    TargetCandidatesFn targetCandidates_ = nullptr;
    ResultViewFn resultView_ = nullptr;
    ResultFreeFn resultFree_ = nullptr;
};

}  // namespace gtasubs::native

