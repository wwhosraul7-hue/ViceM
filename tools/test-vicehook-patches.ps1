# Offline fixture: a fresh, reused, mismatched and conflicting checkout.
$ErrorActionPreference = 'Stop'
$dir = Join-Path ([IO.Path]::GetTempPath()) "vimp-vicehook-fixture-$([Guid]::NewGuid().ToString('N'))"
$repo = Join-Path $dir 'hook'
$patches = Join-Path $dir 'patches'
$patcher = Join-Path $PSScriptRoot 'apply-vicehook-patches.ps1'
$file = Join-Path $repo 'overlay.cpp'
$original = "first line`nold overlay`nlast line`n"
$patched = "first line`nnew overlay`nlast line`n"
$local = "first line`nmy local overlay`nlast line`n"

function Check([bool]$Condition, [string]$Message) {
    if (-not $Condition) { throw "FAILED: $Message" }
}

try {
    New-Item -ItemType Directory -Path $repo, $patches -Force | Out-Null
    git -C $repo init -q
    Check ($LASTEXITCODE -eq 0) 'init fixture'
    git -C $repo config core.autocrlf false
    Check ($LASTEXITCODE -eq 0) 'set fixture line endings'
    [IO.File]::WriteAllText($file, $original)
    git -C $repo add -- overlay.cpp
    Check ($LASTEXITCODE -eq 0) 'stage fixture'
    git -C $repo -c 'user.name=VI-MP test' -c 'user.email=vi-mp-test@users.noreply.github.com' -c 'core.hooksPath=/dev/null' commit -qm fixture
    Check ($LASTEXITCODE -eq 0) 'commit fixture'
    $pin = git -C $repo rev-parse HEAD
    Check ($LASTEXITCODE -eq 0) 'read fixture pin'
    [IO.File]::WriteAllText($file, $patched)
    git -C $repo diff "--output=$(Join-Path $patches '0001-overlay.patch')" -- overlay.cpp
    Check ($LASTEXITCODE -eq 0) 'create patch'
    [IO.File]::WriteAllText($file, $original)
    $unrelated = Join-Path $repo 'local-notes.txt'
    [IO.File]::WriteAllText($unrelated, 'keep me')

    & $patcher -Worktree $repo -ExpectedCommit $pin -PatchDir $patches
    Check ([IO.File]::ReadAllText($file) -ceq $patched) 'reused checkout at the right HEAD gets patched'
    & $patcher -Worktree $repo -ExpectedCommit $pin -PatchDir $patches
    Check ([IO.File]::ReadAllText($file) -ceq $patched) 'already applied is idempotent'
    Check ([IO.File]::ReadAllText($unrelated) -ceq 'keep me') 'unrelated changes stay untouched'

    [IO.File]::WriteAllText($file, $original)
    $rejected = $false
    try { & $patcher -Worktree $repo -ExpectedCommit ('0' * 40) -PatchDir $patches }
    catch { $rejected = $true }
    Check ($rejected -and [IO.File]::ReadAllText($file) -ceq $original) 'wrong HEAD is rejected before writing'

    [IO.File]::WriteAllText($file, $local)
    $rejected = $false
    try { & $patcher -Worktree $repo -ExpectedCommit $pin -PatchDir $patches }
    catch { $rejected = $true }
    Check ($rejected -and [IO.File]::ReadAllText($file) -ceq $local) 'conflict stops before overwriting developer edits'

    $rejected = $false
    try { & $patcher -Worktree $patches -ExpectedCommit $pin -PatchDir $patches }
    catch { $rejected = $true }
    Check $rejected 'non-checkout paths are refused'
    $nested = Join-Path $repo 'nested'
    New-Item -ItemType Directory -Path $nested | Out-Null
    $rejected = $false
    try { & $patcher -Worktree $nested -ExpectedCommit $pin -PatchDir $patches }
    catch { $rejected = $true }
    Check $rejected 'nested paths cannot patch a parent checkout'
    Write-Host 'ViceHook patch reuse test passed'
} finally {
    if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
}
