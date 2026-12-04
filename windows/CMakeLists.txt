cmake_minimum_required(VERSION 3.24)
project(Normii LANGUAGES CXX)

set(NORMII_VERSION "0.0.0" CACHE STRING "Version stamped into Normii.exe")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(MSVC)
  add_compile_options(/W4 /utf-8)
else()
  add_compile_options(-Wall -Wextra)
endif()

include(FetchContent)
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(json)

# Portable core: no Windows headers.
add_library(core STATIC core/nesso.cpp core/pointer.cpp core/settings.cpp)
target_include_directories(core PUBLIC core)
target_link_libraries(core PRIVATE nlohmann_json::nlohmann_json)

enable_testing()
add_executable(core_test tests/core_test.cpp)
target_link_libraries(core_test PRIVATE core)
add_test(NAME core_test COMMAND core_test)

if(WIN32)
  add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
                          _WIN32_WINNT=0x0A00 WINVER=0x0A00)

  add_executable(nesso-probe src/probe.cpp src/nesso_input.cpp)
  target_include_directories(nesso-probe PRIVATE src)
  target_link_libraries(nesso-probe PRIVATE core user32 hid)

  # Version "X.Y.Z" -> "X,Y,Z,0" for VERSIONINFO.
  string(REGEX MATCHALL "[0-9]+" _ver_parts "${NORMII_VERSION}")
  list(APPEND _ver_parts 0 0 0)
  list(SUBLIST _ver_parts 0 3 _ver_parts)
  list(JOIN _ver_parts "," _ver_comma)

  add_executable(Normii WIN32
    src/main.cpp src/app.cpp src/tray.cpp src/panel.cpp src/nesso_input.cpp
    src/firmware.cpp src/overlay.cpp src/normii.rc)
  target_include_directories(Normii PRIVATE src)
  set_source_files_properties(src/normii.rc PROPERTIES COMPILE_DEFINITIONS
    "NORMII_VERSION_COMMA=${_ver_comma},0;NORMII_VERSION_STR=\"${NORMII_VERSION}\"")
  target_link_options(Normii PRIVATE /MANIFEST:NO)
  target_link_libraries(Normii PRIVATE core user32 gdi32 shell32 comctl32
    magnification hid setupapi dwmapi shcore advapi32 ole32)
endif()
