cmake_minimum_required(VERSION 3.24)
project(Gooseify LANGUAGES C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Minecraft runs on 64-bit Java. Configure with: cmake -B build -A x64")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT so the DLL doesn't need the VC++ redistributable inside the game process.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Lets CMake 4.x configure dependencies that still declare very old minimum versions.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

include(FetchContent)

# --- Dear ImGui (no CMake project of its own; we build the files we need) ---
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.91.8
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl2.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC opengl32 dwmapi)
# Or it loads Windows' controller library into the game and asks it for buttons every frame.
target_compile_definitions(imgui PRIVATE IMGUI_IMPL_WIN32_DISABLE_GAMEPAD)

# --- MinHook (SOURCE_SUBDIR trick: fetch only, build our own static target) ---
FetchContent_Declare(minhook
  GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
  GIT_TAG v1.3.4
  GIT_SHALLOW TRUE
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(minhook)

add_library(minhook STATIC
  ${minhook_SOURCE_DIR}/src/buffer.c
  ${minhook_SOURCE_DIR}/src/hook.c
  ${minhook_SOURCE_DIR}/src/trampoline.c
  ${minhook_SOURCE_DIR}/src/hde/hde64.c)
target_include_directories(minhook PUBLIC ${minhook_SOURCE_DIR}/include)

# --- nlohmann/json ---
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz)
FetchContent_MakeAvailable(json)

# --- JNI headers (only headers; jvm.dll is found at runtime inside the game) ---
set(GOOSE_JDK "$ENV{JAVA_HOME}" CACHE PATH "JDK folder; only include/jni.h is used")
if(NOT EXISTS "${GOOSE_JDK}/include/jni.h")
  file(GLOB _jdks "C:/Program Files/Java/jdk*" "C:/Program Files/Eclipse Adoptium/jdk*" "C:/Program Files/Microsoft/jdk*")
  foreach(_jdk IN LISTS _jdks)
    if(EXISTS "${_jdk}/include/jni.h")
      set(GOOSE_JDK "${_jdk}" CACHE PATH "" FORCE)
      break()
    endif()
  endforeach()
endif()
if(NOT EXISTS "${GOOSE_JDK}/include/jni.h")
  message(FATAL_ERROR "No JDK found. Install one or pass -DGOOSE_JDK=<path to JDK>.")
endif()
message(STATUS "JNI headers from ${GOOSE_JDK}")

# --- gooseify.dll (injected into the game) ---
add_library(gooseify_core SHARED
  core/dllmain.cpp
  core/core.cpp
  core/util/log.cpp
  core/util/crash.cpp
  core/util/perf.cpp
  core/util/threads.cpp
  core/notify.cpp
  core/util/paths.cpp
  core/util/files.cpp
  core/util/secret.cpp
  core/config.cpp
  core/util/report.cpp
  core/util/report_text.cpp
  core/net/http.cpp
  core/net/updates.cpp
  core/net/update_parse.cpp
  core/stats/hypixel.cpp
  core/stats/providers.cpp
  core/stats/session.cpp
  core/stats/quests.cpp
  core/stats/calc.cpp
  core/stats/modes.cpp
  core/stats/tag_parse.cpp
  core/stats/encounters.cpp
  core/stats/notes.cpp
  core/stats/backup.cpp
  core/game/jvm.cpp
  core/game/chat.cpp
  core/game/parse.cpp
  core/game/live_game.cpp
  core/game/party.cpp
  core/game/card.cpp
  core/game/lookup.cpp
  core/game/autoplay.cpp
  core/game/game.cpp
  core/game/chat_reader.cpp
  core/game/tab_stats.cpp
  core/game/sidebar.cpp
  core/game/tablist.cpp
  core/game/hud.cpp
  core/game/generators.cpp
  core/game/log_watcher.cpp
  core/render/hook.cpp
  core/render/draw.cpp
  core/ui/theme.cpp
  core/ui/widgets.cpp
  core/ui/hud.cpp
  core/ui/columns.cpp
  core/ui/rows.cpp
  core/ui/place.cpp
  core/ui/search.cpp
  core/ui/controls.cpp
  core/ui/tablist.cpp
  core/ui/hud_overlay.cpp
  core/ui/hud_session.cpp
  core/ui/hud_game.cpp
  core/ui/hud_quests.cpp
  core/ui/hud_notify.cpp
  core/ui/menu.cpp
  core/ui/notes.cpp
  core/ui/ui.cpp)
set_target_properties(gooseify_core PROPERTIES OUTPUT_NAME gooseify)

# --- Version: `git describe` into generated/version.h, refreshed on every build ---
set(GOOSE_GENERATED "${CMAKE_BINARY_DIR}/generated")
set(GOOSE_VERSION_ARGS -DSRC=${CMAKE_SOURCE_DIR} -DOUT=${GOOSE_GENERATED}/version.h -P ${CMAKE_SOURCE_DIR}/cmake/version.cmake)
execute_process(COMMAND ${CMAKE_COMMAND} ${GOOSE_VERSION_ARGS})  # so the header exists right after configure
add_custom_target(gooseify_version
  COMMAND ${CMAKE_COMMAND} ${GOOSE_VERSION_ARGS}
  BYPRODUCTS ${GOOSE_GENERATED}/version.h
  COMMENT "Reading Gooseify's version from git")
add_dependencies(gooseify_core gooseify_version)
target_include_directories(gooseify_core PRIVATE ${GOOSE_GENERATED})

# --- Fonts: assets/fonts (Inter, Lucide) as byte arrays inside the DLL ---
include(cmake/fonts.cmake)
goose_embed_fonts(${GOOSE_GENERATED}/fonts_data.cpp)
target_sources(gooseify_core PRIVATE ${GOOSE_GENERATED}/fonts_data.cpp core/ui/sample.cpp core/gooseify.rc)
target_include_directories(gooseify_core PRIVATE core "${GOOSE_JDK}/include" "${GOOSE_JDK}/include/win32")
target_compile_definitions(gooseify_core PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(gooseify_core PRIVATE imgui minhook nlohmann_json::nlohmann_json winhttp)
# Symbols for Release too, so crash offsets in gooseify.log can be mapped to functions.
# /OPT:REF and /OPT:ICF are set again because /DEBUG would otherwise turn them off.
target_compile_options(gooseify_core PRIVATE $<$<CONFIG:Release>:/Zi>)
target_link_options(gooseify_core PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)

# --- Gooseify.exe (finds games and loads the DLL into them) ---
add_executable(gooseify_launcher WIN32
  launcher/main.cpp
  launcher/inject.cpp
  launcher/settings.cpp
  launcher/view.cpp
  launcher/launcher.rc
  # The menu's look, and the parts of the DLL it shares.
  core/ui/theme.cpp
  core/ui/controls.cpp
  core/ui/search.cpp
  core/net/http.cpp
  core/net/updates.cpp
  core/net/update_parse.cpp
  core/util/crash.cpp
  core/util/files.cpp
  core/util/log.cpp
  core/util/paths.cpp
  core/util/report.cpp
  core/util/report_text.cpp
  core/util/threads.cpp
  ${GOOSE_GENERATED}/fonts_data.cpp)
set_target_properties(gooseify_launcher PROPERTIES OUTPUT_NAME Gooseify)
target_include_directories(gooseify_launcher PRIVATE core ${GOOSE_GENERATED})
target_compile_definitions(gooseify_launcher PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
target_link_libraries(gooseify_launcher PRIVATE imgui nlohmann_json::nlohmann_json winhttp dwmapi opengl32)
add_dependencies(gooseify_launcher gooseify_core gooseify_version)  # the DLL first: both use fonts_data.cpp

# --- Unit tests: the pure parsing and maths, no game needed. Run with: ctest -C Release ---
option(GOOSE_TESTS "Build the unit tests (gooseify_tests)" ON)
if(GOOSE_TESTS)
  enable_testing()
  add_executable(gooseify_tests
    tests/tests.cpp
    core/game/parse.cpp
    core/game/live_game.cpp
    core/game/party.cpp
    core/ui/rows.cpp
    core/ui/place.cpp
    core/ui/search.cpp
    core/stats/calc.cpp
    core/stats/modes.cpp
    core/stats/tag_parse.cpp
    core/net/update_parse.cpp
    core/util/report_text.cpp)
  target_include_directories(gooseify_tests PRIVATE core)
  target_link_libraries(gooseify_tests PRIVATE nlohmann_json::nlohmann_json)
  add_test(NAME unit COMMAND gooseify_tests)

  # The stats cache, tag services, encounters and config, against a made-up network.
  add_executable(gooseify_state_tests
    tests/state_tests.cpp
    core/config.cpp
    core/util/secret.cpp
    core/util/files.cpp
    core/game/autoplay.cpp
    core/game/card.cpp
    core/game/lookup.cpp
    core/game/parse.cpp
    core/stats/hypixel.cpp
    core/stats/providers.cpp
    core/stats/encounters.cpp
    core/stats/notes.cpp
    core/stats/backup.cpp
    core/stats/calc.cpp
    core/stats/modes.cpp
    core/stats/tag_parse.cpp)
  target_include_directories(gooseify_state_tests PRIVATE core)
  target_compile_definitions(gooseify_state_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(gooseify_state_tests PRIVATE nlohmann_json::nlohmann_json)
  add_test(NAME state COMMAND gooseify_state_tests)

  # Chat, the sidebar and the tab list as they come in, and what's sent because of them.
  add_executable(gooseify_chat_tests
    tests/chat_tests.cpp
    core/game/autoplay.cpp
    core/game/chat.cpp
    core/game/generators.cpp
    core/game/live_game.cpp
    core/game/parse.cpp
    core/game/party.cpp
    core/stats/calc.cpp
    core/stats/modes.cpp)
  target_include_directories(gooseify_chat_tests PRIVATE core)
  target_compile_definitions(gooseify_chat_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(gooseify_chat_tests PRIVATE nlohmann_json::nlohmann_json)
  add_test(NAME chat COMMAND gooseify_chat_tests)

  # What's read from the game, against a stand-in for its Java side; Session Stats and quests.
  add_executable(gooseify_game_tests
    tests/game_tests.cpp
    core/util/files.cpp
    core/game/sidebar.cpp
    core/game/hud.cpp
    core/game/generators.cpp
    core/game/parse.cpp
    core/stats/session.cpp
    core/stats/quests.cpp
    core/stats/calc.cpp
    core/stats/modes.cpp)
  target_include_directories(gooseify_game_tests PRIVATE core tests "${GOOSE_JDK}/include" "${GOOSE_JDK}/include/win32")
  target_compile_definitions(gooseify_game_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(gooseify_game_tests PRIVATE nlohmann_json::nlohmann_json)
  add_test(NAME game COMMAND gooseify_game_tests)
  add_test(NAME session COMMAND gooseify_game_tests session)
  add_test(NAME quests COMMAND gooseify_game_tests quests)

  # Requests, against a server of its own on this PC.
  add_executable(gooseify_http_tests tests/http_tests.cpp core/net/http.cpp core/util/paths.cpp)
  target_include_directories(gooseify_http_tests PRIVATE core ${GOOSE_GENERATED})
  target_compile_definitions(gooseify_http_tests PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(gooseify_http_tests PRIVATE winhttp ws2_32)
  add_dependencies(gooseify_http_tests gooseify_version)
  add_test(NAME http COMMAND gooseify_http_tests)

  # A stand-in for Minecraft that the real launcher injects into (tools/smoke.ps1).
  add_executable(gooseify_fake_game WIN32 tests/fake_game.cpp)
  set_target_properties(gooseify_fake_game PROPERTIES OUTPUT_NAME javaw)
  target_compile_definitions(gooseify_fake_game PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(gooseify_fake_game PRIVATE opengl32)
endif()
