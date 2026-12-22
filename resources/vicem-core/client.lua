-- vicem-core client: syncs Cash, Bank & Job to the top-right Apple frosted-glass HUD.

RegisterNetEvent('vicem-core:updateHud', function(data)
    SendNUIMessage({
        type = 'hud:update',
        cash = data.cash or 0,
        bank = data.bank or 0,
        job = data.job or 'Unemployed',
        playerId = data.playerId or 0,
    })
end)

RegisterNetEvent('vicem-core:toast', function(text, kind)
    SendNUIMessage({
        type = 'hud:toast',
        text = text,
        kind = kind or 'ok',
    })
end)

RegisterNUICallback('hud:ready', function(_, cb)
    TriggerServerEvent('vicem-core:requestSync')
    cb({ ok = true })
end)

CreateThread(function()
    Wait(1000)
    TriggerServerEvent('vicem-core:requestSync')
end)
