#include "App.h"

#include <windows.h>

namespace {

DWORD WINAPI StartupThread(LPVOID moduleValue) {
    const auto module = static_cast<HMODULE>(moduleValue);
    return static_cast<DWORD>(gtasubs::RunApplication(module));
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        HANDLE thread = CreateThread(nullptr, 0, StartupThread, instance, 0, nullptr);
        if (thread == nullptr) {
            return FALSE;
        }
        CloseHandle(thread);
    }
    return TRUE;
}

