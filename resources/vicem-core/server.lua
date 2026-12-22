-- vicem-core: Zero-MySQL persistent RP Economy (Cash, Bank, Job) + HUD sync.
-- Saves automatically to both VI:MP KVP (SQLite) and accounts.json for Web Admin visibility.

local RES = GetCurrentResourceName()
local FILE = 'accounts.json'
local STARTING_CASH = 1500
local STARTING_BANK = 8500
local Accounts = {}

local function loadAccounts()
    local raw = LoadResourceFile(RES, FILE)
    if raw and raw ~= '' then
        local ok, parsed = pcall(json.decode, raw)
        if ok and type(parsed) == 'table' then
            Accounts = parsed
            return
        end
    end
    Accounts = {}
end

local function saveAccounts()
    SaveResourceFile(RES, FILE, json.encode(Accounts), -1)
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

local function ensureAccount(src)
    local key = getPlayerKey(src)
    local acc = Accounts[key]
    if not acc then
        -- Fallback check in KVP if accounts.json was cleared
        local kvp = GetResourceKvpString('vicem_acc:' .. key)
        if kvp and kvp ~= '' then
            local ok, decoded = pcall(json.decode, kvp)
            if ok and type(decoded) == 'table' then
                acc = decoded
            end
        end
    end
    if not acc then
        acc = {
            name = GetPlayerName(src) or ('Player #' .. tostring(src)),
            cash = STARTING_CASH,
            bank = STARTING_BANK,
            job = 'Unemployed',
        }
    else
        acc.name = GetPlayerName(src) or acc.name
    end
    Accounts[key] = acc
    SetResourceKvp('vicem_acc:' .. key, json.encode(acc))
    saveAccounts()
    return acc, key
end

local function syncHud(src)
    if not DoesPlayerExist(src) then return end
    local acc = ensureAccount(src)
    TriggerClientEvent('vicem-core:updateHud', src, {
        cash = acc.cash,
        bank = acc.bank,
        job = acc.job,
        playerId = src,
        playerName = acc.name,
    })
end

function GetPlayerAccount(src)
    return ensureAccount(src)
end

function GetBalance(src, accountType)
    local acc = ensureAccount(src)
    if accountType == 'cash' then return acc.cash end
    if accountType == 'bank' then return acc.bank end
    return { cash = acc.cash, bank = acc.bank }
end

function AddMoney(src, accountType, amount, reason)
    amount = math.floor(tonumber(amount) or 0)
    if amount <= 0 then return false end
    local acc, key = ensureAccount(src)
    local field = (accountType == 'cash') and 'cash' or 'bank'
    acc[field] = acc[field] + amount
    SetResourceKvp('vicem_acc:' .. key, json.encode(acc))
    saveAccounts()
    syncHud(src)
    if reason and reason ~= '' then
        TriggerClientEvent('vicem-core:toast', src, string.format('+$%d (%s)', amount, reason), 'ok')
    end
    return true
end

function RemoveMoney(src, accountType, amount, reason)
    amount = math.floor(tonumber(amount) or 0)
    if amount <= 0 then return false end
    local acc, key = ensureAccount(src)
    local field = (accountType == 'cash') and 'cash' or 'bank'
    if acc[field] < amount then return false end
    acc[field] = acc[field] - amount
    SetResourceKvp('vicem_acc:' .. key, json.encode(acc))
    saveAccounts()
    syncHud(src)
    if reason and reason ~= '' then
        TriggerClientEvent('vicem-core:toast', src, string.format('-$%d (%s)', amount, reason), 'warn')
    end
    return true
end

function TransferMoney(fromSrc, toSrc, amount)
    amount = math.floor(tonumber(amount) or 0)
    toSrc = tonumber(toSrc)
    if amount <= 0 or not toSrc or not DoesPlayerExist(toSrc) or fromSrc == toSrc then
        return false, 'Invalid target player or amount'
    end
    if not RemoveMoney(fromSrc, 'bank', amount, 'Bank transfer to #' .. tostring(toSrc)) then
        return false, 'Insufficient bank balance'
    end
    AddMoney(toSrc, 'bank', amount, 'Bank transfer from ' .. (GetPlayerName(fromSrc) or ('#' .. tostring(fromSrc))))
    return true, 'Transfer sent'
end

function SetJob(src, jobName)
    local acc, key = ensureAccount(src)
    acc.job = tostring(jobName or 'Unemployed')
    SetResourceKvp('vicem_acc:' .. key, json.encode(acc))
    saveAccounts()
    syncHud(src)
    return true
end

function GetJob(src)
    local acc = ensureAccount(src)
    return acc.job
end

exports('GetPlayerAccount', GetPlayerAccount)
exports('GetBalance', GetBalance)
exports('AddMoney', AddMoney)
exports('RemoveMoney', RemoveMoney)
exports('TransferMoney', TransferMoney)
exports('SetJob', SetJob)
exports('GetJob', GetJob)

RegisterNetEvent('vicem-core:requestSync', function()
    syncHud(source)
end)

RegisterCommand('balance', function(src)
    if src == 0 then return end
    local acc = ensureAccount(src)
    TriggerClientEvent('chat:addMessage', src, {
        args = { 'ViceM Bank', string.format('Cash: $%d | Bank: $%d | Job: %s', acc.cash, acc.bank, acc.job) }
    })
end, false)

RegisterCommand('givemoney', function(src, args)
    local target = tonumber(args[1]) or src
    local amount = tonumber(args[2]) or 1000
    if target == 0 or not DoesPlayerExist(target) then return end
    AddMoney(target, 'bank', amount, 'Admin Grant')
end, false)

loadAccounts()
