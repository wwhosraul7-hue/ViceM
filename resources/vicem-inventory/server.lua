-- vicem-inventory server: Zero-MySQL persistent inventory using VI:MP KVP (SQLite) + inventories.json.
-- Exports: AddItem, RemoveItem, GetInventory, HasItem.

local RES = GetCurrentResourceName()
local FILE = 'inventories.json'
local Inventories = {}

local function loadInventories()
    local raw = LoadResourceFile(RES, FILE)
    if raw and raw ~= '' then
        local ok, parsed = pcall(json.decode, raw)
        if ok and type(parsed) == 'table' then
            Inventories = parsed
            return
        end
    end
    Inventories = {}
end

local function saveInventories()
    SaveResourceFile(RES, FILE, json.encode(Inventories), -1)
end

local function getPlayerKey(src)
    if type(GetNumPlayerIdentifiers) == 'function' and type(GetPlayerIdentifier) == 'function' then
        local n = GetNumPlayerIdentifiers(src) or 0
        for i = 0, n - 1 do
            local id = GetPlayerIdentifier(src, i)
            if id and id:sub(1, 8) == 'license:' then
                return id
            end
        end
        if n > 0 then
            local first = GetPlayerIdentifier(src, 0)
            if first and first ~= '' then return first end
        end
    end
    return 'name:' .. (GetPlayerName(src) or tostring(src))
end

local function cloneStarter()
    local items = {}
    for id, count in pairs(Config.StarterItems) do
        if Config.Items[id] and count > 0 then
            items[id] = count
        end
    end
    return items
end

local function ensureInventory(src)
    local key = getPlayerKey(src)
    local inv = Inventories[key]
    if not inv then
        local kvp = GetResourceKvpString('vicem_inv:' .. key)
        if kvp and kvp ~= '' then
            local ok, decoded = pcall(json.decode, kvp)
            if ok and type(decoded) == 'table' then
                inv = decoded
            end
        end
    end
    if not inv then
        inv = cloneStarter()
    end
    Inventories[key] = inv
    SetResourceKvp('vicem_inv:' .. key, json.encode(inv))
    saveInventories()
    return inv, key
end

local function persistInventory(key, inv)
    Inventories[key] = inv
    SetResourceKvp('vicem_inv:' .. key, json.encode(inv))
    saveInventories()
end

local function computeStats(inv)
    local weight = 0.0
    local slots = 0
    local list = {}
    for id, count in pairs(inv) do
        local meta = Config.Items[id]
        if meta and count and count > 0 then
            slots = slots + 1
            local totalW = math.floor((meta.weight * count) * 100 + 0.5) / 100
            weight = weight + totalW
            list[#list + 1] = {
                id = meta.id,
                label = meta.label,
                category = meta.category,
                weight = meta.weight,
                totalWeight = totalW,
                price = meta.price,
                usable = meta.usable,
                description = meta.description,
                count = count,
            }
        end
    end
    table.sort(list, function(a, b) return a.label < b.label end)
    weight = math.floor(weight * 100 + 0.5) / 100
    return {
        items = list,
        weight = weight,
        maxWeight = Config.MaxWeight,
        slots = slots,
        maxSlots = Config.MaxSlots,
    }
end

local function getBalances(src)
    local ok, bal = pcall(function()
        return exports['vicem-core']:GetBalance(src)
    end)
    if ok and type(bal) == 'table' then
        return { cash = tonumber(bal.cash) or 0, bank = tonumber(bal.bank) or 0 }
    end
    return { cash = 0, bank = 0 }
end

local function getShopCatalog()
    local out = {}
    for _, id in ipairs(Config.ShopCatalog) do
        local meta = Config.Items[id]
        if meta then out[#out + 1] = meta end
    end
    return out
end

local function syncClient(src)
    if not DoesPlayerExist(src) then return end
    local inv = ensureInventory(src)
    TriggerClientEvent('vicem-inventory:sync', src, {
        inventory = computeStats(inv),
        balances = getBalances(src),
    })
end

function GetInventory(src)
    local inv = ensureInventory(src)
    return computeStats(inv)
end

function HasItem(src, itemId, count)
    count = math.max(1, math.floor(tonumber(count) or 1))
    local inv = ensureInventory(src)
    local cur = tonumber(inv[itemId]) or 0
    return cur >= count, cur
end

function AddItem(src, itemId, count)
    count = math.floor(tonumber(count) or 0)
    local meta = Config.Items[itemId]
    if not meta or count <= 0 then return false, 'Invalid item or amount' end

    local inv, key = ensureInventory(src)
    local stats = computeStats(inv)
    local addedWeight = meta.weight * count
    if (stats.weight + addedWeight) > (Config.MaxWeight + 0.001) then
        return false, 'Inventory weight limit exceeded'
    end
    if not inv[itemId] and stats.slots >= Config.MaxSlots then
        return false, 'No free inventory slots'
    end

    inv[itemId] = (inv[itemId] or 0) + count
    persistInventory(key, inv)
    syncClient(src)
    return true
end

function RemoveItem(src, itemId, count)
    count = math.floor(tonumber(count) or 0)
    if count <= 0 then return false, 'Invalid amount' end

    local inv, key = ensureInventory(src)
    local cur = tonumber(inv[itemId]) or 0
    if cur < count then
        return false, 'Not enough items'
    end
    local nextCount = cur - count
    if nextCount <= 0 then
        inv[itemId] = nil
    else
        inv[itemId] = nextCount
    end
    persistInventory(key, inv)
    syncClient(src)
    return true
end

exports('AddItem', AddItem)
exports('RemoveItem', RemoveItem)
exports('GetInventory', GetInventory)
exports('HasItem', HasItem)

RegisterNetEvent('vicem-inventory:requestOpen', function(initialTab, shopName)
    local src = source
    local inv = ensureInventory(src)
    TriggerClientEvent('vicem-inventory:openMenu', src, {
        tab = (initialTab == 'shop') and 'shop' or 'inventory',
        shopName = shopName or '24/7 Market',
        inventory = computeStats(inv),
        shop = getShopCatalog(),
        balances = getBalances(src),
    })
end)

RegisterNetEvent('vicem-inventory:useItem', function(itemId)
    local src = source
    local meta = Config.Items[itemId]
    if not meta or not meta.usable then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = 'Item cannot be used.' })
        return
    end
    local ok, err = RemoveItem(src, itemId, 1)
    if not ok then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = err or 'Missing item.' })
        return
    end
    TriggerClientEvent('vicem-inventory:itemUsed', src, {
        id = meta.id,
        label = meta.label,
        effect = meta.effect,
    })
    TriggerClientEvent('vicem-inventory:actionResult', src, {
        ok = true,
        message = 'Used 1× ' .. meta.label,
    })
end)

RegisterNetEvent('vicem-inventory:giveItem', function(itemId, targetId, count)
    local src = source
    targetId = tonumber(targetId)
    count = math.max(1, math.floor(tonumber(count) or 1))
    local meta = Config.Items[itemId]
    if not meta then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = 'Unknown item.' })
        return
    end
    if not targetId or targetId == src or not DoesPlayerExist(targetId) then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = 'Target player #' .. tostring(targetId or '?') .. ' is not online.' })
        return
    end

    local has = HasItem(src, itemId, count)
    if not has then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = 'Not enough ' .. meta.label .. '.' })
        return
    end

    local okAdd, addErr = AddItem(targetId, itemId, count)
    if not okAdd then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = 'Target cannot carry more: ' .. (addErr or 'full') })
        return
    end

    RemoveItem(src, itemId, count)
    local senderName = GetPlayerName(src) or ('#' .. tostring(src))
    local targetName = GetPlayerName(targetId) or ('#' .. tostring(targetId))
    TriggerClientEvent('vicem-core:toast', targetId, string.format('Received %d× %s from %s', count, meta.label, senderName), 'ok')
    TriggerClientEvent('vicem-inventory:actionResult', src, {
        ok = true,
        message = string.format('Gave %d× %s to %s (#%d)', count, meta.label, targetName, targetId),
    })
end)

RegisterNetEvent('vicem-inventory:dropItem', function(itemId, count)
    local src = source
    count = math.max(1, math.floor(tonumber(count) or 1))
    local meta = Config.Items[itemId]
    if not meta then return end
    local ok, err = RemoveItem(src, itemId, count)
    if not ok then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = err or 'Could not drop item.' })
        return
    end
    TriggerClientEvent('vicem-inventory:actionResult', src, {
        ok = true,
        message = string.format('Dropped %d× %s', count, meta.label),
    })
end)

RegisterNetEvent('vicem-inventory:buyItem', function(itemId, count, paymentMethod)
    local src = source
    count = math.max(1, math.min(25, math.floor(tonumber(count) or 1)))
    local meta = Config.Items[itemId]
    if not meta then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = 'Item not sold here.' })
        return
    end

    local inv = ensureInventory(src)
    local stats = computeStats(inv)
    if (stats.weight + meta.weight * count) > (Config.MaxWeight + 0.001) then
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = 'Too heavy! Free up space in your inventory.' })
        return
    end

    local totalCost = meta.price * count
    local account = (paymentMethod == 'bank') and 'bank' or 'cash'
    local okPay, paid = pcall(function()
        return exports['vicem-core']:RemoveMoney(src, account, totalCost, string.format('24/7: %d× %s', count, meta.label))
    end)

    if not okPay or not paid then
        TriggerClientEvent('vicem-inventory:actionResult', src, {
            ok = false,
            message = string.format('Insufficient %s funds ($%d needed).', account, totalCost),
        })
        return
    end

    local okAdd, addErr = AddItem(src, itemId, count)
    if not okAdd then
        -- Refund if adding failed unexpectedly
        pcall(function() exports['vicem-core']:AddMoney(src, account, totalCost, '24/7 Refund') end)
        TriggerClientEvent('vicem-inventory:actionResult', src, { ok = false, message = addErr or 'Inventory full.' })
        return
    end

    TriggerClientEvent('vicem-inventory:actionResult', src, {
        ok = true,
        message = string.format('Bought %d× %s for $%d', count, meta.label, totalCost),
    })
end)

loadInventories()
