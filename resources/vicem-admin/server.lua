-- vicem-admin: /savepos <name>, /announce <msg>, /tp <x> <y> <z>
-- Saves coordinates to saved_positions.json inside this resource folder so the
-- ViceM Web Admin Panel and Raul can read them directly.

local RES = GetCurrentResourceName()
local FILE = 'saved_positions.json'

local function reply(src, text)
    if src == 0 then
        print('[vicem-admin] ' .. text)
    else
        TriggerClientEvent('chat:addMessage', src, { args = { 'ViceM Admin', text } })
    end
end

local function loadPositions()
    local raw = LoadResourceFile(RES, FILE)
    if not raw or raw == '' then return {} end
    local ok, parsed = pcall(json.decode, raw)
    if ok and type(parsed) == 'table' then return parsed end
    return {}
end

local function savePositions(list)
    local encoded = json.encode(list)
    SaveResourceFile(RES, FILE, encoded, -1)
end

-- Client reports exact GTA VI position & heading for /savepos
RegisterNetEvent('vicem-admin:savePosResult', function(name, x, y, z, headingRad)
    local src = source
    if not name or name == '' then
        reply(src, 'Usage: /savepos <name>')
        return
    end
    local rx = tonumber(string.format('%.2f', tonumber(x) or 0.0))
    local ry = tonumber(string.format('%.2f', tonumber(y) or 0.0))
    local rz = tonumber(string.format('%.2f', tonumber(z) or 0.0))
    local hRad = tonumber(string.format('%.4f', tonumber(headingRad) or 0.0))
    local hDeg = tonumber(string.format('%.1f', (hRad * 180.0) / math.pi))

    local list = loadPositions()
    local entry = {
        name = tostring(name),
        x = rx,
        y = ry,
        z = rz,
        heading = hRad,
        headingDeg = hDeg,
        savedBy = GetPlayerName(src) or ('Player #' .. tostring(src)),
        savedAt = os.date('%Y-%m-%d %H:%M:%S'),
    }
    list[#list + 1] = entry
    savePositions(list)

    local formatted = string.format(
        'Saved "%s" -> { x = %.2f, y = %.2f, z = %.2f, heading = %.4f } (%.1f deg)',
        entry.name, rx, ry, rz, hRad, hDeg
    )
    print('[vicem-admin] ' .. formatted)
    reply(src, formatted)
end)

RegisterCommand('savepos', function(src, args)
    if src == 0 then
        reply(0, 'Run /savepos <name> from in-game so your character coordinates can be captured.')
        return
    end
    local label = table.concat(args, '_')
    if label == '' then
        reply(src, 'Usage: /savepos <name>  (e.g. /savepos garaj_plaja)')
        return
    end
    TriggerClientEvent('vicem-admin:requestPos', src, label)
end, false)

RegisterCommand('positions', function(src)
    local list = loadPositions()
    if #list == 0 then
        reply(src, 'No saved positions yet. Use /savepos <name> in-game.')
        return
    end
    reply(src, string.format('%d saved position(s) in %s:', #list, FILE))
    local startIdx = math.max(1, #list - 9)
    for i = startIdx, #list do
        local p = list[i]
        reply(src, string.format('#%d %s -> (%.2f, %.2f, %.2f, h=%.3f)', i, p.name, p.x, p.y, p.z, p.heading or 0))
    end
end, false)

RegisterCommand('announce', function(src, args)
    local msg = table.concat(args, ' ')
    if msg == '' then
        reply(src, 'Usage: /announce <message>')
        return
    end
    local author = src == 0 and 'Server' or (GetPlayerName(src) or 'Admin')
    TriggerClientEvent('chat:addMessage', -1, { args = { 'ANNOUNCEMENT', msg } })
    TriggerEvent('vicem-phone:serverBroadcastNews', author, msg)
    print(string.format('[vicem-admin] Announcement by %s: %s', author, msg))
end, false)

RegisterCommand('tp', function(src, args)
    if src == 0 then
        reply(0, 'Usage (in-game): /tp <x> <y> <z>')
        return
    end
    local x, y, z = tonumber(args[1]), tonumber(args[2]), tonumber(args[3])
    if not x or not y or not z then
        reply(src, 'Usage: /tp <x> <y> <z>  (e.g. /tp -2283.9 -5936.5 2.9)')
        return
    end
    TriggerClientEvent('vicem-admin:teleportCoords', src, x, y, z)
    reply(src, string.format('Teleporting to %.2f, %.2f, %.2f', x, y, z))
end, false)
