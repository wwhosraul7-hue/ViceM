#!/bin/sh
# Offline macOS helper checks. Requires the local WindowServer, not Wine, MinGW, or GTA.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
if [ "$#" -gt 1 ]; then
    printf 'Usage: %s [scratch-parent]\n' "$0" >&2
    exit 2
fi
scratch=${1:-"${TMPDIR:-/tmp}"}
mkdir -p "$scratch"
work=$(mktemp -d "$scratch/vimp-nui-check.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work/nui" "$work/probe"
swiftc -O -swift-version 5 -framework AppKit -framework WebKit "$here/host/Host.swift" -o "$work/nui/vimp-nui-host"
cp "$here/host/page.js" "$work/nui/page.js"
# The launch configuration test validates the shim path but never starts the Windows executable.
: > "$work/nui/vimp-nui-mac.exe"
swiftc -O -swift-version 5 "$here/../NUIConfig.swift" "$here/tests/LauncherHostTests.swift" -o "$work/launcher-host-tests"
"$work/launcher-host-tests" "$work"
if ! python3 "$here/tests/host_protocol.py" "$work/nui" "$work/probe"; then
    tail -50 "$work/probe/host.stderr" >&2
    exit 1
fi
