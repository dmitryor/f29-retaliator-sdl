cmake_minimum_required(VERSION 3.16)
project(retal C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(RETAL_BUILD_SDL3 "Build the SDL3 game executable" ON)
option(RETAL_FETCH_SDL3 "Download and build SDL3 if it is not installed" OFF)
option(RETAL_PROFILE "Accept the profile switches (/P /G /L /A) and print their counters" ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# src/ is flat, as retal-c's is: a file's prefix names its module. i_ is the
# platform; the hosts (i_sdl3.c, i_headless.c) are the two executables.
file(GLOB RETAL_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/*.c)
list(FILTER RETAL_SOURCES EXCLUDE REGEX "/i_(sdl3|headless)\.c$")

add_library(retal_game STATIC ${RETAL_SOURCES})
target_include_directories(retal_game PUBLIC ${CMAKE_SOURCE_DIR}/src)
# a_main.c is retal-c's, main and all. Here the game is a function the hosts
# run (i_host.h): the headless host from its own main, the SDL host on a
# thread while SDL owns main.
set_source_files_properties(${CMAKE_SOURCE_DIR}/src/a_main.c PROPERTIES
  COMPILE_DEFINITIONS main=GameMain)
if(RETAL_PROFILE)
  target_compile_definitions(retal_game PUBLIC RETAL_PROFILE_OUTPUT=1)
endif()
if(NOT MSVC)
  target_link_libraries(retal_game PUBLIC m)
endif()

# The game is 16-bit integer code written for Open Watcom: wraparound is part
# of its behaviour, `char` is unsigned, and resource buffers are read through
# record types. doc/sdl-port.md, "Arithmetic", has the reasons.
if(MSVC)
  target_compile_options(retal_game PUBLIC /J /W3 /wd4244 /wd4267 /wd4146 /wd5286 /wd5287)
  target_compile_definitions(retal_game PUBLIC _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(retal_game PUBLIC
    -fwrapv -fno-strict-aliasing -funsigned-char
    -Wall -Wno-unused-function -Wno-address-of-packed-member
    -Werror=int-conversion -Werror=incompatible-pointer-types
    -Werror=implicit-function-declaration -Werror=int-to-pointer-cast
    -Werror=pointer-to-int-cast)
endif()

add_executable(retal-headless src/i_headless.c)
target_link_libraries(retal-headless PRIVATE retal_game)

if(RETAL_BUILD_SDL3)
  find_package(SDL3 CONFIG QUIET)
  if(NOT SDL3_FOUND AND RETAL_FETCH_SDL3)
    include(FetchContent)
    FetchContent_Declare(SDL3
      GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
      GIT_TAG release-3.4.20
      GIT_SHALLOW TRUE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(SDL3)
    set(SDL3_FOUND TRUE)
  endif()
  if(NOT SDL3_FOUND)
    message(FATAL_ERROR
      "SDL3 was not found, so the game window (retal) cannot be built.\n"
      "Install its development package and configure again:\n"
      "  Debian 13+ / Ubuntu 25.04+:  sudo apt install libsdl3-dev\n"
      "  Fedora:                      sudo dnf install SDL3-devel\n"
      "  Arch:                        sudo pacman -S sdl3\n"
      "  macOS (Homebrew):            brew install sdl3\n"
      "  Windows (vcpkg):             vcpkg install sdl3\n"
      "or choose one of:\n"
      "  -DRETAL_FETCH_SDL3=ON   download and build SDL3 (preset: fetch-sdl3)\n"
      "  -DRETAL_BUILD_SDL3=OFF  build only retal-headless (preset: headless)")
  endif()
  add_executable(retal src/i_sdl3.c)
  target_link_libraries(retal PRIVATE retal_game SDL3::SDL3)
endif()
