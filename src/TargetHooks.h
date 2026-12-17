#pragma once

#include "MatchEngine.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace gtasubs {

class TargetHooks final {
public:
    struct Impl;

    TargetHooks();
    ~TargetHooks();

    void Start(const std::filesystem::path& moduleDirectory, bool enabled);
    void Stop();

    std::optional<CaptionLine> CurrentCaption() const;
    std::string Status() const;

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace gtasubs

