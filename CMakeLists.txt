cmake_minimum_required(VERSION 3.25)

# Select the vcpkg toolchain before project() so a plain
# `cmake -B build -G Ninja` (e.g. an editor build shortcut) works without the
# caller having to pass -DCMAKE_TOOLCHAIN_FILE every time.
#
# Priority: an explicit toolchain, VCPKG_ROOT, then local vcpkg checkouts.
# The last item is a convenience fallback for this WSL workspace; other
# machines should set VCPKG_ROOT or pass the toolchain explicitly.
if(NOT CMAKE_TOOLCHAIN_FILE)
    set(_vcpkg_toolchain_root "")
    if(DEFINED ENV{VCPKG_ROOT} AND
       EXISTS "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
        set(_vcpkg_toolchain_root "$ENV{VCPKG_ROOT}")
    endif()
    if(NOT _vcpkg_toolchain_root)
        foreach(_vcpkg_candidate IN ITEMS
                "/mnt/d/dev/workspace/vcpkg-work/vcpkg"
                "/vcpkg"
                "$ENV{HOME}/vcpkg"
                "/opt/vcpkg"
                "/usr/local/vcpkg")
            if(EXISTS "${_vcpkg_candidate}/scripts/buildsystems/vcpkg.cmake")
                set(_vcpkg_toolchain_root "${_vcpkg_candidate}")
                break()
            endif()
        endforeach()
    endif()
    if(_vcpkg_toolchain_root)
        set(CMAKE_TOOLCHAIN_FILE
            "${_vcpkg_toolchain_root}/scripts/buildsystems/vcpkg.cmake"
            CACHE FILEPATH "vcpkg toolchain file")
    endif()
endif()

# Reuse the repository-local dependency tree (the one scripts/build.sh and the
# CodeCrafters image create) instead of installing a separate copy under build/.
if(NOT DEFINED VCPKG_INSTALLED_DIR)
    set(VCPKG_INSTALLED_DIR "${CMAKE_CURRENT_LIST_DIR}/vcpkg_installed"
        CACHE PATH "vcpkg installed directory")
endif()

project(redis-starter-cpp LANGUAGES CXX)

include(CTest)

# CodeCrafters' cpp-23 buildpack builds with CMAKE_BUILD_TYPE=Release by default
# (see .codecrafters/compile.sh). Keep a sensible default for local builds too.
# Both .codecrafters/compile.sh and your_program.sh go through scripts/build.sh.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# Installed by vcpkg (port `lsqyling-coronet`, overlay in packaging/vcpkg).
find_package(coronet CONFIG QUIET)
if(NOT coronet_FOUND)
    message(FATAL_ERROR
        "coronet was not found. Run ./scripts/build.sh once to install vcpkg "
        "dependencies, or configure with "
        "-DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake.")
endif()

# ---------------------------------------------------------------------------
# Redis server
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SOURCE_FILES CONFIGURE_DEPENDS src/*.cpp)

add_executable(redis ${SOURCE_FILES})
target_include_directories(redis PRIVATE src)
target_link_libraries(redis PRIVATE coronet::coronet Threads::Threads)

# Keep each command family in its own source file, but compile groups of them
# together. A clean build parses the shared coronet/std/project headers once per
# group instead of once per file, keeping CodeCrafters' timed builds fast.
set_target_properties(redis PROPERTIES
    UNITY_BUILD ON
    UNITY_BUILD_BATCH_SIZE 12
)

# clangd looks for compile_commands.json at the project root (or an ancestor).
# Copy it there after every build so Neovim/clangd works regardless of whether
# the build directory is `build` or `buildmsvc` (Visual Studio generators do
# not support CMAKE_EXPORT_COMPILE_COMMANDS).
if(CMAKE_EXPORT_COMPILE_COMMANDS AND NOT CMAKE_GENERATOR MATCHES "Visual Studio")
    add_custom_target(update_compile_commands ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_BINARY_DIR}/compile_commands.json"
                "${CMAKE_SOURCE_DIR}/compile_commands.json"
        COMMENT "Updating compile_commands.json for clangd"
        VERBATIM)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
