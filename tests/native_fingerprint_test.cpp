#include "native/Fingerprint.h"
#include "native/GameSubCompat.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::wcerr << L"usage: native_fingerprint_test <gamesub_compat.dll> <pcm.f32> [density]\n";
        return 2;
    }

    gtasubs::native::GameSubCompat compat;
    std::wstring error;
    if (!compat.Load(argv[1], error)) {
        std::wcerr << error << L'\n';
        return 1;
    }

    std::ifstream input(std::filesystem::path(argv[2]), std::ios::binary);
    if (!input) {
        std::wcerr << L"cannot open PCM file\n";
        return 1;
    }
    input.seekg(0, std::ios::end);
    const auto bytes = input.tellg();
    input.seekg(0, std::ios::beg);
    if (bytes <= 0 || bytes % static_cast<std::streamoff>(sizeof(float)) != 0) {
        std::wcerr << L"PCM file must contain float32 samples\n";
        return 1;
    }
    std::vector<float> samples(static_cast<size_t>(bytes) / sizeof(float));
    input.read(reinterpret_cast<char*>(samples.data()), bytes);

    double density = argc > 3 ? std::stod(argv[3]) : 70.0;
    const auto hashes = gtasubs::native::AnalyzeFingerprint(samples, compat, density);
    for (const auto& point : hashes) {
        std::cout << point.time << ',' << point.hash << '\n';
    }
    return 0;
}

