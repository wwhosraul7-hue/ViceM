-- vicem-phone server: Bank transfers, RP Messages, and City Announcements.

local Announcements = {
    { id = 1, author = 'ViceM City Hall', time = 'Just now', text = 'Welcome to ViceM Roleplay! Visit Vice Beach Garage (E) or start a job with /job courier.' },
    { id = 2, author = 'Leonida Motors',  time = '10m ago',  text = 'Fresh Dominator Buggies and Vice GT Coupes are stocked in all player garages.' },
}

local MessagesByPlayer = {}

local function getMsgs(src)
    MessagesByPlayer[src] = MessagesByPlayer[src] or {
        { from = 'ViceM Concierge', text = 'Hey! Tap Bank to send money, or GPS to route to garages & jobs.', time = 'Now', outgoing = false },
    }
    return MessagesByPlayer[src]
end

RegisterNetEvent('vicem-phone:requestState', function()
    local src = source
    local bal = { cash = 1500, bank = 8500 }
    local job = 'Unemployed'
    pcall(function()
        bal = exports['vicem-core']:GetBalance(src) or bal
        job = exports['vicem-core']:GetJob(src) or job
    end)
    TriggerClientEvent('vicem-phone:state', src, {
        playerId = src,
        playerName = GetPlayerName(src) or ('Player #' .. tostring(src)),
        cash = bal.cash or 0,
        bank = bal.bank or 0,
        job = job,
        messages = getMsgs(src),
        news = Announcements,
    })
end)

RegisterNetEvent('vicem-phone:bankTransfer', function(targetId, amount)
    local src = source
    local ok, msg = false, 'vicem-core unavailable'
    pcall(function()
        ok, msg = exports['vicem-core']:TransferMoney(src, tonumber(targetId), tonumber(amount))
    end)
    TriggerClientEvent('vicem-phone:notify', src, ok and 'ok' or 'err', msg)
    TriggerEvent('vicem-phone:syncPlayer', src)
    if ok and tonumber(targetId) and DoesPlayerExist(tonumber(targetId)) then
        TriggerEvent('vicem-phone:syncPlayer', tonumber(targetId))
    end
end)

RegisterNetEvent('vicem-phone:sendMessage', function(targetId, text)
    local src = source
    targetId = tonumber(targetId)
    text = tostring(text or ''):sub(1, 220)
    if text == '' then return end

    local now = os.date('%H:%M')
    local senderName = GetPlayerName(src) or ('#' .. tostring(src))

    local myList = getMsgs(src)
    myList[#myList + 1] = { from = 'To #' .. tostring(targetId or '?'), text = text, time = now, outgoing = true }

    if targetId and DoesPlayerExist(targetId) then
        local theirList = getMsgs(targetId)
        theirList[#theirList + 1] = { from = senderName .. ' (#' .. tostring(src) .. ')', text = text, time = now, outgoing = false }
        TriggerClientEvent('vicem-phone:notify', targetId, 'ok', 'New message from ' .. senderName)
        TriggerEvent('vicem-phone:syncPlayer', targetId)
    end
    TriggerEvent('vicem-phone:syncPlayer', src)
end)

AddEventHandler('vicem-phone:syncPlayer', function(src)
    if not DoesPlayerExist(src) then return end
    local bal = { cash = 0, bank = 0 }
    local job = 'Unemployed'
    pcall(function()
        bal = exports['vicem-core']:GetBalance(src) or bal
        job = exports['vicem-core']:GetJob(src) or job
    end)
    TriggerClientEvent('vicem-phone:state', src, {
        playerId = src,
        playerName = GetPlayerName(src) or ('Player #' .. tostring(src)),
        cash = bal.cash or 0,
        bank = bal.bank or 0,
        job = job,
        messages = getMsgs(src),
        news = Announcements,
    })
end)

-- Called by vicem-admin /announce
AddEventHandler('vicem-phone:serverBroadcastNews', function(author, text)
    table.insert(Announcements, 1, {
        id = #Announcements + 1,
        author = tostring(author or 'Admin'),
        time = os.date('%H:%M'),
        text = tostring(text or ''),
    })
    if #Announcements > 20 then table.remove(Announcements) end
    TriggerClientEvent('vicem-phone:newsUpdate', -1, Announcements)
end)

AddEventHandler('playerDropped', function()
    MessagesByPlayer[source] = nil
end)
