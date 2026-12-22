-- Example only: no entity spawns, server calls, focus changes or forced input.
local prompt = PromptArbiter.new({
    begin = UiPromptRegisterBegin, control = UiPromptSetControlAction, mode = UiPromptSetStandardMode,
    enabled = UiPromptSetEnabled, visible = UiPromptSetVisible, finish = UiPromptRegisterEnd,
    text = UiPromptSetText, isPressed = UiPromptIsPressed, justPressed = UiPromptIsJustPressed, delete = UiPromptDelete,
}, GetHashKey('INPUT_ENTER'))

local entries, context

local function position()
    local ped = PlayerPedId()
    if ped == 0 or not DoesEntityExist(ped) then return nil end
    return GetEntityCoords(ped, true)
end

RegisterCommand('promptdemo', function(_, args)
    local selected = args[1] or 'arena'
    if selected == 'stop' then
        entries, context = nil, nil
        prompt.clear()
        return
    end
    if selected ~= 'arena' and selected ~= 'garage' then
        print('Usage: /promptdemo arena | garage | stop')
        return
    end
    local pos = position()
    if not pos then return end
    -- Restart around the player intentionally; no map coordinates or spawn code required.
    prompt.clear()
    entries = {
        {id='arena-a', label='Inspect Arena A', x=pos.x-2, y=pos.y, z=pos.z, radius=4, priority=10},
        {id='arena-b', label='Inspect Arena B', x=pos.x+2, y=pos.y, z=pos.z, radius=4, priority=10},
        {id='garage', label='Inspect Garage', x=pos.x, y=pos.y, z=pos.z, radius=1.5, priority=20, context='garage'},
    }
    context = selected
end, false)

CreateThread(function()
    while true do
        if entries then
            -- Do not poll action presses or display our prompt while any NUI page or Pause owns interaction.
            local blocked = IsNuiFocused() or IsPauseMenuActive()
            local action = prompt.step(entries, not blocked and position() or nil, context, blocked)
            if action then print('Prompt example selected: ' .. action.id) end
            Wait(0)
        else
            Wait(250)
        end
    end
end)

AddEventHandler('onResourceStop', function(resource)
    if resource == GetCurrentResourceName() then
        entries, context = nil, nil
        prompt.clear()  -- VI:MP also cleans up the resource's registered prompts
    end
end)
