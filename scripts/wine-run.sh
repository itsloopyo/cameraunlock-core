#!/usr/bin/env bash
# Runs a Windows program under Wine: the C++ tests on Linux, which ctest starts through this script
# (CMAKE_CROSSCOMPILING_EMULATOR, set by the Linux build-cpp task). The Wine is CAMERAUNLOCK_WINE
# if set, else `wine` on PATH, else the newest numbered Proton in Steam's libraries. The prefix is
# cpp/build-test-linux/wineprefix, made by `wine-run.sh --init`, which also says which Wine it is.
#   wine-run.sh --init
#   wine-run.sh <program.exe> [args...]
set -euo pipefail

repo=$(cd "$(dirname "$0")/.." && pwd)

find_wine() {
    if [[ -n "${CAMERAUNLOCK_WINE:-}" ]]; then
        [[ -x "$CAMERAUNLOCK_WINE" ]] || { echo "wine-run.sh: CAMERAUNLOCK_WINE is $CAMERAUNLOCK_WINE, which is not a program" >&2; return 1; }
        echo "$CAMERAUNLOCK_WINE"
        return
    fi
    if command -v wine >/dev/null 2>&1; then
        command -v wine
        return
    fi
    local steam=${XDG_DATA_HOME:-$HOME/.local/share}/Steam
    local folders=$steam/steamapps/libraryfolders.vdf
    local libraries=("$steam")
    if [[ -f "$folders" ]]; then
        while IFS= read -r line; do libraries+=("$line"); done < <(sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$folders")
    fi
    local found=()
    for lib in "${libraries[@]}"; do
        for wine in "$lib"/steamapps/common/Proton\ [0-9]*/files/bin/wine; do
            [[ -x "$wine" ]] && found+=("$wine")
        done
    done
    if ((${#found[@]} == 0)); then
        echo "wine-run.sh: no Wine found: install it (sudo apt install wine), set CAMERAUNLOCK_WINE to a wine program, or install a Proton in Steam" >&2
        return 1
    fi
    printf '%s\n' "${found[@]}" | awk -F'/Proton ' '{ print $2 "\t" $0 }' | sort -V | tail -1 | cut -f2-
}

wine=$(find_wine)
export WINEPREFIX="$repo/cpp/build-test-linux/wineprefix"
export WINEDEBUG=-all
# No Mono or Gecko: the tests need neither, and their installers would ask.
export WINEDLLOVERRIDES="mscoree,mshtml="

case "${1:-}" in
    --init)
        if [[ ! -f "$WINEPREFIX/system.reg" ]]; then
            mkdir -p "$WINEPREFIX"
            "$wine" wineboot -i
            # The registry is written when the wineserver exits. A distribution's wine may keep
            # it elsewhere than beside wine, on PATH.
            server="$(dirname "$wine")/wineserver"
            [[ -x "$server" ]] || server=$(command -v wineserver) || { echo "wine-run.sh: no wineserver beside $wine or on PATH" >&2; exit 1; }
            "$server" -w
        fi
        echo "wine-run.sh: the tests run under $wine ($("$wine" --version)), prefix $WINEPREFIX"
        ;;
    "")
        echo "wine-run.sh: name a program to run, or --init" >&2
        exit 2
        ;;
    *)
        if [[ ! -f "$WINEPREFIX/system.reg" ]]; then
            echo "wine-run.sh: no prefix in $WINEPREFIX yet: run scripts/wine-run.sh --init" >&2
            exit 2
        fi
        exec "$wine" "$@"
        ;;
esac
