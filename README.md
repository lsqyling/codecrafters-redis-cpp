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

1. Ensure you have a C++23 compiler, `cmake` (>= 3.20), `make` and `vcpkg`
   installed locally, with `VCPKG_ROOT` set to the vcpkg installation.
1. Run `./your_program.sh` to build and run your Redis server, which is
   implemented in `src/main.cpp`.
1. Run `codecrafters submit` to submit your solution to CodeCrafters. Test
   output will be streamed to your terminal.

# Build and dependencies

The project uses [coronet](https://github.com/lsqyling/coronet) as its
coroutine/network library. coronet is installed through **vcpkg** using the
`lsqyling-coronet` port from the coronet repository.

The overlay port is copied into `packaging/vcpkg` (same layout as
`packaging/vcpkg` in the coronet workspace), and `vcpkg-configuration.json`
points vcpkg at that overlay:

```json
{
  "overlay-ports": ["./packaging/vcpkg/ports"]
}
```

`vcpkg.json` depends on `lsqyling-coronet` with default features disabled
(TLS/OpenSSL is not needed by the Redis server). The CodeCrafters cpp-23 image
runs `vcpkg install` before `.codecrafters/compile.sh`, so coronet is built
once and cached with the image instead of being recompiled on every submission.
Installed packages live in `vcpkg_installed/` (gitignored), and CMake consumes
them with:

```cmake
find_package(coronet CONFIG REQUIRED)
target_link_libraries(redis PRIVATE coronet::coronet Threads::Threads)
```

```sh
# Same build entry point used by .codecrafters/compile.sh and ./your_program.sh
sh scripts/build.sh
```

# Source layout

| File | Responsibility |
|------|----------------|
| `src/resp.hpp` / `src/resp.cpp` | RESP request parsing and response encoding. Errors use C++23 `std::expected` (`ParseError`). |
| `src/store.hpp` / `src/store.cpp` | Data store module: strings, lists, streams, key expiry. Store errors use `std::expected`. |
| `src/waiters.hpp` / `src/waiters.cpp` | Blocked-client registry for `BLPOP` and `XREAD BLOCK`, including timeouts. |
| `src/commands.hpp` / `src/commands.cpp` | Command dispatch: PING/ECHO/SET/GET/TYPE, list commands and stream commands. Command errors use `std::expected`. |
| `src/main.cpp` | coronet `io_context` server, connection coroutines, RESP frame handling. |

# Neovim / clangd

The build exports `compile_commands.json` (`CMAKE_EXPORT_COMPILE_COMMANDS ON`)
and copies it to the repository root after each build, so clangd can resolve
the C++23 flags, `src/` headers, and the vcpkg-installed coronet headers
without extra editor configuration:

```sh
VCPKG_ROOT=/path/to/vcpkg sh scripts/build.sh
clangd --check=src/main.cpp
```

The root `compile_commands.json` is gitignored. After a fresh clone, run the
build once (or press the build key in Neovim) so the database exists; restart
the LSP client in Neovim (`:LspRestart`) if it was already running.
