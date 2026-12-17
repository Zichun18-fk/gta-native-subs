#include "native/WaveformVerifier.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

std::vector<float> ReadFloats(const wchar_t* path) {
    std::ifstream input(std::filesystem::path(path), std::ios::binary | std::ios::ate);
    const auto bytes = input.tellg();
    input.seekg(0, std::ios::beg);
    std::vector<float> values(static_cast<size_t>(bytes) / sizeof(float));
    input.read(reinterpret_cast<char*>(values.data()), bytes);
    return values;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) {
        std::wcerr << L"usage: waveform_verify_test <query.f32> <reference-filtered.f32> <position>\n";
        return 2;
    }
    const auto query = ReadFloats(argv[1]);
    const auto reference = ReadFloats(argv[2]);
    gtasubs::native::WaveformVerifier verifier;
    const auto result = verifier.Verify(query, reference, std::stod(argv[3]));
    if (!result) {
        std::cout << "none\n";
        return 0;
    }
    std::cout << std::setprecision(15) << "position=" << result->position
              << " correlation=" << result->correlation
              << " decoy=" << result->decoyFloor << " overlap=" << result->overlap
              << " coverage=" << result->referenceCoverage
              << " short=" << (result->shortReference ? 1 : 0)
              << " can_confirm=" << (result->canConfirm ? 1 : 0) << '\n';
    return 0;
}

