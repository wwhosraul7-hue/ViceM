-- vicem-loading: gracefully closes the loading screen once the player session is active.
local dismissed = false

local function closeLoadingScreen()
    if dismissed then return end
    dismissed = true
    if type(ShutdownLoadingScreenNui) == 'function' then
        pcall(ShutdownLoadingScreenNui)
    end
    if type(ShutdownLoadingScreen) == 'function' then
        pcall(ShutdownLoadingScreen)
    end
    SendNUIMessage({ type = 'loading:done' })
end

RegisterNUICallback('loading:ready', function(_, cb)
    SendNUIMessage({
        type = 'loading:init',
        serverName = GetConvar('sv_hostname', 'ViceM Roleplay'),
    })
    cb({ ok = true })
end)

CreateThread(function()
    local start = GetGameTimer()
    while not dismissed do
        if type(NetworkIsSessionStarted) == 'function' and NetworkIsSessionStarted() then
            Wait(1200)
            closeLoadingScreen()
            break
        end
        if GetGameTimer() - start > 15000 then
            closeLoadingScreen()
            break
        end
        Wait(250)
    end
end)

AddEventHandler('playerSpawned', function()
    closeLoadingScreen()
end)
