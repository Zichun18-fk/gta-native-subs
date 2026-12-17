cmake_minimum_required(VERSION 3.25)

project(GTA6NativeSubs VERSION 1.3.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(gtasubs SHARED
    src/dllmain.cpp
    src/App.cpp
    src/Common.cpp
    src/Config.cpp
    src/EngineController.cpp
    src/Logger.cpp
    src/MatchEngine.cpp
    src/NativeMatchEngine.cpp
    src/OverlayWindow.cpp
    src/ProcessLoopbackCapture.cpp
    src/SettingsWindow.cpp
    src/SubtitleRenderer.cpp
    src/TargetHooks.cpp
    src/WaveAudioTracker.cpp
    src/native/CompactMatcher.cpp
    src/native/Fingerprint.cpp
    src/native/GameSubCompat.cpp
    src/native/NpyArray.cpp
    src/native/PoliceNativeMatcher.cpp
    src/native/WaveformTemplates.cpp
    src/native/WaveformVerifier.cpp
    third_party/minhook/src/buffer.c
    third_party/minhook/src/hook.c
    third_party/minhook/src/trampoline.c
    third_party/minhook/src/hde/hde32.c
    third_party/minhook/src/hde/hde64.c
    third_party/miniz/miniz_tinfl.c
)

target_compile_definitions(gtasubs PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

target_include_directories(gtasubs PRIVATE
    src
    third_party
    third_party/minhook/include
    third_party/minhook/src
)

target_compile_options(gtasubs PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:/utf-8 /W4 /permissive->
    $<$<COMPILE_LANGUAGE:C>:/W0>
)

set_target_properties(gtasubs PROPERTIES
    OUTPUT_NAME gtasubs
    SUFFIX ".asi"
    PREFIX ""
)

target_link_libraries(gtasubs PRIVATE
    user32
    gdi32
    gdiplus
    advapi32
    ole32
    oleaut32
    mmdevapi
    propsys
    shell32
    dwmapi
    psapi
    winsqlite3
    comctl32
)

