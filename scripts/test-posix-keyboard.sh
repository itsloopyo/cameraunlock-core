#!/usr/bin/env bash
# Runs cpp/tests/posix_keyboard_tests.cpp against an X server of its own (Xvfb) in a container, with
# xdotool pressing the keys. Needs podman or docker and a network for the packages, so it is not
# part of check.
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd)
engine=$(command -v podman || command -v docker)
"$engine" run --rm -i -v "$repo/cpp:/cpp:ro,z" docker.io/library/ubuntu:24.04 bash -euo pipefail <<'IN'
export DEBIAN_FRONTEND=noninteractive
{ apt-get update && apt-get install -y --no-install-recommends g++ libxcb1-dev xvfb xdotool x11-xkb-utils xkb-data; } >/dev/null
g++ -std=c++17 -Wall -Wextra -Werror -I/cpp/include /cpp/tests/posix_keyboard_tests.cpp /cpp/src/os/posix_keyboard.cpp \
    /cpp/src/os/posix_host.cpp -lxcb -ldl -lpthread -o /tmp/keyboard
Xvfb :7 -screen 0 640x480x24 >/dev/null 2>&1 &
export DISPLAY=:7
until xdotool getmouselocation >/dev/null 2>&1; do sleep 0.1; done
timeout 60 /tmp/keyboard
IN
