# Vendored coronet

- Upstream: https://github.com/lsqyling/coronet
- Commit: `cef5aaeab1b99d0bb091018f5fb514b2077a000e`
- License: MIT (see `LICENSE` and `NOTICE`)

Only the files needed to build the `coronet::coronet` library are vendored
(`include/`, `src/`, `cmake/`, `CMakeLists.txt`). Tests, benchmarks, examples
and stress tests are intentionally omitted.

The server links against the library with `coronet::coronet`; see the root
`CMakeLists.txt`. To update the copy:

```sh
git clone https://github.com/lsqyling/coronet.git /tmp/coronet
git -C /tmp/coronet checkout <commit>
rm -rf third_party/coronet/include third_party/coronet/src third_party/coronet/cmake
cp -r /tmp/coronet/include /tmp/coronet/src /tmp/coronet/cmake \
      /tmp/coronet/CMakeLists.txt /tmp/coronet/LICENSE /tmp/coronet/NOTICE \
      third_party/coronet/
```

You can also build against a separate checkout without touching this copy:

```sh
cmake -B build -S . -DCORONET_SOURCE_DIR=/path/to/coronet
```

If `third_party/coronet` is removed, CMake falls back to fetching the pinned
commit from GitHub via `FetchContent` (mirroring coronet's own dependency
loading strategy).

When updating this copy, also make a trivial change to the root
`CMakeLists.txt`. CodeCrafters only rebuilds its test-runner image (and thus
re-seeds the cached coronet build) when `CMakeLists.txt`, `vcpkg.json`, or
`vcpkg-configuration.json` changes.

## Local patches

- `include/coronet/task.hpp`: include every standard header the file uses
  directly (`<cassert>`, `<concepts>`, `<coroutine>`, `<cstddef>`, `<cstdint>`,
  `<exception>`, `<memory>`, `<new>`, `<optional>`, `<type_traits>`,
  `<utility>`) and spell the enum's underlying type as `std::uint8_t`.
  The CodeCrafters cpp-23 image compiles with GCC 16, which no longer provides
  `<cstdint>` transitively through `<coroutine>`/`<memory>`; without it,
  `uint8_t` in `task_promise` fails to compile.
