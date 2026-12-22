$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dest = Join-Path $root 'third_party\v8'
if (Test-Path (Join-Path $dest 'include\v8.h')) { Write-Host "V8 is already in $dest"; exit 0 }
$version = '13.0.245.25'
$packages = @(
    @{ id = 'v8-v143-x64'; sha512 = 'eGIm4+QHjzqwAXsYYG+cNCFvr00pduhNmQVDZfoEkL7I9mERRRs09JkhGpDiJbWWw8a4jrKE/BuW9Sy6I5auiw==' },
    @{ id = 'v8.redist-v143-x64'; sha512 = 'QKFQoloNkHmoCFhHsAgDnEaHgxb2tsQYEswZwPXEoOzJf03tzvH5M31iWY9NDDuQwmk5R3lLXr+MvFHqyh8Q7Q==' }
)
$tmp = Join-Path ([IO.Path]::GetTempPath()) ('v8-' + [guid]::NewGuid())
New-Item -ItemType Directory $tmp | Out-Null
try {
    foreach ($p in $packages) {
        $zip = Join-Path $tmp "$($p.id).zip"
        Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/$($p.id)/$version/$($p.id).$version.nupkg" -OutFile $zip
        $sha = [Convert]::ToBase64String([Security.Cryptography.SHA512]::Create().ComputeHash([IO.File]::ReadAllBytes($zip)))
        if ($sha -ne $p.sha512) { throw "$($p.id) $($version): wrong SHA-512" }
        Expand-Archive $zip -DestinationPath (Join-Path $tmp $p.id)
    }
    $dev = Join-Path $tmp 'v8-v143-x64'
    $redist = Join-Path $tmp 'v8.redist-v143-x64'
    New-Item -ItemType Directory -Force (Join-Path $dest 'lib'), (Join-Path $dest 'bin') | Out-Null
    Move-Item (Join-Path $dev 'include') $dest
    Copy-Item (Join-Path $dev 'lib\Release\*.lib') (Join-Path $dest 'lib')
    Copy-Item (Join-Path $redist 'lib\Release\*') (Join-Path $dest 'bin')
} finally {
    Remove-Item -Recurse -Force $tmp
}
Write-Host "V8 $version in $dest"
