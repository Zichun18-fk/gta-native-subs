#include "native/WaveformTemplates.h"

#include "Common.h"

#include <miniz/miniz_tinfl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <numbers>

namespace gtasubs::native {

namespace {

using Json = nlohmann::json;

struct NpyView {
    HANDLE file = INVALID_HANDLE_VALUE;
    HANDLE mapping = nullptr;
    const uint8_t* view = nullptr;
    const uint8_t* data = nullptr;
    size_t bytes = 0;

    ~NpyView() {
        if (view != nullptr) {
            UnmapViewOfFile(view);
        }
        if (mapping != nullptr) {
            CloseHandle(mapping);
        }
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
        }
    }
};

uint32_t ReadU32(const uint8_t* data) {
    return static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
           (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
}

uint16_t ReadU16(const uint8_t* data) {
    return static_cast<uint16_t>(data[0] | (data[1] << 8));
}

uint64_t ReadU64(const uint8_t* data) {
    uint64_t value = 0;
    std::memcpy(&value, data, sizeof(value));
    return value;
}

float HalfToFloat(uint16_t half) {
    const uint32_t sign = static_cast<uint32_t>(half & 0x8000u) << 16;
    uint32_t exponent = (half >> 10) & 0x1fu;
    uint32_t mantissa = half & 0x3ffu;
    uint32_t bits = sign;
    if (exponent == 0) {
        if (mantissa != 0) {
            exponent = 127 - 14;
            while ((mantissa & 0x400u) == 0) {
                mantissa <<= 1;
                --exponent;
            }
            mantissa &= 0x3ffu;
            bits |= (exponent << 23) | (mantissa << 13);
        }
    } else if (exponent == 0x1f) {
        bits |= 0x7f800000u | (mantissa << 13);
    } else {
        bits |= ((exponent + 112) << 23) | (mantissa << 13);
    }
    float result = 0.0f;
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}

bool MapNpyView(const std::filesystem::path& path, NpyView& view, std::wstring& error) {
    view.file = CreateFileW(path.wstring().c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (view.file == INVALID_HANDLE_VALUE) {
        error = L"Cannot open template array: " + path.wstring();
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(view.file, &size) || size.QuadPart <= 0) {
        error = L"Invalid template array size: " + path.wstring();
        return false;
    }
    view.mapping = CreateFileMappingW(view.file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (view.mapping == nullptr) {
        error = L"Cannot map template array: " + path.wstring();
        return false;
    }
    view.view = static_cast<const uint8_t*>(MapViewOfFile(view.mapping, FILE_MAP_READ, 0, 0, 0));
    if (view.view == nullptr) {
        error = L"Cannot view template array: " + path.wstring();
        return false;
    }
    view.bytes = static_cast<size_t>(size.QuadPart);
    if (view.bytes < 12 || view.view[0] != 0x93 || view.view[1] != 'N' || view.view[2] != 'U' ||
        view.view[3] != 'M' || view.view[4] != 'P' || view.view[5] != 'Y') {
        error = L"Invalid NPY magic: " + path.wstring();
        return false;
    }
    const uint8_t major = view.view[6];
    size_t headerOffset = 10;
    uint32_t headerLength = 0;
    if (major == 1) {
        headerLength = ReadU16(view.view + 8);
    } else if (major == 2 || major == 3) {
        headerOffset = 12;
        headerLength = ReadU32(view.view + 8);
    } else {
        error = L"Unsupported NPY version: " + path.wstring();
        return false;
    }
    view.data = view.view + headerOffset + headerLength;
    if (headerOffset + headerLength > view.bytes) {
        error = L"Truncated NPY header: " + path.wstring();
        return false;
    }
    view.bytes -= headerOffset + headerLength;
    return true;
}

template <size_t N>
const std::array<double, N * N>& IdctBasis() {
    static const std::array<double, N * N> basis = [] {
        std::array<double, N * N> result{};
        const double scale0 = 1.0 / std::sqrt(static_cast<double>(N));
        const double scale = std::sqrt(2.0 / static_cast<double>(N));
        for (size_t n = 0; n < N; ++n) {
            for (size_t k = 0; k < N; ++k) {
                result[n * N + k] =
                    (k == 0 ? scale0
                            : scale * std::cos(std::numbers::pi *
                                               (static_cast<double>(n) + 0.5) *
                                               static_cast<double>(k) / static_cast<double>(N)));
            }
        }
        return result;
    }();
    return basis;
}

uint32_t ReadPackedBits(const uint8_t* bytes, size_t bitOffset, unsigned width) {
    uint32_t value = 0;
    for (unsigned bit = 0; bit < width; ++bit) {
        const size_t absolute = bitOffset + bit;
        value |= static_cast<uint32_t>((bytes[absolute / 8] >> (absolute % 8)) & 1u) << bit;
    }
    return value;
}

template <size_t Width>
void DecodeBlocks(const std::vector<double>& coefficients, uint32_t blocks, size_t keep,
                  uint32_t sampleCount, std::vector<float>& output) {
    const auto& basis = IdctBasis<Width>();
    output.resize(sampleCount);
    for (uint32_t block = 0; block < blocks; ++block) {
        const double* coeff = coefficients.data() + static_cast<size_t>(block) * keep;
        const size_t baseSample = static_cast<size_t>(block) * Width;
        for (size_t sample = 0; sample < Width; ++sample) {
            const size_t target = baseSample + sample;
            if (target >= sampleCount) {
                return;
            }
            double value = 0.0;
            const double* row = basis.data() + sample * Width;
            for (size_t k = 0; k < keep; ++k) {
                value += coeff[k] * row[k];
            }
            output[target] = static_cast<float>(value);
        }
    }
}

}  // namespace

WaveformTemplateBank::~WaveformTemplateBank() {
    Close();
}

void WaveformTemplateBank::Close() {
    if (entriesView_ != nullptr) {
        UnmapViewOfFile(entriesView_);
    }
    if (entriesMapping_ != nullptr) {
        CloseHandle(entriesMapping_);
    }
    if (entriesFile_ != INVALID_HANDLE_VALUE) {
        CloseHandle(entriesFile_);
    }
    entriesView_ = nullptr;
    entriesData_ = nullptr;
    entriesMapping_ = nullptr;
    entriesFile_ = INVALID_HANDLE_VALUE;
    entriesSize_ = 0;

    if (packetsView_ != nullptr) {
        UnmapViewOfFile(packetsView_);
    }
    if (packetsMapping_ != nullptr) {
        CloseHandle(packetsMapping_);
    }
    if (packetsFile_ != INVALID_HANDLE_VALUE) {
        CloseHandle(packetsFile_);
    }
    packetsView_ = nullptr;
    packetsMapping_ = nullptr;
    packetsFile_ = INVALID_HANDLE_VALUE;
    packetsSize_ = 0;
    packetBytes_ = 0;
    trackCount_ = 0;
    maximumTrack_ = 0;
}

bool WaveformTemplateBank::Load(const std::filesystem::path& manifest, int rate,
                                std::wstring& error) {
    Close();
    std::ifstream input(manifest, std::ios::binary);
    if (!input) {
        error = L"Cannot open waveform template manifest: " + manifest.wstring();
        return false;
    }
    Json root;
    try {
        input >> root;
    } catch (const std::exception& exception) {
        error = L"Invalid waveform template manifest: " + Utf8ToWide(exception.what());
        return false;
    }
    if (root.value("format", std::string()) != "police-dct-templates-v1" ||
        root.value("rate", 0) != rate) {
        error = L"Unsupported waveform template format";
        return false;
    }
    trackCount_ = root.value("tracks", 0);
    maximumTrack_ = root.value("max_track", 0);
    packetBytes_ = root.value("packet_bytes", uint64_t{0});
    if (trackCount_ <= 0 || maximumTrack_ < 0 || packetBytes_ == 0) {
        error = L"Invalid waveform template counts";
        return false;
    }

    std::string name = manifest.filename().string();
    const std::string suffix = ".templates.json";
    if (name.size() > suffix.size() &&
        name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) {
        name.resize(name.size() - suffix.size());
    } else {
        name = "unified.dct";
    }
    NpyView entries;
    if (!MapNpyView(manifest.parent_path() / (name + ".entries.npy"), entries, error)) {
        return false;
    }
    const uint64_t entryBytes = static_cast<uint64_t>(maximumTrack_ + 1) * 12;
    if (entries.bytes < entryBytes) {
        error = L"Waveform template entries array is truncated";
        return false;
    }
    entriesFile_ = entries.file;
    entriesMapping_ = entries.mapping;
    entriesView_ = entries.view;
    entriesData_ = entries.data;
    entriesSize_ = entries.bytes;
    entries.file = INVALID_HANDLE_VALUE;
    entries.mapping = nullptr;
    entries.view = nullptr;

    const std::filesystem::path packetsPath =
        manifest.parent_path() / (name + ".packets.bin");
    packetsFile_ = CreateFileW(packetsPath.wstring().c_str(), GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (packetsFile_ == INVALID_HANDLE_VALUE) {
        error = L"Cannot open waveform template packets: " + packetsPath.wstring();
        Close();
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(packetsFile_, &size) || static_cast<uint64_t>(size.QuadPart) != packetBytes_) {
        error = L"Waveform template packet file size differs from manifest";
        Close();
        return false;
    }
    packetsMapping_ = CreateFileMappingW(packetsFile_, nullptr, PAGE_READONLY, 0, 0, nullptr);
    packetsView_ = packetsMapping_ != nullptr
                       ? static_cast<const uint8_t*>(
                             MapViewOfFile(packetsMapping_, FILE_MAP_READ, 0, 0, 0))
                       : nullptr;
    if (packetsView_ == nullptr) {
        error = L"Cannot map waveform template packets";
        Close();
        return false;
    }
    packetsSize_ = static_cast<size_t>(packetBytes_);
    return true;
}

bool WaveformTemplateBank::Decode(int trackNumber, double duration, std::vector<float>& output,
                                  std::wstring& error) const {
    output.clear();
    if (entriesData_ == nullptr || packetsView_ == nullptr || trackNumber < 0 ||
        trackNumber > maximumTrack_) {
        error = L"Waveform template track is out of range";
        return false;
    }
    const uint8_t* entry = entriesData_ + static_cast<size_t>(trackNumber) * 12;
    const uint64_t offset = ReadU64(entry);
    const uint32_t bytes = ReadU32(entry + 8);
    if (bytes < 20 || offset > packetBytes_ || bytes > packetBytes_ - offset) {
        error = L"Invalid waveform template entry";
        return false;
    }
    const uint8_t* packet = packetsView_ + offset;
    if (std::memcmp(packet, "WVT1", 4) != 0 || packet[4] != 0 || packet[5] != 4 ||
        ReadU16(packet + 18) != 4) {
        error = L"Invalid waveform template header";
        return false;
    }
    const uint16_t width = ReadU16(packet + 6);
    const uint32_t samples = ReadU32(packet + 8);
    const uint32_t blocks = ReadU32(packet + 12);
    const uint16_t keep = ReadU16(packet + 16);
    const uint32_t maximumSamples =
        static_cast<uint32_t>(std::ceil(duration * 11025.0)) + 11025u;
    if ((width != 176 && width != 352) || samples == 0 || samples > maximumSamples ||
        blocks != (samples + width - 1) / width ||
        (width == 176 && keep != 176) || (width == 352 && keep != 2)) {
        error = L"Unsupported waveform template layout";
        return false;
    }

    const size_t positionBytes =
        keep == width ? 0 : (static_cast<size_t>(blocks) * keep * 9 + 7) / 8;
    const size_t payloadBytes = static_cast<size_t>(blocks) * 4 + positionBytes +
                                (static_cast<size_t>(blocks) * keep * 4 + 7) / 8;
    std::vector<uint8_t> payload(payloadBytes);
    const size_t decompressed = tinfl_decompress_mem_to_mem(
        payload.data(), payload.size(), packet + 20, bytes - 20, TINFL_FLAG_PARSE_ZLIB_HEADER);
    if (decompressed != payloadBytes) {
        error = L"Corrupt waveform template payload";
        return false;
    }

    std::vector<double> scales(blocks);
    for (uint32_t block = 0; block < blocks; ++block) {
        scales[block] = HalfToFloat(ReadU16(payload.data() + static_cast<size_t>(blocks) * 2 +
                                            static_cast<size_t>(block) * 2));
        if (!std::isfinite(scales[block]) || scales[block] < 0.0) {
            error = L"Invalid waveform template scale";
            return false;
        }
    }

    const uint8_t* positions = payload.data() + static_cast<size_t>(blocks) * 4;
    const uint8_t* quantized = positions + positionBytes;
    std::vector<double> coefficients(static_cast<size_t>(blocks) * keep, 0.0);
    std::vector<std::array<uint16_t, 2>> longPositions(blocks);
    for (uint32_t block = 0; block < blocks; ++block) {
        if (keep == width) {
            for (size_t k = 0; k < width; ++k) {
                const size_t item = static_cast<size_t>(block) * keep + k;
                const uint32_t q = ReadPackedBits(quantized, item * 4, 4);
                if (q > 14) {
                    error = L"Invalid waveform template coefficient";
                    return false;
                }
                coefficients[item] = (static_cast<double>(q) - 7.0) * scales[block];
            }
        } else {
            for (size_t k = 0; k < 2; ++k) {
                const size_t item = static_cast<size_t>(block) * 2 + k;
                const uint32_t position = ReadPackedBits(positions, item * 9, 9);
                if (position >= width) {
                    error = L"Invalid waveform template coefficient position";
                    return false;
                }
                longPositions[block][k] = static_cast<uint16_t>(position);
                const uint32_t q = ReadPackedBits(quantized, item * 4, 4);
                if (q > 14) {
                    error = L"Invalid waveform template coefficient";
                    return false;
                }
                coefficients[item] = (static_cast<double>(q) - 7.0) * scales[block];
            }
        }
    }

    if (width == 176) {
        DecodeBlocks<176>(coefficients, blocks, keep, samples, output);
    } else {
        const auto& basis = IdctBasis<352>();
        output.resize(samples);
        for (uint32_t block = 0; block < blocks; ++block) {
            const double c0 = coefficients[static_cast<size_t>(block) * 2];
            const double c1 = coefficients[static_cast<size_t>(block) * 2 + 1];
            const size_t p0 = longPositions[block][0];
            const size_t p1 = longPositions[block][1];
            const size_t base = static_cast<size_t>(block) * 352;
            for (size_t sample = 0; sample < 352 && base + sample < samples; ++sample) {
                output[base + sample] = static_cast<float>(
                    c0 * basis[sample * 352 + p0] + c1 * basis[sample * 352 + p1]);
            }
        }
    }
    return true;
}

}  // namespace gtasubs::native

