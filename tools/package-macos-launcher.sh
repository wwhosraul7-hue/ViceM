#!/usr/bin/env bash
# Build and verify a local universal launcher preview on macOS. This script never publishes a release.
set -euo pipefail
if [[ $(uname -s) != Darwin ]]; then
  echo "The macOS launcher must be built on macOS with Xcode." >&2
  exit 1
fi
root=$(cd "$(dirname "$0")/.." && pwd)
version=$(sed -nE 's/^version = "([^"]+)".*/\1/p' "$root/cli/Cargo.toml" | head -n 1)
if [[ ! "$version" =~ ^([0-9]+\.[0-9]+\.[0-9]+)(-[0-9A-Za-z.-]+)?$ ]]; then
  echo "Cannot read a launcher version from cli/Cargo.toml." >&2
  exit 1
fi
short=${BASH_REMATCH[1]}
build_number=${VIMP_MACOS_BUILD_NUMBER:-1}
nui_mode=${VIMP_MACOS_WITH_NUI:-auto}
make_dmg=${VIMP_MACOS_DMG:-0}
if [[ ! "$build_number" =~ ^[0-9]+(\.[0-9]+){0,2}$ ]]; then
  echo "VIMP_MACOS_BUILD_NUMBER must contain one to three numeric components." >&2
  exit 1
fi
case "$nui_mode" in 0|1|auto) ;; *) echo "VIMP_MACOS_WITH_NUI must be 0, 1 or auto." >&2; exit 1 ;; esac
case "$make_dmg" in 0|1) ;; *) echo "VIMP_MACOS_DMG must be 0 or 1." >&2; exit 1 ;; esac
src="$root/launcher/macos"
external_nui=${VIMP_MACOS_NUI_DIRECTORY:-}
build_nui=0
if [[ "$nui_mode" != 0 && -n "$external_nui" ]]; then
  if [[ ! -d "$external_nui" || -L "$external_nui" ]]; then
    echo "The supplied native NUI directory must exist and cannot be a symlink." >&2
    exit 1
  fi
  for part in vimp-nui-host vimp-nui-mac.exe page.js; do
    if [[ ! -s "$external_nui/$part" || ! -f "$external_nui/$part" || -L "$external_nui/$part" ]]; then
      echo "The supplied native NUI directory lacks a regular, nonempty $part file." >&2
      exit 1
    fi
  done
  if [[ ! -x "$external_nui/vimp-nui-host" ]]; then
    echo "The supplied native NUI host is not executable." >&2
    exit 1
  fi
  build_nui=1
elif [[ "$nui_mode" != 0 && -f "$src/nui/build.sh" ]] && command -v x86_64-w64-mingw32-gcc >/dev/null; then
  # No folder supplied: build the helpers of launcher/macos/nui with tools that are already here.
  build_nui=1
elif [[ "$nui_mode" == 1 ]]; then
  echo "A Play-enabled preview requires x86_64-w64-mingw32-gcc for launcher/macos/nui, or compatible helpers in VIMP_MACOS_NUI_DIRECTORY." >&2
  exit 1
fi
file_sha256() {
  local sum
  sum=$(shasum -a 256 < "$1") || return 1
  printf '%s\n' "${sum%% *}"
}
manifest_sha256() {
  # The release lists plain basenames, not extracted paths. Reject missing or duplicate rows.
  LC_ALL=C awk -v file="$2" '
    { sub(/\r$/, "") }
    $2 == file || $2 == "*" file {
      seen++
      if (length($1) != 64 || $1 !~ /^[[:xdigit:]]+$/ || NF != 2) bad=1
      hash=tolower($1)
    }
    END { if (seen != 1 || bad) exit 1; print hash }
  ' "$1"
}
play_client_version=""
client=""
sums=""
if [[ -n ${VIMP_MACOS_PLAY_ZIP:-} || -n ${VIMP_MACOS_PLAY_VERSION:-} || -n ${VIMP_MACOS_PLAY_SHA256SUMS:-} ]]; then
  if [[ -n ${VIMP_MACOS_PLAY_BETA8_ZIP:-} || -z ${VIMP_MACOS_PLAY_ZIP:-} ||
        -z ${VIMP_MACOS_PLAY_VERSION:-} || -z ${VIMP_MACOS_PLAY_SHA256SUMS:-} ]]; then
    echo "Provide the version, ZIP and SHA256SUMS together, without the legacy beta.8 variable." >&2
    exit 1
  fi
  play_client_version=$VIMP_MACOS_PLAY_VERSION
  client=$VIMP_MACOS_PLAY_ZIP
  sums=$VIMP_MACOS_PLAY_SHA256SUMS
elif [[ -n ${VIMP_MACOS_PLAY_BETA8_ZIP:-} ]]; then
  play_client_version=0.3.5-beta.8
  client=$VIMP_MACOS_PLAY_BETA8_ZIP
fi
if [[ -n "$client" ]]; then
  case "$play_client_version" in
    0.3.5-beta.8) pinned=6cd52af808c29b4421509c594d512a2cb6a014728dacbd97461785d74fc630ec ;;
    0.3.5-beta.9) pinned=d16b62248034bacc8cfc2278e72369c234c722252563fc93dc2aca3224baf316 ;;
    *) echo "No official Windows ZIP hash is pinned for $play_client_version." >&2; exit 1 ;;
  esac
  prefix="VI-MP-v$play_client_version-windows-x64"
  if [[ ! -f "$client" || $(file_sha256 "$client") != "$pinned" ]]; then
    echo "The local Windows ZIP does not match the pinned hash for $play_client_version." >&2
    exit 1
  fi
  if [[ -n "$sums" ]]; then
    if [[ ! -f "$sums" || ${client##*/} != "$prefix.zip" || $(manifest_sha256 "$sums" "$prefix.zip") != "$pinned" ]]; then
      echo "The Windows ZIP name/version does not have one matching entry in the supplied SHA256SUMS." >&2
      exit 1
    fi
  fi
  echo "Verified the pinned local Windows client $play_client_version."
fi
out=${1:-"$root/dist"}
mkdir -p "$out"
out=$(cd "$out" && pwd)
if [[ -n "$sums" && "$out/SHA256SUMS.txt" -ef "$sums" ]]; then
  echo "Choose another output folder: the package manifest must not replace the input SHA256SUMS." >&2
  exit 1
fi
umask 022
tmp=$(mktemp -d "$out/.macos-package.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
app="$tmp/VI-MP.app"
bin="$app/Contents/MacOS/VI-MP"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
sdk=$(xcrun --sdk macosx --show-sdk-path)

# Exercise the parser with the host toolchain before compiling both app slices.
xcrun swiftc -sdk "$sdk" "$src/Masterlist.swift" "$src/ServerArt.swift" "$src/MasterlistTests.swift" -o "$tmp/masterlist-tests"
"$tmp/masterlist-tests"
xcrun swiftc -sdk "$sdk" "$src/Masterlist.swift" "$src/Play.swift" "$src/PlayTests.swift" -o "$tmp/play-tests"
"$tmp/play-tests"
launcher_sources=("$src/Masterlist.swift" "$src/ServerArt.swift" "$src/Play.swift")
launcher_flags=(-sdk "$sdk" -O)
if [[ -f "$src/NUIConfig.swift" ]]; then
  launcher_sources+=("$src/NUIConfig.swift")
fi
if [[ -f "$src/ClientUpdater.swift" || -f "$src/ClientUpdaterTests.swift" ]]; then
  xcrun swiftc -sdk "$sdk" "$src/ClientUpdater.swift" "$src/ClientUpdaterTests.swift" -lz -o "$tmp/client-updater-tests"
  "$tmp/client-updater-tests"
  launcher_sources+=("$src/ClientUpdater.swift")
  launcher_flags+=(-lz)
fi
launcher_sources+=("$src/main.swift")
# The page host's own offline tests: hidden WebKit and loopback only, no Win64 toolchain, no game.
if [[ "$nui_mode" != 0 && -f "$src/nui/test.sh" ]]; then
  sh "$src/nui/test.sh" "$tmp"
fi
for arch in arm64 x86_64; do
  xcrun swiftc "${launcher_flags[@]}" -target "$arch-apple-macos13.0" \
    "${launcher_sources[@]}" -o "$tmp/VI-MP-$arch"
done
xcrun lipo -create "$tmp/VI-MP-arm64" "$tmp/VI-MP-x86_64" -output "$bin"
verify_archs() {
  local archs
  archs=$(xcrun lipo -archs "$1")
  [[ "$archs" == "x86_64 arm64" || "$archs" == "arm64 x86_64" ]] || {
    echo "Expected a universal binary, got: $archs" >&2
    return 1
  }
}
verify_archs "$bin"

# Optional external native NUI binaries: the launcher itself is built entirely from this repository.
nui="$app/Contents/Resources/nui"
if [[ "$build_nui" == 1 ]]; then
  if [[ -z "$external_nui" ]]; then
    sh "$src/nui/build.sh" "$tmp/nui"
    external_nui="$tmp/nui"
  fi
  mkdir -p "$nui"
  for name in vimp-nui-host vimp-nui-mac.exe page.js; do
    [[ -s "$external_nui/$name" ]] || { echo "The native NUI helpers lack $name." >&2; exit 1; }
    cp "$external_nui/$name" "$nui/$name"
  done
else
  echo "Native NUI not bundled; this package can browse servers but cannot start the game."
fi

verify_nui() {
  local path="$1/Contents/Resources/nui"
  if [[ "$build_nui" == 0 ]]; then
    [[ ! -d "$path" ]]
    return
  fi
  [[ -d "$path" ]] || { echo "Expected native NUI files inside the app." >&2; return 1; }
  [[ $(xcrun lipo -archs "$path/vimp-nui-host") == arm64 ]] || { echo "Native NUI host is not arm64." >&2; return 1; }
  file -b "$path/vimp-nui-mac.exe" | grep -Eq '^PE32\+.*(x86-64|x86_64)' || {
    echo "Native NUI bridge is not Win64 x86-64." >&2; return 1;
  }
  [[ -s "$path/page.js" ]]
}

cp "$root/LICENSE" "$app/Contents/Resources/LICENSE.txt"
ui="$app/Contents/Resources/UI"
mkdir -p "$ui/launcher" "$ui/design" "$ui/assets"
cp "$root/launcher/"{index.html,app.js,launcher.css} "$ui/launcher/"
ditto "$root/launcher/locales" "$ui/launcher/locales"
cp "$root/design/vimp.css" "$ui/design/"
ditto "$root/assets/fonts" "$ui/assets/fonts"

# VODKA loads this verified, opt-in Windows client inside Wine, not as native macOS code.
if [[ -n "$client" ]]; then
  play="$app/Contents/Resources/PlayClient"
  mkdir -p "$play"
  parts=(ViceHook.dll vimp.asi vimp.exe)
  if [[ "$play_client_version" == 0.3.5-beta.9 ]]; then parts+=(vimp_stream.dll); fi
  for part in "${parts[@]}"; do
    unzip -j -q "$client" "$prefix/$part" -d "$play"
    if [[ -n "$sums" ]]; then
      expected=$(manifest_sha256 "$sums" "$part") || expected=""
      if [[ -z "$expected" || ! -s "$play/$part" || $(file_sha256 "$play/$part") != "$expected" ]]; then
        echo "Windows client file $part does not match the supplied SHA256SUMS." >&2
        exit 1
      fi
    fi
  done
  mkdir -p "$tmp/base"
  unzip -q "$client" "$prefix/base-save/*" -d "$tmp/base"
  ditto "$tmp/base/$prefix/base-save" "$app/Contents/Resources/PlayBaseSave"
  mkdir -p "$app/Contents/Resources/PlayLicenses"
  unzip -j -q "$client" "$prefix/licenses/*.*" -d "$app/Contents/Resources/PlayLicenses"
fi

cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "https://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleDisplayName</key><string>VI:MP</string>
<key>CFBundleName</key><string>VI-MP</string>
<key>CFBundleExecutable</key><string>VI-MP</string>
<key>CFBundleIdentifier</key><string>app.vimp.launcher</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>$short</string>
<key>VIMPReleaseVersion</key><string>$version</string>
<key>CFBundleVersion</key><string>$build_number</string>
<key>LSMinimumSystemVersion</key><string>13.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
if [[ -n "$play_client_version" ]]; then
  plutil -insert VIMPPlayClientVersion -string "$play_client_version" "$app/Contents/Info.plist"
fi
plutil -lint "$app/Contents/Info.plist"
verify_nui "$app"
zip_archive() {
  local path="$1"
  (
    cd "$tmp"
    # Stable member order and no ZIP extra timestamps/UIDs. Preserve executable modes and symlinks.
    find VI-MP.app -print | LC_ALL=C sort | TZ=UTC ZIPOPT= zip -X -q -y -9 "$path" -@
  )
}
normalize_preview_times() {
  local epoch stamp
  epoch=${SOURCE_DATE_EPOCH:-$(git -C "$root" log -1 --format=%ct 2>/dev/null || echo 315532800)}
  if [[ ! "$epoch" =~ ^[0-9]{1,10}$ ]] || (( 10#$epoch < 315532800 || 10#$epoch > 4354819198 )); then
    echo "SOURCE_DATE_EPOCH must fall in the ZIP timestamp range (1980–2107)." >&2
    return 1
  fi
  stamp=$(date -u -r "$epoch" +%Y%m%d%H%M.%S)
  TZ=UTC find "$app" -exec touch -h -t "$stamp" {} +
}
name="VI-MP-Launcher-v$version-macos-universal"
if [[ "$build_nui" == 0 ]]; then name="$name-browse-only"; fi
if [[ -n ${VIMP_MACOS_SIGN_IDENTITY:-} && -n ${VIMP_MACOS_NOTARY_PROFILE:-} ]]; then
  if [[ "$nui_mode" != 0 && "$build_nui" == 0 ]]; then
    echo "A signed build must include native NUI, or specify VIMP_MACOS_WITH_NUI=0 for browse-only." >&2
    exit 1
  fi
  if [[ "$VIMP_MACOS_SIGN_IDENTITY" != "Developer ID Application:"* ]]; then
    echo "A Developer ID Application signing identity is required." >&2
    exit 1
  fi
  if [[ -d "$nui" ]]; then
    codesign --force --options runtime --timestamp --sign "$VIMP_MACOS_SIGN_IDENTITY" "$nui/vimp-nui-host"
  fi
  codesign --force --options runtime --timestamp --sign "$VIMP_MACOS_SIGN_IDENTITY" "$app"
  ditto -c -k --sequesterRsrc --keepParent "$app" "$tmp/notarize.zip"
  notary_args=(--keychain-profile "$VIMP_MACOS_NOTARY_PROFILE")
  if [[ -n ${VIMP_MACOS_NOTARY_KEYCHAIN:-} ]]; then
    notary_args+=(--keychain "$VIMP_MACOS_NOTARY_KEYCHAIN")
  fi
  xcrun notarytool submit "$tmp/notarize.zip" "${notary_args[@]}" --wait --timeout 15m
  xcrun stapler staple "$app"
  xcrun stapler validate "$app"
  spctl --assess --type execute --verbose "$app"
elif [[ -n ${VIMP_MACOS_SIGN_IDENTITY:-} || -n ${VIMP_MACOS_NOTARY_PROFILE:-} ]]; then
  echo "Provide both signing identity and notary profile, or neither for a development preview." >&2
  exit 1
else
  if [[ -d "$nui" ]]; then
    codesign --force --timestamp=none --sign - "$nui/vimp-nui-host"
  fi
  codesign --force --timestamp=none --sign - "$app"
  if [[ -n "$play_client_version" ]]; then
    name="$name-client-v$play_client_version"
  fi
  name="$name-preview"
fi
codesign --verify --deep --strict --verbose=2 "$app"
if [[ "$name" == *-preview ]]; then
  normalize_preview_times
  zip_archive "$tmp/$name.zip"
  zip_archive "$tmp/repeat.zip"
  cmp "$tmp/$name.zip" "$tmp/repeat.zip"
else
  # Keep the notarization ticket and Apple metadata. Signed-and-notarized output is not reproducible.
  ditto -c -k --sequesterRsrc --keepParent "$app" "$tmp/$name.zip"
fi

# Check the archive a tester receives, not just the original build directory.
mkdir "$tmp/check"
ditto -x -k "$tmp/$name.zip" "$tmp/check"
codesign --verify --deep --strict "$tmp/check/VI-MP.app"
diff -qr "$ui" "$tmp/check/VI-MP.app/Contents/Resources/UI"
cmp "$root/launcher/app.js" "$ui/launcher/app.js"
verify_archs "$tmp/check/VI-MP.app/Contents/MacOS/VI-MP"
verify_nui "$tmp/check/VI-MP.app"
if [[ -n "$client" ]]; then
  [[ $(plutil -extract VIMPPlayClientVersion raw -o - "$tmp/check/VI-MP.app/Contents/Info.plist") == "$play_client_version" ]]
  for part in "${parts[@]}"; do
    cmp "$app/Contents/Resources/PlayClient/$part" "$tmp/check/VI-MP.app/Contents/Resources/PlayClient/$part"
  done
fi
if [[ "$build_nui" == 1 ]]; then
  codesign --verify --strict "$tmp/check/VI-MP.app/Contents/Resources/nui/vimp-nui-host"
  diff -qr "$nui" "$tmp/check/VI-MP.app/Contents/Resources/nui"
fi

artifacts=("$name.zip")
if [[ "$make_dmg" == 1 ]]; then
  if [[ "$name" != *-preview ]]; then
    echo "The optional DMG is only supported for ad-hoc development previews." >&2
    exit 1
  fi
  mkdir "$tmp/image"
  ditto "$tmp/check/VI-MP.app" "$tmp/image/VI-MP.app"
  hdiutil create -fs HFS+ -format UDZO -volname VI-MP -srcfolder "$tmp/image" "$tmp/$name.dmg"
  hdiutil verify "$tmp/$name.dmg"
  artifacts+=("$name.dmg")
fi
(
  cd "$tmp"
  shasum -a 256 "${artifacts[@]}" > SHA256SUMS.txt
  shasum -a 256 -c SHA256SUMS.txt
)
for artifact in "${artifacts[@]}" SHA256SUMS.txt; do
  mv "$tmp/$artifact" "$out/$artifact"
  echo "$out/$artifact"
done
