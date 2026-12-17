#include "ProcessLoopbackCapture.h"

#include "Common.h"

#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

namespace gtasubs {

namespace {

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::FtmBase;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

constexpr GUID kMmDeviceEnumeratorClass{
    0xbcde0395,
    0xe52f,
    0x467c,
    {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};

class ActivationHandler final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, FtmBase,
                          IActivateAudioInterfaceCompletionHandler> {
public:
    ActivationHandler() : completed_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

    STDMETHODIMP ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        HRESULT activateResult = E_UNEXPECTED;
        ComPtr<IUnknown> unknown;
        HRESULT result = operation != nullptr
                             ? operation->GetActivateResult(&activateResult, unknown.GetAddressOf())
                             : E_POINTER;
        if (SUCCEEDED(result)) {
            result = activateResult;
        }
        if (SUCCEEDED(result)) {
            result = unknown.As(&audioClient_);
        }
        result_ = result;
        if (completed_ != nullptr) {
            SetEvent(completed_);
        }
        return S_OK;
    }

    HANDLE completed() const {
        return completed_;
    }
    HRESULT result() const {
        return result_;
    }
    ComPtr<IAudioClient> audioClient() const {
        return audioClient_;
    }

protected:
    ~ActivationHandler() override {
        if (completed_ != nullptr) {
            CloseHandle(completed_);
        }
    }

private:
    HANDLE completed_ = nullptr;
    HRESULT result_ = E_UNEXPECTED;
    ComPtr<IAudioClient> audioClient_;
};

std::wstring HexHresult(HRESULT result) {
    wchar_t buffer[32]{};
    swprintf_s(buffer, L"0x%08X", static_cast<unsigned int>(result));
    return buffer;
}

}  // namespace

struct ProcessLoopbackCapture::Impl {
    std::atomic<bool> stopRequested{false};
    HANDLE initDone = nullptr;
    HRESULT initResult = E_UNEXPECTED;
    std::wstring failure;
    AudioCallback audioCallback;
    ErrorCallback errorCallback;
    std::thread captureThread;

    bool RunCapture(DWORD processId, bool includeProcessTree, bool defaultDevice) {
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        const bool uninitializeCom = SUCCEEDED(comResult);
        if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) {
            failure = L"COM initialization failed: " + HexHresult(comResult);
            return false;
        }
        auto releaseCom = [&] {
            if (uninitializeCom) {
                CoUninitialize();
            }
        };

        HANDLE sampleReady = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (sampleReady == nullptr) {
            failure = L"CreateEventW failed: " + Utf8ToWide(FormatWindowsError(GetLastError()));
            releaseCom();
            return false;
        }
        auto closeSampleReady = [&] { CloseHandle(sampleReady); };

        ComPtr<IAudioClient> audioClient;
        if (defaultDevice) {
            ComPtr<IMMDeviceEnumerator> enumerator;
            HRESULT result = CoCreateInstance(kMmDeviceEnumeratorClass, nullptr, CLSCTX_ALL,
                                              IID_PPV_ARGS(enumerator.GetAddressOf()));
            if (FAILED(result)) {
                failure = L"Cannot create MMDeviceEnumerator: " + HexHresult(result);
                closeSampleReady();
                releaseCom();
                return false;
            }
            ComPtr<IMMDevice> device;
            result = enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, device.GetAddressOf());
            if (FAILED(result)) {
                failure = L"Cannot get default render endpoint: " + HexHresult(result);
                closeSampleReady();
                releaseCom();
                return false;
            }
            result = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                      reinterpret_cast<void**>(audioClient.GetAddressOf()));
            if (FAILED(result)) {
                failure = L"Cannot activate default endpoint audio client: " + HexHresult(result);
                closeSampleReady();
                releaseCom();
                return false;
            }
        } else {
            AUDIOCLIENT_ACTIVATION_PARAMS activation{};
            activation.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
            activation.ProcessLoopbackParams.TargetProcessId = processId;
            activation.ProcessLoopbackParams.ProcessLoopbackMode =
                includeProcessTree ? PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE
                                   : PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

            PROPVARIANT params{};
            params.vt = VT_BLOB;
            params.blob.cbSize = sizeof(activation);
            params.blob.pBlobData = reinterpret_cast<BYTE*>(&activation);

            ComPtr<ActivationHandler> handler = Make<ActivationHandler>();
            ComPtr<IActivateAudioInterfaceAsyncOperation> activationOperation;
            const HRESULT activateCall = ActivateAudioInterfaceAsync(
                VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &params,
                handler.Get(), activationOperation.GetAddressOf());
            if (FAILED(activateCall)) {
                failure = L"ActivateAudioInterfaceAsync failed: " + HexHresult(activateCall);
                closeSampleReady();
                releaseCom();
                return false;
            }
            if (WaitForSingleObject(handler->completed(), 15'000) != WAIT_OBJECT_0) {
                failure = L"Audio activation timed out";
                closeSampleReady();
                releaseCom();
                return false;
            }
            if (FAILED(handler->result())) {
                failure = L"Process loopback activation failed: " + HexHresult(handler->result());
                closeSampleReady();
                releaseCom();
                return false;
            }
            audioClient = handler->audioClient();
        }

        if (!audioClient) {
            failure = L"Activated audio client is null";
            closeSampleReady();
            releaseCom();
            return false;
        }

        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        format.nChannels = 1;
        format.nSamplesPerSec = 11'025;
        format.wBitsPerSample = 32;
        format.nBlockAlign = static_cast<WORD>(format.nChannels * format.wBitsPerSample / 8);
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

        constexpr DWORD kFlags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                 AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                 AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        HRESULT result =
            audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, kFlags, 0, 0, &format, nullptr);
        if (FAILED(result)) {
            failure = L"IAudioClient::Initialize failed: " + HexHresult(result);
            closeSampleReady();
            releaseCom();
            return false;
        }
        result = audioClient->SetEventHandle(sampleReady);
        if (FAILED(result)) {
            failure = L"IAudioClient::SetEventHandle failed: " + HexHresult(result);
            closeSampleReady();
            releaseCom();
            return false;
        }

        ComPtr<IAudioCaptureClient> captureClient;
        result = audioClient->GetService(IID_PPV_ARGS(captureClient.GetAddressOf()));
        if (FAILED(result)) {
            failure = L"IAudioClient::GetService failed: " + HexHresult(result);
            closeSampleReady();
            releaseCom();
            return false;
        }
        result = audioClient->Start();
        if (FAILED(result)) {
            failure = L"IAudioClient::Start failed: " + HexHresult(result);
            closeSampleReady();
            releaseCom();
            return false;
        }

        initResult = S_OK;
        SetEvent(initDone);

        std::vector<float> silence(1103, 0.0f);
        int64_t lastPacketAt = NowMicroseconds();
        int64_t nextSilenceAt = lastPacketAt + 150'000;
        while (!stopRequested.load(std::memory_order_relaxed)) {
            const DWORD wait = WaitForSingleObject(sampleReady, 50);
            for (;;) {
                UINT32 packetFrames = 0;
                if (FAILED(captureClient->GetNextPacketSize(&packetFrames)) || packetFrames == 0) {
                    break;
                }
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                UINT64 devicePosition = 0;
                UINT64 qpcPosition = 0;
                if (FAILED(captureClient->GetBuffer(&data, &frames, &flags, &devicePosition,
                                                    &qpcPosition))) {
                    break;
                }
                lastPacketAt = NowMicroseconds();
                nextSilenceAt = lastPacketAt + 150'000;
                if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr) {
                    if (audioCallback) {
                        audioCallback(silence.data(), frames);
                    }
                } else if (audioCallback) {
                    audioCallback(reinterpret_cast<const float*>(data), frames);
                }
                captureClient->ReleaseBuffer(frames);
            }
            if (wait == WAIT_TIMEOUT) {
                const int64_t now = NowMicroseconds();
                if (now >= nextSilenceAt && audioCallback) {
                    audioCallback(silence.data(), silence.size());
                    nextSilenceAt = now + 100'000;
                }
            }
        }

        audioClient->Stop();
        closeSampleReady();
        releaseCom();
        return true;
    }
};

ProcessLoopbackCapture::ProcessLoopbackCapture() : impl_(std::make_unique<Impl>()) {}

ProcessLoopbackCapture::~ProcessLoopbackCapture() {
    Stop();
}

bool ProcessLoopbackCapture::Start(DWORD processId, bool includeProcessTree, bool defaultDevice,
                                   AudioCallback audioCallback, ErrorCallback errorCallback,
                                   std::wstring& error) {
    Stop();
    if (impl_->initDone != nullptr) {
        CloseHandle(impl_->initDone);
        impl_->initDone = nullptr;
    }

    impl_->initDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (impl_->initDone == nullptr) {
        error = L"CreateEventW failed for capture initialization";
        return false;
    }
    impl_->stopRequested.store(false, std::memory_order_relaxed);
    impl_->initResult = E_UNEXPECTED;
    impl_->failure.clear();
    impl_->audioCallback = std::move(audioCallback);
    impl_->errorCallback = std::move(errorCallback);

    impl_->captureThread = std::thread([this, processId, includeProcessTree, defaultDevice] {
        const bool ok = impl_->RunCapture(processId, includeProcessTree, defaultDevice);
        if (!ok && impl_->initDone != nullptr) {
            SetEvent(impl_->initDone);
        }
        if (!ok && impl_->errorCallback && !impl_->failure.empty()) {
            impl_->errorCallback(impl_->failure);
        }
    });

    const DWORD wait = WaitForSingleObject(impl_->initDone, 15'000);
    if (wait != WAIT_OBJECT_0 || FAILED(impl_->initResult)) {
        error = wait != WAIT_OBJECT_0 ? L"Loopback capture initialization timed out"
                                      : impl_->failure;
        impl_->stopRequested.store(true, std::memory_order_relaxed);
        if (impl_->captureThread.joinable()) {
            impl_->captureThread.join();
        }
        return false;
    }
    return true;
}

void ProcessLoopbackCapture::Stop() {
    if (!impl_) {
        return;
    }
    impl_->stopRequested.store(true, std::memory_order_relaxed);
    if (impl_->captureThread.joinable()) {
        impl_->captureThread.join();
    }
    if (impl_->initDone != nullptr) {
        CloseHandle(impl_->initDone);
        impl_->initDone = nullptr;
    }
}

}  // namespace gtasubs
