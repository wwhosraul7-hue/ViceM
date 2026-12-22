$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root 'third_party\dotnet'
$version = '10.0.16'
$sha512 = '49d59abed15d08c1369a9b8b4441dc472ef95a915d38c0c1090d0b2d6b5fa9e430cf4e6a410629afeab54dac4b3b0d102ebcdc07ae3930f5954dcf8fe0c30858'
if (Test-Path (Join-Path $dest 'dotnet.exe')) { Write-Host ".NET is already in $dest"; exit 0 }
$name = "dotnet-runtime-$version-win-x64"
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('dotnet-' + [guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
try {
    $zip = Join-Path $tmp "$name.zip"
    Invoke-WebRequest "https://builds.dotnet.microsoft.com/dotnet/Runtime/$version/$name.zip" -OutFile $zip
    if ((Get-FileHash $zip -Algorithm SHA512).Hash -ne $sha512) { throw "$($name).zip: wrong SHA-512" }
    Expand-Archive $zip -DestinationPath $dest
} finally {
    Remove-Item -Recurse -Force $tmp
}
Write-Host ".NET $version in $dest"
