cmake_minimum_required(VERSION 3.20)

project(redis-starter-cpp LANGUAGES CXX)

# CodeCrafters' cpp-23 buildpack builds with CMAKE_BUILD_TYPE=Release by default
# (see .codecrafters/compile.sh). Keep a sensible default for local builds too.
# Both .codecrafters/compile.sh and your_program.sh go through scripts/build.sh,
# which reuses the cached coronet build when third_party/coronet build inputs
# (include/, src/, cmake/, CMakeLists.txt) are unchanged.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# coronet (https://github.com/lsqyling/coronet)
#
# Integration follows coronet's own external-dependency convention
# (cmake/Extra.cmake): prefer a pre-populated source tree and fall back to
# FetchContent from GitHub, pinned to an exact commit.
#
# The repository vendors a pinned copy in third_party/coronet so CodeCrafters
# builds work offline. Point CORONET_SOURCE_DIR at another checkout (for
# example while developing coronet itself), or delete third_party/coronet to
# make CMake fetch it.
# ---------------------------------------------------------------------------
set(CORONET_DEVELOPER_MODE OFF CACHE BOOL "" FORCE)
set(CORONET_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CORONET_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CORONET_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(CORONET_BUILD_STRESS_TESTS OFF CACHE BOOL "" FORCE)
set(CORONET_IOURING OFF CACHE BOOL "" FORCE)
# The Redis server does not use TLS, so avoid requiring OpenSSL or downloading it.
set(CORONET_WITH_TLS OFF CACHE BOOL "" FORCE)
set(CORONET_USE_MIMALLOC OFF CACHE BOOL "" FORCE)

set(CORONET_SOURCE_DIR "" CACHE PATH
    "Path to a coronet source tree (defaults to third_party/coronet, falls back to FetchContent)")
if(NOT CORONET_SOURCE_DIR)
    set(CORONET_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/coronet")
endif()

if(EXISTS "${CORONET_SOURCE_DIR}/CMakeLists.txt")
    message(STATUS "Using coronet from ${CORONET_SOURCE_DIR}")
    add_subdirectory("${CORONET_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/third_party/coronet")
else()
    message(STATUS "coronet not found at ${CORONET_SOURCE_DIR}; fetching from GitHub")
    include(FetchContent)
    set(FETCHCONTENT_BASE_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/extern/_deps-${CMAKE_HOST_SYSTEM_NAME}"
        CACHE PATH "Directory under which FetchContent stores downloaded sources" FORCE)
    FetchContent_Declare(
        coronet
        GIT_REPOSITORY https://github.com/lsqyling/coronet.git
        GIT_TAG        cef5aaeab1b99d0bb091018f5fb514b2077a000e
        GIT_SHALLOW    FALSE
    )
    FetchContent_MakeAvailable(coronet)
endif()

# ---------------------------------------------------------------------------
# Redis server
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SOURCE_FILES CONFIGURE_DEPENDS src/*.cpp)

add_executable(redis ${SOURCE_FILES})
target_compile_features(redis PRIVATE cxx_std_23)
target_link_libraries(redis PRIVATE coronet::coronet Threads::Threads)
