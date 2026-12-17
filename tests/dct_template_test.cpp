#include "native/WaveformTemplates.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    if (argc < 5) {
        std::wcerr << L"usage: dct_template_test <manifest> <track-number> <duration> <out.f32>\n";
        return 2;
    }
    gtasubs::native::WaveformTemplateBank bank;
    std::wstring error;
    if (!bank.Load(argv[1], 11025, error)) {
        std::wcerr << error << L'\n';
        return 1;
    }
    std::vector<float> samples;
    if (!bank.Decode(std::stoi(argv[2]), std::stod(argv[3]), samples, error)) {
        std::wcerr << error << L'\n';
        return 1;
    }
    std::ofstream output(std::filesystem::path(argv[4]), std::ios::binary);
    output.write(reinterpret_cast<const char*>(samples.data()),
                 static_cast<std::streamsize>(samples.size() * sizeof(float)));
    std::cout << "samples=" << samples.size() << '\n';
    return 0;
}

