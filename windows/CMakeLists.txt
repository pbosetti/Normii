cmake_minimum_required(VERSION 3.24)
project(Normii LANGUAGES CXX)

# Normii's version: the latest vX.Y.Z git tag, 0.0.1 without one (as ../version.py). CI passes
# the release tag as -DNORMII_VERSION.
# shortcut: read at configure time, so a new tag needs a reconfigure (CI configures fresh).
if(NOT NORMII_VERSION OR NORMII_VERSION STREQUAL "0.0.0")
  execute_process(
    COMMAND git describe --tags --abbrev=0 --match "v[0-9]*.[0-9]*.[0-9]*"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE _tag OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(_tag MATCHES "^v([0-9]+[.][0-9]+[.][0-9]+)$")
    set(NORMII_VERSION ${CMAKE_MATCH_1})
  else()
    set(NORMII_VERSION 0.0.1)
  endif()
endif()
message(STATUS "Normii version ${NORMII_VERSION}")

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
    src/firmware.cpp src/overlay.cpp src/shortcuts.cpp src/capture.cpp
    src/normii.rc)
  target_include_directories(Normii PRIVATE src)
  target_compile_definitions(Normii PRIVATE "NORMII_VERSION_STR=\"${NORMII_VERSION}\"")
  set_source_files_properties(src/normii.rc PROPERTIES COMPILE_DEFINITIONS
    "NORMII_VERSION_COMMA=${_ver_comma},0")
  target_link_options(Normii PRIVATE /MANIFEST:NO)
  target_link_libraries(Normii PRIVATE core user32 gdi32 shell32 comctl32
    d3d11 dxgi hid setupapi dwmapi shcore advapi32 ole32)

  # Nesso firmware: nesso.bin and espflash.exe next to Normii.exe, as build.sh
  # does for the Mac app. Pass -DESPFLASH=<path> when espflash is not on PATH.
  find_program(ARDUINO_CLI arduino-cli)
  find_program(ESPFLASH espflash)
  if(ARDUINO_CLI AND ESPFLASH)
    set(_sketch ${CMAKE_CURRENT_SOURCE_DIR}/../NessoFirmware)
    file(GLOB _sketch_files CONFIGURE_DEPENDS
      ${_sketch}/*.ino ${_sketch}/*.cpp ${_sketch}/*.h)
    set(_fw_out ${CMAKE_CURRENT_BINARY_DIR}/nesso)
    list(GET _ver_parts 0 _major)
    list(GET _ver_parts 1 _minor)
    list(GET _ver_parts 2 _patch)
    set(_fw_version_flags "-DNORMII_VERSION_MAJOR=${_major} -DNORMII_VERSION_MINOR=${_minor} -DNORMII_VERSION_PATCH=${_patch}")
    add_custom_command(
      OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/nesso.bin
             ${CMAKE_CURRENT_BINARY_DIR}/espflash.exe
      COMMAND ${ARDUINO_CLI} compile --fqbn esp32:esp32:arduino_nesso_n1
              --export-binaries --output-dir ${_fw_out}
              --build-property "compiler.cpp.extra_flags=${_fw_version_flags}"
              ${_sketch}
      COMMAND ${CMAKE_COMMAND} -E copy ${_fw_out}/NessoFirmware.ino.merged.bin
              ${CMAKE_CURRENT_BINARY_DIR}/nesso.bin
      COMMAND ${CMAKE_COMMAND} -E copy ${ESPFLASH}
              ${CMAKE_CURRENT_BINARY_DIR}/espflash.exe
      DEPENDS ${_sketch_files}
      COMMENT "Building the Nesso firmware"
      VERBATIM)
    add_custom_target(firmware ALL
      DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/nesso.bin
              ${CMAKE_CURRENT_BINARY_DIR}/espflash.exe)
  else()
    message(STATUS "Nesso firmware not bundled: arduino-cli and espflash "
                   "must both be found (set -DESPFLASH=<path> if needed)")
  endif()
endif()
