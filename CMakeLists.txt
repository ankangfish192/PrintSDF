cmake_minimum_required(VERSION 3.20)
project(PrintSDF VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PRINTSDF_BUILD_TESTS  "Build unit tests" ON)
option(PRINTSDF_BUILD_VIEWER "Build the interactive viewer (Win32, no external deps)" ON)

option(PRINTSDF_BUILD_SDL_VIEWER "Build the portable interactive viewer" OFF)
option(PRINTSDF_FETCH_SDL3 "Allow a pinned SDL3 source download" OFF)

# Only apply project diagnostics to our own translation units.
function(printsdf_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /permissive-)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()

find_package(Threads REQUIRED)

# ---------------------------------------------------------------- core
add_library(printsdf_core STATIC
  src/viewer/viewer_state.cpp
  src/viewer/frame.cpp
  src/viewer/frame_scheduler.cpp
  src/core/sdf.cpp
  src/core/primitives.cpp
  src/core/ops.cpp
  src/core/json.cpp
  src/core/json_parse.cpp
  src/core/stroke_builder.cpp
  src/core/scene.cpp
  src/core/analysis.cpp
  src/core/report.cpp
  src/core/feature_histogram.cpp
  src/core/opening.cpp
  src/core/dataset.cpp
  src/render/cpu_renderer.cpp
  src/render/surface_probe.cpp
  src/render/heat_palette.cpp
  src/render/surface_nets.cpp
  src/render/mesh_io.cpp
  src/core/mesh_field.cpp
  src/render/heatmap.cpp
)
target_include_directories(printsdf_core PUBLIC include src)
target_link_libraries(printsdf_core PUBLIC Threads::Threads)
if(MSVC)  # the ray march and probe loops are SIMD-bound: SSE2-only codegen costs ~2x
  target_compile_options(printsdf_core PRIVATE $<$<CONFIG:Release>:/arch:AVX2>)
endif()

# ---------------------------------------------------------------- cli
add_executable(printsdf_cli src/cli/main.cpp)
target_link_libraries(printsdf_cli PRIVATE printsdf_core)

# ---------------------------------------------------------------- viewer (Win32 only)
# The viewer talks to Win32/GDI directly, so the target may only exist on Windows.
# Creating it on Linux/macOS makes the CI build fail with "windows.h: No such file".
if(PRINTSDF_BUILD_VIEWER)
  if(WIN32)
    add_executable(printsdf_viewer src/viewer/main.cpp)
    target_link_libraries(printsdf_viewer PRIVATE printsdf_core user32 gdi32)
  else()
    message(STATUS "Skipping legacy Win32 viewer on this platform.")
  endif()
endif()

if(PRINTSDF_BUILD_SDL_VIEWER)
  enable_language(C)
  find_package(SDL3 3.4.22 EXACT CONFIG QUIET)
  if(NOT SDL3_FOUND)
    if(NOT PRINTSDF_FETCH_SDL3 AND NOT FETCHCONTENT_SOURCE_DIR_SDL3)
      message(FATAL_ERROR "Install SDL3 3.4.22, specify FETCHCONTENT_SOURCE_DIR_SDL3 or enable PRINTSDF_FETCH_SDL3")
    endif()
    include(FetchContent)
    if(POLICY CMP0135)
      cmake_policy(SET CMP0135 NEW)
    endif()
    set(SDL_STATIC ON)
    set(SDL_SHARED OFF)
    set(SDL_TESTS OFF)
    set(SDL_TEST_LIBRARY OFF)
    set(SDL_EXAMPLES OFF)
    FetchContent_Declare(SDL3
      URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz
      URL_HASH SHA256=60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427)
    FetchContent_MakeAvailable(SDL3)
  endif()
  add_executable(printsdf_viewer_sdl src/viewer/sdl_main.cpp src/viewer/window.cpp
    src/viewer/heat_hud.cpp src/viewer/toolbar.cpp src/viewer/app.cpp src/viewer/replay.cpp
    src/viewer/benchmark.cpp)
  if(TARGET SDL3::SDL3-static)
    target_link_libraries(printsdf_viewer_sdl PRIVATE printsdf_core SDL3::SDL3-static)
  else()
    target_link_libraries(printsdf_viewer_sdl PRIVATE printsdf_core SDL3::SDL3)
  endif()
endif()

# ---------------------------------------------------------------- tests
enable_testing()
if(TARGET printsdf_viewer_sdl AND PRINTSDF_BUILD_TESTS)
  add_test(NAME viewer_sdl_smoke COMMAND printsdf_viewer_sdl --smoke)
  set_tests_properties(viewer_sdl_smoke PROPERTIES TIMEOUT 20)
endif()
if(PRINTSDF_BUILD_TESTS)
  add_executable(printsdf_tests tests/test_core.cpp)
  target_link_libraries(printsdf_tests PRIVATE printsdf_core)
  add_test(NAME core COMMAND printsdf_tests)
  function(viewer_test name)
    add_executable(test_${name} tests/test_${name}.cpp)
    target_link_libraries(test_${name} PRIVATE printsdf_core)
    printsdf_warnings(test_${name})
    add_test(NAME ${name} COMMAND test_${name})
  endfunction()
  viewer_test(viewer_state)
  viewer_test(frame_scheduler)
  viewer_test(heat_render)
  viewer_test(surface_probe)
  viewer_test(mesh_field)
endif()

# The CLI self-test is a real end-to-end check (six models + strokes + brush shapes + clay),
# so it runs in CI as well; CMake supplies the right executable path on every generator.
if(TARGET printsdf_cli)
  add_test(NAME selftest COMMAND printsdf_cli selftest)
endif()
foreach(t printsdf_core printsdf_cli printsdf_tests printsdf_viewer printsdf_viewer_sdl)
  if(TARGET ${t})
    printsdf_warnings(${t})
  endif()
endforeach()
