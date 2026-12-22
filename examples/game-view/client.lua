-- Leave focus with the game so the player can move the camera. Only a local command
-- authorizes a share. A server message by itself cannot start sending the game view.
local call, serial = nil, 0

local function stop()
    if call then TriggerServerEvent('gameview:stop', call.id or 0, call.request) end
    call = nil
    SendNUIMessage({ type = 'stop' })
end

RegisterCommand('gameview', function()
    if call then stop() else SendNUIMessage({ type = 'togglePreview' }) end
end, false)

RegisterCommand('viewzoom', function(_, args)
    local factor = tonumber(args[1])
    if not factor or factor < 1 or factor > 5 then return print('Usage: /viewzoom 1..5') end
    SendNUIMessage({ type = 'zoom', factor = factor })
end, false)

RegisterCommand('viewrtc', function()
    if call then stop() end
    SendNUIMessage({ type = 'loopback' })
end, false)

RegisterCommand('viewstop', stop, false)

local function begin(role, peer)
    if call then return print('Close the pending or active stream with /viewstop first.') end
    serial = serial + 1
    call = { peer = peer, role = role, request = serial }
    TriggerServerEvent(role == 'publish' and 'gameview:invite' or 'gameview:watch', peer, serial)
end

local function player(arg)
    local id = math.tointeger(tonumber(arg))
    if id and id > 0 and id < 65000 then return id end
end

RegisterCommand('viewshare', function(_, args)
    if not args[1] then return begin('publish', 0) end
    local viewer = player(args[1])
    if not viewer then return print('Usage: /viewshare [viewer id]') end
    begin('publish', viewer)
end, false)

RegisterNetEvent('gameview:invited', function(_, peer)
    print(('Player %d is sharing video. /viewwatch %d to watch.'):format(peer, peer))
end)

local function watch(_, args)
    local publisher = player(args[1])
    if not publisher then return print('Usage: /viewwatch <publisher id>') end
    begin('watch', publisher)
end
RegisterCommand('viewwatch', watch, false)
RegisterCommand('viewaccept', watch, false)

RegisterNetEvent('gameview:published', function(id, request)
    if not call or call.role ~= 'publish' or call.request ~= request then return end
    call.id, call.active = id, false
    SendNUIMessage({ type = 'published', peer = call.peer })
    print('Stream available. Use /viewstop to stop sharing.')
end)

RegisterNetEvent('gameview:ready', function(id, peer, role, request, turn)
    if not call or call.request ~= request or role ~= call.role or call.active then return end
    if (call.peer ~= 0 and call.peer ~= peer) or (call.id and call.id ~= id) then return end
    call.id, call.active = id, true
    SendNUIMessage({ type = role, id = id, peer = peer, turn = turn })
end)

RegisterNUICallback('viewSignal', function(data, cb)
    if call and call.active and type(data) == 'table' and call.id == data.id then
        if data.kind == 'stop' then
            TriggerServerEvent('gameview:stop', call.id, call.request)
            call = nil
            return cb({ ok = true })
        elseif data.kind == (call.role == 'publish' and 'offer' or 'answer')
           and type(data.sdp) == 'string' and #data.sdp > 0 and #data.sdp <= 32768 then
            TriggerLatentServerEvent('gameview:signal', 0, call.id, data.kind, data.sdp)
            return cb({ ok = true })
        end
    end
    cb({ ok = false })
end)

RegisterNetEvent('gameview:signal', function(id, kind, sdp)
    if call and call.active and call.id == id then
        SendNUIMessage({ type = 'signal', id = id, kind = kind, sdp = sdp })
    end
end)

RegisterNetEvent('gameview:end', function(id, reason, request)
    if not call or call.request ~= request or (call.id and call.id ~= id) then return end
    if call.id then SendNUIMessage({ type = 'stop' }) end
    call = nil
    print(reason)
end)

AddEventHandler('onClientResourceStop', function(name)
    if name == GetCurrentResourceName() then stop() end
end)
