-- vicem-phone client: opens iPhone-style NUI on key M (or /phone). Never conflicts with GTA VI default phone.

local phoneOpen = false

local function setOpen(state)
    phoneOpen = state
    SetNuiFocus(state, state)
    SendNUIMessage({ type = state and 'phone:open' or 'phone:close' })
    if state then
        TriggerServerEvent('vicem-phone:requestState')
    end
end

RegisterCommand('phone', function()
    setOpen(not phoneOpen)
end, false)

if type(RegisterKeyMapping) == 'function' then
    RegisterKeyMapping('phone', 'Toggle ViceM RP Phone', 'keyboard', 'M')
end

RegisterNetEvent('vicem-phone:state', function(data)
    SendNUIMessage({ type = 'phone:state', data = data })
end)

RegisterNetEvent('vicem-phone:newsUpdate', function(news)
    SendNUIMessage({ type = 'phone:news', news = news })
end)

RegisterNetEvent('vicem-phone:notify', function(kind, text)
    SendNUIMessage({ type = 'phone:toast', kind = kind, text = text })
end)

RegisterNUICallback('phone:close', function(_, cb)
    setOpen(false)
    cb({ ok = true })
end)

RegisterNUICallback('phone:transfer', function(data, cb)
    TriggerServerEvent('vicem-phone:bankTransfer', data.targetId, data.amount)
    cb({ ok = true })
end)

RegisterNUICallback('phone:sendMsg', function(data, cb)
    TriggerServerEvent('vicem-phone:sendMessage', data.targetId, data.text)
    cb({ ok = true })
end)

RegisterNUICallback('phone:gps', function(data, cb)
    local x, y = tonumber(data.x), tonumber(data.y)
    if x and y and type(SetNewWaypoint) == 'function' then
        pcall(SetNewWaypoint, x + 0.0, y + 0.0)
    end
    TriggerEvent('chat:addMessage', {
        args = { 'ViceM GPS', 'Route set to ' .. tostring(data.label or 'Destination') }
    })
    cb({ ok = true })
end)

AddEventHandler('onResourceStop', function(resName)
    if resName == GetCurrentResourceName() and phoneOpen then
        SetNuiFocus(false, false)
    end
end)
