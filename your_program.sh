#!/bin/sh
#
# Use this script to run your program LOCALLY.
#
# Note: Changing this script WILL NOT affect how CodeCrafters runs your program.
#
# Learn more: https://codecrafters.io/program-interface

set -e # Exit early if any commands fail

# Shared with .codecrafters/compile.sh so local and remote builds use the same
# rules (including reuse of the cached coronet build).
repo_root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
sh "$repo_root/scripts/build.sh"

# Copied from .codecrafters/run.sh
#
# - Edit this to change how your program runs locally
# - Edit .codecrafters/run.sh to change how your program runs remotely
exec "$repo_root/build/redis" "$@"
