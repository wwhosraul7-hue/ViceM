# Game test with ONE game and a bot as the second player (vimp-bot --scenario car): the bot drives a car near our
# player, sending known pitch and roll; gets out; starts over with a new session number. The script does it all:
#
#   1. takes the shared lock (C:\Projects\VIctory-runs\JUEGO-EN-USO.txt); stops if it is someone else's or a game
#      is open;
#   2. backs up larp-runtime\mods\vimp.asi, vimp.ini and ViceHook.dll and puts the kit's there;
#   3. starts its own vimp-server on a free port (7811-7830) and one game, Jugador1, with the ultra-low profile;
#   4. waits for "welcome: we are player" in mods\vimp-Jugador1.log and 20 s more for the world; nobody plays,
#      so larp's scripted pad (LARP_INPUT_SCRIPT, LARP_INPUT_LIVE) presses A every 5 s until the welcome, to get
#      past the start screen and the menus (-NoPad: no presses);
#   5. runs the bot; reads the game's log from where it stood at the start and writes PASS or FAIL per check;
#   6. closes ITS game and ITS server by their PIDs, puts the mods back and lets the lock go.
#
#   powershell -ExecutionPolicy Bypass -File tools\test-bot-car.ps1 [-Kit <folder>] [-Path line|circle] [-Drive 30]
#   powershell -ExecutionPolicy Bypass -File tools\test-bot-car.ps1 -NoGame [-SampleLog <a vimp-*.log>]
#
# -Kit: a folder with vimp.exe, vimp-server.exe, vimp-bot.exe, vimp.asi, ViceHook.dll, vimp.ini.example, config.ini.
# -Chat: the game runs with VIMP_DEV=1 and, after the bot, gets chat commands through mods\vimp-chat-<player>.txt
#   (a vimp.asi that reads it: test/ronda3): car, car 2 (a model to load), clearworld peds, clearworld cars, tasks 10; then 30 s to see the
#   game is still up. Checks: the model's load and the car's making with their times, clearworld's start and done
#   with what it deleted, tasks' start and end, the game alive.
# -NoGame: no lock, no mods, no game: the server, a walking bot named Jugador1 in place of the game and the scenario
#   bot; the checks then run on -SampleLog (if given), to try the reading of a log.
param(
    [string]$Kit = 'C:\Projects\VIctory-runs\prueba-autos-20261210\ronda2-42e2fc8',
    [string]$Player = 'Jugador1',
    [ValidateSet('line', 'circle')][string]$Path = 'line',
    [int]$Drive = 30,
    [int]$StreamMB = 2560,
    [int]$WelcomeMinutes = 15,
    [switch]$NoGame,
    [switch]$Chat,
    [switch]$NoPad,
    [string]$SampleLog = ''
)
$ErrorActionPreference = 'Stop'
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
$Runs = 'C:\Projects\VIctory-runs'
$Rt = "$Runs\larp-runtime"
$Mods = "$Rt\mods"
$Game = 'C:\filemanager\GTA6\game_scarlett_master.exe'
$Lock = "$Runs\JUEGO-EN-USO.txt"
$Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$Out = Join-Path $Kit "logs\test-bot-car-$Stamp"
New-Item -ItemType Directory -Force $Out | Out-Null
$Resp = "$Out\respaldo-mods"
$Files = 'vimp.asi', 'vimp.ini', 'ViceHook.dll'
$Tag = "test-bot-car $Stamp"
$results = New-Object System.Collections.Generic.List[string]
function Say($m) { $l = "{0:HH:mm:ss} {1}" -f (Get-Date), $m; Write-Host $l; Add-Content "$Out\test.log" $l }
function Check($name, [bool]$ok, $detail) {
    $l = "{0}  {1}: {2}" -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $name, $detail
    $results.Add($l); Say $l
}
function Games { @(Get-Process larp, vodka, victory -ErrorAction SilentlyContinue) }
function FreePort { $p = 7811; while ((Get-NetUDPEndpoint -LocalPort $p -ErrorAction SilentlyContinue) -and $p -lt 7830) { $p++ }; $p }

foreach ($f in 'vimp.exe', 'vimp-server.exe', 'vimp-bot.exe', 'vimp.asi', 'ViceHook.dll', 'vimp.ini.example') {
    if (-not (Test-Path "$Kit\$f")) { throw "the kit has no $f ($Kit)" }
}
$server = $null; $gamePid = $null; $tookLock = $false; $modsSwapped = $false; $fake = $null
$logFile = "$Mods\vimp-$Player.log"
$logFrom = 0
$chatFile = "$Mods\vimp-chat-$Player.txt"
$chatMade = $false
# The game's log from where it stood at the start (read while the game writes it).
function GameLog {
    if (-not (Test-Path $logFile)) { return @() }
    $fs = [IO.File]::Open($logFile, 'Open', 'Read', 'ReadWrite')
    try { $fs.Seek($logFrom, 'Begin') | Out-Null; return (New-Object IO.StreamReader($fs)).ReadToEnd() -split "`r?`n" } finally { $fs.Close() }
}
# Waits up to $sec seconds for a line matching $pattern in the game's log after line $after; the matching line or $null.
function WaitLine($pattern, $sec, $after) {
    $until = (Get-Date).AddSeconds($sec)
    do {
        $l = @(GameLog)
        if ($l.Count -gt $after) { $m = $l[$after..($l.Count - 1)] | Select-String $pattern | Select-Object -First 1; if ($m) { return $m.Line } }
        if ($gamePid -and -not (Get-Process -Id $gamePid -ErrorAction SilentlyContinue)) { return $null }
        Start-Sleep 1
    } while ((Get-Date) -lt $until)
    return $null
}
function Since($n) { $l = @(GameLog); if ($l.Count -gt $n) { $l[$n..($l.Count - 1)] } else { @() } }
function SendChat($line) { Add-Content -Encoding ascii $chatFile $line; $script:chatMade = $true; Say "chat file: $line" }
function LineTime($line) { if ($line -match '^\[(\d\d):(\d\d):(\d\d)\.(\d+)') { [TimeSpan]::new(0, [int]$Matches[1], [int]$Matches[2], [int]$Matches[3], [int]$Matches[4]) } }
try {
    if (-not $NoGame) {
        # 1. The lock.
        if (Test-Path $Lock) { throw "the lock is taken: $(Get-Content $Lock -Raw)" }
        $g = Games
        if ($g) { throw "a game is open (pid $($g.Id -join ', '))" }
        "$Tag (one game and a bot; tools\test-bot-car.ps1)" | Set-Content -Encoding utf8 $Lock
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
        Say "mods: the kit's vimp.asi ($((Get-FileHash "$Kit\vimp.asi").Hash.Substring(0, 12))), ViceHook.dll and vimp.ini; backup in $Resp"
    }
    # 3. The server.
    $port = FreePort
    $server = Start-Process "$Kit\vimp-server.exe" -ArgumentList "--bind 127.0.0.1:$port --name test-bot-car" -WorkingDirectory $Kit `
        -PassThru -WindowStyle Hidden -RedirectStandardOutput "$Out\server.log" -RedirectStandardError "$Out\server-err.log"
    Start-Sleep 1
    if ($server.HasExited) { throw "the server did not start (see $Out\server-err.log)" }
    Say "server: pid $($server.Id), 127.0.0.1:$port"
    if ($NoGame) {
        $fake = Start-Process "$Kit\vimp-bot.exe" -ArgumentList "--server 127.0.0.1:$port --count 1 --names $Player --center 100,200,10 --seconds $($Drive + 60)" `
            -PassThru -WindowStyle Hidden -RedirectStandardOutput "$Out\player-bot.log"
        Say "no game: a walking bot named $Player (pid $($fake.Id)) stands in for it"
    } else {
        if (Test-Path $logFile) { $logFrom = (Get-Item $logFile).Length }
        if ($Chat) { if (Test-Path $chatFile) { Remove-Item -Force $chatFile }; $env:VIMP_DEV = '1' }
        $env:VIMP_CONFIG = "$Kit\config.ini"
        $ups = 'off'
        $sl = 'C:\Projects\_respaldo-codigo-2026-12-10\streamline-x64'
        if (Test-Path "$sl\sl.interposer.dll") { $env:VIMP_STREAMLINE = $sl; $ups = 'dlss' }
        $a = @('play', "127.0.0.1:$port", '--name', $Player, '--no-install', '--game', $Game, '--cache', "$Rt\cache", '--log', "$Out\larp.log",
            '--console', 's', '--resolution', '1280x720', '--fps', '30', '--upscaler', $ups, '--fg', 'off', '--controls', 'mnk',
            '--set', 'LARP_TEXTURE_DETAIL=2 levels down', '--set', 'LARP_PRELOAD_THREADS=low', '--set', 'LARP_DSTORAGE_WORKERS=4',
            '--set', 'LARP_KEPT_MIPS_MB=128', '--set', 'LARP_PERF_OVERLAY=0', '--set', 'LARP_FIRST_PERSON=off')
        if ($ups -eq 'dlss') { $a += '--quality', 'ultra-performance' }
        if ($Chat) { $a += '--set', 'VIMP_DEV=1' }
        $pad = "$Out\pad.txt"
        if (-not $NoPad) {
            "# test-bot-car: A every 5 s until the welcome (lines added while the game runs)" | Set-Content -Encoding ascii $pad
            $a += '--set', "LARP_INPUT_SCRIPT=$pad", '--set', 'LARP_INPUT_LIVE=1'
        }
        $a += '--', '--card-budget', '4096', '--stream-budget', "$StreamMB"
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
        $welcome = $false
        $presses = 0
        while (-not $welcome -and (Get-Date) -lt $deadline) {
            Start-Sleep 5
            if (-not (Get-Process -Id $gamePid -ErrorAction SilentlyContinue)) { throw 'the game closed before the welcome' }
            if (-not $NoPad) { Add-Content -Encoding ascii $pad '+0s press A'; $presses++ }
            if (Test-Path $logFile) {
                $fs = [IO.File]::Open($logFile, 'Open', 'Read', 'ReadWrite')
                try { if ($fs.Length -lt $logFrom) { $logFrom = 0 }; $fs.Seek($logFrom, 'Begin') | Out-Null; $txt = (New-Object IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Close() }
                $welcome = $txt -match 'welcome: we are player'
            }
        }
        if (-not $welcome) { throw "no 'welcome: we are player' in $WelcomeMinutes min" }
        Say "welcome seen$(if (-not $NoPad) { " after $presses presses of A" }); 20 s for the world"
        Start-Sleep 20
    }
    # 5. The bot.
    $botOut = "$Out\scenario.log"
    $bot = Start-Process "$Kit\vimp-bot.exe" -ArgumentList "--server 127.0.0.1:$port --scenario car --for $Player --path $Path --drive $Drive --wait 120" `
        -PassThru -WindowStyle Hidden -RedirectStandardOutput $botOut -RedirectStandardError "$Out\scenario-err.log"
    if (-not $bot.WaitForExit(($Drive + 180) * 1000)) { Stop-Process -Id $bot.Id; Say "the bot did not finish: stopped (pid $($bot.Id))" }
    $sc = Get-Content $botOut, "$Out\scenario-err.log" -ErrorAction SilentlyContinue
    $sc | ForEach-Object { Say "  $_" }
    Check 'bot scenario' (($sc -match 'done: bye sent').Count -gt 0 -and ($sc -match 'FAIL').Count -eq 0) ($(($sc | Select-Object -Last 1)))
    $srvLog = Get-Content "$Out\server.log" -ErrorAction SilentlyContinue
    Check 'server: starting over is a new session' (($srvLog -match 'botcar \(id \d+\): reconnecting').Count -eq 1) `
        ("{0} reconnecting, {1} joins of botcar" -f ($srvLog -match 'reconnecting').Count, ($srvLog -match 'join: botcar').Count)

    # The game's log.
    $log = @()
    if ($NoGame) { if ($SampleLog) { $log = Get-Content $SampleLog } }
    elseif (Test-Path $logFile) {
        $fs = [IO.File]::Open($logFile, 'Open', 'Read', 'ReadWrite')
        try { $fs.Seek($logFrom, 'Begin') | Out-Null; $log = (New-Object IO.StreamReader($fs)).ReadToEnd() -split "`r?`n" } finally { $fs.Close() }
        $log | Set-Content "$Out\vimp-$Player.log"
    }
    if ($log.Count -eq 0) { Say 'no game log to check' }
    else {
        # The copy of the bot's car: announced -> made, and how long it took.
        # This client says "vehicle N (owner M): 0x... created in X ms"; older ones "entity N (car): creating (try T) -> made".
        $made = $log | Select-String 'vehicle (\d+) \(owner \d+\): 0x[0-9A-F]+ created in (\d+) ms|entity (\d+) \(car\): creating \(try \d+\) -> made' | Select-Object -First 1
        $id = if ($made) { $g = $made.Matches[0].Groups; if ($g[1].Success) { $g[1].Value } else { $g[3].Value } }
        $ann = if ($id) { $log | Select-String "^\[(\d\d):(\d\d):(\d\d)\.(\d+).*(owner: vehicle $id -> |entity $id \(car\): announced -> creating)" | Select-Object -First 1 }
        $took = 'no copy'; $secs = -1
        if ($made -and $ann -and $made.Line -match '^\[(\d\d):(\d\d):(\d\d)\.(\d+)') {
            $t1 = [TimeSpan]::new(0, [int]$Matches[1], [int]$Matches[2], [int]$Matches[3], [int]$Matches[4])
            $g = $ann.Matches[0].Groups
            $t0 = [TimeSpan]::new(0, [int]$g[1].Value, [int]$g[2].Value, [int]$g[3].Value, [int]$g[4].Value)
            $secs = ($t1 - $t0).TotalSeconds
            $took = '{0:N1} s from its announcement{1}' -f $secs, $(if ($made.Matches[0].Groups[2].Success) { " (the game made it in $($made.Matches[0].Groups[2].Value) ms)" })
        }
        $fails = ($log | Select-String 'entity \d+ \(car\): creating \(try \d+\) -> failed').Count
        Check 'copy of the car made' ([bool]$made -and $secs -ge 0 -and $secs -le 30) "$took, $fails failed tries before"
        $loaded = $log | Select-String 'model 0x[0-9A-F]+ (loaded after \d+ ms|still not loaded.*)' | ForEach-Object { $_.Matches[0].Value }
        if ($loaded) { Say "  models: $($loaded -join '; ')" }
        # Pitch and roll: shown within 0.05 rad of sent.
        $rows = @(foreach ($m in ($log | Select-String 'car \d+: rot sent p/r/y (-?[\d.]+)/(-?[\d.]+)/(-?[\d.]+) vs shown (-?[\d.]+)/(-?[\d.]+)/(-?[\d.]+)')) {
            $g = $m.Matches[0].Groups
            [pscustomobject]@{ P = [double]$g[1].Value; R = [double]$g[2].Value; SP = [double]$g[4].Value; SR = [double]$g[5].Value }
        })
        if (-not $rows) { Check 'pitch and roll shown as sent' $false 'no "car N: rot sent" line' }
        else {
            $bad = @($rows | Where-Object { [Math]::Abs($_.P - $_.SP) -ge 0.05 -or [Math]::Abs($_.R - $_.SR) -ge 0.05 })
            $worst = ($rows | ForEach-Object { [Math]::Max([Math]::Abs($_.P - $_.SP), [Math]::Abs($_.R - $_.SR)) } | Measure-Object -Maximum).Maximum
            Check 'pitch and roll shown as sent' ($bad.Count -le [Math]::Max(1, $rows.Count / 10)) ("{0} of {1} seconds off by 0.05 rad or more; worst {2:N3}" -f $bad.Count, $rows.Count, $worst)
            $sentSet = ($rows | ForEach-Object { '{0:N2}/{1:N2}' -f $_.P, $_.R } | Sort-Object -Unique) -join ' '
            Say "  sent p/r seen in the game: $sentSet (the bot sends 0/0, -0.05/0, 0.05/0, 0/-0.05, 0/0.05)"
        }
        # Height: the copy on our ground, not floating above its pose.
        $h = @(foreach ($m in ($log | Select-String 'car \d+: off its pose ([\d.]+) m \(max ([\d.]+)\) across, (-?[\d.]+) m above our ground \(max (-?[\d.]+)\), its pose (-?[\d.]+) m; (\d+) put back')) {
            $g = $m.Matches[0].Groups
            [pscustomobject]@{ Agl = [double]$g[3].Value; Pose = [double]$g[5].Value; Snaps = [int]$g[6].Value; OffMax = [double]$g[2].Value }
        })
        if (-not $h) { Check 'height above the ground' $false 'no "car N: off its pose" line' }
        else {
            $float = ($h | ForEach-Object { $_.Agl - $_.Pose } | Measure-Object -Average -Maximum)
            Check 'height above the ground' ($float.Average -lt 0.3 -and $float.Maximum -lt 0.6) ("above its pose: avg {0:N2} m, max {1:N2} m; put back at once {2} times in {3} s" -f `
                $float.Average, $float.Maximum, ($h | Measure-Object Snaps -Sum).Sum, $h.Count)
        }
        # Long pauses of our pass.
        $pauses = @($log | Select-String 'pause: our pass took (\d+) ms' | Where-Object { [int]$_.Matches[0].Groups[1].Value -ge 1000 })
        Check 'no long pauses (1 s or more)' ($pauses.Count -eq 0) ("{0} pause lines of 1 s or more{1}" -f $pauses.Count, $(if ($pauses) { ': ' + $pauses[0].Line } else { '' }))
        # The phone.
        $off = @($log | Select-String 'phone: action 0x[0-9A-F]+ disabled every frame').Count
        $took = @($log | Select-String 'phone: our ped took out the phone').Count
        Check 'phone kept away' ($off -gt 0 -and $took -eq 0) "disabled lines $off, taken out $took"
    }
    # The chat commands (-Chat, with the game).
    if ($Chat -and $NoGame) { Say 'no game: -Chat skipped' }
    elseif ($Chat) {
        $n = @(GameLog).Count
        SendChat 'car'
        $seen = WaitLine 'dev chat: car' 10 $n
        Check 'chat file read (dev=1)' ([bool]$seen) $(if ($seen) { $seen } else { 'no "dev chat: car" in 10 s: an old vimp.asi or dev off' })
        $made = WaitLine 'car command: (0x[0-9A-F]+ made in \d+ ms|spawnVehicle .* refused)|ui: /car' 80 $n
        $l = (Since $n)
        $chosen = $l | Select-String 'car command: 0x[0-9A-F]+ chosen: .*' | Select-Object -First 1
        $load = $l | Select-String 'car command: model 0x[0-9A-F]+ (loaded after \d+ ms|still not loaded.*)' | Select-Object -First 1
        if ($chosen) { Say "  $($chosen.Matches[0].Value)" }
        $t0 = LineTime ($l | Select-String 'dev chat: car' | Select-Object -First 1).Line
        $t1 = if ($made) { LineTime $made }
        $secs = if ($t0 -and $t1) { ($t1 - $t0).TotalSeconds } else { -1 }
        Check 'car made (model loaded first)' ($made -match 'made in') ("{0}; model: {1}; {2:N1} s from the command" -f $made, $(if ($load) { $load.Matches[0].Value } else { 'already loaded' }), $secs)
        Start-Sleep 5
        # car 2 (0xC90B5928E300DA7F, refused in ronda 2): a model that is usually not loaded, for the wait on its load.
        # /car refuses while we sit in a car ("get out of this one first"): Y on larp's pad gets us out of the first.
        if (-not $NoPad) { Add-Content -Encoding ascii $pad '+0s press Y'; Say 'pad: Y, out of the car'; Start-Sleep 5 }
        $n = @(GameLog).Count
        SendChat 'car 2'
        $made2 = WaitLine 'car command: (0x[0-9A-F]+ made in \d+ ms|spawnVehicle .* refused)|car command: model 0x[0-9A-F]+ still not loaded|ui: /car ' 80 $n
        $l = Since $n
        $asked = $l | Select-String 'car command: model 0x[0-9A-F]+ not loaded yet: asked for it' | Select-Object -First 1
        $load2 = $l | Select-String 'car command: model 0x[0-9A-F]+ (loaded after \d+ ms|still not loaded.*)' | Select-Object -First 1
        $t0 = LineTime ($l | Select-String 'dev chat: car 2' | Select-Object -First 1).Line
        $t1 = if ($made2) { LineTime $made2 }
        $secs2 = if ($t0 -and $t1) { ($t1 - $t0).TotalSeconds } else { -1 }
        Check 'car 2 made (a model to load)' ($made2 -match 'made in') ("{0}; model: {1}; {2:N1} s from the command" -f $made2, $(if ($load2) { $load2.Matches[0].Value } elseif ($asked) { 'asked, no answer' } else { 'already loaded (no wait to see)' }), $secs2)
        Start-Sleep 5
        foreach ($what in 'peds', 'cars') {
            $n = @(GameLog).Count
            SendChat "clearworld $what"
            $start = WaitLine 'clearworld: start' 15 $n
            $done = WaitLine 'clearworld: done' 90 $n
            $l = (Since $n)
            $plan = $l | Select-String 'clearworld: \d+ to delete.*' | Select-Object -First 1
            $after = WaitLine 'clearworld: 1 s after' 5 $n
            $gone = ($l | Select-String 'clearworld: deleted').Count
            Say "  $(if ($plan) { $plan.Matches[0].Value })"
            if ($after) { Say "  $after" }
            Check "clearworld $what" ([bool]$start -and [bool]$done) ("start {0}, {1}; {2} 'deleted' lines" -f [bool]$start, $(if ($done) { $done -replace '^\[[^\]]*\] ', '' } else { 'no done line' }), $gone)
        }
        $n = @(GameLog).Count
        SendChat 'tasks 10'
        $ts = WaitLine 'tasks: start' 10 $n
        $te = WaitLine 'tasks: end after' 30 $n
        Check 'tasks 10' ([bool]$ts -and [bool]$te) $(if ($te) { $te -replace '^\[[^\]]*\] ', '' } else { 'no end line' })
        Say 'game: 30 s more to see it stays up'
        Start-Sleep 30
        $alive = [bool](Get-Process -Id $gamePid -ErrorAction SilentlyContinue)
        Check 'game alive 30 s after the commands' $alive $(if ($alive) { "pid $gamePid" } else { 'it closed; last line: ' + (@(GameLog) | Where-Object { $_ } | Select-Object -Last 1) })
        @(GameLog) | Set-Content "$Out\vimp-$Player.log"
    }
} catch {
    Say "stopped: $($_.Exception.Message)"
    $results.Add("FAIL  run: $($_.Exception.Message)")
} finally {
    # 6. Ours only, by PID.
    if ($fake -and -not $fake.HasExited) { Stop-Process -Id $fake.Id -ErrorAction SilentlyContinue }
    if ($gamePid -and (Get-Process -Id $gamePid -ErrorAction SilentlyContinue)) {
        Stop-Process -Id $gamePid -ErrorAction SilentlyContinue; Say "game pid $gamePid closed"
        for ($i = 0; $i -lt 30 -and (Get-Process -Id $gamePid -ErrorAction SilentlyContinue); $i++) { Start-Sleep 1 }
    }
    if ($server -and -not $server.HasExited) { Stop-Process -Id $server.Id -ErrorAction SilentlyContinue; Say "server pid $($server.Id) closed" }
    if ($chatMade -and (Test-Path $chatFile)) { Remove-Item -Force $chatFile }
    if ($modsSwapped) {
        foreach ($f in $Files) {
            if (Test-Path "$Resp\$f") { Copy-Item -Force "$Resp\$f" "$Mods\$f" }
            elseif ((Test-Path "$Resp\$f.no-habia") -and (Test-Path "$Mods\$f")) { Remove-Item -Force "$Mods\$f" }
        }
        Say 'mods put back'
    }
    if ($tookLock -and (Test-Path $Lock) -and ((Get-Content $Lock -Raw) -match [regex]::Escape($Tag))) { Remove-Item -Force $Lock; Say 'lock let go' }
    Say "results in $Out\test.log"
    $results | ForEach-Object { Write-Host $_ }
}
if ($results | Where-Object { $_ -like 'FAIL*' }) { exit 1 } else { exit 0 }
