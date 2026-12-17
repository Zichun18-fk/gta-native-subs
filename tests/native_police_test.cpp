#include "native/PoliceNativeMatcher.h"
#include "native/GameSubCompat.h"

#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    if (argc < 7) {
        std::wcerr << L"usage: native_police_test <compat.dll> <tracks.sqlite> <engine.json> "
                      L"<postings.index.json> <dct.templates.json> <query.f32>\n";
        return 2;
    }
    gtasubs::native::GameSubCompat compat;
    std::wstring error;
    if (!compat.Load(argv[1], error)) {
        std::wcerr << error << L'\n';
        return 1;
    }
    gtasubs::native::PoliceNativeMatcher matcher;
    if (!matcher.Load(compat, argv[2], argv[3], argv[4], argv[5], error)) {
        std::wcerr << error << L'\n';
        return 1;
    }
    std::ifstream input(std::filesystem::path(argv[6]), std::ios::binary | std::ios::ate);
    const auto bytes = input.tellg();
    input.seekg(0, std::ios::beg);
    std::vector<float> samples(static_cast<size_t>(bytes) / sizeof(float));
    input.read(reinterpret_cast<char*>(samples.data()), bytes);

    const auto result = matcher.MatchWindow(samples);
    if (!result) {
        std::cout << "none\n";
        return 0;
    }
    std::cout << std::setprecision(15) << "public_id=" << result->publicId
              << " offset=" << result->offsetSeconds
              << " confidence=" << result->confidence
              << " votes=" << result->matchedHashCount
              << " runner_up=" << result->runnerUp << " age=" << result->evidenceAge << '\n';
    return 0;
}

