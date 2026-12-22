-- vicem-jobs server: manages /job <courier|taxi|race|leave> and pays via vicem-core.

local ActiveJobs = {}

local function chat(src, text)
    TriggerClientEvent('chat:addMessage', src, { args = { 'ViceM Jobs', text } })
end

RegisterCommand('job', function(src, args)
    if src == 0 then return end
    local sub = (args[1] or ''):lower()

    if sub == 'leave' or sub == 'off' or sub == 'stop' then
        ActiveJobs[src] = nil
        pcall(function() exports['vicem-core']:SetJob(src, 'Unemployed') end)
        TriggerClientEvent('vicem-jobs:stop', src)
        chat(src, 'You are now off duty.')
        return
    end

    local jobDef = Config.Jobs[sub]
    if not jobDef then
        chat(src, 'Available jobs: /job courier | /job taxi | /job race | /job leave')
        return
    end

    ActiveJobs[src] = sub
    pcall(function() exports['vicem-core']:SetJob(src, jobDef.label) end)
    TriggerClientEvent('vicem-jobs:start', src, sub)
    chat(src, ('Started %s! Follow your GPS waypoint to each checkpoint.'):format(jobDef.label))
end, false)

RegisterNetEvent('vicem-jobs:completeStop', function(jobKey, stopName)
    local src = source
    if ActiveJobs[src] ~= jobKey then return end
    local jobDef = Config.Jobs[jobKey]
    if not jobDef then return end

    local payout = math.random(jobDef.payoutMin, jobDef.payoutMax)
    local paid = false
    pcall(function()
        paid = exports['vicem-core']:AddMoney(src, 'bank', payout, jobDef.label .. ' · ' .. tostring(stopName))
    end)
    if not paid then
        chat(src, ('Completed %s (+$%d)'):format(tostring(stopName), payout))
    end
end)

AddEventHandler('playerDropped', function()
    ActiveJobs[source] = nil
end)
