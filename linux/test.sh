#!/usr/bin/env bash
# Run all checks in an isolated build directory and virtual X11 session.
set -euo pipefail
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
build=$(realpath -m -- "${1:-$here/../.build/linux}")
export LC_ALL=C.UTF-8
export XDG_CONFIG_HOME="$build/.build/config"
mkdir -p "$XDG_CONFIG_HOME"
if [[ "${2:-}" != --desktop ]]; then
    cmake -S "$here" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
    cmake --build "$build" --parallel "${JOBS:-3}"
    python3 "$here/../tests/fixtures.py" --out "$build/.build/fixtures"
    # Wayland socket paths are limited to 108 bytes, including the terminator.
    # Keep the socket independent of the checkout and build directory names.
    runtime=$(mktemp -d /tmp/pdf-viewer-tests.XXXXXXXX)
    trap 'rm -rf -- "$runtime"' EXIT
    export XDG_RUNTIME_DIR="$runtime"
    dbus-run-session -- xvfb-run -a -s '-screen 0 2680x1900x24' bash "$here/test.sh" "$build" --desktop
    exit 0
fi
export QT_QPA_PLATFORM=xcb
openbox --sm-disable >"$build/.build/openbox.log" 2>&1 &
manager=$!
trap 'kill "$manager" 2>/dev/null || true' EXIT
for i in {1..50}; do
    if xprop -root _NET_SUPPORTING_WM_CHECK | grep -q 'window id'; then break; fi
    sleep .05
done
cd "$build"
for scale in 1.5 2; do
    QT_SCALE_FACTOR="$scale" ctest -R '^desktop$' --output-on-failure
done
QT_SCALE_FACTOR=1 ctest --output-on-failure

# A nested Weston session gives Qt a Wayland keyboard and pointer without
# moving the user's mouse or sending keystrokes to the real desktop.
if [[ "${TEST_WAYLAND:-0}" == 1 ]]; then
    command -v weston >/dev/null
    command -v xdotool >/dev/null
    export WAYLAND_DISPLAY="pdf-viewer-$$"
    log="$build/.build/weston.log"
    : > "$log"
    weston --backend=x11-backend.so --use-pixman --width=1700 --height=1230 \
        --socket="$WAYLAND_DISPLAY" --idle-time=0 --no-config --log="$log" &
    compositor=$!
    trap 'kill "$compositor" "$manager" 2>/dev/null || true' EXIT
    for i in {1..100}; do
        if [[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]] &&
            grep -q 'weston-desktop-shell' "$log"; then break; fi
        kill -0 "$compositor" 2>/dev/null || break
        sleep .1
    done
    output=$(awk '/x11 output .*window id/ { id=$NF } END { print id }' "$log")
    if [[ -z "$output" || ! -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]]; then
        cat "$log" >&2
        exit 1
    fi
    timeout 10 xdotool windowactivate --sync "$output"
    xdotool mousemove --window "$output" 850 615
    QT_QPA_PLATFORM=wayland QT_SCALE_FACTOR=1 ctest -R '^desktop$' --output-on-failure
fi
