#!/bin/sh
# Build the native WKWebView host and Wine helper using installed tools only.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
if [ "$#" -gt 1 ]; then
    printf 'Usage: %s [output-directory]\n' "$0" >&2
    exit 2
fi
out=${1:-"$here/build"}
PATH="/opt/homebrew/bin:$PATH"
mkdir -p "$out"
x86_64-w64-mingw32-gcc -municode -O2 -Wall -Wextra -Werror -Wl,--no-insert-timestamp "$here/win/vimp-nui-mac.c" -lws2_32 \
    -o "$out/vimp-nui-mac.exe"
swiftc -target arm64-apple-macos13.0 -O -swift-version 5 -framework AppKit -framework WebKit "$here/host/Host.swift" \
    -o "$out/vimp-nui-host"
cp "$here/host/page.js" "$out/page.js"
printf 'Built %s\n' "$out"
