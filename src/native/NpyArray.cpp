#include "native/NpyArray.h"

#include "Common.h"

#include <cstring>

namespace gtasubs::native {

namespace {

uint32_t HeaderLength(const uint8_t* bytes, size_t available) {
    if (available < 10 || bytes[0] != 0x93 || bytes[1] != 'N' || bytes[2] != 'U' ||
        bytes[3] != 'M' || bytes[4] != 'P' || bytes[5] != 'Y') {
        return 0;
    }
    const uint8_t major = bytes[6];
    if (major == 1) {
        return static_cast<uint32_t>(bytes[8]) | (static_cast<uint32_t>(bytes[9]) << 8);
    }
    if ((major == 2 || major == 3) && available >= 12) {
        return static_cast<uint32_t>(bytes[8]) | (static_cast<uint32_t>(bytes[9]) << 8) |
               (static_cast<uint32_t>(bytes[10]) << 16) |
               (static_cast<uint32_t>(bytes[11]) << 24);
    }
    return 0;
}

std::string ExtractQuoted(const std::string& header, const char* key) {
    size_t position = header.find(key);
    if (position == std::string::npos) {
        return {};
    }
    position = header.find(':', position);
    if (position == std::string::npos) {
        return {};
    }
    position = header.find_first_of("'\"", position);
    if (position == std::string::npos) {
        return {};
    }
    const char quote = header[position];
    const size_t end = header.find(quote, position + 1);
    return end == std::string::npos ? std::string() : header.substr(position + 1, end - position - 1);
}

uint64_t ParseFirstDimension(const std::string& header) {
    size_t position = header.find("shape");
    if (position == std::string::npos) {
        return 0;
    }
    position = header.find('(', position);
    if (position == std::string::npos) {
        return 0;
    }
    ++position;
    while (position < header.size() && header[position] == ' ') {
        ++position;
    }
    uint64_t value = 0;
    while (position < header.size() && header[position] >= '0' && header[position] <= '9') {
        value = value * 10 + static_cast<uint64_t>(header[position] - '0');
        ++position;
    }
    return value;
}

}  // namespace

NpyArray::~NpyArray() {
    Close();
}

void NpyArray::Close() {
    if (mapped_ != nullptr) {
        UnmapViewOfFile(mapped_);
        mapped_ = nullptr;
    }
    if (mapping_ != nullptr) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
    if (file_ != INVALID_HANDLE_VALUE) {
        CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
    }
    data_ = nullptr;
    width_ = 0;
    size_ = 0;
}

bool NpyArray::Load(const std::filesystem::path& path, std::wstring& error) {
    Close();
    file_ = CreateFileW(path.wstring().c_str(), GENERIC_READ,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) {
        error = L"Cannot open NPY file: " + path.wstring();
        return false;
    }
    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(file_, &fileSize) || fileSize.QuadPart <= 0) {
        error = L"Invalid NPY file size: " + path.wstring();
        Close();
        return false;
    }
    mapping_ = CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (mapping_ == nullptr) {
        error = L"Cannot map NPY file: " + path.wstring();
        Close();
        return false;
    }
    mapped_ = static_cast<const uint8_t*>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0));
    if (mapped_ == nullptr) {
        error = L"Cannot view NPY file: " + path.wstring();
        Close();
        return false;
    }
    const size_t totalSize = static_cast<size_t>(fileSize.QuadPart);
    const uint32_t headerLength = HeaderLength(mapped_, totalSize);
    const size_t headerOffset = mapped_[6] == 1 ? 10 : 12;
    if (headerLength == 0 || headerOffset + headerLength > totalSize) {
        error = L"Invalid NPY header: " + path.wstring();
        Close();
        return false;
    }
    const std::string header(reinterpret_cast<const char*>(mapped_ + headerOffset), headerLength);
    const std::string descriptor = ExtractQuoted(header, "descr");
    if (descriptor.empty()) {
        error = L"NPY descriptor missing: " + path.wstring();
        Close();
        return false;
    }
    width_ = static_cast<uint32_t>(descriptor.back() - '0');
    if (width_ != 1 && width_ != 2 && width_ != 4 && width_ != 8) {
        error = L"Unsupported NPY element width: " + Utf8ToWide(descriptor);
        Close();
        return false;
    }
    size_ = ParseFirstDimension(header);
    const size_t dataOffset = headerOffset + headerLength;
    if (size_ == 0 || totalSize - dataOffset != size_ * width_) {
        error = L"NPY shape does not match file size: " + path.wstring();
        Close();
        return false;
    }
    data_ = mapped_ + dataOffset;
    return true;
}

uint64_t NpyArray::Value(uint64_t index) const {
    if (data_ == nullptr || index >= size_) {
        return 0;
    }
    uint64_t value = 0;
    std::memcpy(&value, data_ + index * width_, width_);
    return value;
}

}  // namespace gtasubs::native
