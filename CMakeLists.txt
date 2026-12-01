cmake_minimum_required(VERSION 3.20)
project(ScriptSmooth VERSION 1.0.0 LANGUAGES CXX)

if(NOT MSVC)
    message(FATAL_ERROR "ScriptSmooth must be built with MSVC (Visual Studio 2022) or clang-cl for Windows x64.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Minecraft Bedrock is x64 only. Configure with: cmake -A x64")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT: the DLL then needs no extra Visual C++ runtime beyond what the loader already requires.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(ScriptSmooth SHARED
    src/dllmain.cpp
    src/Config.cpp
    src/CpuTopology.cpp
    src/Governor.cpp
    src/Log.cpp
)

target_compile_definitions(ScriptSmooth PRIVATE
    UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00
    SS_VERSION="${PROJECT_VERSION}"
)
target_compile_options(ScriptSmooth PRIVATE /W4 /utf-8 /permissive- /EHsc /Zc:__cplusplus)

# Lay out a ready-to-import mod folder next to the DLL: package/ScriptSmooth/{dll, manifest.json, config.ini}
set(PKG_DIR "${CMAKE_BINARY_DIR}/package/ScriptSmooth")
configure_file("${CMAKE_SOURCE_DIR}/manifest.json.in" "${CMAKE_BINARY_DIR}/manifest.json" @ONLY)
add_custom_command(TARGET ScriptSmooth POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PKG_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:ScriptSmooth>" "${PKG_DIR}/ScriptSmooth.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/manifest.json" "${PKG_DIR}/manifest.json"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/config.ini" "${PKG_DIR}/config.ini"
    COMMENT "Packaging mod folder -> ${PKG_DIR}"
)
