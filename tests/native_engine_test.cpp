#include "NativeMatchEngine.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
    std::wcerr << L"usage: native_engine_test <engine-root> <pcm.f32> [radio|music|npc|police]\n";
        return 2;
    }

    gtasubs::Config config;
    config.nativeMatcher = true;
    const std::wstring channel = argc > 3 ? argv[3] : L"radio";
    config.sources.radio = channel == L"radio";
    config.sources.music = channel == L"music";
    config.sources.npc = channel == L"npc";
    config.sources.police = channel == L"police";
    const gtasubs::Channel target = channel == L"music"
                                        ? gtasubs::Channel::Music
                                        : channel == L"npc"
                                              ? gtasubs::Channel::Npc
                                              : channel == L"police" ? gtasubs::Channel::Police
                                                                     : gtasubs::Channel::Radio;

    gtasubs::NativeMatchEngine engine;
    std::wstring error;
    if (!engine.Start(argv[1], config, error)) {
        std::wcerr << error << L'\n';
        return 1;
    }

    std::ifstream input(std::filesystem::path(argv[2]), std::ios::binary);
    input.seekg(0, std::ios::end);
    const auto bytes = input.tellg();
    input.seekg(0, std::ios::beg);
    std::vector<float> samples(static_cast<size_t>(bytes) / sizeof(float));
    input.read(reinterpret_cast<char*>(samples.data()), bytes);

    constexpr size_t blockSamples = 1102;
    for (size_t offset = 0; offset < samples.size(); offset += blockSamples) {
        const size_t count = std::min(blockSamples, samples.size() - offset);
        engine.PushAudio(samples.data() + offset, count);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        const auto snapshot = engine.Snapshot();
        if (const auto& line = snapshot.At(target);
            line.has_value() && !line->chinese.empty()) {
            std::cout << "audio_id=" << line->id << '\n';
            std::cout << "zh=" << line->chinese << '\n';
            std::cout << "en=" << line->english << '\n';
            engine.Shutdown();
            return 0;
        }
    }

    std::cout << "none\n";
    engine.Shutdown();
    return 1;
}

