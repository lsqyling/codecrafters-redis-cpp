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

# Implemented features

- RESP2 parsing/encoding, pipelining, and inline commands
- Strings, lists (including `BLPOP`), and streams (`XADD`/`XRANGE`/`XREAD BLOCK`)
- Transactions (`MULTI`/`EXEC`/`DISCARD`) and optimistic locking (`WATCH`/`UNWATCH`)
- Pub/Sub (`SUBSCRIBE`/`UNSUBSCRIBE`/`PUBLISH`)
- Sorted sets, bitmaps, and geospatial commands
- Authentication and the default ACL user (`AUTH`/`ACL`)
- RDB loading at startup
- AOF persistence, manifest handling, and replay
- Master/replica replication (handshake, RDB transfer, command propagation,
  replica acknowledgements, and `WAIT`)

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
find_package(coronet CONFIG QUIET)  # CMakeLists reports a clearer error if missing
target_link_libraries(redis PRIVATE coronet::coronet Threads::Threads)
```

```sh
# Same build entry point used by .codecrafters/compile.sh and ./your_program.sh
sh scripts/build.sh
```

The `redis` target uses CMake's unity build (`UNITY_BUILD_BATCH_SIZE 12`) so a
clean build parses the shared coronet/std/project headers once per group of
source files. Each command family still lives in its own source file.

CMakeLists selects the vcpkg toolchain before `project()`: an explicit
`-DCMAKE_TOOLCHAIN_FILE` wins, then `VCPKG_ROOT`, then a local vcpkg checkout.
It also reuses the repository's `vcpkg_installed/` tree. This means a plain
configure works after dependencies have been installed once, including editor
build shortcuts such as `cmake -B build -G Ninja`.

# Source layout

| File | Responsibility |
|------|----------------|
| `src/resp.hpp` / `src/resp.cpp` | RESP request parsing and response encoding. Errors use C++23 `std::expected` (`ParseError`). |
| `src/store.hpp` / `src/store.cpp` | Data store: strings, lists, streams, sorted sets, expiry, and key versions for `WATCH`. |
| `src/connection.hpp` / `src/connection.cpp` | Per-connection state (auth, transaction queue, watches, subscriptions, replication offsets) and outbound buffer. |
| `src/server.hpp` / `src/server.cpp` | Server-wide modules and startup (RDB load, AOF replay). |
| `src/waiters.hpp` / `src/waiters.cpp` | Blocked-client registry for `BLPOP`, `XREAD BLOCK`, and replication acks, including timeouts. |
| `src/commands.hpp` / `src/commands.cpp` | Command table, authentication/subscribed-mode checks, transaction dispatch, and write hooks (AOF/replication). |
| `src/commands_*.cpp` | One translation unit per command family: core, list, stream, zset, bitmap, geo, pubsub, auth, replication. |
| `src/config.hpp` / `src/config.cpp` | Command-line configuration (`--port`, RDB/AOF options, `--replicaof`). |
| `src/aof.hpp` / `src/aof.cpp` | AOF directory/manifest setup, append, and replay input. |
| `src/rdb.hpp` / `src/rdb.cpp` | RDB string-key loader (expiry, AUX, length/string encodings, LZF). |
| `src/replication.hpp` / `src/replication.cpp` | Replica list, master offset/propagation, `PSYNC` RDB payload, and replica client handshake/stream loop. |
| `src/pubsub.hpp` / `src/pubsub.cpp` | Channel subscriptions and message fan-out. |
| `src/auth.hpp` / `src/auth.cpp`, `src/sha256.cpp` | Default user password state and SHA-256 hashing. |
| `src/geo.hpp` / `src/geo.cpp` | Redis geohash encode/decode and haversine distance. |
| `src/util.hpp`, `src/command_utils.hpp` | Small shared helpers: ASCII case-insensitivity, double formatting, error results. |
| `src/main.cpp` | coronet `io_context` server, accept loop, and per-connection RESP coroutine. |
| `tests/CMakeLists.txt` | CTest integration: registers one CTest test per CodeCrafters stage. |
| `tests/run_codecrafters_stage.cmake` | Runs one redis-tester stage in an isolated temporary directory. |
| `tests/codecrafters_cases.json` | Generated stage manifest (slug, title, test function, CTest name). |
| `scripts/generate_codecrafters_test_cases.py` | Regenerates the manifest from a redis-tester checkout. |

# Testing

The repository has a CTest integration for the official CodeCrafters Redis
tester: **one CTest test per stage** (124 stages). The stage list is generated
from the tester's `tester_definition.go` and `course_definition.yml`, so tests
stay aligned with the tester version:

```sh
python3 scripts/generate_codecrafters_test_cases.py /path/to/redis-tester
```

Build with the tester path (and, on WSL, network isolation) through the same
script used by CodeCrafters:

```sh
VCPKG_ROOT=/path/to/vcpkg \
CODECRAFTERS_TESTER=/path/to/redis-tester \
REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK=ON \
    sh scripts/build.sh
ctest --test-dir build --output-on-failure
```

`REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK=ON` is only needed when a host-side
listener owns port 6379 (for example WSL); omit it on a clean Linux host. A
plain build shortcut (`cmake -B build -G Ninja`) also works now; to make such a
build register the CTest stages, export `CODECRAFTERS_TESTER` and, on WSL,
`REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK=ON` before configuring.

`CODECRAFTERS_TESTER` can also be supplied through the environment, or a
`redis-tester` executable in `PATH` is used automatically. If no tester is
found, CMake still configures normally and simply skips registering the
CodeCrafters tests; the CodeCrafters submission build therefore does not depend
on the test runner. Test targets are labelled with `codecrafters` and their
group, for example `ctest --test-dir build -L rdb`. They are marked
`RUN_SERIAL` because each stage starts a server on the standard Redis ports.

The runner creates an isolated temporary repository per stage with a generated
`your_program.sh` pointing at the just-built `redis` binary. This mirrors what
the CodeCrafters platform does, including the working directory used by
configuration tests.

The tester itself is not vendored. On WSL, a Windows-side listener on port 6379
can intercept tests. The `REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK=ON` option
above runs each stage in a private network namespace through `bwrap`.

# Design notes

- A single `coronet::io_context` runs all connections. Each client is an
  independent coroutine, so blocked commands (`BLPOP`, `XREAD BLOCK`, `WAIT`)
  suspend only that client and never block the event loop.
- Request-path errors are returned as `std::expected`; no exceptions are used
  for normal protocol or validation failures.
- Command handlers never touch persistence or replication directly. After a
  successful command marked `write`, the dispatcher appends the original RESP
  command to the AOF (when enabled) and propagates it to replicas (when master),
  advancing the master replication offset.
- The outbound buffer uses a non-blocking raw `send()` instead of coronet's
  async `send()`. coronet registers one `EPOLLONESHOT` operation per fd, so a
  write coroutine awaiting `send()` on the same socket as a `recv()` wait would
  overwrite the read registration. If the kernel send buffer is full, a short
  timer retries the send without touching the socket's epoll registration.

# Neovim / clangd

The build exports `compile_commands.json` (`CMAKE_EXPORT_COMPILE_COMMANDS ON`)
and copies it to the repository root after each build, so clangd can resolve
the C++23 flags, `src/` headers, and the vcpkg-installed coronet headers
without extra editor configuration:

```sh
VCPKG_ROOT=/path/to/vcpkg sh scripts/build.sh
clangd --check=src/main.cpp
```

Because the target is a unity build, `compile_commands.json` lists the generated
unity translation units rather than every source file. clangd infers a
per-source command from those entries, so per-file diagnostics and
`clangd --check=src/main.cpp` still work.

The root `compile_commands.json` is gitignored. After a fresh clone, run the
build once (or press the build key in Neovim) so the database exists; restart
the LSP client in Neovim (`:LspRestart`) if it was already running.
