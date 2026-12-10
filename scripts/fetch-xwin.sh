#!/usr/bin/env bash
# The MSVC C runtime and Windows SDK the C++ tests are cross-compiled against on Linux
# (cpp/cmake/clang-cl-xwin.cmake), into $XWIN (by default ~/.local/share/xwin), with a pinned xwin
# checked against its SHA-256. The pins are HeadStart's, so the two share one copy. Running this
# accepts Microsoft's licence for them: https://go.microsoft.com/fwlink/?LinkId=2086102
set -euo pipefail

version=0.10.0
sha256=d870eb4b2f390878af6da1ccd3cf321d22fcb72720984853b4be732ae597fc88
crt=14.44.17.14
sdk=10.0.26100
out=${XWIN:-$HOME/.local/share/xwin}
out=${out%/}
if [[ $out != /* ]]; then
    echo "fetch-xwin.sh: XWIN must be an absolute path, not $out" >&2
    exit 1
fi

if [[ -d "$out/crt/include" && -d "$out/sdk/include" ]]; then
    echo "$out: already there"
    exit 0
fi
if [[ -e "$out" ]]; then
    echo "fetch-xwin.sh: $out is there but holds no CRT and SDK; move or delete it and run this again" >&2
    exit 1
fi
# Beside the output, as xwin moves what it unpacks there by renaming, which cannot leave /tmp's
# filesystem.
mkdir -p "$(dirname "$out")"
work=$(mktemp -d "$out.work.XXXXXX")
trap 'rm -rf "${work:?}"' EXIT
name=xwin-$version-x86_64-unknown-linux-musl
curl -fsSL --retry 5 --retry-all-errors -o "$work/xwin.tar.gz" "https://github.com/Jake-Shadle/xwin/releases/download/$version/$name.tar.gz"
echo "$sha256  $work/xwin.tar.gz" | sha256sum --check --quiet
tar -xzf "$work/xwin.tar.gz" -C "$work"
# Moved in whole, so a run that stops part way leaves nothing that passes for it.
"$work/$name/xwin" --accept-license --http-retry 5 --cache-dir "$work/cache" --arch x86_64,x86 \
    --crt-version "$crt" --sdk-version "$sdk" splat --output "$work/out"
mv "$work/out" "$out"
