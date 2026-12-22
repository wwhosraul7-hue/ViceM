$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root 'third_party\node'
$version = '26.15.0'
$sha256 = '879421a4c4fc4c77a55c8e12ac1e1dadb3c4d4a52292d89d86a853468ba97f53'
if (Test-Path (Join-Path $dest 'node.exe')) { Write-Host "Node.js is already in $dest"; exit 0 }
$name = "node-v$version-win-x64"
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('node-' + [guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
try {
    $zip = Join-Path $tmp "$name.zip"
    Invoke-WebRequest "https://nodejs.org/dist/v$version/$name.zip" -OutFile $zip
    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $sha256) { throw "$($name).zip: wrong SHA-256" }
    Expand-Archive $zip -DestinationPath $tmp
    New-Item -ItemType Directory -Force $dest | Out-Null
    Copy-Item (Join-Path $tmp "$name\node.exe"), (Join-Path $tmp "$name\LICENSE") $dest
} finally {
    Remove-Item -Recurse -Force $tmp
}
Write-Host "Node.js $version in $dest"
