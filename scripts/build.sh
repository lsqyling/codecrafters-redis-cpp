#!/bin/sh
# Build the Redis server.
#
# CodeCrafters preserves /app/build between test images (via /app-cached), but
# it copies the repository sources into /app with fresh mtimes before running
# .codecrafters/compile.sh. Make then considers every vendored coronet source
# newer than the cached object files and recompiles the whole library even when
# nothing in third_party/coronet changed.
#
# To avoid that, remember a content hash of coronet in the build directory. If
# the cached build's hash matches the current source hash, bump the timestamps
# of the cached coronet artifacts so only the project's own files are rebuilt.

set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$repo_root"

build_dir=build
coronet_dir=third_party/coronet
coronet_hash_file="$build_dir/.coronet-source.sha256"

coronet_source_hash() {
    # Only build inputs: documentation and license files must not invalidate
    # the cached coronet build.
    find "$coronet_dir/include" \
         "$coronet_dir/src" \
         "$coronet_dir/cmake" \
         "$coronet_dir/CMakeLists.txt" \
         -type f -print0 |
        LC_ALL=C sort -z |
        xargs -0 -r sha256sum |
        sha256sum |
        cut -d' ' -f1
}

current_hash=
if [ -d "$coronet_dir" ]; then
    current_hash=$(coronet_source_hash)
fi

cmake -B "$build_dir" -S . -DCMAKE_BUILD_TYPE=Release

reused_coronet=0
if [ -n "$current_hash" ] &&
   [ -f "$coronet_hash_file" ] &&
   [ "$(cat "$coronet_hash_file")" = "$current_hash" ] &&
   [ -d "$build_dir/third_party/coronet" ]; then
    find "$build_dir/third_party/coronet" -type f -exec touch {} +
    # Ensure the archive is newer than its objects so it is not relinked either.
    if [ -f "$build_dir/third_party/coronet/libcoronet.a" ]; then
        touch "$build_dir/third_party/coronet/libcoronet.a"
    fi
    reused_coronet=1
fi

cmake --build "$build_dir" --parallel

if [ -n "$current_hash" ] && [ "$reused_coronet" -eq 0 ]; then
    printf '%s\n' "$current_hash" > "$coronet_hash_file"
fi
