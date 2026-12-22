#!/usr/bin/env bash
# Builds the Linux server archive of a release from a built vimp-server:
#   tools/package-server.sh <version> <arch> <vimp-server> <cs dir> [out]
#   tools/package-server.sh 0.3.5 x64 target/release/vimp-server build/cs dist
# <arch> is x64 or arm64; <cs dir> holds the server's C# host (dotnet build dotnet/CitizenFX.Core.Server -o <dir>).
# Writes <out>/VI-MP-server-v<version>-linux-<arch>/ and its .tar.gz (the folder at its root), with what the Windows
# server zip has (tools/package-release.ps1): the server, start.sh, an example server, its resources, the licences.
# Text files keep LF line endings. The name must not end with -windows-x64.zip: the launcher's updater
# (cli/src/update.rs) takes the first asset that does.
set -euo pipefail

if [ $# -lt 4 ]; then
    sed -n '2,9p' "$0" >&2
    exit 2
fi
version=$1 arch=$2 bin=$3 cs=$4 out=${5:-dist}
case "$arch" in x64 | arm64) ;; *) echo "arch must be x64 or arm64, not $arch" >&2; exit 2 ;; esac
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$out"
out=$(cd "$out" && pwd)
name="VI-MP-server-v$version-linux-$arch"
dir="$out/$name"
rm -rf "$dir" "$dir.tar.gz"
mkdir -p "$dir/server/resources" "$dir/licenses" "$dir/cs"

need() { [ -e "$1" ] || { echo "missing: $1" >&2; exit 1; }; }

need "$bin"
install -m 755 "$bin" "$dir/vimp-server"
install -m 755 "$root/packaging/start-server.sh" "$dir/start.sh"
need "$cs/CitizenFX.Core.Server.dll"
cp "$cs"/CitizenFX.Core.Server.* "$dir/cs/"
cp "$root/packaging/server.cfg.example" "$dir/server.cfg.example"
sed "s/@VERSION@/$version/g; s/@PLATFORM@/Linux $arch/g" "$root/packaging/README-SERVER.txt" > "$dir/README-SERVER.txt"
cp "$root/LICENSE" "$root/THIRD_PARTY.md" "$dir/"
for f in "$root"/third_party/licenses/*; do cp "$f" "$dir/licenses/"; done

# The example server: server-data's server.cfg, listening on 7788 for everyone (its endpoint lines say the port, so
# start.sh needs no --bind), and the resources of packaging/server-resources.txt.
need "$root/server-data/server.cfg"
sed 's/\r$//' "$root/server-data/server.cfg" | awk '
    /^# Example: / {
        print "# Started by start.sh: ./vimp-server --cfg server/server.cfg"
        print "# The port players join on, UDP and TCP: open it. Change both lines for another one."
        print "endpoint_add_udp \"0.0.0.0:7788\""
        print "endpoint_add_tcp \"0.0.0.0:7788\""
        next
    }
    { print }' > "$dir/server/server.cfg"
grep -q '^endpoint_add_udp' "$dir/server/server.cfg" || { echo "server-data/server.cfg has no '# Example:' line" >&2; exit 1; }
while read -r resource; do
    case "$resource" in '' | '#'*) continue ;; esac
    need "$root/server-data/resources/$resource"
    cp -R "$root/server-data/resources/$resource" "$dir/server/resources/"
done < <(sed 's/\r$//' "$root/packaging/server-resources.txt")
# Text files as Linux tools expect them (a checkout on Windows may have CRLF).
find "$dir" -type f \( -name '*.lua' -o -name '*.cfg' -o -name '*.md' -o -name '*.txt' -o -name '*.json' -o -name '*.js' \
    -o -name '*.html' -o -name '*.css' -o -name '*.sql' -o -name '*.example' -o -name 'LICENSE' \) -exec sed -i 's/\r$//' {} +

(cd "$out" && tar --owner=0 --group=0 --numeric-owner -czf "$name.tar.gz" "$name")

echo "Linux server archive: $out/$name.tar.gz"
(cd "$out" && sha256sum "$name.tar.gz")
