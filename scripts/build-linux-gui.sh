#!/bin/bash
# Builds logwerk on Linux with the GUI (logwerk-gui), in place, with a preset:
#     scripts/build-linux-gui.sh [--install-deps] [--no-tests] [--run] [preset]   (default preset: gcc-release)
#   --install-deps  apt-installs the missing system packages (asks sudo for its password)
#   --no-tests      builds without running ctest
#   --run           opens `logwerk-gui demo` after the build
# It checks out the submodules that are missing, checks the X11/OpenGL headers the GUI needs (and the libraries of
# SSH sources, which are optional), configures with LOGW_BUILD_GUI=ON so that a missing header is an error
# rather than a GUI silently left out, builds and tests. CMAKE_BUILD_PARALLEL_LEVEL defaults to 2 (this machine's
# memory, see AGENTS.md).
set -u -o pipefail

install_deps=0
run_tests=1
run_gui=0
preset=""
for arg in "$@"; do
    case "$arg" in
        --install-deps) install_deps=1 ;;
        --no-tests) run_tests=0 ;;
        --run) run_gui=1 ;;
        -h | --help)
            sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        -*)
            echo "unknown option: $arg (see --help)" >&2
            exit 2
            ;;
        *)
            if [ -n "$preset" ]; then
                echo "only one preset, got '$preset' and '$arg'" >&2
                exit 2
            fi
            preset="$arg"
            ;;
    esac
done
preset="${preset:-gcc-release}"
case "$preset" in
    msvc-*)
        echo "$preset is a Windows preset: use scripts\\build-msvc.bat" >&2
        exit 2
        ;;
esac

source_dir="$(cd "$(dirname "$0")/.." && pwd)"
cd "$source_dir" || exit 1
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

# --- System packages -------------------------------------------------------------------------------------------
gui_packages="libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev"
tool_packages="cmake ninja-build g++"
case "$preset" in
    clang-* | asan | tsan | tidy) tool_packages="$tool_packages clang" ;;
esac
[ "$preset" = "tidy" ] && tool_packages="$tool_packages clang-tidy"
# SSH sources (optional): libssl-dev, and the static libraries Ubuntu's static OpenSSL needs (LOGW_STATIC=ON).
ssh_packages="libssl-dev libzstd-dev libjitterentropy3-dev zlib1g-dev"

missing_packages() {
    local missing="" p
    for p in "$@"; do
        if ! dpkg-query -W -f='${Status}' "$p" 2>/dev/null | grep -q "ok installed"; then
            missing="$missing $p"
        fi
    done
    echo "${missing# }"
}

if command -v dpkg-query >/dev/null 2>&1; then
    # shellcheck disable=SC2086
    required="$(missing_packages $tool_packages $gui_packages)"
    # shellcheck disable=SC2086
    optional="$(missing_packages $ssh_packages)"
    if [ -n "$required$optional" ] && [ "$install_deps" -eq 1 ]; then
        echo "=== installing:$( [ -n "$required" ] && echo " $required")$( [ -n "$optional" ] && echo " $optional")"
        # shellcheck disable=SC2086
        sudo apt-get update && sudo apt-get install -y $required $optional || exit 1
        required=""
        optional=""
    fi
    if [ -n "$required" ]; then
        echo "missing packages the GUI build needs: $required" >&2
        echo "install them with: sudo apt install $required   (or run this script with --install-deps)" >&2
        exit 1
    fi
    # libssl-dev alone decides SSH here; the static libraries next to it are needed only on some systems.
    case " $optional " in
        *" libssl-dev "*)
            echo "note: without libssl-dev, logwerk-gui is built without SSH sources (--install-deps adds it)"
            ;;
    esac
else
    echo "note: no dpkg here, so the packages are not checked; CMake will say what is missing"
fi

# --- Submodules -----------------------------------------------------------------------------------------------
if [ -d .git ] || [ -f .git ]; then
    for sub in external/taktwerk external/letterwerk external/imgui external/glfw external/libssh2; do
        if [ -z "$(ls -A "$sub" 2>/dev/null)" ]; then
            echo "=== checking out $sub"
            git submodule update --init "$sub" || exit 1
        fi
    done
    if [ -d external/letterwerk/.git ] || [ -f external/letterwerk/.git ]; then
        if [ -z "$(ls -A external/letterwerk/external/stb 2>/dev/null)" ]; then
            echo "=== checking out external/letterwerk/external/stb"
            git -C external/letterwerk submodule update --init external/stb || exit 1
        fi
    fi
fi

# --- Configure, build, test -----------------------------------------------------------------------------------
build_dir="build/$preset"
log="$build_dir.log"
mkdir -p build
# Two runs of one preset would configure and build the same tree and write the same log at once, and fail.
exec 9>"build/.$preset.lock"
if ! flock -n 9; then
    echo "another build of $preset is running here (build/.$preset.lock): wait for it, or use another preset" >&2
    exit 1
fi
show_failure() {
    grep -a -E 'error|Error|FAILED' "$log" | head -40
    echo "--- last lines of $log:" >&2
    tail -n 20 "$log" >&2
    echo "$1 failed: see $log" >&2
}
echo "=== $preset (log: $log)"
if ! cmake --preset "$preset" -DLOGW_BUILD_GUI=ON >"$log" 2>&1; then
    show_failure configure
    exit 1
fi
grep -a -E '^-- logwerk|logwerk-gui' "$log"
if ! cmake --build --preset "$preset" >>"$log" 2>&1; then
    show_failure build
    exit 1
fi
grep -a -E 'warning' "$log" | head -20

if [ "$run_tests" -eq 1 ]; then
    if ! ctest --preset "$preset" 2>&1 | tail -4; then
        echo "tests failed" >&2
        exit 1
    fi
fi

gui="$(find "$build_dir" -type f -name logwerk-gui -perm -u+x 2>/dev/null | head -1)"
if [ -z "$gui" ]; then
    echo "logwerk-gui was not built: see $log" >&2
    exit 1
fi
echo "built: $source_dir/$gui"
if [ "$run_gui" -eq 1 ]; then
    if [ -z "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]; then
        echo "no DISPLAY or WAYLAND_DISPLAY: not opening the window" >&2
        exit 1
    fi
    exec "$gui" demo
fi
