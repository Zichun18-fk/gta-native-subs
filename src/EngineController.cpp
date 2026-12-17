#include "EngineController.h"

#include "Common.h"
#include "Logger.h"

#include <atomic>

namespace gtasubs {

struct EngineController::Impl {
    MatchEngine bridge;
    NativeMatchEngine native;
    std::atomic<bool> useNative{false};
};

EngineController::EngineController() : impl_(std::make_unique<Impl>()) {}

EngineController::~EngineController() {
    Shutdown();
}

bool EngineController::Start(const std::filesystem::path& engineRoot, const Config& config,
                             std::wstring& error) {
    Shutdown();
    const bool preferNative = config.nativeMatcher;
    if (preferNative) {
        std::wstring nativeError;
        if (impl_->native.Start(engineRoot, config, nativeError)) {
            impl_->useNative.store(true, std::memory_order_relaxed);
            Logger::Instance().Info("Using native C++ hash matcher");
            return true;
        }
        Logger::Instance().Warn("Native matcher unavailable, falling back to GameSub bridge: " +
                                WideToUtf8(nativeError));
        impl_->native.Shutdown();
    }

    impl_->useNative.store(false, std::memory_order_relaxed);
    if (!impl_->bridge.Start(engineRoot, config, error)) {
        return false;
    }
    Logger::Instance().Info("Using GameSub build 5 bridge matcher");
    return true;
}

void EngineController::Shutdown() {
    impl_->native.Shutdown();
    impl_->bridge.Shutdown();
    impl_->useNative.store(false, std::memory_order_relaxed);
}

void EngineController::PushAudio(const float* samples, size_t count) {
    if (impl_->useNative.load(std::memory_order_relaxed)) {
        impl_->native.PushAudio(samples, count);
    } else {
        impl_->bridge.PushAudio(samples, count);
    }
}

CaptionSnapshot EngineController::Snapshot() const {
    return impl_->useNative.load(std::memory_order_relaxed) ? impl_->native.Snapshot()
                                                             : impl_->bridge.Snapshot();
}

std::string EngineController::Status() const {
    return impl_->useNative.load(std::memory_order_relaxed) ? impl_->native.Status()
                                                             : impl_->bridge.Status();
}

bool EngineController::Running() const {
    return impl_->useNative.load(std::memory_order_relaxed) ? impl_->native.Running()
                                                             : impl_->bridge.Running();
}

bool EngineController::nativeActive() const {
    return impl_->useNative.load(std::memory_order_relaxed);
}

}  // namespace gtasubs

