#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace gtasubs {

inline constexpr wchar_t kModName[] = L"gtasubs.asi";
inline constexpr wchar_t kModVersion[] = L"1.1.2";

std::wstring Utf8ToWide(std::string_view value);
std::string WideToUtf8(std::wstring_view value);
std::wstring Trim(std::wstring_view value);
std::wstring GetModulePath(HMODULE module);
std::filesystem::path ModuleDirectory(HMODULE module);
int64_t NowMicroseconds();
std::string FormatWindowsError(unsigned long error);
bool WriteAll(HANDLE handle, const void* data, size_t size);

}  // namespace gtasubs

