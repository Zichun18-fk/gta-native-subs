#include "Logger.h"

#include "Common.h"

#include <fstream>
#include <iomanip>
#include <sstream>

namespace gtasubs {

Logger& Logger::Instance() {
    static Logger logger;
    return logger;
}

void Logger::Initialize(const std::filesystem::path& path) {
    std::scoped_lock lock(mutex_);
    path_ = path;
    std::error_code error;
    std::filesystem::create_directories(path_.parent_path(), error);
}

void Logger::Info(std::string_view message) {
    Write("INFO", message);
}

void Logger::Warn(std::string_view message) {
    Write("WARN", message);
}

void Logger::Error(std::string_view message) {
    Write("ERROR", message);
}

void Logger::Write(const char* level, std::string_view message) {
    std::scoped_lock lock(mutex_);
    if (path_.empty()) {
        return;
    }

    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::ostringstream line;
    line << std::setfill('0') << std::setw(4) << now.wYear << '-' << std::setw(2) << now.wMonth << '-'
         << std::setw(2) << now.wDay << ' ' << std::setw(2) << now.wHour << ':' << std::setw(2)
         << now.wMinute << ':' << std::setw(2) << now.wSecond << '.' << std::setw(3) << now.wMilliseconds
         << " [" << level << "] " << message << '\n';

    std::ofstream output(path_, std::ios::binary | std::ios::app);
    if (output) {
        const std::string text = line.str();
        output.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
}

}  // namespace gtasubs

