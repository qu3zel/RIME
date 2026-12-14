cmake_minimum_required(VERSION 3.16)
project(Rime VERSION 1.3.1 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(Rime WIN32
    src/main.cpp
    src/config.cpp
    src/overlay.cpp
    src/window_tracker.cpp
    src/weather_engine.cpp
    src/weather_effects.cpp
    src/zen_hud.cpp
    src/desktop_diorama.cpp
    src/tray_ui.cpp
    src/audio_reactor.cpp
    src/ambient_sound.cpp
    src/live_weather.cpp
    src/media_tracker.cpp
    resources/rime.rc
)

target_include_directories(Rime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_compile_definitions(Rime PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(Rime PRIVATE
        /W4
        /permissive-
        /utf-8
        $<$<CONFIG:Release>:/O2 /Oi /GL /Gy>
    )
    target_link_options(Rime PRIVATE
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
else()
    target_compile_options(Rime PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wno-missing-field-initializers
        $<$<CONFIG:Release>:-O3 -ffunction-sections -fdata-sections>
    )
    target_link_options(Rime PRIVATE
        -municode
        -static
        -static-libgcc
        -static-libstdc++
        $<$<CONFIG:Release>:-Wl,--gc-sections -s>
    )
endif()

# Strictly link only native Windows OS system libraries
target_link_libraries(Rime PRIVATE
    d2d1
    dwrite
    d3d11
    dxgi
    dcomp
    dwmapi
    gdi32
    advapi32
    shell32
    user32
    ole32
    windowscodecs
    winhttp
)

set_target_properties(Rime PROPERTIES
    OUTPUT_NAME "Rime"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
)
