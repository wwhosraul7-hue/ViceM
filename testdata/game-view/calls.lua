-- Run the example's actual Lua handlers. Hold server replies in a queue so a
-- command can race a notification that is already on its way to the client.
local function loadResource(file, host)
    local handlers = {}
    host.RegisterNetEvent = function(name, fn) handlers[name] = fn end
    host.AddEventHandler = host.RegisterNetEvent
    host.print = function() end
    local env = setmetatable(host, { __index = _G })
    assert(loadfile('examples/game-view/' .. file, 't', env))()
    return handlers
end

local function fixture(noRelay)
    local f = { now = 100000, sent = 0 }
    local queue = {}
    local function enqueue(name, target, ...)
        if name == 'chat:addMessage' then return end
        assert(f[target], 'invalid target')
        queue[#queue + 1] = { name = name, target = target, args = table.pack(...) }
    end
    local host = {
        Config = { InviteCooldownMs = 10000, InviteTimeoutMs = 30000, GetTurn = function(player)
            if noRelay then return nil end
            return { urls = { 'turn:relay.example.invalid' }, username = 'user' .. player, credential = 'test' }
        end },
        TriggerClientEvent = enqueue,
        TriggerLatentClientEvent = function(name, target, rate, ...) enqueue(name, target, ...) end,
        GetGameTimer = function() return f.now end,
        GetPlayers = function() return { '1', '2', '3' } end,
        GetPlayerName = function(id)
            assert(id >= 1 and id <= 0xffff, 'player ID outside the host range')
            return f[id] and 'Player' .. id
        end,
        SetTimeout = function() end,
    }
    local server = loadResource('server.lua', host)
    function f.send(id, name, ...)
        f.sent = f.sent + 1
        host.source = id
        server[name](...)
        host.source = nil
    end
    function f.deliver()
        while #queue > 0 do
            local msg = table.remove(queue, 1)
            f[msg.target].events[msg.name](table.unpack(msg.args, 1, msg.args.n))
        end
    end
    for id = 1, 3 do
        local p = { commands = {}, callbacks = {}, messages = {} }
        f[id] = p
        p.events = loadResource('client.lua', {
            RegisterCommand = function(name, fn) p.commands[name] = fn end,
            RegisterNUICallback = function(name, fn) p.callbacks[name] = fn end,
            TriggerServerEvent = function(name, ...) f.send(id, name, ...) end,
            TriggerLatentServerEvent = function(name, rate, ...) f.send(id, name, ...) end,
            SendNUIMessage = function(msg)
                p.messages[#p.messages + 1] = msg
                p.last = msg
            end,
            GetCurrentResourceName = function() return 'game-view' end,
        })
        function p.run(name, arg)
            p.commands[name](0, arg and { tostring(arg) } or {})
        end
        function p.received(kind)
            for _, msg in ipairs(p.messages) do
                if msg.type == kind then return true end
            end
            return false
        end
        function p.signal(kind, sdp)
            local ack
            p.callbacks.viewSignal({ kind = kind, sdp = sdp, id = p.last.id }, function(reply) ack = reply end)
            return assert(ack, 'missing NUI reply').ok
        end
    end
    return f
end

local function connected(viewer)
    local f = fixture()
    f[1].run('viewshare', viewer)
    f.deliver()
    assert(not f[2].received('watch'), 'an invitation alone must not start viewing')
    if viewer then
        f[3].run('viewwatch', 1)
        f.deliver()
        assert(not f[3].received('watch'), 'private stream visible to another viewer')
    end
    f[2].run('viewwatch', 1)
    f.deliver()
    local publisher, watcher = f[1].last, f[2].last
    assert(publisher.type == 'publish' and watcher.type == 'watch' and publisher.id == watcher.id)
    assert(not f[2].received('publish'), 'viewer published their own game')
    assert(publisher.turn.username == 'user1' and watcher.turn.username == 'user2')
    return f
end

local video = 'v=0\r\nm=video 9 UDP/TLS/RTP/SAVPF 96\r\n'
local candidate = 'a=candidate:1 1 udp 123 192.0.2.1 50000 typ '
local relay = candidate .. 'relay raddr 0.0.0.0 rport 0\r\n'
do
    local f = connected(2)
    local sent = f.sent
    assert(f[1].signal('offer', string.rep('x', 32769)) == false and f.sent == sent)
    assert(f[1].signal('offer', video .. 'a=sendonly\r\n' .. relay))
    f.deliver()
    assert(f[2].last.kind == 'offer')
    assert(f[2].signal('answer', video .. 'a=recvonly\r\n' .. relay))
    f.deliver()
    assert(f[1].last.kind == 'answer')
    f[2].run('viewstop')
    f.deliver()
    assert(f[1].last.type == 'stop' and f[2].last.type == 'stop')
end

do
    local f = connected()
    f.send(1, 'gameview:signal', f[1].last.id, 'offer', video .. 'a=sendonly\r\n' .. relay .. candidate .. 'host\r\n')
    f.deliver()
    assert(not f[2].received('signal'), 'host address reached viewer')
end

for _, bad in ipairs({
    relay:gsub('0%.0%.0%.0', '192.0.2.99'),
    relay .. 'c=IN IP4 192.0.2.99\r\n',
    relay .. 'a=remote-candidates:1 192.0.2.99 50123\r\n',
    relay .. 'm=audio 9 UDP/TLS/RTP/SAVPF 0\r\n',
}) do
    local f = connected()
    f.send(1, 'gameview:signal', f[1].last.id, 'offer', video .. 'a=sendonly\r\n' .. bad)
    f.deliver()
    assert(not f[2].received('signal'), 'unsafe or unexpected SDP reached the viewer')
end

do
    local f = connected()
    local old = f[1].last.id
    f[2].run('viewstop')
    f.deliver()
    f[3].run('viewwatch', 1)
    f.deliver()
    assert(f[1].last.type == 'publish' and f[1].last.peer == 3 and f[1].last.id ~= old)
    assert(f[3].last.type == 'watch', 'the next viewer should not need publisher approval')
    f.send(1, 'gameview:signal', old, 'offer', video .. 'a=sendonly\r\n' .. relay)
    f.deliver()
    assert(not f[3].received('signal'), 'old viewer signalling crossed sessions')
    f[1].run('viewstop')
    f.deliver()
    assert(f[3].last.type == 'stop')
end

do
    local f = connected()
    local old = f[1].last.id
    assert(f[1].signal('offer', video .. 'a=sendonly\r\n' .. relay))
    f.deliver()
    f.send(2, 'gameview:signal', old, 'answer', video .. 'a=recvonly\r\n' .. candidate .. 'host\r\n')
    f.deliver()
    assert(f[2].last.type == 'stop' and not f[1].received('signal'))
    f[3].run('viewwatch', 1)
    f.deliver()
    assert(f[3].last.type == 'watch' and f[3].last.id ~= old, 'bad answer ended a public stream')
end

do
    local f = fixture()
    f[1].run('viewshare', 65536)
    assert(f.sent == 0, 'client sent an out-of-range viewer ID')
    f.send(1, 'gameview:invite', 65536, 1)
    f.deliver()
end

do
    local f = fixture()
    f[1].run('viewshare', 2)
    f[1].run('viewstop')
    f[1].run('viewshare', 3)
    f.deliver()
    f[3].run('viewwatch', 1)
    f.deliver()
    assert(not f[1].received('publish') and not f[3].received('watch'), 'cooldown bypassed')
end

do
    local f = fixture()
    f[1].run('viewshare', 2)
    f[1].run('viewstop')
    f.now = f.now + 11000 -- Past the cooldown, with the old replies still queued.
    f[1].run('viewshare', 3)
    f.deliver()
    f[3].run('viewwatch', 1)
    f.deliver()
    assert(f[1].last.type == 'publish' and f[1].last.peer == 3, 'old reply cleared a new stream')
end

do
    local f = fixture()
    f[1].run('viewshare', 2)
    f[2].run('viewwatch', 1)
    f[1].run('viewstop') -- The server has accepted the viewer, but the sender still has no ID.
    f.deliver()
    assert(not f[1].received('publish'), 'cancelled sender started sharing')
    assert(f[2].last.type == 'stop', 'viewer stayed busy after the publisher cancelled')
end

do
    local f = fixture(true)
    f[1].run('viewshare', 2)
    f.deliver()
    f[2].run('viewwatch', 1)
    f.deliver()
    assert(not f[1].received('publish') and not f[2].received('watch'), 'sharing started without a TURN server')
end

print('game_view_calls_test: all checks passed')
