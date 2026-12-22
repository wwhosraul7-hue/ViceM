-- From testdata/status-suite: texlua tests/synctest_vehicle.lua
Config = { suiteVehicleWitness = true }
local calls = 0
GetVehiclePedIsUsing = function(ped, exact)
    calls = calls + 1
    assert(ped == 7 and exact == false)
    return 41
end
DoesEntityExist = function(entity) assert(entity == 41) return true end
GetVehicleBodyHealth = function(entity) assert(entity == 41) return 600 end
GetVehicleEngineHealth = function(entity) assert(entity == 41) return 300 end
IsVehicleTyreBurst = function(entity, slot, onRim)
    assert(entity == 41 and slot == 0 and onRim == false)
    return false
end
IsVehicleWindowIntact = function(entity, slot) assert(entity == 41 and slot == 0) return true end
dofile('resources/synctest/suite_vehicle.lua')
assert(SynctestSuiteVehicle('sync-other', 7) == nil and calls == 0)
local health = SynctestSuiteVehicle('sync-vehhealth', 7)
assert(health.status_id == 'D10' and health.vehicle_probed and health.vehicle == 41)
assert(health.body_health == 600 and health.engine_health == 300)
local parts = SynctestSuiteVehicle('sync-tyrewindow', 7)
assert(parts.status_id == 'D12' and parts.tyre_burst == false and parts.window_intact == true)
GetVehicleEngineHealth = nil
assert(SynctestSuiteVehicle('sync-vehhealth', 7).engine_health == nil)
GetVehicleBodyHealth = function() return 0/0 end
assert(SynctestSuiteVehicle('sync-vehhealth', 7).body_health == nil)
GetVehiclePedIsUsing = function() return 0 end
assert(not SynctestSuiteVehicle('sync-vehhealth', 7).vehicle_probed)
Config.suiteVehicleWitness = false
assert(SynctestSuiteVehicle('sync-vehhealth', 7) == nil)
print('vehicle witness: typed wrappers, false versus missing, no entity and opt-out passed')
