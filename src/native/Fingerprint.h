#pragma once

#include "native/GameSubCompat.h"

#include <cstdint>
#include <vector>

namespace gtasubs::native {

struct FingerprintPoint {
    int32_t time = 0;
    int32_t hash = 0;

    bool operator==(const FingerprintPoint& other) const = default;
};

std::vector<FingerprintPoint> AnalyzeFingerprint(const std::vector<float>& samples,
                                                 const GameSubCompat& compat,
                                                 double density = 70.0);

}  // namespace gtasubs::native

