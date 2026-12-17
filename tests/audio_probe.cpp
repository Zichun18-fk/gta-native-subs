#include <windows.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <iostream>

using Microsoft::WRL::ComPtr;

namespace {

constexpr GUID kMmDeviceEnumeratorClass{
    0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};

}  // namespace

void ProbeDevice(IMMDevice* rawDevice, bool isDefault) {
    ComPtr<IMMDevice> device(rawDevice);
    LPWSTR id = nullptr;
    device->GetId(&id);
    std::wcout << L"\nendpoint" << (isDefault ? L" [default]" : L"") << L": "
               << (id != nullptr ? id : L"-") << L'\n';
    CoTaskMemFree(id);

    ComPtr<IAudioEndpointVolume> volume;
    if (SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                   reinterpret_cast<void**>(volume.GetAddressOf())))) {
        BOOL muted = FALSE;
        float level = 0.0f;
        volume->GetMute(&muted);
        volume->GetMasterVolumeLevelScalar(&level);
        std::wcout << L"mute=" << (muted ? 1 : 0) << L" volume=" << level << L'\n';
    }

    ComPtr<IAudioSessionManager2> manager;
    if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(manager.GetAddressOf())))) {
        std::wcout << L"session manager failed\n";
        return;
    }
    ComPtr<IAudioSessionEnumerator> sessions;
    if (FAILED(manager->GetSessionEnumerator(sessions.GetAddressOf()))) {
        return;
    }
    int count = 0;
    sessions->GetCount(&count);
    std::wcout << L"sessions=" << count << L'\n';
    for (int index = 0; index < count; ++index) {
        ComPtr<IAudioSessionControl> control;
        if (FAILED(sessions->GetSession(index, control.GetAddressOf()))) {
            continue;
        }
        ComPtr<IAudioSessionControl2> control2;
        control.As(&control2);
        DWORD processId = 0;
        AudioSessionState state = AudioSessionStateExpired;
        if (control2) {
            control2->GetProcessId(&processId);
        }
        control->GetState(&state);
        float peak = 0.0f;
        ComPtr<IAudioMeterInformation> meter;
        if (SUCCEEDED(control.As(&meter))) {
            meter->GetPeakValue(&peak);
        }
        BOOL sessionMuted = FALSE;
        float sessionVolume = 1.0f;
        ComPtr<ISimpleAudioVolume> simpleVolume;
        if (SUCCEEDED(control.As(&simpleVolume))) {
            simpleVolume->GetMute(&sessionMuted);
            simpleVolume->GetMasterVolume(&sessionVolume);
        }
        LPWSTR display = nullptr;
        control->GetDisplayName(&display);
        std::wcout << L"  session pid=" << processId << L" state=" << static_cast<int>(state)
                   << L" peak=" << peak << L" mute=" << (sessionMuted ? 1 : 0)
                   << L" volume=" << sessionVolume
                   << L" name=" << (display != nullptr ? display : L"-") << L'\n';
        CoTaskMemFree(display);
    }
}

int wmain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(kMmDeviceEnumeratorClass, nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(enumerator.GetAddressOf())))) {
        std::wcout << L"enumerator failed\n";
        return 1;
    }
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, device.GetAddressOf()))) {
        std::wcout << L"default endpoint failed\n";
        return 1;
    }
    ProbeDevice(device.Get(), true);
    ComPtr<IMMDeviceCollection> collection;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE,
                                                 collection.GetAddressOf()))) {
        UINT count = 0;
        collection->GetCount(&count);
        LPWSTR defaultId = nullptr;
        device->GetId(&defaultId);
        for (UINT index = 0; index < count; ++index) {
            ComPtr<IMMDevice> item;
            if (FAILED(collection->Item(index, item.GetAddressOf()))) {
                continue;
            }
            LPWSTR id = nullptr;
            item->GetId(&id);
            const bool isDefault = id != nullptr && defaultId != nullptr &&
                                   wcscmp(id, defaultId) == 0;
            CoTaskMemFree(id);
            if (!isDefault) {
                ProbeDevice(item.Get(), false);
            }
        }
        CoTaskMemFree(defaultId);
    }
    CoUninitialize();
    return 0;
}

