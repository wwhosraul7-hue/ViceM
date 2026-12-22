# Builds the release folder and zip from built binaries:
#   tools\package-release.ps1 -Version 0.2.5 -ViceHook C:\vicehook [-Out dist]
# Expects target\release\{vimp,vimp-server,vimp-bot}.exe, build\client\Release\vimp.asi, a ViceHook build
# with the overlay patch (third_party\vicehook-patches) in <ViceHook>\build\Release\ViceHook.dll, its loader
# (target ViceHookLoader) in <ViceHook>\build\Release\xinput1_4.dll, and libopus in third_party\opus.
# Writes <Out>\VI-MP-v<Version>-windows-x64\ and its .zip, and prints the
# SHA-256 of the zip and of every file in it (also saved as <Out>\SHA256SUMS.txt).
# The auto-updater (cli/src/update.rs) needs exactly this: one *-windows-x64.zip with vimp.exe inside one folder.
# The runtimes for JavaScript and C# (V8, Node.js, .NET: about 88 MB zipped) go into a zip of their own,
# <Out>\VI-MP-runtimes-v<Version>-x64.zip, so every update does not download them: only someone who turns JS or C#
# on takes it, once, and extracts it into the VI:MP folder (the updater adds and replaces files, it never removes
# them). Its name must not end with -windows-x64.zip: the updater takes the first asset that does.
# The server alone (vimp-server.exe, start.bat, an example server listening on 7788, the C# host, licences) goes into
# <Out>\VI-MP-server-v<Version>-win64.zip, for people who host without the launcher; tools/package-server.sh makes
# the Linux ones in the release workflow. It must not end with -windows-x64.zip either.
param(
  [Parameter(Mandatory)][string]$Version,
  [Parameter(Mandatory)][string]$ViceHook,
  [string]$Out = 'dist'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path $root $Out }
$name = "VI-MP-v$Version-windows-x64"
$dir = Join-Path $Out $name
$zip = "$dir.zip"
$rtName = "VI-MP-runtimes-v$Version-x64"
$rt = Join-Path $Out $rtName
$rtZip = "$rt.zip"
foreach ($old in $dir, $rt) { if (Test-Path $old) { Remove-Item -Recurse -Force $old } }
foreach ($old in $zip, $rtZip) { if (Test-Path $old) { Remove-Item -Force $old } }
New-Item -ItemType Directory -Force $dir, "$dir\licenses", "$dir\loader", "$dir\server\resources" | Out-Null
New-Item -ItemType Directory -Force $rt, "$rt\licenses", "$rt\node" | Out-Null

function Copy-Need($from, $to) {
  if (-not (Test-Path $from)) { throw "missing: $from" }
  Copy-Item $from $to
}

# Programs
Copy-Need "$root\target\release\vimp.exe" $dir
Copy-Need "$root\target\release\vimp-server.exe" $dir
Copy-Need "$root\packaging\server.cfg.example" $dir
Copy-Need "$root\target\release\vimp-bot.exe" $dir
Copy-Need "$root\build\client\Release\vimp.asi" $dir
Copy-Need "$root\build\client\Release\vimp_stream.dll" $dir
Copy-Need "$ViceHook\build\Release\ViceHook.dll" $dir
# ViceHook's loader, in its own folder: an xinput1_4.dll beside vimp.exe would be loaded by anything started from
# there. vimp.exe copies it beside the program of a layer that loads no mods by itself (docs/RUNTIMES.md).
Copy-Need "$ViceHook\build\Release\xinput1_4.dll" "$dir\loader"
# The base save freeroam starts from (past the prologue, so the pause map opens): cli/src/main.rs put_base_save.
if (-not (Get-ChildItem "$root\assets\base-save" -Directory -Filter 'SARC*' -ErrorAction SilentlyContinue)) { throw "missing: $root\assets\base-save\SARC*" }
Copy-Item "$root\assets\base-save" "$dir\base-save" -Recurse
foreach ($need in "$root\build\client\Release\v8\v8.dll", "$root\build\client\Release\cs\CitizenFX.Core.Client.dll",
                  "$root\target\release\cs\CitizenFX.Core.Server.dll", "$root\third_party\node\node.exe", "$root\third_party\dotnet\dotnet.exe") {
  if (-not (Test-Path $need)) { throw "missing: $need" }
}
# The C# API (client and server, about 2 MB) is built with this version, so it stays in the main zip.
Copy-Item "$root\build\client\Release\cs" "$dir\cs" -Recurse
Copy-Item "$root\target\release\cs\CitizenFX.Core.Server.*" "$dir\cs"
# The runtimes are pinned third-party builds: their own zip.
Copy-Item "$root\build\client\Release\v8" "$rt\v8" -Recurse
Copy-Item "$root\third_party\node\node.exe" "$rt\node"
Copy-Item "$root\third_party\dotnet" "$rt\dotnet" -Recurse

# Settings and docs (text files with Windows line endings, as people open them in Notepad)
function Write-Crlf($from, $to, [hashtable]$replace = @{}) {
  if (-not (Test-Path $from)) { throw "missing: $from" }
  $text = [IO.File]::ReadAllText($from) -replace "`r`n", "`n"
  foreach ($k in $replace.Keys) { $text = $text.Replace($k, $replace[$k]) }
  [IO.File]::WriteAllText($to, ($text -replace "`n", "`r`n"), (New-Object Text.UTF8Encoding $false))
}
Write-Crlf "$root\client\vimp.ini.example" "$dir\vimp.ini.example"
Write-Crlf "$root\packaging\README-RELEASE.txt" "$dir\README-RELEASE.txt" @{ '@VERSION@' = $Version }
Write-Crlf "$root\LICENSE" "$dir\LICENSE"
Write-Crlf "$root\THIRD_PARTY.md" "$dir\THIRD_PARTY.md"

# Licences of what is inside
Write-Crlf "$ViceHook\LICENSE" "$dir\licenses\LICENSE-ViceHook.txt"
Write-Crlf "$ViceHook\NOTICE.md" "$dir\licenses\NOTICE-ViceHook.md"
$minhook = Get-ChildItem "$ViceHook\build\_deps" -Recurse -Filter LICENSE.txt -ErrorAction SilentlyContinue |
  Where-Object { $_.FullName -match 'minhook' } | Select-Object -First 1
if (-not $minhook) { throw "MinHook's LICENSE.txt not found under $ViceHook\build\_deps" }
Write-Crlf $minhook.FullName "$dir\licenses\LICENSE-MinHook.txt"
Write-Crlf "$root\third_party\opus\COPYING" "$dir\licenses\LICENSE-opus.txt"
Write-Crlf "$root\third_party\node\LICENSE" "$rt\licenses\LICENSE-Node.js.txt"
Write-Crlf "$root\third_party\dotnet\LICENSE.txt" "$rt\licenses\LICENSE-dotnet.txt"
Write-Crlf "$root\third_party\dotnet\ThirdPartyNotices.txt" "$rt\licenses\NOTICE-dotnet.txt"
Write-Crlf "$root\packaging\NOTICE-V8.txt" "$rt\licenses\NOTICE-V8.txt"
Write-Crlf "$root\packaging\README-RUNTIMES.txt" "$rt\README-RUNTIMES.txt" @{ '@VERSION@' = $Version }
foreach ($f in 'OFL-Barlow.txt', 'OFL-BarlowCondensed.txt', 'OFL-MrDafoe.txt') {
  Write-Crlf "$root\assets\fonts\$f" "$dir\licenses\$f"
}
# Licences of code copied into this program (THIRD_PARTY.md names them): every file of third_party\licenses
$copied = Get-ChildItem "$root\third_party\licenses" -File
if (-not $copied) { throw "no licence files in $root\third_party\licenses" }
foreach ($f in $copied) { Write-Crlf $f.FullName "$dir\licenses\$($f.Name)" }

# Example server: server.cfg, the default resources and the hello example
$cfg = [IO.File]::ReadAllText("$root\server-data\server.cfg") -replace "`r`n", "`n"
$cfg = $cfg -replace '(?m)^# Example: .*$', '# Example: vimp-server --cfg server\server.cfg --bind 0.0.0.0:7788'
[IO.File]::WriteAllText("$dir\server\server.cfg", ($cfg -replace "`n", "`r`n"), (New-Object Text.UTF8Encoding $false))
# The resources an example server ships (packaging\server-resources.txt, shared with tools/package-server.sh).
$resources = @(Get-Content "$root\packaging\server-resources.txt" | ForEach-Object { $_.Trim() } | Where-Object { $_ -and -not $_.StartsWith('#') })
if (-not $resources) { throw "no resources in $root\packaging\server-resources.txt" }
foreach ($resource in $resources) {
  $from = "$root\server-data\resources\$resource"
  Get-ChildItem $from -Recurse -File | ForEach-Object {
    $rel = $_.FullName.Substring($from.Length + 1)
    $to = Join-Path "$dir\server\resources\$resource" $rel
    New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
    Write-Crlf $_.FullName $to
  }
}

# Fingerprints for the client files the launcher copies into a game (cli/src/client_digest.rs).
$digestLines = @('# VI:MP: SHA-256 of client files beside vimp.exe. Checked before Connect; do not edit.')
foreach ($rel in @('vimp.asi', 'ViceHook.dll', 'vimp_stream.dll')) {
  $digestLines += "$((Get-FileHash (Join-Path $dir $rel) -Algorithm SHA256).Hash.ToLower())`t$rel"
}
$digestLines += "$((Get-FileHash (Join-Path $dir 'loader\xinput1_4.dll') -Algorithm SHA256).Hash.ToLower())`tloader/xinput1_4.dll"
[IO.File]::WriteAllLines((Join-Path $dir 'client.sha256'), $digestLines)

# Zip with the folder at its root (tar.exe makes standard zips with forward slashes)
Push-Location $Out
try { tar.exe -a -c -f "$name.zip" $name; if ($LASTEXITCODE) { throw "tar failed" } } finally { Pop-Location }
# The runtimes zip has its files at its root: it is extracted straight into the VI:MP folder.
Push-Location $rt
try { tar.exe -a -c -f $rtZip *; if ($LASTEXITCODE) { throw "tar failed (runtimes)" } } finally { Pop-Location }

# The server alone. Its server.cfg says the port (endpoint lines), so start.bat needs no --bind.
$srvName = "VI-MP-server-v$Version-win64"
$srv = Join-Path $Out $srvName
$srvZip = "$srv.zip"
foreach ($old in $srv, $srvZip) { if (Test-Path $old) { Remove-Item -Recurse -Force $old } }
New-Item -ItemType Directory -Force $srv, "$srv\cs" | Out-Null
Copy-Item "$dir\vimp-server.exe", "$dir\server.cfg.example", "$dir\LICENSE", "$dir\THIRD_PARTY.md" $srv
# Only the licences of code in the server (third_party\licenses); ViceHook's, opus' and the fonts' are the client's.
New-Item -ItemType Directory -Force "$srv\licenses" | Out-Null
foreach ($f in $copied) { Write-Crlf $f.FullName "$srv\licenses\$($f.Name)" }
Copy-Item "$root\target\release\cs\CitizenFX.Core.Server.*" "$srv\cs"
Copy-Item "$dir\server" "$srv\server" -Recurse
$srvCfg = [IO.File]::ReadAllText("$srv\server\server.cfg") -replace "`r`n", "`n"
$srvCfg = $srvCfg -replace '(?m)^# Example: .*$', ("# Started by start.bat: vimp-server --cfg server\server.cfg`n" +
  "# The port players join on, UDP and TCP: open it. Change both lines for another one.`n" +
  "endpoint_add_udp `"0.0.0.0:7788`"`nendpoint_add_tcp `"0.0.0.0:7788`"")
if ($srvCfg -notmatch '(?m)^endpoint_add_udp') { throw "server-data\server.cfg has no '# Example:' line" }
[IO.File]::WriteAllText("$srv\server\server.cfg", ($srvCfg -replace "`n", "`r`n"), (New-Object Text.UTF8Encoding $false))
Write-Crlf "$root\packaging\start-server.cmd" "$srv\start.bat"
Write-Crlf "$root\packaging\README-SERVER.txt" "$srv\README-SERVER.txt" @{ '@VERSION@' = $Version; '@PLATFORM@' = 'Windows x64' }
Push-Location $Out
try { tar.exe -a -c -f "$srvName.zip" $srvName; if ($LASTEXITCODE) { throw "tar failed (server)" } } finally { Pop-Location }

# Checksums
$lines = @()
$lines += "$((Get-FileHash $zip -Algorithm SHA256).Hash.ToLower())  $name.zip"
$lines += ''
$lines += "Files in the zip ($name/):"
$lines += ''
Get-ChildItem $dir -Recurse -File | Sort-Object { $_.FullName.Substring($dir.Length + 1).Replace('\', '/') } -Culture ([Globalization.CultureInfo]::InvariantCulture) | ForEach-Object {
  $rel = $_.FullName.Substring($dir.Length + 1).Replace('\', '/')
  $lines += "$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $rel"
}
$lines += ''
$lines += "$((Get-FileHash $rtZip -Algorithm SHA256).Hash.ToLower())  $rtName.zip"
$lines += ''
$lines += "Files in the runtimes zip (extracted into the VI:MP folder):"
$lines += ''
Get-ChildItem $rt -Recurse -File | Sort-Object { $_.FullName.Substring($rt.Length + 1).Replace('\', '/') } -Culture ([Globalization.CultureInfo]::InvariantCulture) | ForEach-Object {
  $rel = $_.FullName.Substring($rt.Length + 1).Replace('\', '/')
  $lines += "$((Get-FileHash $_.FullName -Algorithm SHA256).Hash.ToLower())  $rel"
}
$lines += ''
$lines += "$((Get-FileHash $srvZip -Algorithm SHA256).Hash.ToLower())  $srvName.zip"
$sums = Join-Path $Out 'SHA256SUMS.txt'
[IO.File]::WriteAllLines($sums, $lines)
$lines | ForEach-Object { Write-Host $_ }
Write-Host "Release zip: $zip"
Write-Host "Runtimes zip: $rtZip"
Write-Host "Server zip: $srvZip"
