-- Run from this example directory: lua5.4 tests.lua
dofile('prompt_arbitration/arbitration.lua')
local pos = {x=0, y=0, z=0}
local a = {id='a', label='Arena A', x=-1, y=0, z=0, radius=3, priority=10}
local b = {id='b', label='Arena B', x=1, y=0, z=0, radius=3, priority=10}
local g = {id='g', label='Garage', x=0, y=1.5, z=0, radius=2, priority=20, context='garage'}
local pick = PromptArbiter.pick
assert(pick({a,b,g}, pos, 'garage') == g)  -- higher priority wins despite being farther
assert(pick({b,a,g}, pos, 'arena') == a)   -- tie is independent of enumeration order
assert(pick({a,b,g}, {x=.001,y=0,z=0}, 'arena') == b)
assert(pick({a,b,g}, {x=0,y=0,z=4}, 'garage') == nil)  -- not on another level
assert(pick({a,b,g}, {x=0/0,y=0,z=0}, 'garage') == nil)
assert(pick({a,b,g}, nil, 'garage') == nil)
assert(pick({a,b,g}, {x=4,y=0,z=0}, 'arena') == b)    -- inclusive outer edge

-- Run the actual shipped client flow with the game inputs stubbed. Fake state fails on an illegal
-- native sequence or an attempted invisible press rather than just counting calls at a model boundary.
local cmd, stop, thread
local flags = {pause=false, focused=false}
local state = {alive=false, enabled=false, visible=false, pressed=false, slot=0, polls=0, deletes=0, creates=0}
local function handle(h) assert(h == 42 and state.alive, 'native called for no live prompt') end
GetCurrentResourceName = function() return 'prompt_arbitration' end
GetHashKey = function(s) assert(s == 'INPUT_ENTER'); return 100 end
UiPromptRegisterBegin = function()
    assert(not state.alive, 'only one prompt can exist')
    state.alive, state.label = true, nil
    state.creates = state.creates + 1
    return 42
end
UiPromptSetControlAction = function(h, key) handle(h); assert(key == 100); return state.slot end
UiPromptSetStandardMode = function(h, m) handle(h); assert(m == 1) end
UiPromptSetEnabled = function(h, enabled) handle(h); state.enabled = enabled end
UiPromptSetVisible = function(h, visible) handle(h); state.visible = visible end
UiPromptSetText = function(h, label) handle(h); state.label = label end
UiPromptRegisterEnd = function(h) handle(h); assert(not state.enabled and not state.visible) end
UiPromptIsPressed = function(h)
    handle(h)
    assert(state.visible and state.enabled and not flags.pause and not flags.focused)
    return state.pressed
end
UiPromptIsJustPressed = function(h)
    handle(h)
    assert(state.visible and state.enabled and not flags.pause and not flags.focused)
    state.polls = state.polls + 1
    return state.pressed
end
UiPromptDelete = function(h) handle(h); state.alive, state.enabled, state.visible = false, false, false; state.deletes = state.deletes + 1 end
PlayerPedId = function() return 3 end
DoesEntityExist = function(h) assert(h == 3); return true end
GetEntityCoords = function(h, alive) assert(h == 3 and alive); return pos end
IsNuiFocused = function() return flags.focused end
IsPauseMenuActive = function() return flags.pause end
CreateThread = function(f) thread = coroutine.create(f) end
Wait = function(ms) coroutine.yield(ms) end
RegisterCommand = function(name, f, restricted) assert(name == 'promptdemo' and not restricted); cmd = f end
AddEventHandler = function(name, f) assert(name == 'onResourceStop'); stop = f end
local output, realPrint = {}, print
print = function(message) output[#output+1] = message end

dofile('prompt_arbitration/client.lua')
local function frame(delay)
    local ok, wait = coroutine.resume(thread)
    assert(ok, wait)
    assert(wait == delay)
end
frame(250)
assert(state.creates == 0)
cmd(nil, {'arena'})
state.pressed = true
frame(0)
assert(state.label == 'Inspect Arena A' and state.visible and state.enabled)
assert(state.polls == 0 and #output == 0)              -- not on first show
frame(0); frame(0)
assert(state.polls == 0 and #output == 0)              -- a prior hold is not a fresh press
state.pressed = false; frame(0)                       -- observe release
state.pressed = true; frame(0)
assert(output[1] == 'Prompt example selected: arena-a')
pos = {x=1, y=0, z=0}
frame(0)
assert(state.label == 'Inspect Arena B' and #output == 1) -- not on winner change
assert(state.creates == 1)
frame(0)
assert(state.polls == 1 and #output == 1)              -- the same hold cannot reach arena B

flags.focused = true; frame(0)
assert(not state.visible and not state.enabled and state.polls == 1)
flags.focused = false; flags.pause = true; frame(0)
assert(not state.visible and state.polls == 1)
flags.pause = false; frame(0)
assert(state.visible and state.polls == 1)             -- input not inherited on resume
frame(0); assert(state.polls == 1 and #output == 1)     -- still physically held
state.pressed = false; frame(0)
state.pressed = true; frame(0)
assert(output[2] == 'Prompt example selected: arena-b')

cmd(nil, {'garage'}); frame(0)
assert(state.label == 'Inspect Garage' and state.creates == 2 and state.deletes == 1)
stop('some_other_resource')
assert(state.alive)
stop('prompt_arbitration')
stop('prompt_arbitration')
assert(not state.alive and state.deletes == 2)
frame(250)

state.slot = 4
cmd(nil, {'arena'}); frame(0); frame(0)
assert(not state.alive and state.creates == 3 and state.deletes == 3) -- no partial prompt/retry storm
cmd(nil, {'stop'})
frame(250)
assert(state.deletes == 3)

print = realPrint
print('Native prompt example: chooser, NUI/pause, input handoff, refusal and cleanup PASS')
