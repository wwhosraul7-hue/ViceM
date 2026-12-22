-- vicem-dealership server: verifies prices server-side, deducts via vicem-core,
-- and registers purchased vehicles in vicem-garage + KVP/purchases.json backup.

local RES = GetCurrentResourceName()
local FILE = 'purchases.json'
local PurchasesDb = {}

local function loadDb()
    local raw = LoadResourceFile(RES, FILE)
    if raw and raw ~= '' then
        local ok, parsed = pcall(json.decode, raw)
        if ok and type(parsed) == 'table' then
            PurchasesDb = parsed
            return
        end
    end
    PurchasesDb = {}
end

local function saveDb()
    SaveResourceFile(RES, FILE, json.encode(PurchasesDb), -1)
end

local function getPlayerKey(src)
    if type(GetNumPlayerIdentifiers) == 'function' and type(GetPlayerIdentifier) == 'function' then
        local n = GetNumPlayerIdentifiers(src) or 0
        for i = 0, n - 1 do
            local id = GetPlayerIdentifier(src, i)
            if id and id:sub(1, 8) == 'license:' then
                return id
            end
        end
        if n > 0 then
            local first = GetPlayerIdentifier(src, 0)
            if first and first ~= '' then return first end
        end
    end
    return 'name:' .. (GetPlayerName(src) or tostring(src))
end

local function findVehicleById(id)
    for _, v in ipairs(Config.Vehicles) do
        if v.id == id then return v end
    end
    return nil
end

local function getBalances(src)
    local ok, bal = pcall(function()
        return exports['vicem-core']:GetBalance(src)
    end)
    if ok and type(bal) == 'table' then
        return { cash = tonumber(bal.cash) or 0, bank = tonumber(bal.bank) or 0 }
    end
    return { cash = 0, bank = 0 }
end

local function generatePlate()
    local chars = 'ABCDEFGHJKLMNPQRSTUVWXYZ23456789'
    local out = 'VM'
    for _ = 1, 5 do
        local idx = math.random(1, #chars)
        out = out .. chars:sub(idx, idx)
    end
    return out
end

local function recordPurchase(src, vehRecord)
    local key = getPlayerKey(src)
    if not PurchasesDb[key] then
        local kvp = GetResourceKvpString('vicem_dealer_owned:' .. key)
        if kvp and kvp ~= '' then
            local ok, decoded = pcall(json.decode, kvp)
            if ok and type(decoded) == 'table' then
                PurchasesDb[key] = decoded
            end
        end
    end
    if not PurchasesDb[key] then PurchasesDb[key] = {} end
    PurchasesDb[key][#PurchasesDb[key] + 1] = vehRecord
    SetResourceKvp('vicem_dealer_owned:' .. key, json.encode(PurchasesDb[key]))
    saveDb()
end

RegisterNetEvent('vicem-dealership:requestOpen', function(showroomId)
    local src = source
    local bal = getBalances(src)
    TriggerClientEvent('vicem-dealership:openMenu', src, {
        showroomId = showroomId or Config.Showrooms[1].id,
        balances = bal,
        vehicles = Config.Vehicles,
        categories = Config.Categories,
        testDriveSeconds = Config.TestDriveSeconds,
    })
end)

RegisterNetEvent('vicem-dealership:buy', function(vehicleId, paymentMethod)
    local src = source
    local veh = findVehicleById(vehicleId)
    if not veh then
        TriggerClientEvent('vicem-dealership:buyResult', src, {
            ok = false,
            message = 'Vehicle not found in showroom catalog.',
            balances = getBalances(src),
        })
        return
    end

    local account = (paymentMethod == 'cash') and 'cash' or 'bank'
    local okRemove, removed = pcall(function()
        return exports['vicem-core']:RemoveMoney(src, account, veh.price, 'Purchased ' .. veh.label)
    end)

    if not okRemove or not removed then
        TriggerClientEvent('vicem-dealership:buyResult', src, {
            ok = false,
            message = string.format('Insufficient %s funds ($%d required).', account, veh.price),
            balances = getBalances(src),
        })
        return
    end

    local plate = generatePlate()
    local ownedEntry = {
        id = string.format('%s_%d_%d', veh.id, os.time(), math.random(100, 999)),
        label = veh.label,
        category = veh.category,
        plate = plate,
        modelKey = veh.modelKey,
        fuel = 100,
        engine = 100,
        stored = true,
    }

    -- Save to dealership backup KVP/JSON
    recordPurchase(src, ownedEntry)

    -- Push directly into vicem-garage (export + internal event for compatibility)
    local addedViaExport = pcall(function()
        exports['vicem-garage']:AddOwnedVehicle(src, ownedEntry)
    end)
    if not addedViaExport then
        TriggerEvent('vicem-garage:addOwnedVehicle', src, ownedEntry)
    end

    TriggerClientEvent('vicem-core:toast', src, string.format('Bought %s [%s] — stored in /garage', veh.label, plate), 'ok')
    TriggerClientEvent('vicem-dealership:buyResult', src, {
        ok = true,
        vehicle = ownedEntry,
        message = string.format('%s [%s] delivered to your Garage.', veh.label, plate),
        balances = getBalances(src),
    })
end)

loadDb()
