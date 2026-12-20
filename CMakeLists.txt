cmake_minimum_required(VERSION 3.20)

project(redis-starter-cpp LANGUAGES CXX)

# CodeCrafters' cpp-23 buildpack builds with CMAKE_BUILD_TYPE=Release by default
# (see .codecrafters/compile.sh). Keep a sensible default for local builds too.
# Both .codecrafters/compile.sh and your_program.sh go through scripts/build.sh.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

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
target_compile_features(redis PRIVATE cxx_std_23)
target_link_libraries(redis PRIVATE coronet::coronet Threads::Threads)
