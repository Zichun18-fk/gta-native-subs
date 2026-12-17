#include "native/Fingerprint.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>

namespace gtasubs::native {

namespace {

constexpr int kNfft = 512;
constexpr int kHop = 256;
constexpr int kRows = 256;
constexpr int kBins = kNfft / 2 + 1;
constexpr double kPeakSpread = 30.0;
constexpr int kMaxPeaksPerFrame = 5;

using Complex = std::complex<double>;

void Fft(std::array<Complex, kNfft>& values) {
    for (int i = 1, j = 0; i < kNfft; ++i) {
        int bit = kNfft >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(values[i], values[j]);
        }
    }

    for (int length = 2; length <= kNfft; length <<= 1) {
        const double angle = -2.0 * std::numbers::pi / static_cast<double>(length);
        const Complex root(std::cos(angle), std::sin(angle));
        for (int start = 0; start < kNfft; start += length) {
            Complex factor(1.0, 0.0);
            for (int offset = 0; offset < length / 2; ++offset) {
                const Complex even = values[start + offset];
                const Complex odd = values[start + offset + length / 2] * factor;
                values[start + offset] = even + odd;
                values[start + offset + length / 2] = even - odd;
                factor *= root;
            }
        }
    }
}

std::vector<bool> LocalMaxima(const std::vector<double>& values) {
    const size_t size = values.size();
    std::vector<bool> rising(size + 1, false);
    rising[0] = true;
    for (size_t i = 1; i < size; ++i) {
        rising[i] = values[i] >= values[i - 1];
    }
    std::vector<bool> result(size, false);
    for (size_t i = 0; i < size; ++i) {
        result[i] = rising[i] && !rising[i + 1];
    }
    return result;
}

std::vector<double> SpreadPeaks(const std::vector<double>& values, size_t count,
                                double width = kPeakSpread) {
    std::vector<double> spread(count, 0.0);
    const auto maxima = LocalMaxima(values);
    for (size_t pos = 0; pos < maxima.size() && pos < count; ++pos) {
        if (!maxima[pos]) {
            continue;
        }
        const double peak = values[pos];
        for (size_t index = 0; index < count; ++index) {
            const double delta = (static_cast<double>(index) - static_cast<double>(pos)) / width;
            spread[index] = std::max(spread[index], peak * std::exp(-0.5 * delta * delta));
        }
    }
    return spread;
}

float PaddedSample(const std::vector<float>& samples, int absoluteIndex) {
    const int size = static_cast<int>(samples.size());
    int index = absoluteIndex;
    if (index < 0) {
        index = -index;
    } else if (index >= size) {
        index = 2 * size - 2 - index;
    }
    return samples[static_cast<size_t>(index)];
}

}  // namespace

std::vector<FingerprintPoint> AnalyzeFingerprint(const std::vector<float>& samples,
                                                 const GameSubCompat& compat, double density) {
    if (samples.size() < static_cast<size_t>(kNfft) + kHop) {
        return {};
    }

    double maximumInput = 0.0;
    for (float value : samples) {
        if (!std::isfinite(value)) {
            return {};
        }
        maximumInput = std::max(maximumInput, std::abs(static_cast<double>(value)));
    }
    if (maximumInput == 0.0) {
        return {};
    }

    const int columns = 1 + static_cast<int>(samples.size()) / kHop;
    std::vector<double> spectrogram(static_cast<size_t>(kBins) * columns, 0.0);
    std::array<double, kNfft> window{};
    for (int index = 0; index < kNfft; ++index) {
        window[index] =
            0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(index + 1) / 513.0);
    }

    double spectralMax = 0.0;
    for (int column = 0; column < columns; ++column) {
        std::array<Complex, kNfft> frame{};
        const int start = column * kHop - kNfft / 2;
        for (int index = 0; index < kNfft; ++index) {
            frame[index] = Complex(PaddedSample(samples, start + index) * window[index], 0.0);
        }
        Fft(frame);
        for (int row = 0; row < kBins; ++row) {
            const double magnitude = std::abs(frame[row]);
            spectrogram[static_cast<size_t>(row) * columns + column] = magnitude;
            spectralMax = std::max(spectralMax, magnitude);
        }
    }

    if (spectralMax <= 0.0) {
        return {};
    }
    const double floor = spectralMax * 1e-6;
    double mean = 0.0;
    for (double& value : spectrogram) {
        value = std::log(std::max(value, floor));
        mean += value;
    }
    mean /= static_cast<double>(spectrogram.size());
    for (double& value : spectrogram) {
        value -= mean;
    }

    std::vector<double> filtered(static_cast<size_t>(kRows) * columns, 0.0);
    for (int row = 0; row < kRows; ++row) {
        double previousInput = 0.0;
        double previousOutput = 0.0;
        for (int column = 0; column < columns; ++column) {
            const double input = spectrogram[static_cast<size_t>(row) * columns + column];
            const double output = input - previousInput + 0.98 * previousOutput;
            filtered[static_cast<size_t>(row) * columns + column] = output;
            previousInput = input;
            previousOutput = output;
        }
    }

    const double decay = 1.0 - 0.01 * (density * std::sqrt(kHop / 352.8) / 35.0);
    std::vector<double> gaussian(2 * kRows + 1, 0.0);
    for (int index = -kRows; index <= kRows; ++index) {
        const double scaled = static_cast<double>(index) / kPeakSpread;
        gaussian[index + kRows] = std::exp(-0.5 * scaled * scaled);
    }

    std::vector<double> initialRows(kRows, 0.0);
    const int initialColumns = std::min(10, columns);
    for (int row = 0; row < kRows; ++row) {
        for (int column = 0; column < initialColumns; ++column) {
            initialRows[row] =
                std::max(initialRows[row],
                         filtered[static_cast<size_t>(row) * columns + column]);
        }
    }
    std::vector<double> threshold = SpreadPeaks(initialRows, kRows);
    std::vector<double> peaks(static_cast<size_t>(kRows) * columns, 0.0);
    if (compat.PeakPrune(kRows, columns, filtered.data(), threshold.data(), gaussian.data(),
                         decay, kMaxPeaksPerFrame, false, peaks.data()) != 0) {
        return {};
    }

    std::vector<double> finalRows(kRows, 0.0);
    for (int row = 0; row < kRows; ++row) {
        finalRows[row] = filtered[static_cast<size_t>(row) * columns + (columns - 1)];
    }
    threshold = SpreadPeaks(finalRows, kRows);
    if (compat.PeakPrune(kRows, columns, filtered.data(), threshold.data(), gaussian.data(),
                         decay, kMaxPeaksPerFrame, true, peaks.data()) != 0) {
        return {};
    }

    std::vector<int64_t> points;
    points.reserve(static_cast<size_t>(columns) * 4);
    for (int column = 0; column < columns; ++column) {
        for (int row = 0; row < kRows; ++row) {
            if (peaks[static_cast<size_t>(row) * columns + column] != 0.0) {
                points.push_back(column);
                points.push_back(row);
            }
        }
    }
    if (points.empty()) {
        return {};
    }

    const uint64_t pointCount = points.size() / 2;
    std::vector<int64_t> landmarks(pointCount * 3 * 4, 0);
    const int64_t landmarkCount =
        compat.PeakPair(points.data(), pointCount, landmarks.data(), pointCount * 3);
    if (landmarkCount <= 0) {
        return {};
    }

    std::vector<FingerprintPoint> hashes;
    hashes.reserve(static_cast<size_t>(landmarkCount));
    for (int64_t index = 0; index < landmarkCount; ++index) {
        const int64_t* landmark = landmarks.data() + index * 4;
        const int64_t time = landmark[0];
        const int64_t first = landmark[1];
        const int64_t second = landmark[2];
        const int64_t deltaTime = landmark[3];
        const int32_t hash = static_cast<int32_t>(((first & 255) << 12) |
                                                 (((second - first) & 63) << 6) |
                                                 (deltaTime & 63));
        hashes.push_back(FingerprintPoint{static_cast<int32_t>(time), hash});
    }
    return hashes;
}

}  // namespace gtasubs::native

