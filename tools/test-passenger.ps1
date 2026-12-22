# Game test of getting in as a passenger (G), with ONE game and a bot at the wheel. The game runs with VIMP_DEV=1 and
# the passenger bench (client\paxtest.h): each variant is N tries of G's way into the bot's car, without a key, and
# the game's log says OK / CANCEL / WHEEL / EJECT / TIMEOUT per try. The script:
#
#   1. takes the shared lock (C:\Projects\VIctory-runs\JUEGO-EN-USO.txt); stops if it is someone else's or a game
#      is open;
#   2. backs up larp-runtime\mods\vimp.asi, vimp.ini and ViceHook.dll and puts the kit's there;
#   3. starts its own vimp-server on a free port (7811-7830) and one game, Jugador1, with the player's own graphics
#      profile (only the streaming budget is set: 3072 MB);
#   4. presses A through larp's scripted pad until the welcome (nobody plays the start screen), then 20 s for the world;
#   5. per bot path (park: standing with its engine on; line: back and forth at -Speed m/s), starts the bot
#      (vimp-bot --scenario car --path ...) and writes one "paxtest ..." line per variant to mods\vimp-paxtest-<player>.txt,
#      waiting for each "paxtest: <variant> done k/N";
#   6. writes results.md (variant -> OK/N per path) and the logs to -Out; closes ITS game, bot and server by their
#      PIDs, puts the mods back and lets the lock go.
#
#   powershell -ExecutionPolicy Bypass -File tools\test-passenger.ps1 -Kit <folder> [-N 10] [-Paths park,line] [-Only base,warp]
#
# -Kit: a folder with vimp.exe, vimp-server.exe, vimp-bot.exe, vimp.asi, ViceHook.dll, vimp.ini.example, config.ini.
param(
    [Parameter(Mandatory = $true)][string]$Kit,
    [string]$Out = '',
    [string]$Player = 'Jugador1',
    [int]$N = 10,
    [string[]]$Paths = @('park', 'line'),
    [double]$Speed = 1.5,
    [string[]]$Only = @(),
    [int]$StreamMB = 3072,
    [int]$WelcomeMinutes = 15,
    [int]$RunMinutes = 8,
    [ValidateSet('larp', 'vodka')][string]$Runtime = 'larp',  # vodka: C:\Vodka\vodka-win64 (its mods backed up and put back)
    [int]$Rounds = 0,
    [string]$Goto = '',  # 'x y z': the player moved there before the bot starts (an open place: the line runs 20 m east)   # >0: each variant one try per line (n=1), up to -Rounds lines, stopping at its first failure
    [string]$Env = ''   # more VIMP_ settings for the game, 'VIMP_FREEROAM_KILL=CBC14F15;VIMP_X=1'
)
$ErrorActionPreference = 'Stop'
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
$Runs = 'C:\Projects\VIctory-runs'
$Rt = if ($Runtime -eq 'vodka') { 'C:\Vodka\vodka-win64' } else { "$Runs\larp-runtime" }
$Mods = "$Rt\mods"
$Game = 'C:\filemanager\GTA6\game_scarlett_master.exe'
$Lock = "$Runs\JUEGO-EN-USO.txt"
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
if (-not $Out) { $Out = "$Runs\pasajero\$Stamp" }
New-Item -ItemType Directory -Force $Out | Out-Null
$Resp = "$Out\respaldo-mods"
$Files = 'vimp.asi', 'vimp.ini', 'ViceHook.dll'
$Tag = "hilo pasajero $(Get-Date -Format 'yyyy-MM-dd HH:mm')"

# The variants: name -> the options of the paxtest line (client\paxtest.h).
$Variants = [ordered]@{
    'base'        = 'warp=0 flags=1 speed=1.0 timeout=10000'          # G as it is (passenger_stay=1: the guard, clear and back in our seat)
    'noguard'     = 'warp=0 flags=1 speed=1.0 timeout=10000 stay=0'   # passenger_stay=0: no guard
    'g1'          = 'warp=0 flags=1 speed=1.0 timeout=10000 guard=1'  # put back in our seat only, the pull left running
    'warp'        = 'warp=1'                                          # SET_PED_INTO_VEHICLE, no animation (with the guard)
    'nolock'      = 'warp=0 flags=1 speed=1.0 timeout=10000 lock=0'
    'flags0'      = 'warp=0 flags=0 speed=1.0 timeout=10000'
    'speed2'      = 'warp=0 flags=1 speed=2.0 timeout=10000'
    'wait_driver' = 'warp=0 flags=1 speed=1.0 timeout=10000 wait_driver=1'
    'phone0'      = 'warp=0 flags=1 speed=1.0 timeout=10000 phone=0'
    # 12-15, the moving car: warp_above (a car faster than that is warped into, no walk), copy (the driver's copy kept at
    # the wheel: 1 its flag 26, 2 its being-pulled task cleared, 4 cleared at once and back at the wheel); 15 s held.
    'final'       = 'hold=20000'                                       # G as it ships: guard 7, warp_above 1.0, copy 8 (12-16)
    'copy0'       = 'hold=20000 copy=0'                                # as it shipped before 12-16: no exclusive driver
    'h15'         = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000'
    'wa'          = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0'
    'wa-c1'       = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0 copy=1'
    'wa-c2'       = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0 copy=2'
    'wa-c4'       = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0 copy=4'
    'wa-c5'       = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0 copy=5'
    'wa-t'        = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0 guard=7'
    'wa-t-c4'     = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0 guard=7 copy=4'
    't'           = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 guard=7'
    'wa-c6'       = 'warp=0 flags=1 speed=1.0 timeout=10000 hold=20000 warp_above=1.0 copy=6'
    # 12-16: the driver's copy the car's only driver (copy 8, SET_VEHICLE_EXCLUSIVE_DRIVER), with and without the guard.
    'ex'          = 'hold=20000 copy=8'
    'ex-g0'       = 'hold=20000 copy=8 guard=0'
}
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$Paths = @($Paths | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
if ($Only) { foreach ($k in @($Variants.Keys)) { if ($Only -notcontains $k) { $Variants.Remove($k) } } }
if ($Variants.Count -eq 0) { throw "no variant left (-Only $($Only -join ','))" }

# VODKA's title screen wants the keyboard (Shift, then Enter) since AmericasM 2.0.1: keys go only to the game's window,
# brought to the front first and checked to be in front right before each key (never to another program).
Add-Type @"
using System; using System.Runtime.InteropServices;
public class PaxWin {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
}
"@
function GameWin { $p = Get-Process -Id $gamePid -ErrorAction SilentlyContinue; if ($p) { $p.MainWindowHandle } else { [IntPtr]::Zero } }
function FrontGame {
    $h = GameWin
    if ($h -eq [IntPtr]::Zero -or [PaxWin]::GetForegroundWindow() -eq $h) { return }
    [PaxWin]::keybd_event(0x12, 0, 0, [UIntPtr]::Zero); [PaxWin]::keybd_event(0x12, 0, 2, [UIntPtr]::Zero)
    [PaxWin]::ShowWindow($h, 9) | Out-Null
    [PaxWin]::SetForegroundWindow($h) | Out-Null
}
function TapGame($vk, $scan) {
    $h = GameWin
    if ($h -eq [IntPtr]::Zero -or [PaxWin]::GetForegroundWindow() -ne $h) { return $false }
    [PaxWin]::keybd_event($vk, $scan, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 80; [PaxWin]::keybd_event($vk, $scan, 2, [UIntPtr]::Zero)
    return $true
}

function Say($m) {
    $l = "{0:HH:mm:ss} {1}" -f (Get-Date), $m
    Write-Host $l
    for ($i = 0; $i -lt 5; $i++) { try { Add-Content "$Out\test.log" $l -ErrorAction Stop; break } catch { Start-Sleep -Milliseconds 200 } }
}
function Games { @(Get-Process larp, vodka, victory, game_scarlett_master -ErrorAction SilentlyContinue) }
function FreePort { $p = 7811; while ((Get-NetUDPEndpoint -LocalPort $p -ErrorAction SilentlyContinue) -and $p -lt 7830) { $p++ }; $p }

foreach ($f in 'vimp.exe', 'vimp-server.exe', 'vimp-bot.exe', 'vimp.asi', 'ViceHook.dll', 'vimp.ini.example') {
    if (-not (Test-Path "$Kit\$f")) { throw "the kit has no $f ($Kit)" }
}
$server = $null; $gamePid = $null; $bot = $null; $tookLock = $false; $modsSwapped = $false
$logFile = "$Mods\vimp-$Player.log"
$logFrom = 0
$benchFile = "$Mods\vimp-paxtest-$Player.txt"
function GameLog {
    if (-not (Test-Path $logFile)) { return @() }
    $fs = [IO.File]::Open($logFile, 'Open', 'Read', 'ReadWrite')
    try { if ($fs.Length -lt $script:logFrom) { $script:logFrom = 0 }; $fs.Seek($script:logFrom, 'Begin') | Out-Null; return (New-Object IO.StreamReader($fs)).ReadToEnd() -split "`r?`n" } finally { $fs.Close() }
}
# A screenshot of the whole screen as runN.png in -Out, not looked at here (the player reviews them).
$script:shot = 0
function Shot {
    try {
        Add-Type -AssemblyName System.Windows.Forms, System.Drawing
        $b = [Windows.Forms.SystemInformation]::VirtualScreen
        $bmp = New-Object Drawing.Bitmap $b.Width, $b.Height
        $g = [Drawing.Graphics]::FromImage($bmp)
        $g.CopyFromScreen($b.Left, $b.Top, 0, 0, $bmp.Size)
        $script:shot++
        $bmp.Save("$Out\run$($script:shot).png", [Drawing.Imaging.ImageFormat]::Png)
        $g.Dispose(); $bmp.Dispose()
        return "run$($script:shot).png"
    } catch { return "no screenshot ($($_.Exception.Message))" }
}
function Alive { $gamePid -and (Get-Process -Id $gamePid -ErrorAction SilentlyContinue) }
$table = [ordered]@{}
try {
    # 1. The lock.
    if (Test-Path $Lock) { throw "the lock is taken: $(Get-Content $Lock -Raw)" }
    $g = Games
    if ($g) { throw "a game is open (pid $($g.Id -join ', '))" }
    "$Tag (tools\test-passenger.ps1, $Out)" | Set-Content -Encoding utf8 $Lock
    $tookLock = $true
    # 2. Mods.
    New-Item -ItemType Directory -Force $Resp | Out-Null
    foreach ($f in $Files) {
        if (Test-Path "$Mods\$f") { Copy-Item "$Mods\$f" "$Resp\$f" } else { New-Item -ItemType File "$Resp\$f.no-habia" | Out-Null }
    }
    $modsSwapped = $true
    Copy-Item -Force "$Kit\vimp.asi" "$Mods\vimp.asi"
    Copy-Item -Force "$Kit\ViceHook.dll" "$Mods\ViceHook.dll"
    Copy-Item -Force "$Kit\vimp.ini.example" "$Mods\vimp.ini"
    if (Test-Path $benchFile) { Remove-Item -Force $benchFile }
    Say "mods: the kit's vimp.asi ($((Get-FileHash "$Kit\vimp.asi").Hash.Substring(0, 12))); backup in $Resp"
    # 3. Server and game.
    $port = FreePort
    $server = Start-Process "$Kit\vimp-server.exe" -ArgumentList "--bind 127.0.0.1:$port --name test-passenger" -WorkingDirectory $Kit `
        -PassThru -WindowStyle Hidden -RedirectStandardOutput "$Out\server.log" -RedirectStandardError "$Out\server-err.log"
    Start-Sleep 1
    if ($server.HasExited) { throw "the server did not start (see $Out\server-err.log)" }
    Say "server: pid $($server.Id), 127.0.0.1:$port"
    if (Test-Path $logFile) { $logFrom = (Get-Item $logFile).Length }
    $env:VIMP_DEV = '1'
    $pad = "$Out\pad.txt"
    if ($Runtime -eq 'vodka') {
        # VODKA reads its input script once (no LARP_INPUT_LIVE): A every 5 s for the first 150 s, past the start screen.
        "[vimp]`r`nlarp=$Rt\vodka.exe`r`ngame=$Game`r`nauto_update=off" | Set-Content -Encoding ascii "$Out\config.ini"
        $env:VIMP_CONFIG = "$Out\config.ini"
        # The test player's picture settings: no upscaler, no frame generation, 60 fps (ray tracing comes from VODKA's launcher).
        $st = "$Rt\vimp\$Player\data\7952987A"
        if (-not (Test-Path "$st\settings.ini")) {
            New-Item -ItemType Directory -Force $st | Out-Null
            "[picture]`r`nframe_rate = 60`r`nframe_generation = off`r`nupscaler = off`r`n" | Set-Content -Encoding ascii "$st\settings.ini"
            Say "settings: $st\settings.ini (no upscaler, no frame generation, 60 fps)"
        }
        @('# test-passenger: A every 5 s for 150 s') + @(1..30 | ForEach-Object { '+5s press A' }) | Set-Content -Encoding ascii $pad
        $a = @('play', "127.0.0.1:$port", '--name', $Player, '--no-install', '--game', $Game, '--log', "$Out\vodka.log",
            '--set', 'VIMP_DEV=1', '--set', "LARP_INPUT_SCRIPT=$pad",
            '--', '--stream-budget', "$StreamMB")
    } else {
        if (Test-Path "$Kit\config.ini") { $env:VIMP_CONFIG = "$Kit\config.ini" }
        "# test-passenger: A every 5 s until the welcome" | Set-Content -Encoding ascii $pad
        $a = @('play', "127.0.0.1:$port", '--name', $Player, '--no-install', '--game', $Game, '--cache', "$Rt\cache", '--log', "$Out\larp.log",
            '--console', 's', '--controls', 'mnk', '--set', 'VIMP_DEV=1', '--set', "LARP_INPUT_SCRIPT=$pad", '--set', 'LARP_INPUT_LIVE=1',
            '--', '--stream-budget', "$StreamMB")
    }
    $launchedAt = Get-Date
    foreach ($kv in ($Env -split ';' | Where-Object { $_ })) { $a = @($a[0..($a.IndexOf('--') - 1)]) + @('--set', $kv) + @($a[$a.IndexOf('--')..($a.Count - 1)]); Say "env: $kv" }
    $before = @(Games | ForEach-Object Id)
    & "$Kit\vimp.exe" @a
    if ($LASTEXITCODE -ne 0) { throw "vimp play failed ($LASTEXITCODE)" }
    for ($i = 0; $i -lt 60 -and -not $gamePid; $i++) {
        Start-Sleep 1
        $gamePid = (Games | Where-Object { $before -notcontains $_.Id } | Select-Object -First 1).Id
    }
    if (-not $gamePid) { throw 'no game process appeared in 60 s' }
    Say "game: pid $gamePid ($Player, stream budget $StreamMB MB)"
    # 4. Welcome.
    $deadline = (Get-Date).AddMinutes($WelcomeMinutes)
    $welcome = $false; $presses = 0
    while (-not $welcome -and (Get-Date) -lt $deadline) {
        Start-Sleep 5
        if (-not (Alive)) { throw 'the game closed before the welcome' }
        if ($Runtime -ne 'vodka') { Add-Content -Encoding ascii $pad '+0s press A'; $presses++ }
        else { FrontGame; Start-Sleep -Milliseconds 300; if (TapGame 0x10 0x2A) { Start-Sleep -Milliseconds 1200; if (TapGame 0x0D 0x1C) { $presses++ } } }
        $welcome = (GameLog) -match 'welcome: we are player'
    }
    if (-not $welcome) { throw "no 'welcome: we are player' in $WelcomeMinutes min" }
    Say "welcome after $presses presses (A, or Shift+Enter in VODKA); 20 s for the world"
    Start-Sleep 20
    if ($Runtime -eq 'vodka') { $left = 160 - ((Get-Date) - $launchedAt).TotalSeconds; if ($left -gt 0) { Say "the input script presses A until 150 s: $([int]$left) s more"; Start-Sleep ([int]$left) } }
    # 5. Per path, the bot and the variants.
    foreach ($path in $Paths) {
        if ($Goto) { Add-Content -Encoding ascii $benchFile "paxgoto $Goto"; Say "goto: $Goto"; Start-Sleep 15 }
        $botOut = "$Out\bot-$path.log"
        $bot = Start-Process "$Kit\vimp-bot.exe" -ArgumentList "--server 127.0.0.1:$port --scenario car --for $Player --path $path --speed $Speed --drive 7200 --wait 120" `
            -PassThru -WindowStyle Hidden -RedirectStandardOutput $botOut -RedirectStandardError "$Out\bot-$path-err.log"
        Say "bot: pid $($bot.Id), path $path"
        Start-Sleep 12  # the car, its copy here and the driver's
        foreach ($name in $Variants.Keys) {
            $tries = if ($Rounds -gt 0) { $Rounds } else { 1 }
            $okSum = 0; $ran = 0; $what = @()
            for ($r = 1; $r -le $tries; $r++) {
                $v = if ($Rounds -gt 0) { "$path-$name-r$r" } else { "$path-$name" }
                $n1 = if ($Rounds -gt 0) { 1 } else { $N }
                $line = "paxtest name=$v n=$n1 $($Variants[$name])"
                Add-Content -Encoding ascii $benchFile $line
                Say "bench: $line"
                Start-Sleep 12
                if ($r -eq 1) { Say "screenshot: $(Shot) ($v, first try)" }
                $until = (Get-Date).AddMinutes($RunMinutes)
                $done = $null
                while (-not $done -and (Get-Date) -lt $until) {
                    Start-Sleep 3
                    if (-not (Alive)) { throw "the game closed during $v" }
                    if ($bot.HasExited) { Say "the bot ended during $v (see $botOut)"; break }
                    $done = (GameLog) | Select-String "paxtest: $([regex]::Escape($v)) done (\d+)/(\d+) \((.*)\)" | Select-Object -Last 1
                }
                if (-not $table.Contains($name)) { $table[$name] = [ordered]@{} }
                if (-not $done) { Say "$v : no result in $RunMinutes min"; $table[$name][$path] = 'sin resultado'; break }
                $g = $done.Matches[0].Groups
                $okSum += [int]$g[1].Value; $ran += [int]$g[2].Value; $what += $g[3].Value
                $table[$name][$path] = "$okSum/$ran ($($what -join '; '))"
                Say "$v : $($g[1].Value)/$($g[2].Value) ($($g[3].Value))"
                if ($Rounds -gt 0 -and [int]$g[1].Value -lt [int]$g[2].Value) { break }  # a failure ends this variant
            }
        }
        if (-not $bot.HasExited) { Stop-Process -Id $bot.Id -Force }
        $bot = $null
        Start-Sleep 5
    }
} catch {
    Say "STOPPED: $($_.Exception.Message)"
} finally {
    # 6. Results, then everything back as it was.
    $md = @("# Passenger bench $Stamp", '', "N = $N per variant; bot paths: $($Paths -join ', ') (line at $Speed m/s)", '',
        "| variant | $($Paths -join ' | ') |", "|---|$(($Paths | ForEach-Object { '---' }) -join '|')|")
    foreach ($name in $table.Keys) { $md += "| $name | $(($Paths | ForEach-Object { if ($table[$name].Contains($_)) { $table[$name][$_] } else { '-' } }) -join ' | ') |" }
    $md | Set-Content -Encoding utf8 "$Out\results.md"
    (GameLog) | Set-Content -Encoding utf8 "$Out\vimp-$Player.log"
    (GameLog) | Select-String 'paxtest:|passenger:|seat:' | ForEach-Object Line | Set-Content -Encoding utf8 "$Out\paxtest-lines.log"
    if ($bot -and -not $bot.HasExited) { Stop-Process -Id $bot.Id -Force }
    if (Alive) { Stop-Process -Id $gamePid -Force; Say "game $gamePid closed"; Start-Sleep 5 }
    if ($server -and -not $server.HasExited) { Stop-Process -Id $server.Id -Force }
    if ($modsSwapped) {
        foreach ($f in $Files) {
            if (Test-Path "$Resp\$f") { Copy-Item -Force "$Resp\$f" "$Mods\$f" }
            elseif (Test-Path "$Resp\$f.no-habia") { Remove-Item -Force "$Mods\$f" -ErrorAction SilentlyContinue }
        }
        Say 'mods: put back'
    }
    if (Test-Path $benchFile) { Remove-Item -Force $benchFile }
    Remove-Item Env:VIMP_DEV -ErrorAction SilentlyContinue
    if ($tookLock) { Remove-Item -Force $Lock -ErrorAction SilentlyContinue; Say 'lock let go' }
    Say "results: $Out\results.md"
}
