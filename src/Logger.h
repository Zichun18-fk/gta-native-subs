#pragma once

#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace gtasubs {

class Logger final {
public:
    static Logger& Instance();

    void Initialize(const std::filesystem::path& path);
    void Info(std::string_view message);
    void Warn(std::string_view message);
    void Error(std::string_view message);

private:
    void Write(const char* level, std::string_view message);

    std::mutex mutex_;
    std::filesystem::path path_;
};

}  // namespace gtasubs

