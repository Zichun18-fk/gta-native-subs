#pragma once

#include <optional>
#include <vector>

namespace gtasubs::native {

struct WaveformVerifyResult {
    double position = 0.0;
    double correlation = 0.0;
    double decoyFloor = 0.0;
    double overlap = 0.0;
    double referenceCoverage = 0.0;
    double correction = 0.0;
    bool shortReference = false;
    bool canConfirm = false;
};

class WaveformVerifier final {
public:
    explicit WaveformVerifier(int rate = 11025);

    std::vector<double> Filter(const std::vector<float>& samples) const;
    std::optional<WaveformVerifyResult> Verify(const std::vector<float>& query,
                                               const std::vector<float>& reference,
                                               double position,
                                               const std::vector<double>* filteredQuery = nullptr) const;

private:
    int rate_ = 11025;
};

}  // namespace gtasubs::native

