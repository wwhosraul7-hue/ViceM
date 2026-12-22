-- vicem-dealership client: /dealership anywhere OR press E near any showroom.
-- Supports 30s Test Drive with automatic cleanup and return to showroom.

local uiOpen = false
local activeShowroom = Config.Showrooms[1]
local showroomBlips = {}

local testDriveActive = false
local testDriveVeh = nil
local testDriveReturnPos = nil
local testDriveToken = 0

local function safeCall(fn, ...)
    if type(fn) ~= 'function' then return nil end
    local ok, res = pcall(fn, ...)
    if ok then return res end
    return nil
end

local function findNearestShowroom()
    local ped = PlayerPedId()
    local pos = GetEntityCoords(ped)
    local best, bestDist = Config.Showrooms[1], 99999.0
    for _, s in ipairs(Config.Showrooms) do
        local dx, dy, dz = pos.x - s.x, pos.y - s.y, pos.z - s.z
        local d = math.sqrt(dx * dx + dy * dy + dz * dz)
        if d < bestDist then
            bestDist = d
            best = s
        end
    end
    return best, bestDist
end

local function openDealership(showroom)
    if uiOpen then return end
    activeShowroom = showroom or Config.Showrooms[1]
    TriggerServerEvent('vicem-dealership:requestOpen', activeShowroom.id)
end

local function closeDealership()
    if not uiOpen then return end
    uiOpen = false
    SetNuiFocus(false, false)
    SendNUIMessage({ type = 'dealership:close' })
end

local function endTestDrive(silent)
    testDriveToken = testDriveToken + 1
    if testDriveVeh and safeCall(DoesEntityExist, testDriveVeh) then
        safeCall(DeleteEntity, testDriveVeh)
    end
    testDriveVeh = nil
    if testDriveActive and testDriveReturnPos then
        local ped = PlayerPedId()
        safeCall(SetEntityCoords, ped, testDriveReturnPos.x, testDriveReturnPos.y, testDriveReturnPos.z, false, false, false, false)
    end
    testDriveReturnPos = nil
    if testDriveActive and not silent then
        TriggerEvent('vicem-core:toast', 'Test drive ended — returned to showroom.', 'ok')
    end
    testDriveActive = false
end

RegisterNetEvent('vicem-dealership:openMenu', function(payload)
    for _, s in ipairs(Config.Showrooms) do
        if s.id == payload.showroomId then activeShowroom = s break end
    end
    uiOpen = true
    SetNuiFocus(true, true)
    SendNUIMessage({
        type = 'dealership:open',
        showroom = activeShowroom,
        balances = payload.balances or { cash = 0, bank = 0 },
        vehicles = payload.vehicles or Config.Vehicles,
        categories = payload.categories or Config.Categories,
        testDriveSeconds = payload.testDriveSeconds or Config.TestDriveSeconds,
    })
end)

RegisterNetEvent('vicem-dealership:buyResult', function(res)
    SendNUIMessage({
        type = 'dealership:buyResult',
        ok = res.ok == true,
        message = res.message or '',
        balances = res.balances,
        vehicle = res.vehicle,
    })
end)

RegisterNUICallback('dealership:close', function(_, cb)
    closeDealership()
    cb({ ok = true })
end)

RegisterNUICallback('dealership:buy', function(data, cb)
    if not data or not data.id then
        cb({ ok = false })
        return
    end
    TriggerServerEvent('vicem-dealership:buy', data.id, data.payment or 'bank')
    cb({ ok = true })
end)

RegisterNUICallback('dealership:testDrive', function(data, cb)
    local modelKey = tonumber(data and data.modelKey)
    local label = (data and data.label) or 'Vehicle'
    if not modelKey then
        cb({ ok = false, error = 'Invalid model key' })
        return
    end

    if testDriveActive then
        endTestDrive(true)
    end

    local ped = PlayerPedId()
    local pos = GetEntityCoords(ped)
    testDriveReturnPos = { x = pos.x, y = pos.y, z = pos.z }

    local nearest, dist = findNearestShowroom()
    local useShowroomSpawn = nearest and nearest.testDriveSpawn and dist <= 40.0
    local sx = useShowroomSpawn and nearest.testDriveSpawn.x or (pos.x + 3.5)
    local sy = useShowroomSpawn and nearest.testDriveSpawn.y or (pos.y + 3.5)
    local sz = useShowroomSpawn and nearest.testDriveSpawn.z or pos.z
    local sh = useShowroomSpawn and nearest.testDriveSpawn.heading or (safeCall(GetEntityHeading, ped) or 0.0)

    safeCall(RequestModel, modelKey)
    local deadline = GetGameTimer() + 4000
    while type(HasModelLoaded) == 'function' and not HasModelLoaded(modelKey) and GetGameTimer() < deadline do
        Wait(50)
    end

    local veh = safeCall(CreateVehicle, modelKey, sx + 0.0, sy + 0.0, sz + 0.0, sh + 0.0)
    if not veh or veh == 0 then
        testDriveReturnPos = nil
        cb({ ok = false, error = 'Could not spawn test drive vehicle' })
        return
    end

    testDriveVeh = veh
    testDriveActive = true
    testDriveToken = testDriveToken + 1
    local myToken = testDriveToken

    if type(SetVehicleNumberPlateText) == 'function' then
        safeCall(SetVehicleNumberPlateText, veh, 'TESTDRV')
    end
    if type(TaskWarpPedIntoVehicle) == 'function' then
        safeCall(TaskWarpPedIntoVehicle, ped, veh, -1)
    elseif type(SetPedIntoVehicle) == 'function' then
        safeCall(SetPedIntoVehicle, ped, veh, -1)
    end

    closeDealership()
    local seconds = Config.TestDriveSeconds or 30
    TriggerEvent('vicem-core:toast', string.format('Test Drive: %s (%ds)', label, seconds), 'ok')
    cb({ ok = true })

    CreateThread(function()
        local remaining = seconds
        while remaining > 0 and testDriveActive and testDriveToken == myToken do
            Wait(1000)
            remaining = remaining - 1
            if remaining == 10 and testDriveActive and testDriveToken == myToken then
                TriggerEvent('vicem-core:toast', 'Test drive ends in 10 seconds...', 'warn')
            end
        end
        if testDriveActive and testDriveToken == myToken then
            endTestDrive(false)
        end
    end)
end)

-- /dealership works from anywhere (no custom location needed!)
RegisterCommand('dealership', function()
    local nearest = findNearestShowroom()
    openDealership(nearest)
end, false)

-- E keybind near configurable showrooms
RegisterCommand('vicem_dealership_interact', function()
    if uiOpen then return end
    local nearest, dist = findNearestShowroom()
    if nearest and dist <= Config.InteractDistance then
        openDealership(nearest)
    end
end, false)

if type(RegisterKeyMapping) == 'function' then
    RegisterKeyMapping('vicem_dealership_interact', 'Open ViceM Dealership (near showroom)', 'keyboard', 'E')
end

-- Create GTA VI map blips for showrooms
CreateThread(function()
    for _, s in ipairs(Config.Showrooms) do
        local blip = safeCall(BlipAddForCoords, 0x811F9939, s.x + 0.0, s.y + 0.0, s.z + 0.0)
        if blip then showroomBlips[#showroomBlips + 1] = blip end
    end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName ~= GetCurrentResourceName() then return end
    if uiOpen then SetNuiFocus(false, false) end
    if testDriveActive then endTestDrive(true) end
    if Citizen and type(Citizen.PointerValueIntInitialized) == 'function' then
        for _, h in ipairs(showroomBlips) do
            safeCall(RemoveBlip, Citizen.PointerValueIntInitialized(h))
        end
    end
end)
