#include "native/WaveformVerifier.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>

namespace gtasubs::native {

namespace {

using Complex = std::complex<double>;

constexpr double kSos[4][6] = {
    {0.15049729714039098, 0.30099459428078196, 0.15049729714039098, 1.0,
     0.3503448577703291, 0.07844557986354192},
    {1.0, 2.0, 1.0, 1.0, 0.6070620404933107, 0.5177170263385216},
    {1.0, -2.0, 1.0, 1.0, -1.6795303655842622, 0.7099371656463125},
    {1.0, -2.0, 1.0, 1.0, -1.8589185225188471, 0.8871826712067075},
};

void Fft(std::vector<Complex>& values, bool inverse) {
    const size_t size = values.size();
    for (size_t i = 1, j = 0; i < size; ++i) {
        size_t bit = size >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(values[i], values[j]);
        }
    }
    constexpr double kPi = 3.141592653589793238462643383279502884;
    for (size_t length = 2; length <= size; length <<= 1) {
        const double angle = (inverse ? 2.0 : -2.0) * kPi / static_cast<double>(length);
        const Complex root(std::cos(angle), std::sin(angle));
        for (size_t start = 0; start < size; start += length) {
            Complex factor(1.0, 0.0);
            for (size_t offset = 0; offset < length / 2; ++offset) {
                const Complex even = values[start + offset];
                const Complex odd = values[start + offset + length / 2] * factor;
                values[start + offset] = even + odd;
                values[start + offset + length / 2] = even - odd;
                factor *= root;
            }
        }
    }
    if (inverse) {
        for (Complex& value : values) {
            value /= static_cast<double>(size);
        }
    }
}

std::vector<double> CrossCorrelate(const std::vector<double>& signal,
                                   const std::vector<double>& reference) {
    const size_t needed = signal.size() + reference.size() - 1;
    size_t size = 1;
    while (size < needed) {
        size <<= 1;
    }
    std::vector<Complex> left(size);
    std::vector<Complex> right(size);
    for (size_t i = 0; i < signal.size(); ++i) {
        left[i] = signal[i];
    }
    for (size_t i = 0; i < reference.size(); ++i) {
        right[i] = reference[reference.size() - 1 - i];
    }
    Fft(left, false);
    Fft(right, false);
    for (size_t i = 0; i < size; ++i) {
        left[i] *= right[i];
    }
    Fft(left, true);
    std::vector<double> output(needed);
    for (size_t i = 0; i < needed; ++i) {
        output[i] = left[i].real();
    }
    return output;
}

double Dot(const double* left, const double* right, size_t count) {
    double sum = 0.0;
    for (size_t i = 0; i < count; ++i) {
        sum += left[i] * right[i];
    }
    return sum;
}

}  // namespace

WaveformVerifier::WaveformVerifier(int rate) : rate_(rate) {}

std::vector<double> WaveformVerifier::Filter(const std::vector<float>& samples) const {
    std::vector<double> filtered(samples.size(), 0.0);
    std::array<std::array<double, 2>, 4> states{};
    for (size_t index = 0; index < samples.size(); ++index) {
        double value = static_cast<double>(samples[index]);
        for (size_t section = 0; section < 4; ++section) {
            const double* sos = kSos[section];
            const double output = sos[0] * value + states[section][0];
            states[section][0] = sos[1] * value - sos[4] * output + states[section][1];
            states[section][1] = sos[2] * value - sos[5] * output;
            value = output;
        }
        filtered[index] = value;
    }
    double previous = 0.0;
    for (double& value : filtered) {
        const double carrier = value;
        value = carrier - 0.9 * previous;
        previous = carrier;
    }
    return filtered;
}

std::optional<WaveformVerifyResult> WaveformVerifier::Verify(
    const std::vector<float>& query, const std::vector<float>& reference, double position,
    const std::vector<double>* filteredQuery) const {
    if (query.size() < 512 || reference.empty()) {
        return std::nullopt;
    }
    const int radius = static_cast<int>(std::round(0.075 * rate_));
    const int n = static_cast<int>(query.size());
    const int referenceLength = static_cast<int>(reference.size());
    const int origin = static_cast<int>(std::round(position * rate_)) - n;
    const int first = std::max(0, -origin) + radius;
    const int last = std::min(n, referenceLength - origin) - radius;
    const int shortLimit = static_cast<int>(std::round((1.25 + 2.0 * 0.075) * rate_));
    const bool shortReference = referenceLength < shortLimit;
    const double minimumSeconds =
        shortReference ? std::min(1.25, std::max(0.3, 0.55 * referenceLength / rate_)) : 1.25;
    if (last - first < static_cast<int>(std::round(minimumSeconds * rate_))) {
        return std::nullopt;
    }
    const double referenceCoverage =
        static_cast<double>(last - first) / static_cast<double>(referenceLength);
    if (shortReference && referenceCoverage < 0.75) {
        return std::nullopt;
    }
    if (first + radius < 0 || last + radius > n || origin + first < 0 ||
        origin + last > referenceLength) {
        return std::nullopt;
    }

    const std::vector<double> localQuery =
        filteredQuery != nullptr ? *filteredQuery : Filter(query);
    if (localQuery.size() != query.size()) {
        return std::nullopt;
    }
    std::vector<double> localReference(reference.begin(), reference.end());
    const size_t overlap = static_cast<size_t>(last - first);
    const std::vector<double> referenceSegment(
        localReference.begin() + origin + first, localReference.begin() + origin + last);
    const std::vector<double> test(localQuery.begin() + first - radius,
                                   localQuery.begin() + last + radius);
    const std::vector<double> numerator = CrossCorrelate(test, referenceSegment);
    const size_t base = overlap - 1;
    const double referenceEnergy = Dot(referenceSegment.data(), referenceSegment.data(), overlap);

    std::vector<double> prefix(test.size() + 1, 0.0);
    for (size_t i = 0; i < test.size(); ++i) {
        prefix[i + 1] = prefix[i] + test[i] * test[i];
    }
    const size_t scoreCount = static_cast<size_t>(2 * radius + 1);
    std::vector<double> scores(scoreCount, 0.0);
    size_t bestIndex = 0;
    double bestAbsolute = -1.0;
    for (size_t index = 0; index < scoreCount; ++index) {
        const double energy = prefix[index + overlap] - prefix[index];
        scores[index] = numerator[base + index] /
                        std::sqrt(std::max(1e-20, energy * referenceEnergy));
        if (std::abs(scores[index]) > bestAbsolute) {
            bestAbsolute = std::abs(scores[index]);
            bestIndex = index;
        }
    }

    const double correlation = std::abs(scores[bestIndex]);
    const int lag = static_cast<int>(bestIndex) - radius;
    const int alignedStart = first + lag;
    if (alignedStart < 0 || alignedStart + static_cast<int>(overlap) > n) {
        return std::nullopt;
    }
    const double* aligned = localQuery.data() + alignedStart;
    double alignedEnergy = 0.0;
    for (size_t i = 0; i < overlap; ++i) {
        alignedEnergy += aligned[i] * aligned[i];
    }
    const double norm = std::sqrt(std::max(1e-20, alignedEnergy * referenceEnergy));
    std::array<double, 4> decoys{};
    constexpr double shiftsSeconds[4] = {0.23, 0.41, 0.67, 0.89};
    for (size_t d = 0; d < decoys.size(); ++d) {
        const int shift = static_cast<int>(std::llround(shiftsSeconds[d] * rate_));
        double dot = 0.0;
        for (int i = 0; i < static_cast<int>(overlap); ++i) {
            const int source = ((i - shift) % static_cast<int>(overlap) +
                                static_cast<int>(overlap)) %
                               static_cast<int>(overlap);
            dot += aligned[i] * referenceSegment[static_cast<size_t>(source)];
        }
        decoys[d] = std::abs(dot) / norm;
    }
    std::sort(decoys.begin(), decoys.end());
    const double decoyFloor = std::max(0.015, (decoys[1] + decoys[2]) / 2.0);
    const double requiredCorrelation = shortReference ? 0.55 : 0.16;
    const double requiredRatio = shortReference ? 4.0 : 2.5;
    if (correlation < requiredCorrelation || correlation < requiredRatio * decoyFloor) {
        return std::nullopt;
    }

    WaveformVerifyResult result;
    result.position = position - static_cast<double>(lag) / rate_;
    result.correlation = correlation;
    result.decoyFloor = decoyFloor;
    result.overlap = static_cast<double>(overlap) / rate_;
    result.referenceCoverage = referenceCoverage;
    result.correction = static_cast<double>(lag) / rate_;
    result.shortReference = shortReference;
    result.canConfirm = !shortReference || referenceCoverage >= 0.75;
    return result;
}

}  // namespace gtasubs::native

