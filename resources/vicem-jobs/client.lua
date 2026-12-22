-- vicem-jobs client: guides player through courier, taxi, and street-race checkpoints.

local activeJob = nil
local stopIndex = 1
local currentBlip = nil

local function safeCall(fn, ...)
    if type(fn) ~= 'function' then return nil end
    local ok, res = pcall(fn, ...)
    if ok then return res end
    return nil
end

local function clearBlip()
    if currentBlip and Citizen and type(Citizen.PointerValueIntInitialized) == 'function' then
        safeCall(RemoveBlip, Citizen.PointerValueIntInitialized(currentBlip))
    end
    currentBlip = nil
end

local function setStopBlip(stop)
    clearBlip()
    if not stop then return end
    currentBlip = safeCall(BlipAddForCoords, 0x811F9939, stop.x + 0.0, stop.y + 0.0, stop.z + 0.0)
    safeCall(SetNewWaypoint, stop.x + 0.0, stop.y + 0.0)
    TriggerEvent('chat:addMessage', {
        args = { 'ViceM Jobs', string.format('Next stop: %s (%.1f, %.1f)', stop.name, stop.x, stop.y) }
    })
end

RegisterNetEvent('vicem-jobs:start', function(jobKey)
    local def = Config.Jobs[jobKey]
    if not def or #def.stops == 0 then return end
    activeJob = jobKey
    stopIndex = 1
    setStopBlip(def.stops[stopIndex])
end)

RegisterNetEvent('vicem-jobs:stop', function()
    activeJob = nil
    clearBlip()
end)

CreateThread(function()
    while true do
        if activeJob then
            local def = Config.Jobs[activeJob]
            local stop = def and def.stops[stopIndex]
            if stop then
                local pos = GetEntityCoords(PlayerPedId())
                local dx, dy, dz = pos.x - stop.x, pos.y - stop.y, pos.z - stop.z
                local dist = math.sqrt(dx * dx + dy * dy + dz * dz)
                if dist <= Config.CheckpointRadius then
                    TriggerServerEvent('vicem-jobs:completeStop', activeJob, stop.name)
                    stopIndex = (stopIndex % #def.stops) + 1
                    setStopBlip(def.stops[stopIndex])
                    Wait(1500)
                else
                    Wait(300)
                end
            else
                Wait(600)
            end
        else
            Wait(800)
        end
    end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() then clearBlip() end
end)
