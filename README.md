[![progress-banner](https://backend.codecrafters.io/progress/redis/7dfaf450-22ab-4f93-bff4-4bfd46128fdd)](https://app.codecrafters.io/users/lsqyling?r=2qF)

This is a starting point for C++ solutions to the
["Build Your Own Redis" Challenge](https://codecrafters.io/challenges/redis).

In this challenge, you'll build a toy Redis clone that's capable of handling
basic commands like `PING`, `SET` and `GET`. Along the way we'll learn about
event loops, the Redis protocol and more.

**Note**: If you're viewing this repo on GitHub, head over to
[codecrafters.io](https://codecrafters.io) to try the challenge.

# Passing the first stage

The entry point for your Redis implementation is in `src/main.cpp`. Study and
uncomment the relevant code, then run the command below to execute the tests on
our servers:

```sh
codecrafters submit
```

That's all!

# Stage 2 & beyond

Note: This section is for stages 2 and beyond.

1. Ensure you have a C++23 compiler, `cmake` (>= 3.20) and `make` installed
   locally. No package manager or `VCPKG_ROOT` is required.
1. Run `./your_program.sh` to build and run your Redis server, which is
   implemented in `src/main.cpp`.
1. Run `codecrafters submit` to submit your solution to CodeCrafters. Test
   output will be streamed to your terminal.

# Build and dependencies

The project uses [coronet](https://github.com/lsqyling/coronet) as its
coroutine/network library. `asio` and `vcpkg` are no longer used.

`vcpkg.json` is intentionally kept with an empty `dependencies` list: the
CodeCrafters cpp-23 buildpack's Docker image unconditionally runs
`vcpkg install` before `.codecrafters/compile.sh`, and removing the manifest
would make that step fail. No package is fetched or installed through vcpkg,
and the CMake build does not use the vcpkg toolchain.

coronet is vendored at a pinned commit in `third_party/coronet` (see
`third_party/coronet/VENDORED.md`), so `.codecrafters/compile.sh` works
offline in the CodeCrafters cpp-23 buildpack and locally. The integration in
`CMakeLists.txt` mirrors coronet's own dependency-loading approach: a
pre-populated source tree is preferred, and if `third_party/coronet` is
missing CMake falls back to `FetchContent` from GitHub at the same pinned
commit.

```sh
# Same commands used by .codecrafters/compile.sh and ./your_program.sh
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build ./build --parallel
```

To develop against a different coronet checkout:

```sh
cmake -B build -S . -DCORONET_SOURCE_DIR=/path/to/coronet
```
