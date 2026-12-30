#!/bin/bash
# Builds and tests presets in WSL from a copy of the tree on the Linux file system, because building on
# /mnt/<drive> is slow:
#     scripts/build-wsl.sh [preset ...]        (default: gcc-debug)
# From Windows (Git Bash): MSYS_NO_PATHCONV=1 wsl bash scripts/build-wsl.sh gcc-debug asan
# The copy is ~/logwerk-work/<name of the source directory> (so git worktrees do not collide); build trees
# stay there between runs. CMAKE_BUILD_PARALLEL_LEVEL defaults to 2,
# because GCC can crash when more jobs run out of memory.
set -u -o pipefail

source_dir="$(cd "$(dirname "$0")/.." && pwd)"
work_dir="$HOME/logwerk-work/$(basename "$source_dir")"
if [ $# -eq 0 ]; then
    set -- gcc-debug
fi
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

mkdir -p "$work_dir"
rsync -a --delete --exclude build --exclude .git --exclude local "$source_dir/" "$work_dir/" || exit 1
cd "$work_dir" || exit 1

failed=""
for preset in "$@"; do
    echo "=== $preset ==="
    if cmake --preset "$preset" >"build-$preset.log" 2>&1 &&
        cmake --build --preset "$preset" >>"build-$preset.log" 2>&1; then
        grep -E 'warning' "build-$preset.log" | head -20
        if ! ctest --preset "$preset" 2>&1 | tail -4; then
            failed="$failed $preset"
        fi
    else
        grep -E 'error|Error|FAILED' "build-$preset.log" | head -40
        failed="$failed $preset"
    fi
done

if [ -n "$failed" ]; then
    echo "FAILED:$failed"
    exit 1
fi
echo "all presets passed: $*"
