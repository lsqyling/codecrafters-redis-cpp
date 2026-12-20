cmake_minimum_required(VERSION 3.25)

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
find_package(coronet CONFIG REQUIRED)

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
