# Gooseify's screens drawn with sample data into PNG files, on any OS and without the game or a
# GPU. For checking the look of a UI change:
#   cmake -S tools/preview -B build-preview
#   cmake --build build-preview
#   build-preview/gooseify_preview <out dir> [width height]
cmake_minimum_required(VERSION 3.24)
project(GooseifyPreview LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include(FetchContent)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.8 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)
FetchContent_Declare(json URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
FetchContent_MakeAvailable(json)

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
include(${ROOT}/cmake/fonts.cmake)
goose_embed_fonts(${CMAKE_BINARY_DIR}/generated/fonts_data.cpp)
file(WRITE ${CMAKE_BINARY_DIR}/generated/version.h "#pragma once\n#define GOOSE_VERSION \"preview\"\n")

file(GLOB ui_sources ${ROOT}/core/ui/*.cpp)
add_executable(gooseify_preview
  main.cpp
  stubs.cpp
  ${ui_sources}
  ${ROOT}/launcher/view.cpp
  ${ROOT}/core/game/parse.cpp
  ${ROOT}/core/stats/modes.cpp
  ${CMAKE_BINARY_DIR}/generated/fonts_data.cpp
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
target_include_directories(gooseify_preview PRIVATE shim ${ROOT}/core ${ROOT} ${imgui_SOURCE_DIR} ${CMAKE_BINARY_DIR}/generated)
if(NOT WIN32)
  target_include_directories(gooseify_preview BEFORE PRIVATE shim/posix)  # a stand-in <windows.h>
else()
  target_compile_definitions(gooseify_preview PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()
target_link_libraries(gooseify_preview PRIVATE nlohmann_json::nlohmann_json)
