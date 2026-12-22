-- Observations on the real receiving client. These say nothing about visible animation, particles or audio.
if not Config.suite then return end

local prefix, event = '[synctest-evidence] ', 'synctest:suite:'
local current = nil

local function evidence(run, stage, data)
    data = data or {}
    data.schema, data.run_id, data.side, data.stage, data.ms = 1, run.id, 'client', stage, GetGameTimer() - run.started
    print(prefix .. json.encode(data))
end

RegisterNetEvent(event .. 'begin', function(id, names, duration)
    if type(id) ~= 'string' or type(names) ~= 'table' or type(duration) ~= 'number' then return end
    local run = { id = id, names = names, started = GetGameTimer(), seq = 0, lastIds = {}, knownPlayers = {} }
    current = run
    evidence(run, 'begin', { actor_count = #names, duration_seconds = duration })
    SetTimeout((duration + 5) * 1000, function()
        if current ~= run then return end
        evidence(run, 'end', { reason = 'end_not_received', last_seq = run.seq })
        current = nil
    end)
end)

RegisterNetEvent(event .. 'sample', function(id, seq, ids)
    local run = current
    if not run or run.id ~= id or type(seq) ~= 'number' or seq <= run.seq or type(ids) ~= 'table' then return end
    evidence(run, 'sample', { seq = seq, skipped = seq - run.seq - 1, actor_count = #run.names })
    for i, name in ipairs(run.names) do
        local actor = ids[i] or 0
        if actor ~= 0 then run.lastIds[i] = actor end
        -- A server disconnect is not proof of local removal. Probe the previous ID, and,
        -- after the listing is gone, retain its known virtual player index to check the ped.
        local probe = run.lastIds[i] or 0
        local player = probe ~= 0 and GetPlayerFromServerId(probe) or -1
        if player ~= -1 then run.knownPlayers[probe] = player end
        local known = run.knownPlayers[probe]
        local ped = known and GetPlayerPed(known) or 0
        local present = ped ~= 0 and DoesEntityExist(ped) or false
        local row = { seq = seq, actor = name, id = actor, probe_id = probe,
            listed = player ~= -1, replica_probe = known ~= nil, replica_present = present }
        if present then
            local p = GetEntityCoords(ped, false)
            row.x, row.y, row.z = p.x, p.y, p.z
        end
        evidence(run, 'actor_sample', row)
        if present and type(SynctestSuiteVehicle) == 'function' then
            local vehicle = SynctestSuiteVehicle(name, ped)
            if vehicle then
                vehicle.seq, vehicle.actor, vehicle.id = seq, name, actor
                evidence(run, 'vehicle_sample', vehicle)
            end
        end
    end
    run.seq = seq
end)

local function readInteger(probe)
    if type(probe) ~= 'function' then return nil end
    local ok, value = pcall(probe)
    if ok and type(value) == 'number' then return math.tointeger(value) end
end

RegisterNetEvent(event .. 'world_target', function(id, index, phase, hour, minute, weather)
    local run = current
    if not run or run.id ~= id or type(index) ~= 'number' or index < 1 or index > 2
        or (run.world and index <= run.world.index) or type(phase) ~= 'string'
        or type(hour) ~= 'number' or type(minute) ~= 'number' or type(weather) ~= 'string' then return end
    -- The hash is computed by the supported GetHashKey wrapper, not guessed or called by numeric address.
    local expected = readInteger(function() return GetHashKey(weather) end)
    run.world = { index = index, phase = phase, hour = hour, minute = minute,
        weatherHash = expected and (expected & 0xffffffff) }
    evidence(run, 'world_target', { phase = phase, hour = hour, minute = minute, weather = weather, status_id = 'W9' })
end)

RegisterNetEvent(event .. 'world_sample', function(id, index, seq)
    local run = current
    if not run or run.id ~= id or not run.world or run.world.index ~= index or type(seq) ~= 'number' or seq <= run.seq then return end
    local target = run.world
    -- Use only non-mutating getters. Client clock/weather setters would invalidate this sync test.
    local hour, minute = readInteger(GetClockHours), readInteger(GetClockMinutes)
    local weather = readInteger(GetPrevWeatherTypeHashName)
    if hour and (hour < 0 or hour >= 24) then hour = nil end
    if minute and (minute < 0 or minute >= 60) then minute = nil end
    if weather then weather = weather & 0xffffffff end
    local canClock, canWeather = hour ~= nil and minute ~= nil, weather ~= nil and target.weatherHash ~= nil
    -- An unavailable native is not a mismatch. Inspect clock_probed / weather_probed with each verdict.
    evidence(run, 'world_sample', { seq = seq, phase = target.phase, status_id = 'W9',
        hour = hour, minute = minute, weather_hash = weather, expected_weather_hash = target.weatherHash,
        clock_probed = canClock, weather_probed = canWeather,
        clock_match = canClock and hour == target.hour and minute == target.minute,
        weather_match = canWeather and weather == target.weatherHash })
    run.seq = seq
end)

RegisterNetEvent(event .. 'mark', function(id, label)
    local run = current
    if not run or run.id ~= id then return end
    evidence(run, 'mark', { label = label })
end)

RegisterNetEvent(event .. 'end', function(id, reason)
    local run = current
    if not run or run.id ~= id then return end
    evidence(run, 'end', { reason = reason, last_seq = run.seq })
    current = nil
end)
