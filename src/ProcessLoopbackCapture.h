#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace gtasubs {

class ProcessLoopbackCapture final {
public:
    using AudioCallback = std::function<void(const float* samples, size_t count)>;
    using ErrorCallback = std::function<void(const std::wstring& message)>;

    ProcessLoopbackCapture();
    ~ProcessLoopbackCapture();

    bool Start(DWORD processId, bool includeProcessTree, bool defaultDevice,
               AudioCallback audioCallback, ErrorCallback errorCallback, std::wstring& error);
    void Stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gtasubs

