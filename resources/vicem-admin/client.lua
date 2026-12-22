-- vicem-admin client: reads exact GTA VI ped coords/heading for /savepos and handles /tp.

local teleporting = false

RegisterNetEvent('vicem-admin:requestPos', function(label)
    local ped = PlayerPedId()
    local pos = GetEntityCoords(ped)
    local heading = 0.0
    if type(GetEntityHeading) == 'function' then
        local ok, h = pcall(GetEntityHeading, ped)
        if ok and type(h) == 'number' then heading = h end
    end
    TriggerServerEvent('vicem-admin:savePosResult', label, pos.x, pos.y, pos.z, heading)
end)

RegisterNetEvent('vicem-admin:teleportCoords', function(x, y, z)
    if teleporting then return end
    teleporting = true
    local ped = PlayerPedId()
    if type(RequestCollisionAtCoord) == 'function' then
        pcall(RequestCollisionAtCoord, x + 0.0, y + 0.0, z + 0.0)
    end
    SetEntityCoords(ped, x + 0.0, y + 0.0, z + 0.0)
    if type(FreezeEntityPosition) == 'function' then
        pcall(FreezeEntityPosition, ped, true)
        local untilTime = GetGameTimer() + 1200
        while GetGameTimer() < untilTime do
            if type(RequestCollisionAtCoord) == 'function' then
                pcall(RequestCollisionAtCoord, x + 0.0, y + 0.0, z + 0.0)
            end
            Wait(100)
        end
        pcall(FreezeEntityPosition, ped, false)
    end
    teleporting = false
end)
