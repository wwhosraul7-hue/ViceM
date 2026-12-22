-- Optional observer readback. Uses only the core build's typed, non-mutating player/vehicle getters.
-- A missing entity or unsupported value is not evidence of a negative effect.
local function query(name, expected, ...)
    local f = _G[name]
    if type(f) ~= 'function' then return nil end
    local ok, value = pcall(f, ...)
    if not ok or type(value) ~= expected then return nil end
    if expected == 'number' and (value ~= value or value == math.huge or value == -math.huge) then return nil end
    return value
end

function SynctestSuiteVehicle(actor, ped)
    if not Config.suiteVehicleWitness then return nil end
    local case
    if actor == 'sync-vehhealth' then case = 'D10'
    elseif actor == 'sync-tyrewindow' then case = 'D12'
    else return nil end

    local obs = { status_id = case, vehicle_probed = false }
    local veh = query('GetVehiclePedIsUsing', 'number', ped, false)
    if not veh or veh == 0 or query('DoesEntityExist', 'boolean', veh) ~= true then return obs end
    obs.vehicle, obs.vehicle_probed = veh, true

    if case == 'D10' then
        obs.body_health = query('GetVehicleBodyHealth', 'number', veh)
        obs.engine_health = query('GetVehicleEngineHealth', 'number', veh)
    else
        -- The matching bot lane changes only slot/bit zero. never infer other slots.
        obs.tyre_slot, obs.window_slot = 0, 0
        obs.tyre_burst = query('IsVehicleTyreBurst', 'boolean', veh, 0, false)
        obs.window_intact = query('IsVehicleWindowIntact', 'boolean', veh, 0)
    end
    return obs
end
