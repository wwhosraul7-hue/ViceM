AddEventHandler('onClientResourceStart', function(name)
    if name ~= GetCurrentResourceName() then return end
    local ped = PlayerPedId()
    local pos = GetEntityCoords(ped)
    local model = GetEntityModel(ped)
    print(('Ped model %016X at %.1f %.1f %.1f'):format(model, pos.x, pos.y, pos.z))
end)
