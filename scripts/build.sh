#!/bin/sh
# Build the Redis server. coronet is installed by vcpkg (manifest mode) from
# the overlay port in packaging/vcpkg.
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$repo_root"

if [ -z "${VCPKG_ROOT:-}" ] && command -v vcpkg >/dev/null 2>&1; then
    VCPKG_ROOT=$(CDPATH= cd -- "$(dirname -- "$(command -v vcpkg)")" && pwd)
    export VCPKG_ROOT
fi
if [ -z "${VCPKG_ROOT:-}" ]; then
    echo "VCPKG_ROOT is not set (install vcpkg and export VCPKG_ROOT)" >&2
    exit 1
fi

cmake -B build -S . -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" \
    -DVCPKG_INSTALLED_DIR="${repo_root}/vcpkg_installed"
cmake --build ./build --parallel
