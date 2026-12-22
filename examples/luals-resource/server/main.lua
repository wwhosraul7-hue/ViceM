AddEventHandler('onResourceStart', function(name)
    if name ~= GetCurrentResourceName() then return end
    for _, player in ipairs(GetPlayers()) do
        local ped = GetPlayerPed(player)
        local pos = GetEntityCoords(ped)
        print(('Player %s near %.1f %.1f'):format(player, pos.x, pos.y))
    end
end)
