-- vicem-garage server: stores each player's owned vehicles in KVP + garages.json.

local RES = GetCurrentResourceName()
local FILE = 'garages.json'
local GaragesDb = {}

local function loadDb()
    local raw = LoadResourceFile(RES, FILE)
    if raw and raw ~= '' then
        local ok, parsed = pcall(json.decode, raw)
        if ok and type(parsed) == 'table' then
            GaragesDb = parsed
            return
        end
    end
    GaragesDb = {}
end

local function saveDb()
    SaveResourceFile(RES, FILE, json.encode(GaragesDb), -1)
end

local function playerKey(src)
    if type(GetNumPlayerIdentifiers) == 'function' and type(GetPlayerIdentifier) == 'function' then
        local n = GetNumPlayerIdentifiers(src) or 0
        for i = 0, n - 1 do
            local id = GetPlayerIdentifier(src, i)
            if id and id:sub(1, 8) == 'license:' then return id end
        end
    end
    return 'name:' .. (GetPlayerName(src) or tostring(src))
end

local function cloneStarter()
    local copy = {}
    for i, v in ipairs(Config.StarterVehicles) do
        copy[i] = {
            id = v.id,
            label = v.label,
            category = v.category,
            plate = v.plate,
            modelKey = v.modelKey,
            fuel = v.fuel,
            engine = v.engine,
            stored = true,
        }
    end
    return copy
end

local function getVehicles(src)
    local key = playerKey(src)
    if not GaragesDb[key] then
        GaragesDb[key] = cloneStarter()
        saveDb()
    end
    return GaragesDb[key]
end

RegisterNetEvent('vicem-garage:requestVehicles', function(garageId)
    local src = source
    local list = getVehicles(src)
    TriggerClientEvent('vicem-garage:openMenu', src, garageId or 'vice_beach', list)
end)

RegisterNetEvent('vicem-garage:setStored', function(vehId, isStored)
    local src = source
    local list = getVehicles(src)
    for _, v in ipairs(list) do
        if v.id == vehId then
            v.stored = isStored and true or false
            break
        end
    end
    saveDb()
    TriggerClientEvent('vicem-garage:syncVehicles', src, list)
end)

function AddOwnedVehicle(src, veh)
    if not src or type(veh) ~= 'table' then return false end
    local list = getVehicles(src)
    list[#list + 1] = {
        id = veh.id or ('veh_' .. tostring(os.time())),
        label = veh.label or 'Custom Vehicle',
        category = veh.category or 'Sports',
        plate = veh.plate or 'VICEM',
        modelKey = veh.modelKey or 0x10B562DEC1E138AA,
        fuel = veh.fuel or 100,
        engine = veh.engine or 100,
        stored = true,
    }
    saveDb()
    TriggerClientEvent('vicem-garage:syncVehicles', src, list)
    return true
end

exports('AddOwnedVehicle', AddOwnedVehicle)
AddEventHandler('vicem-garage:addOwnedVehicle', AddOwnedVehicle)

loadDb()
