#!/usr/bin/env bash
# Exercise the real resource assets through the private bridge, without launching the game.
set -euo pipefail
root="$(cd -- "$(dirname -- "$0")" && pwd)"
assets="$(cd -- "$1" && pwd)"
work="$(mktemp -d /tmp/vimp-nui-pilot-smoke.XXXXXX)"
trap 'rm -rf -- "$work"' EXIT
cp "$root/"{broker.py,test_broker.py,prepare.py,test_derby_e2e.py,test_deferred_e2e.py} "$work/"
cp "$root/Host.swift" "$work/Template.swift"
cp "$root/GameWindowFollower.swift" "$work/"
cd -- "$work"
python3 -B test_broker.py
python3 -B prepare.py
mv Host.swift main.swift
swiftc main.swift GameWindowFollower.swift -o Host -framework AppKit -framework WebKit
env -u VIMP_NUI_RENDERER python3 -B test_derby_e2e.py "$assets"
env -u VIMP_NUI_RENDERER python3 -B test_deferred_e2e.py
if [[ "${VIMP_NUI_BUILD_SWIFTUI:-0}" == 1 ]]; then
    swiftc -D VIMP_NUI_SWIFTUI_WEBPAGE main.swift GameWindowFollower.swift -o Host -framework AppKit -framework WebKit -framework SwiftUI
    VIMP_NUI_RENDERER=swiftui-webpage python3 -B test_derby_e2e.py "$assets" 2>&1 | tee swiftui.log
    grep -F 'finish SwiftUI vimppack://vimp-derby/html/index.html' swiftui.log >/dev/null
    VIMP_NUI_RENDERER=swiftui-webpage python3 -B test_deferred_e2e.py
fi
