-- vicem-inventory client: I or /inv for Inventory, /shop or E near 24/7 stores for Shop.

local uiOpen = false
local shopBlips = {}

local function safeCall(fn, ...)
    if type(fn) ~= 'function' then return nil end
    local ok, res = pcall(fn, ...)
    if ok then return res end
    return nil
end

local function findNearestShop()
    local ped = PlayerPedId()
    local pos = GetEntityCoords(ped)
    local best, bestDist = Config.Shops[1], 99999.0
    for _, s in ipairs(Config.Shops) do
        local dx, dy, dz = pos.x - s.x, pos.y - s.y, pos.z - s.z
        local d = math.sqrt(dx * dx + dy * dy + dz * dz)
        if d < bestDist then
            bestDist = d
            best = s
        end
    end
    return best, bestDist
end

local function openUi(tab, shopName)
    if uiOpen then return end
    TriggerServerEvent('vicem-inventory:requestOpen', tab or 'inventory', shopName)
end

local function closeUi()
    if not uiOpen then return end
    uiOpen = false
    SetNuiFocus(false, false)
    SendNUIMessage({ type = 'inv:close' })
end

RegisterNetEvent('vicem-inventory:openMenu', function(payload)
    uiOpen = true
    SetNuiFocus(true, true)
    SendNUIMessage({
        type = 'inv:open',
        tab = payload.tab or 'inventory',
        shopName = payload.shopName or '24/7 Market',
        inventory = payload.inventory,
        shop = payload.shop,
        balances = payload.balances,
    })
end)

RegisterNetEvent('vicem-inventory:sync', function(payload)
    SendNUIMessage({
        type = 'inv:sync',
        inventory = payload.inventory,
        balances = payload.balances,
    })
end)

RegisterNetEvent('vicem-inventory:actionResult', function(res)
    SendNUIMessage({
        type = 'inv:toast',
        ok = res.ok == true,
        message = res.message or '',
    })
end)

RegisterNetEvent('vicem-inventory:itemUsed', function(item)
    local ped = PlayerPedId()
    local effect = item and item.effect
    if effect == 'bandage' or effect == 'food' then
        local hp = safeCall(GetEntityHealth, ped) or 100
        local boost = (effect == 'bandage') and 25 or 15
        safeCall(SetEntityHealth, ped, math.min(200, hp + boost))
    elseif effect == 'medkit' then
        safeCall(SetEntityHealth, ped, 200)
    elseif effect == 'repair' then
        local veh = safeCall(GetVehiclePedIsIn, ped, false)
        if veh and veh ~= 0 then
            safeCall(SetVehicleFixed, veh)
            safeCall(SetVehicleEngineHealth, veh, 1000.0)
        end
    elseif effect == 'lockpick' then
        local veh = safeCall(GetVehiclePedIsIn, ped, false)
        if veh and veh ~= 0 then
            safeCall(SetVehicleDoorsLocked, veh, 1)
        end
    end
    TriggerEvent('vicem-core:toast', 'Used ' .. (item and item.label or 'item'), 'ok')
end)

RegisterNUICallback('inv:close', function(_, cb)
    closeUi()
    cb({ ok = true })
end)

RegisterNUICallback('inv:use', function(data, cb)
    if data and data.id then
        TriggerServerEvent('vicem-inventory:useItem', data.id)
    end
    cb({ ok = true })
end)

RegisterNUICallback('inv:give', function(data, cb)
    if data and data.id then
        TriggerServerEvent('vicem-inventory:giveItem', data.id, data.targetId, data.count or 1)
    end
    cb({ ok = true })
end)

RegisterNUICallback('inv:drop', function(data, cb)
    if data and data.id then
        TriggerServerEvent('vicem-inventory:dropItem', data.id, data.count or 1)
    end
    cb({ ok = true })
end)

RegisterNUICallback('inv:buy', function(data, cb)
    if data and data.id then
        TriggerServerEvent('vicem-inventory:buyItem', data.id, data.count or 1, data.payment or 'cash')
    end
    cb({ ok = true })
end)

-- Commands & Keybinds
RegisterCommand('inv', function()
    if uiOpen then closeUi() else openUi('inventory') end
end, false)

RegisterCommand('shop', function()
    local nearest = findNearestShop()
    openUi('shop', nearest and nearest.name or '24/7 Market')
end, false)

RegisterCommand('vicem_inventory_toggle', function()
    if uiOpen then closeUi() else openUi('inventory') end
end, false)

RegisterCommand('vicem_shop_interact', function()
    if uiOpen then return end
    local nearest, dist = findNearestShop()
    if nearest and dist <= Config.InteractDistance then
        openUi('shop', nearest.name)
    end
end, false)

if type(RegisterKeyMapping) == 'function' then
    RegisterKeyMapping('vicem_inventory_toggle', 'Open ViceM Inventory', 'keyboard', 'I')
    RegisterKeyMapping('vicem_shop_interact', 'Open 24/7 Shop (near store)', 'keyboard', 'E')
end

-- Create GTA VI map blips for 24/7 shops
CreateThread(function()
    for _, s in ipairs(Config.Shops) do
        local blip = safeCall(BlipAddForCoords, 0x811F9939, s.x + 0.0, s.y + 0.0, s.z + 0.0)
        if blip then shopBlips[#shopBlips + 1] = blip end
    end
end)

AddEventHandler('onResourceStop', function(resName)
    if resName ~= GetCurrentResourceName() then return end
    if uiOpen then SetNuiFocus(false, false) end
    if Citizen and type(Citizen.PointerValueIntInitialized) == 'function' then
        for _, h in ipairs(shopBlips) do
            safeCall(RemoveBlip, Citizen.PointerValueIntInitialized(h))
        end
    end
end)
