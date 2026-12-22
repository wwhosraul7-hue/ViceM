-- A deliberately inert, console-driven staging harness. The legacy controller is never started in this mode.
if not Config.suite then return end

local MAX_ACTORS, MAX_SECONDS, SAMPLE_MS = 64, 180, 500
local MAX_START_DISTANCE_SQUARED = 250 * 250
local WORLD_PHASES = {
    { at = 2000, name = 'day', hour = 10, minute = 12, weather = 'am_sunny' },
    { at = 8500, name = 'night', hour = 21, minute = 47, weather = 'am_rain' },
}
local WORLD_SECONDS = 15

local current, used = nil, {}
local event = 'synctest:suite:'
local prefix = '[synctest-evidence] '

local function out(message) print('[synctest-suite] ' .. message) end

local function evidence(run, stage, data)
    data = data or {}
    data.schema, data.run_id, data.side, data.stage, data.ms = 1, run.id, 'server', stage, GetGameTimer() - run.started
    print(prefix .. json.encode(data))
end

local function tag(s)
    return type(s) == 'string' and #s <= 64 and s:match('^[%w][%w_-]*$') ~= nil
end

local function human(id)
    local name = id and GetPlayerName(id)
    return name and name:lower():sub(1, 5) ~= 'sync-'
end

local function spot()
    local s = Config.spot
    if s and type(s.z) == 'number' and s.z ~= 0 then return s end
end

local function observerNear(observer, f)
    local ped = GetPlayerPed(observer)
    if not DoesEntityExist(ped) then return false end
    local p = GetEntityCoords(ped)
    return (p.x - f.x)^2 + (p.y - f.y)^2 + (p.z - f.z)^2 <= MAX_START_DISTANCE_SQUARED
end

local function lanes(raw)
    if not raw or #raw > MAX_ACTORS * 65 or raw:sub(1, 1) == ',' or raw:sub(-1) == ',' or raw:find(',,', 1, true) then
        return nil
    end
    local ordered, expected = {}, {}
    for name in raw:gmatch('[^,]+') do
        if #name > 30 or not name:match('^[a-z][a-z0-9_-]*$') or expected['sync-' .. name] then return nil end
        local full = 'sync-' .. name
        ordered[#ordered + 1], expected[full] = full, true
        if #ordered > MAX_ACTORS then return nil end
    end
    if #ordered == 0 then return nil end
    return ordered, expected
end

local function connected(run)
    local assigned, count = {}, 0
    for _, p in ipairs(GetPlayers()) do
        local id = tonumber(p)
        local name = id and GetPlayerName(id)
        if name and name:lower():sub(1, 5) == 'sync-' then
            if not run.expected[name] then return nil, 'unexpected bot ' .. name:sub(1, 80) end
            if assigned[name] then return nil, 'duplicate bot ' .. name end
            assigned[name], count = id, count + 1
        end
    end
    return assigned, count
end

local function snapshot(run, actor)
    if not actor.id or GetPlayerName(actor.id) ~= actor.name then
        return { actor = actor.name, connected = false }
    end
    local ped = GetPlayerPed(actor.id)
    local data = { actor = actor.name, id = actor.id, connected = true, position_known = DoesEntityExist(ped) }
    if data.position_known then
        local p = GetEntityCoords(ped)
        data.x, data.y, data.z = p.x, p.y, p.z
        if DoesEntityExist(GetPlayerPed(run.observer)) then
            local o = GetEntityCoords(GetPlayerPed(run.observer))
            data.distance_m = math.sqrt((p.x - o.x)^2 + (p.y - o.y)^2 + (p.z - o.z)^2)
        end
    end
    return data
end

local function setWorld(time, scale, weather, blend)
    -- These existing core convars are the documented server replication path, not new settings.
    SetConvar('vimp_time_scale', scale)
    SetConvar('vimp_time', time)
    SetConvar('vimp_weather_blend', blend)
    SetConvar('vimp_weather', weather)
end

local function localObserverOnly(observer)
    local list = GetPlayers()
    return #list == 1 and tonumber(list[1]) == observer
end

local function worldSetup()
    local c = Config.suiteWorld
    if type(c) ~= 'table' or type(c.time) ~= 'string' or type(c.weather) ~= 'string'
        or type(c.scale) ~= 'number' or type(c.blend) ~= 'number' then return nil end
    local h, m = c.time:match('^(%d%d):(%d%d)$')
    if c.time ~= 'real' and c.time ~= 'off' and (not h or tonumber(h) > 23 or tonumber(m) > 59) then return nil end
    if not c.weather:match('^[%w_]+$') or #c.weather > 40
        or not math.tointeger(c.scale) or c.scale < 0 or c.scale > 65535
        or not math.tointeger(c.blend) or c.blend < 0 or c.blend > 300 then return nil end
    return { time = c.time, scale = math.tointeger(c.scale), weather = c.weather, blend = math.tointeger(c.blend) }
end

local function beginWorld(args)
    if current then return out('stop the active run first') end
    local id, observer = args[2], tonumber(args[3])
    if #args ~= 3 or not tag(id) or used[id] or not observer or not math.tointeger(observer) or not human(observer) then
        return out('usage: synctest_suite world <unique-run-id> <observer-id>')
    end
    local restore = worldSetup()
    if not restore then return out('world case disabled: configure the private fixture restore values in Config.suiteWorld') end
    local enabled = GetConvar('vimp_world', 'on'):lower():match('^%s*(.-)%s*$')
    if enabled ~= 'on' and enabled ~= '1' and enabled ~= 'true' and enabled ~= 'yes' then
        return out('world case requires vimp_world on')
    end
    if not localObserverOnly(observer) then return out('world case requires only the requested observer connected') end
    local run = { id = id, observer = observer, actors = {}, worldRestore = restore, worldPhase = 0,
        seconds = WORLD_SECONDS, seq = 0, playing = false, started = GetGameTimer(), mode = 'world' }
    current, used[id] = run, true
    evidence(run, 'begin', { observer = observer, actor_count = 0, mode = run.mode,
        duration_seconds = run.seconds, status_id = 'W9' })
    TriggerClientEvent(event .. 'begin', observer, id, {}, run.seconds)
    TriggerClientEvent('chat:addMessage', observer, { args = { 'synctest', 'RUN ' .. id } })
    out('run ' .. id .. ' started; 2 s for recording lead-in')
end

local function tickWorld(run, elapsed)
    local nextPhase = WORLD_PHASES[run.worldPhase + 1]
    if nextPhase and elapsed >= nextPhase.at then
        run.worldPhase, run.playing = run.worldPhase + 1, true
        local clock = ('%02d:%02d'):format(nextPhase.hour, nextPhase.minute)
        setWorld(clock, 0, nextPhase.weather, 0)
        evidence(run, 'world_target', { phase = nextPhase.name, status_id = 'W9',
            hour = nextPhase.hour, minute = nextPhase.minute, weather = nextPhase.weather,
            expected_weather_hash = GetHashKey(nextPhase.weather) & 0xffffffff })
        TriggerClientEvent(event .. 'world_target', run.observer, run.id, run.worldPhase,
            nextPhase.name, nextPhase.hour, nextPhase.minute, nextPhase.weather)
        TriggerClientEvent('chat:addMessage', run.observer, { args = { 'synctest', run.id .. ' / W9 ' .. nextPhase.name } })
    end
    if run.playing then
        run.seq = run.seq + 1
        evidence(run, 'world_sample', { seq = run.seq, phase = WORLD_PHASES[run.worldPhase].name, status_id = 'W9' })
        TriggerClientEvent(event .. 'world_sample', run.observer, run.id, run.worldPhase, run.seq)
    end
end

local function finish(reason)
    local run = current
    if not run then return end
    current = nil
    if run.worldRestore and run.playing then
        local r = run.worldRestore
        setWorld(r.time, r.scale, r.weather, r.blend)
        evidence(run, 'world_restore', { time = r.time, scale = r.scale, weather = r.weather, blend = r.blend,
            status_id = 'W9' })
    end
    -- Stop only selected actors known to have been started by this run. An unexpected bot is never touched.
    for _, actor in ipairs(run.actors) do
        if actor.started and GetPlayerName(actor.id) == actor.name then TriggerClientEvent('synctest:stop', actor.id) end
    end
    if human(run.observer) then TriggerClientEvent(event .. 'end', run.observer, run.id, reason) end
    evidence(run, 'end', { reason = reason, started = run.playing, samples = run.seq })
    out('run ' .. run.id .. ' ended: ' .. reason .. ' (no verdict)')
end

local function beginActors(run, assigned)
    local f = run.field
    for _, actor in ipairs(run.actors) do
        actor.id = assigned[actor.name]
        actor.started = true
        TriggerClientEvent('synctest:go', actor.id, run.observer, f.x + 0.0, f.y + 0.0, f.z + 0.0,
            (f.heading or 0.0) + 0.0, Config.length + 0.0, Config.gap + 0.0)
        evidence(run, 'go_sent', { actor = actor.name, id = actor.id })
    end
    run.playing = true
end

local function start(mode, args)
    if current then return out('stop the active run first') end
    local id = args[2]
    local observer, seconds = tonumber(args[3]), tonumber(args[5])
    local names, expected = lanes(args[4])
    local f = spot()
    if #args ~= 5 or not tag(id) or used[id] or not observer or not math.tointeger(observer) or not human(observer)
        or not names or not seconds or not math.tointeger(seconds) or seconds < 3 or seconds > MAX_SECONDS then
        return out('usage: synctest_suite ' .. mode .. ' <unique-run-id> <observer-id> <lane[,lane]> <3-180 seconds>')
    end
    if not f then return out('set a nonzero Config.spot.z before starting') end
    if not observerNear(observer, f) then return out('observer position unavailable or more than 250 m from Config.spot') end

    local run = { id = id, observer = observer, actors = {}, expected = expected, field = f,
        seconds = seconds, seq = 0, playing = false, started = GetGameTimer(), mode = mode }
    for _, name in ipairs(names) do run.actors[#run.actors + 1] = { name = name } end
    local present, count = connected(run)
    if not present then return out(count) end
    if mode == 'start' and count ~= #names then return out('exact set of requested bots must be connected; use arm to wait') end
    if mode == 'arm' and count ~= 0 then return out('arm needs all selected bots disconnected at start') end

    current, used[id] = run, true
    evidence(run, 'begin', { observer = observer, actor_count = #names, duration_seconds = seconds, mode = mode })
    TriggerClientEvent(event .. 'begin', observer, id, names, seconds)
    TriggerClientEvent('chat:addMessage', observer, { args = { 'synctest', 'RUN ' .. id } })
    out('run ' .. id .. ' started; ' .. (mode == 'arm' and 'awaiting actors' or '2 s for recording lead-in'))
end

RegisterCommand('synctest_suite', function(src, args)
    if src ~= 0 then return end -- no player can operate the staging harness
    local op = args[1]
    if op == 'start' or op == 'arm' then return start(op, args) end
    if op == 'world' then return beginWorld(args) end
    if op == 'stop' and #args == 1 then return finish('operator_stopped') end
    if op == 'mark' and #args == 2 and tag(args[2]) then
        if not current then return out('no active run') end
        evidence(current, 'mark', { label = args[2] })
        TriggerClientEvent(event .. 'mark', current.observer, current.id, args[2])
        TriggerClientEvent('chat:addMessage', current.observer, { args = { 'synctest', current.id .. ' / ' .. args[2] } })
        return
    end
    out('usage: synctest_suite start|arm <run-id> <observer-id> <lanes> <seconds> | world <run-id> <observer-id> | mark <label> | stop')
end, true)

AddEventHandler('playerDropped', function()
    local id, run = tonumber(source), current
    if not run then return end
    if id == run.observer then return finish('observer_dropped') end
    for _, actor in ipairs(run.actors) do
        if actor.id == id then
            evidence(run, 'actor_dropped', { actor = actor.name, id = actor.id })
            actor.id, actor.started = nil, false
        end
    end
end)

AddEventHandler('onResourceStop', function(name)
    if name == GetCurrentResourceName() then finish('resource_stopped') end
end)

CreateThread(function()
    while true do
        Wait(SAMPLE_MS)
        local run = current
        if run then
            local elapsed = GetGameTimer() - run.started
            if not human(run.observer) then
                finish('observer_dropped')
            elseif elapsed >= run.seconds * 1000 then
                if run.mode == 'world' then
                    finish(run.worldPhase == #WORLD_PHASES and 'duration_elapsed' or 'world_incomplete')
                else
                    finish(run.playing and 'duration_elapsed' or 'actors_not_ready')
                end
            elseif run.mode == 'world' then
                if localObserverOnly(run.observer) then tickWorld(run, elapsed) else finish('unexpected_player') end
            else
                local present, count = connected(run)
                if not present then
                    evidence(run, 'invalid_roster', { reason = count })
                    finish('invalid_roster')
                else
                    for _, actor in ipairs(run.actors) do
                        local id = present[actor.name]
                        if id and id ~= actor.id then
                            actor.id, actor.started = id, false
                            evidence(run, 'actor_present', { actor = actor.name, id = id })
                        end
                    end
                    if not run.playing and elapsed >= 2000 and count == #run.actors then beginActors(run, present) end
                    run.seq = run.seq + 1
                    local ids = {} -- use 0 as a placeholder to preserve array indices across MsgPack
                    evidence(run, 'sample', { seq = run.seq, actor_count = #run.actors })
                    for i, actor in ipairs(run.actors) do
                        local row = snapshot(run, actor)
                        ids[i], row.seq = row.connected and actor.id or 0, run.seq
                        evidence(run, 'actor_sample', row)
                    end
                    TriggerClientEvent(event .. 'sample', run.observer, run.id, run.seq, ids)
                end
            end
        end
    end
end)
