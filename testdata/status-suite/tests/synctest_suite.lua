-- From testdata/status-suite: lua5.4 tests/synctest_suite.lua
-- Runs the actual resource scripts through the registered console/event/timer entry points.
-- VI:MP's native calls/transport are mocked; this does not claim an in-game result.
local root = 'resources/synctest/'
local function runCase(suite)
    local cmd, hooks, cevents, threads, timers = {}, {}, {}, {}, {}
    local sent, lines, records, chat = {}, {}, {}, {}
    local clock, names, position, pedReplica = 0, {}, {}, {}
    local staleList = {}
    local writes, liveWorld = {}, {}
    local worldEnabled = 'on'
    local fake = setmetatable({}, { __index = _G })
    local host = setmetatable({}, { __index = fake })
    local view = setmetatable({}, { __index = fake })
    local function load(path, env) return assert(loadfile(root .. path, 't', env))() end

    fake.GetGameTimer = function() return clock end
    fake.GetEntityCoords = function(ped) return assert(position[ped], 'uninitialized ped ' .. ped) end
    fake.DoesEntityExist = function(ped) return position[ped] ~= nil end
    fake.GetPlayers = function()
        local list = {}
        for id in pairs(names) do list[#list + 1] = tostring(id) end
        return list
    end
    fake.GetPlayerName = function(p) return names[tonumber(p)] end
    host.GetPlayerPed = function(p) return tonumber(p) end
    host.GetAllVehicles = function() error('must not sweep in suite mode') end
    host.GetCurrentResourceName = function() return 'synctest' end
    host.SetConvar = function(k, v) writes[#writes + 1] = {k, v} end
    host.GetConvar = function(k, default)
        assert(k == 'vimp_world' and default == 'on')
        return worldEnabled
    end
    fake.GetHashKey = function(name) return assert(({am_sunny = 321, am_rain = -2})[name]) end
    view.GetClockHours = function() return liveWorld.hour end
    view.GetClockMinutes = function() return liveWorld.minute end
    view.GetPrevWeatherTypeHashName = function() return liveWorld.weather end
    host.RegisterCommand = function(name, fn, restricted) cmd[name] = { fn, restricted } end
    host.AddEventHandler = function(name, fn) hooks[name] = fn end
    host.RegisterNetEvent = host.AddEventHandler
    host.TriggerClientEvent = function(name, target, ...)
        sent[#sent + 1] = { name = name, target = target, args = { ... } }
        if target == 9 and cevents[name] then cevents[name](...) end
    end
    host.CreateThread = function(fn)
        threads[#threads + 1] = coroutine.create(fn)
        assert(coroutine.resume(threads[#threads]))
    end
    host.Wait = function() coroutine.yield() end
    view.RegisterNetEvent = function(name, fn) cevents[name] = fn end
    view.TriggerEvent = function(_, msg) chat[#chat + 1] = msg.args[2] end
    view.SetTimeout = function(ms, fn) timers[#timers + 1] = { fn, clock + ms } end
    view.GetPlayerFromServerId = function(id) return (names[id] or staleList[id]) and id + 1000 or -1 end
    view.GetEntityCoords = function(ped, includeDead)
        assert(includeDead == false, 'client wrapper needs the documented boolean argument')
        return fake.GetEntityCoords(ped)
    end
    view.GetPlayerPed = function(player) return pedReplica[player - 1000] or 0 end
    fake.json = { encode = function(record)
        records[#records + 1] = record
        return '{}'
    end }
    fake.print = function(s) lines[#lines + 1] = s end
    load('config.lua', fake)
    fake.Config.suite = suite
    if not suite then
        assert(loadfile('../../server-data/resources/synctest/server.lua', 't', host))()
    end
    load('suite_server.lua', host)
    load('suite_client.lua', view)
    local function bot(id, lane)
        local s = fake.Config.spot
        names[id], position[id] = 'sync-' .. lane, { x = s.x, y = s.y + id, z = s.z }
    end
    local function drop(id)
        names[id], position[id] = nil, nil
        host.source = tostring(id)
        hooks.playerDropped()
    end
    local function tick(amount)
        clock = clock + amount
        for _, t in ipairs(threads) do
            if coroutine.status(t) ~= 'dead' then assert(coroutine.resume(t)) end
        end
        for _, timer in ipairs(timers) do
            if timer[2] and timer[2] <= clock then timer[2] = nil timer[1]() end
        end
    end
    local function suiteCommand(src, ...) return cmd.synctest_suite[1](src, { ... }) end
    local function last(stage, side, seq)
        for i = #records, 1, -1 do
            local rec = records[i]
            if rec.stage == stage and rec.side == side and (not seq or rec.seq == seq) then return rec end
        end
    end
    local function sentCount(name)
        local count = 0
        for _, row in ipairs(sent) do if row.name == name then count = count + 1 end end
        return count
    end

    if not suite then
        assert(cmd.synctest and not cmd.synctest_suite and next(cevents) == nil)
        assert(#records == 0)
        return
    end

    assert(not cmd.synctest and cmd.synctest_suite[2] and #threads == 1)
    local s = fake.Config.spot
    names[9], position[9] = 'observer', { x = s.x, y = s.y, z = s.z }
    bot(2, 'shoot')
    suiteCommand(9, 'start', 'bad-client-command', '9', 'shoot', '10')
    assert(not last('begin', 'server'))
    suiteCommand(0, 'start', 'bad-repeat-lane', '9', 'shoot,shoot', '10')
    suiteCommand(0, 'start', 'bad-extra-comma', '9', 'shoot,,melee', '10')
    suiteCommand(0, 'start', 'bad-no-lane', '9', ',', '10')
    suiteCommand(0, 'start', 'missing-bot', '9', 'melee,shoot', '10')
    bot(3, 'run')
    suiteCommand(0, 'start', 'unexpected', '9', 'shoot', '10')
    drop(3)
    bot(4, 'shoot')
    suiteCommand(0, 'start', 'duplicate', '9', 'shoot', '10')
    drop(4)
    assert(not last('begin', 'server'))
    suiteCommand(0, 'start', 'baseline', '9', 'shoot', '5')
    assert(last('begin', 'client').run_id == 'baseline' and chat[1] == 'RUN baseline')
    tick(500)
    assert(sentCount('synctest:go') == 0 and last('sample', 'server', 1).actor_count == 1)
    local row = last('actor_sample', 'server', 1)
    assert(row.actor == 'sync-shoot' and row.connected and row.position_known and row.distance_m == 2)
    assert(last('actor_sample', 'client', 1).replica_present == false)
    tick(1500)
    assert(sentCount('synctest:go') == 1)
    for _, msg in ipairs(sent) do
        if msg.name == 'synctest:go' then
            assert(msg.target == 2 and msg.args[1] == 9 and msg.args[2] == s.x and #msg.args == 7)
        end
    end
    pedReplica[2] = 42
    position[42] = { x = s.x + 0.2, y = s.y + 2, z = s.z }
    tick(500)
    local observed = last('actor_sample', 'client', 3)
    assert(observed.replica_present and observed.actor == 'sync-shoot' and observed.x == s.x + 0.2)
    suiteCommand(0, 'mark', 'video_start')
    assert(last('mark', 'server').label == last('mark', 'client').label and chat[2] == 'baseline / video_start')
    cevents['synctest:suite:sample']('baseline', 2, {2})
    assert(last('sample', 'client').seq == 3) -- old duplicate ignored
    tick(2500)
    assert(last('end', 'server').reason == 'duration_elapsed')
    assert(last('end', 'client').reason == 'duration_elapsed' and sentCount('synctest:stop') == 1)

    suiteCommand(0, 'start', 'baseline', '9', 'shoot', '5')
    assert(sentCount('synctest:suite:begin') == 1) -- Run IDs must be unique within resource lifetime.
    drop(2)
    suiteCommand(0, 'arm', 'join-leave', '9', 'shoot', '6')
    tick(500)
    assert(last('actor_sample', 'server').connected == false)
    bot(2, 'shoot')
    tick(1500)
    assert(sentCount('synctest:go') == 2 and last('actor_present', 'server').id == 2)
    drop(2)
    staleList[2] = true
    tick(500)
    assert(last('actor_dropped', 'server').actor == 'sync-shoot')
    local stale = last('actor_sample', 'client')
    assert(stale.id == 0 and stale.probe_id == 2 and stale.listed and stale.replica_probe and stale.replica_present)
    staleList[2] = nil
    tick(500)
    stale = last('actor_sample', 'client')
    assert(stale.id == 0 and stale.probe_id == 2 and not stale.listed and stale.replica_probe and stale.replica_present)
    pedReplica[2] = nil
    tick(500)
    local removed = last('actor_sample', 'client')
    assert(removed.id == 0 and removed.probe_id == 2 and not removed.listed and removed.replica_probe and not removed.replica_present)
    bot(3, 'run')
    tick(500)
    assert(last('end', 'server').reason == 'invalid_roster' and sentCount('synctest:stop') == 1)
    drop(3)

    suiteCommand(0, 'arm', 'missing-at-deadline', '9', 'shoot', '3')
    tick(3000)
    assert(last('end', 'server').reason == 'actors_not_ready')

    suiteCommand(0, 'arm', 'observer-abandon', '9', 'shoot', '5')
    drop(9)
    assert(last('end', 'server').reason == 'observer_dropped')
    tick(10000)
    assert(last('end', 'client').reason == 'end_not_received')

    names[9], position[9] = 'observer', { x = s.x, y = s.y, z = s.z }
    bot(2, 'shoot')
    suiteCommand(0, 'start', 'restart', '9', 'shoot', '5')
    tick(2000)
    hooks.onResourceStop('another-resource')
    assert(last('end', 'server').run_id ~= 'restart')
    hooks.onResourceStop('synctest')
    assert(last('end', 'server').reason == 'resource_stopped' and sentCount('synctest:stop') == 2)
    drop(2)
    suiteCommand(0, 'world', 'world-disabled', '9')
    assert(#writes == 0 and last('begin', 'server').run_id ~= 'world-disabled')
    fake.Config.suiteWorld = { time = '12:34', scale = 2000, weather = 'am_sunny', blend = 30 }
    worldEnabled = 'off'
    suiteCommand(0, 'world', 'world-sync-disabled', '9')
    worldEnabled = 'ON'
    bot(2, 'shoot')
    suiteCommand(0, 'world', 'world-not-alone', '9')
    drop(2)
    assert(#writes == 0 and last('begin', 'server').run_id ~= 'world-not-alone')
    suiteCommand(0, 'world', 'world-check', '9')
    tick(500)
    assert(last('begin', 'server').status_id == 'W9' and #writes == 0)
    -- First observed state disagrees with target: expected world values do not leak into the getter.
    liveWorld.hour, liveWorld.minute, liveWorld.weather = 19, 59, 111
    tick(1500)
    assert(#writes == 4 and writes[1][1] == 'vimp_time_scale' and writes[2][2] == '10:12')
    local phase = last('world_target', 'server')
    local sample = last('world_sample', 'client')
    assert(phase.phase == 'day' and phase.expected_weather_hash == 321)
    assert(sample.phase == 'day' and sample.clock_probed and not sample.clock_match
        and sample.weather_probed and not sample.weather_match and sample.hour == 19)
    liveWorld.hour, liveWorld.minute, liveWorld.weather = 10, 12, 321
    tick(500)
    sample = last('world_sample', 'client')
    assert(sample.clock_match and sample.weather_match)
    -- Emulate unavailable weather getter, then see a second independently observed world target.
    local weatherProbe = view.GetPrevWeatherTypeHashName
    view.GetPrevWeatherTypeHashName = nil
    tick(6000)
    sample = last('world_sample', 'client')
    assert(sample.phase == 'night' and not sample.weather_probed and not sample.weather_match)
    assert(last('world_target', 'server').expected_weather_hash == 4294967294)
    view.GetPrevWeatherTypeHashName = weatherProbe
    liveWorld.hour, liveWorld.minute, liveWorld.weather = 21, 47, -2
    tick(500)
    sample = last('world_sample', 'client')
    assert(sample.clock_match and sample.weather_match and sample.weather_hash == 4294967294)
    cevents['synctest:suite:world_sample']('world-check', 1, sample.seq + 1)
    assert(last('world_sample', 'client').seq == sample.seq)
    tick(6000)
    assert(last('end', 'server').reason == 'duration_elapsed' and #writes == 12)
    assert(writes[9][2] == 2000 and writes[10][2] == '12:34' and writes[11][2] == 30 and writes[12][2] == 'am_sunny')
    assert(last('world_restore', 'server').time == '12:34')
    suiteCommand(0, 'world', 'world-interrupted', '9')
    tick(2000)
    bot(2, 'shoot')
    tick(500)
    assert(last('end', 'server').reason == 'unexpected_player' and #writes == 20)
    assert(last('world_restore', 'server').run_id == 'world-interrupted')
    local evidenceCount = 0
    for _, line in ipairs(lines) do
        if line == '[synctest-evidence] {}' then evidenceCount = evidenceCount + 1 end
    end
    assert(evidenceCount == #records)
end

runCase(false)
runCase(true)
print('synctest suite: legacy, console, roster, dispatch, observer samples, marks and cleanup passed')
