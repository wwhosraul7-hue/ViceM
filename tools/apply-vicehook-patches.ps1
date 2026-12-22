# Apply the VI:MP overlay patch stack to a pinned ViceHook worktree without resetting local changes.
param(
    [Parameter(Mandatory = $true)][string]$Worktree,
    [Parameter(Mandatory = $true)][ValidatePattern('^[0-9a-fA-F]{40}$')][string]$ExpectedCommit,
    [string]$PatchDir = (Join-Path $PSScriptRoot '../third_party/vicehook-patches')
)
$ErrorActionPreference = 'Stop'
# A nonzero git apply --check is an expected result for one of the two patch directions.
$PSNativeCommandUseErrorActionPreference = $false

$root = (Resolve-Path -LiteralPath $Worktree).ProviderPath
$inside = git -C $root rev-parse --is-inside-work-tree 2>$null
if ($LASTEXITCODE -ne 0 -or $inside -ne 'true') { throw "$Worktree is not a Git worktree" }
$prefix = git -C $root rev-parse --show-prefix 2>$null
if ($LASTEXITCODE -ne 0 -or $prefix) { throw "$Worktree is not the root of a Git worktree" }
$head = git -C $root rev-parse --verify HEAD 2>$null
if ($LASTEXITCODE -ne 0 -or $head -ne $ExpectedCommit) {
    throw "$Worktree holds ViceHook '$head', not '$ExpectedCommit': move it aside or pass a different folder"
}
$patches = @(Get-ChildItem -LiteralPath $PatchDir -Filter '*.patch' -File | Sort-Object Name)
if ($patches.Count -eq 0) { throw "No ViceHook patches in $PatchDir" }
foreach ($patch in $patches) {
    git -C $root apply --reverse --check --whitespace=nowarn -- $patch.FullName 2>$null
    if ($LASTEXITCODE -eq 0) {
        Write-Host "Already applied: $($patch.Name)"
        continue
    }
    git -C $root apply --check --whitespace=nowarn -- $patch.FullName
    if ($LASTEXITCODE -ne 0) { throw "Patch $($patch.Name) conflicts with the checkout; not building over it" }
    git -C $root apply --whitespace=nowarn -- $patch.FullName
    if ($LASTEXITCODE -ne 0) { throw "Could not apply $($patch.Name)" }
    Write-Host "Applied: $($patch.Name)"
}
