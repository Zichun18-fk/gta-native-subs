#include "native/CompactMatcher.h"
#include "native/GameSubCompat.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    if (argc < 7) {
        std::wcerr << L"usage: native_match_test <compat.dll> <postings.index.json> <tracks.sqlite> "
                      L"<engine.json> <pcm.f32> <sample-rate>\n";
        return 2;
    }

    gtasubs::native::GameSubCompat compat;
    std::wstring error;
    if (!compat.Load(argv[1], error)) {
        std::wcerr << error << L'\n';
        return 1;
    }
    gtasubs::native::CompactMatcher matcher;
    if (!matcher.Load(compat, argv[2], argv[3], argv[4], error)) {
        std::wcerr << error << L'\n';
        return 1;
    }

    const int rate = std::stoi(argv[6]);
    std::ifstream input(std::filesystem::path(argv[5]), std::ios::binary);
    if (!input) {
        std::wcerr << L"cannot open PCM file\n";
        return 1;
    }
    input.seekg(0, std::ios::end);
    const auto bytes = input.tellg();
    input.seekg(0, std::ios::beg);
    std::vector<float> samples(static_cast<size_t>(bytes) / sizeof(float));
    input.read(reinterpret_cast<char*>(samples.data()), bytes);

    if (rate != matcher.config().rate) {
        std::wcerr << L"sample rate mismatch\n";
        return 1;
    }
    const auto result = matcher.MatchWindow(samples);
    if (!result) {
        std::cout << "none\n";
        return 0;
    }
    std::cout << "audio_id=" << result->audioId
              << " offset=" << result->offsetSeconds
              << " confidence=" << result->confidence
              << " votes=" << result->matchedHashCount
              << " runner_up=" << result->runnerUp
              << " age=" << result->evidenceAge << '\n';
    const auto continuation =
        matcher.MatchWindowContinuation(samples, result->audioId, result->offsetSeconds);
    if (!continuation) {
        std::cerr << "continuation match failed\n";
        return 1;
    }
    std::cout << "continuation_audio_id=" << continuation->audioId
              << " continuation_offset=" << continuation->offsetSeconds
              << " continuation_votes=" << continuation->matchedHashCount << '\n';
    if (matcher.MatchWindowContinuation(samples, result->audioId,
                                        result->offsetSeconds + 5.0).has_value()) {
        std::cerr << "continuation accepted an impossible position jump\n";
        return 1;
    }
    return 0;
}

