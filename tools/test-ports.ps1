# tools\test-ports.ps1: starts each game build ("port") installed on this PC through `vimp play`, sees that its
# program runs and that the client is loaded in it, and closes it at once. The game is not played: it is closed as
# soon as ViceHook says vimp.asi is loaded (a few seconds after the program starts), or after -Seconds.
#
#   tools\test-ports.ps1 C:\Larp C:\Vodka\vodka-win64
#   tools\test-ports.ps1 C:\Larp -Server 203.0.113.10:7788 -Vimp "C:\Program Files\VI-MP\vimp.exe"
#
# With no folder it tests the one in VI:MP's settings. Nothing needs to answer at -Server: the game is closed
# before it would matter. Close your own game first: a port is a whole game in memory.
# The same checks with stand-in programs, for every build VI:MP knows and without a game, are in
# cli\tests\ports.rs (`cargo test -p vimp --test ports`), which every pull request runs.
param(
    [Parameter(Position = 0, ValueFromRemainingArguments = $true)]
    [string[]]$Folders,
    [string]$Server = '127.0.0.1:7788',
    [string]$Vimp,
    [string]$Name = 'PortTest',
    [int]$Seconds = 90
)
$ErrorActionPreference = 'Stop'

if (-not $Vimp) {
    $root = Split-Path -Parent $PSScriptRoot
    $Vimp = @("$root\target\release\vimp.exe", "$root\vimp.exe", "$env:LOCALAPPDATA\Programs\VI-MP\vimp.exe") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $Vimp) { $Vimp = (Get-Command vimp.exe -ErrorAction SilentlyContinue).Source }
    if (-not $Vimp) { throw 'vimp.exe not found: pass -Vimp <path>' }
}
if (-not $Folders) { $Folders = @('') }  # the folder in VI:MP's settings

$results = @()
foreach ($folder in $Folders) {
    $row = [ordered]@{ Folder = $(if ($folder) { $folder } else { '(settings)' }); Build = ''; Started = $false; Client = $false; Note = '' }
    $began = Get-Date
    $playArgs = @('play', $Server, '--name', $Name)
    if ($folder) { $playArgs += @('--larp', $folder) }
    # What would start: the build VI:MP finds there, and where it loads mods from.
    $dry = & $Vimp @playArgs --dry-run 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) {
        $row.Note = ($dry.Trim() -split "`n")[-1]
        $results += [pscustomobject]$row
        continue
    }
    $said = & $Vimp @playArgs 2>&1 | Out-String
    if ($said -match 'starting (.+?) · ') { $row.Build = $Matches[1] }
    if ($said -match 'putting the client in (.+)') { $mods = $Matches[1].Trim() }
    if ($said -match 'started .+ \(pid (\d+)\)') {
        $layer = [int]$Matches[1]
        $row.Started = $true
        # ViceHook writes its log beside itself as it loads the plugins.
        $log = Join-Path $mods 'ViceHook.log'
        $until = (Get-Date).AddSeconds($Seconds)
        while ((Get-Date) -lt $until -and (Get-Process -Id $layer -ErrorAction SilentlyContinue)) {
            if ((Test-Path $log) -and (Get-Item $log).LastWriteTime -ge $began -and (Select-String -Path $log -Pattern 'plugin vimp\.asi loaded' -Quiet)) {
                $row.Client = $true
                break
            }
            Start-Sleep -Milliseconds 500
        }
        if (-not $row.Client) {
            $row.Note = if (Get-Process -Id $layer -ErrorAction SilentlyContinue) { "ViceHook did not load vimp.asi in $Seconds s ($log)" } else { 'its program ended before the client loaded' }
        }
        # Close it, with whatever it started.
        & taskkill.exe /PID $layer /T /F 2>&1 | Out-Null
        # The mods guard takes the client out once the game is gone.
        $until = (Get-Date).AddSeconds(20)
        while ((Get-Date) -lt $until -and (Test-Path (Join-Path $mods 'vimp.asi'))) { Start-Sleep -Milliseconds 500 }
        if (Test-Path (Join-Path $mods 'vimp.asi')) { $row.Note = ($row.Note + ' the client was not taken out of mods').Trim() }
    } else {
        $row.Note = ($said.Trim() -split "`n")[-1]
    }
    $results += [pscustomobject]$row
}

$results | Format-Table -AutoSize -Wrap
$bad = @($results | Where-Object { -not ($_.Started -and $_.Client) })
if ($bad.Count) { Write-Host "$($bad.Count) of $($results.Count) did not start with the client loaded"; exit 1 }
Write-Host "all $($results.Count) started with the client loaded"
