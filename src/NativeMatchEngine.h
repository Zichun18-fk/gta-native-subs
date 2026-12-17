#pragma once

#include "Config.h"
#include "MatchEngine.h"

#include <filesystem>
#include <memory>
#include <string>

namespace gtasubs {

class NativeMatchEngine final {
public:
    NativeMatchEngine();
    ~NativeMatchEngine();

    bool Start(const std::filesystem::path& engineRoot, const Config& config, std::wstring& error);
    void Shutdown();

    void PushAudio(const float* samples, size_t count);
    CaptionSnapshot Snapshot() const;
    std::string Status() const;
    bool Running() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gtasubs

