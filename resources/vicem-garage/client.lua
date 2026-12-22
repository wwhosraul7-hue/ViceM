-- vicem-garage client: Press E near a garage (or /garage) to open the Apple NUI Garage.

local uiOpen = false
local activeGarage = Config.Garages[1]
local spawnedVeh = nil
local spawnedVehId = nil
local garageBlips = {}

local function safeCall(fn, ...)
    if type(fn) ~= 'function' then return nil end
    local ok, res = pcall(fn, ...)
    if ok then return res end
    return nil
end

local function findNearestGarage()
    local ped = PlayerPedId()
    local pos = GetEntityCoords(ped)
    local best, bestDist = nil, 99999.0
    for _, g in ipairs(Config.Garages) do
        local dx, dy, dz = pos.x - g.x, pos.y - g.y, pos.z - g.z
        local d = math.sqrt(dx * dx + dy * dy + dz * dz)
        if d < bestDist then
            bestDist = d
            best = g
        end
    end
    return best, bestDist
end

local function openGarage(garage)
    if uiOpen then return end
    activeGarage = garage or Config.Garages[1]
    TriggerServerEvent('vicem-garage:requestVehicles', activeGarage.id)
end

local function closeGarage()
    if not uiOpen then return end
    uiOpen = false
    SetNuiFocus(false, false)
    SendNUIMessage({ type = 'garage:close' })
end

RegisterNetEvent('vicem-garage:openMenu', function(garageId, vehicles)
    for _, g in ipairs(Config.Garages) do
        if g.id == garageId then activeGarage = g break end
    end
    uiOpen = true
    SetNuiFocus(true, true)
    SendNUIMessage({
        type = 'garage:open',
        garage = activeGarage,
        vehicles = vehicles,
        activeVehicleId = spawnedVehId,
    })
end)

RegisterNetEvent('vicem-garage:syncVehicles', function(vehicles)
    SendNUIMessage({
        type = 'garage:sync',
        vehicles = vehicles,
        activeVehicleId = spawnedVehId,
    })
end)

RegisterNUICallback('garage:close', function(_, cb)
    closeGarage()
    cb({ ok = true })
end)

RegisterNUICallback('garage:spawn', function(data, cb)
    local modelKey = tonumber(data.modelKey)
    local vehId = data.id
    if not modelKey then
        cb({ ok = false, error = 'Invalid model key' })
        return
    end

    -- Clean up previous spawned car if it still exists
    if spawnedVeh and safeCall(DoesEntityExist, spawnedVeh) then
        safeCall(DeleteEntity, spawnedVeh)
        spawnedVeh = nil
    end

    local sp = (activeGarage and activeGarage.spawn) or nil
    local ped = PlayerPedId()
    local pos = GetEntityCoords(ped)
    local sx = sp and sp.x or (pos.x + 3.0)
    local sy = sp and sp.y or (pos.y + 3.0)
    local sz = sp and sp.z or pos.z
    local sh = sp and sp.heading or (safeCall(GetEntityHeading, ped) or 0.0)

    safeCall(RequestModel, modelKey)
    local deadline = GetGameTimer() + 4000
    while type(HasModelLoaded) == 'function' and not HasModelLoaded(modelKey) and GetGameTimer() < deadline do
        Wait(50)
    end

    local veh = safeCall(CreateVehicle, modelKey, sx + 0.0, sy + 0.0, sz + 0.0, sh + 0.0)
    if veh and veh ~= 0 then
        spawnedVeh = veh
        spawnedVehId = vehId
        if data.plate and type(SetVehicleNumberPlateText) == 'function' then
            safeCall(SetVehicleNumberPlateText, veh, tostring(data.plate))
        end
        TriggerServerEvent('vicem-garage:setStored', vehId, false)
        closeGarage()
        cb({ ok = true })
    else
        cb({ ok = false, error = 'Could not spawn vehicle model' })
    end
end)

RegisterNUICallback('garage:park', function(data, cb)
    local ped = PlayerPedId()
    local currentVeh = safeCall(GetVehiclePedIsIn, ped, false)
    local targetVeh = (currentVeh and currentVeh ~= 0) and currentVeh or spawnedVeh
    if targetVeh and safeCall(DoesEntityExist, targetVeh) then
        safeCall(DeleteEntity, targetVeh)
    end
    spawnedVeh = nil
    local targetId = data.id or spawnedVehId
    spawnedVehId = nil
    if targetId then
        TriggerServerEvent('vicem-garage:setStored', targetId, true)
    end
    closeGarage()
    cb({ ok = true })
end)

-- /garage command and E keybind near garage
RegisterCommand('garage', function()
    local nearest = findNearestGarage()
    openGarage(nearest)
end, false)

RegisterCommand('vicem_garage_interact', function()
    if uiOpen then return end
    local nearest, dist = findNearestGarage()
    if nearest and dist <= Config.InteractDistance then
        openGarage(nearest)
    end
end, false)

if type(RegisterKeyMapping) == 'function' then
    RegisterKeyMapping('vicem_garage_interact', 'Open ViceM Garage (near garage)', 'keyboard', 'E')
end

-- Create GTA VI map blips for garages
CreateThread(function()
    for _, g in ipairs(Config.Garages) do
        local blip = safeCall(BlipAddForCoords, 0x811F9939, g.x + 0.0, g.y + 0.0, g.z + 0.0)
        if blip then garageBlips[#garageBlips + 1] = blip end
    end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName ~= GetCurrentResourceName() then return end
    if uiOpen then SetNuiFocus(false, false) end
    if Citizen and type(Citizen.PointerValueIntInitialized) == 'function' then
        for _, h in ipairs(garageBlips) do
            safeCall(RemoveBlip, Citizen.PointerValueIntInitialized(h))
        end
    end
end)
