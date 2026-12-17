#include "native/GameSubCompat.h"

#include "Common.h"

#include <algorithm>

namespace gtasubs::native {

namespace {

template <typename T>
bool Resolve(HMODULE module, const char* name, T& target) {
    target = reinterpret_cast<T>(GetProcAddress(module, name));
    return target != nullptr;
}

}  // namespace

GameSubCompat::~GameSubCompat() {
    Close();
}

bool GameSubCompat::Load(const std::filesystem::path& path, std::wstring& error) {
    Close();
    module_ = LoadLibraryExW(path.wstring().c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                                                 LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (module_ == nullptr) {
        error = L"LoadLibraryExW failed for gamesub_compat.dll: " +
                Utf8ToWide(FormatWindowsError(GetLastError()));
        return false;
    }

    using AbiVersionFn = uint32_t(__cdecl*)();
    AbiVersionFn abiVersion = nullptr;
    if (!Resolve(module_, "gamesub_compat_abi_version", abiVersion) || abiVersion() != 2 ||
        !Resolve(module_, "gs_peak_prune", peakPrune_) ||
        !Resolve(module_, "gs_peak_pair", peakPair_) ||
        !Resolve(module_, "gamesub_compat_target_candidates", targetCandidates_) ||
        !Resolve(module_, "gamesub_compat_result_view", resultView_) ||
        !Resolve(module_, "gamesub_compat_result_free", resultFree_)) {
        Close();
        error = L"gamesub_compat.dll ABI or exports do not match";
        return false;
    }
    return true;
}

void GameSubCompat::Close() {
    if (module_ != nullptr) {
        FreeLibrary(module_);
        module_ = nullptr;
    }
    peakPrune_ = nullptr;
    peakPair_ = nullptr;
    targetCandidates_ = nullptr;
    resultView_ = nullptr;
    resultFree_ = nullptr;
}

bool GameSubCompat::loaded() const {
    return module_ != nullptr;
}

int GameSubCompat::PeakPrune(uint32_t rows, uint32_t columns, double* spectrogram,
                             double* threshold, double* gaussian, double decay,
                             uint32_t maxPeaks, bool reverse, double* peaks) const {
    return peakPrune_(rows, columns, spectrogram, threshold, gaussian, decay, maxPeaks,
                      reverse ? 1u : 0u, peaks);
}

int64_t GameSubCompat::PeakPair(const int64_t* points, uint64_t pointCount, int64_t* output,
                                uint64_t outputCapacity) const {
    return peakPair_(points, pointCount, 2, 63, 31, 3, output, outputCapacity);
}

bool GameSubCompat::TargetCandidates(
    const void* counts, uint32_t countsWidth, uint64_t countsLength, const void* offsets,
    uint32_t offsetsWidth, uint64_t offsetsLength, const void* packed, uint64_t packedLength,
    uint32_t frameBits, uint32_t capacity, const int64_t* hashes, const uint64_t* starts,
    uint64_t hashCount, const int64_t* times, uint64_t timeCount, uint32_t minimumVotes,
    uint32_t offsetLimit, std::vector<CandidateHits>& output) const {
    output.clear();
    void* result = nullptr;
    const int status = targetCandidates_(
        counts, countsWidth, countsLength, offsets, offsetsWidth, offsetsLength, packed,
        packedLength, frameBits, capacity, hashes, starts, hashCount, times, timeCount,
        minimumVotes, offsetLimit, &result);
    if (status != 0 || result == nullptr) {
        return false;
    }

    CompatResultView view{};
    const bool valid = resultView_(result, &view) == 0 && view.abiVersion == 2 &&
                       view.reserved == 0 && view.centerCount <= offsetLimit &&
                       ((view.centerCount == 0) || view.centers != nullptr) &&
                       ((view.hitCount == 0) || view.hitPairs != nullptr);
    if (valid) {
        output.resize(static_cast<size_t>(view.centerCount));
        for (size_t i = 0; i < output.size(); ++i) {
            output[i].center = view.centers[i];
            const uint64_t begin = view.hitOffsets[i];
            const uint64_t end = view.hitOffsets[i + 1];
            if (begin > end || end > view.hitCount) {
                output.clear();
                resultFree_(result);
                return false;
            }
            output[i].hits.reserve(static_cast<size_t>(end - begin));
            for (uint64_t j = begin; j < end; ++j) {
                output[i].hits.emplace_back(view.hitPairs[j * 2], view.hitPairs[j * 2 + 1]);
            }
        }
    }
    resultFree_(result);
    return valid;
}

}  // namespace gtasubs::native

