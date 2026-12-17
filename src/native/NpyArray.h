#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace gtasubs::native {

class NpyArray final {
public:
    NpyArray() = default;
    ~NpyArray();
    NpyArray(const NpyArray&) = delete;
    NpyArray& operator=(const NpyArray&) = delete;

    bool Load(const std::filesystem::path& path, std::wstring& error);
    void Close();

    const void* data() const {
        return data_;
    }
    uint32_t width() const {
        return width_;
    }
    uint64_t size() const {
        return size_;
    }
    uint64_t Value(uint64_t index) const;

private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
    HANDLE mapping_ = nullptr;
    const uint8_t* mapped_ = nullptr;
    const uint8_t* data_ = nullptr;
    uint32_t width_ = 0;
    uint64_t size_ = 0;
};

}  // namespace gtasubs::native

