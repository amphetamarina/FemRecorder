cmake_minimum_required(VERSION 3.24)
cmake_policy(SET CMP0091 NEW)
project(FemRecorder VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Link MSVC C++ runtime statically in Release so FemRecorder.exe is a standalone single binary
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Core DSP library (platform-independent C++20, testable offline)
add_library(fem_dsp STATIC
    src/dsp/fft.cpp
    src/dsp/pitch_yin.cpp
    src/dsp/formants_lpc.cpp
    src/dsp/vocal_weight.cpp
    src/dsp/voice_analyzer.cpp
    src/dsp/time_stretch.cpp
)
target_include_directories(fem_dsp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

if(MSVC)
    target_compile_options(fem_dsp PRIVATE /W4 /utf-8 /EHsc)
else()
    target_compile_options(fem_dsp PRIVATE -Wall -Wextra)
endif()

# Audio & persistence library (Windows WASAPI + Media Foundation + WAV/cache I/O)
if(WIN32)
    add_library(fem_core STATIC
        src/audio/wav_io.cpp
        src/audio/mf_io.cpp
        src/audio/wasapi_engine.cpp
        src/app/recording_library.cpp
        src/app/app_settings.cpp
    )
    target_include_directories(fem_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(fem_core PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(fem_core PUBLIC
        fem_dsp
        ole32
        uuid
        avrt
        mfplat
        mfreadwrite
        mfuuid
        propsys
        shell32
        shlwapi
    )
    if(MSVC)
        target_compile_options(fem_core PRIVATE /W4 /utf-8 /EHsc)
    endif()

    # Main Windows 11 desktop application
    add_executable(FemRecorder WIN32
        src/main.cpp
        src/ui/theme.cpp
        src/ui/strings.cpp
        src/ui/d2d_renderer.cpp
        src/ui/main_window.cpp
        resources/femrecorder.rc
    )
    target_include_directories(FemRecorder PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/resources)
    target_link_libraries(FemRecorder PRIVATE
        fem_core
        d2d1
        dwrite
        dwmapi
        uxtheme
        comdlg32
        user32
        gdi32
    )
    if(MSVC)
        target_compile_options(FemRecorder PRIVATE /W4 /utf-8 /EHsc)
        # Manifest is already embedded via resources/femrecorder.rc
        target_link_options(FemRecorder PRIVATE /MANIFEST:NO)
    endif()
endif()

# Unit tests
enable_testing()
add_executable(fem_dsp_tests tests/dsp_tests.cpp)
target_link_libraries(fem_dsp_tests PRIVATE fem_dsp)
if(MSVC)
    target_compile_options(fem_dsp_tests PRIVATE /W4 /utf-8 /EHsc)
endif()
add_test(NAME dsp_tests COMMAND fem_dsp_tests)

if(WIN32)
    add_executable(fem_io_tests tests/io_tests.cpp)
    target_link_libraries(fem_io_tests PRIVATE fem_core)
    if(MSVC)
        target_compile_options(fem_io_tests PRIVATE /W4 /utf-8 /EHsc)
    endif()
    add_test(NAME io_tests COMMAND fem_io_tests)
endif()
