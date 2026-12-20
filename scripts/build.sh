#!/bin/sh
# Build the Redis server. coronet is installed by vcpkg (manifest mode) from
# the overlay port in packaging/vcpkg.
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$repo_root"

if [ -z "${VCPKG_ROOT:-}" ]; then
    vcpkg_program=$(command -v vcpkg 2>/dev/null || true)
    # On WSL, PATH can expose Windows' vcpkg.exe. It cannot drive a Linux build;
    # require an explicit native vcpkg via VCPKG_ROOT in that case.
    case "$vcpkg_program" in
        ""|*.exe) ;;
        *)
            VCPKG_ROOT=$(CDPATH= cd -- "$(dirname -- "$vcpkg_program")" && pwd)
            export VCPKG_ROOT
            ;;
    esac
fi
if [ -z "${VCPKG_ROOT:-}" ]; then
    echo "VCPKG_ROOT is not set (set it to a native vcpkg installation)" >&2
    exit 1
fi

# Forward the optional CTest network-isolation switch.
set --
if [ -n "${REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK:-}" ]; then
    set -- "-DREDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK=${REDIS_CODECRAFTERS_TEST_ISOLATE_NETWORK}"
fi

cmake -B build -S . -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_INSTALLED_DIR="${repo_root}/vcpkg_installed" \
    "$@"
cmake --build ./build --parallel
