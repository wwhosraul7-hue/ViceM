-- A publication accepts one viewer at a time. Only signalling goes through game events.
-- Bind replies to the issuing command even before the client learns the stream ID.
local calls, cooldown, serial = {}, {}, 0

local function valid(n, max)
    return type(n) == 'number' and math.tointeger(n) and n >= 1 and n <= max
end

local function reject(player, request, reason)
    TriggerClientEvent('gameview:end', player, 0, reason, request)
end

local function turnFor(player)
    local ok, turn = pcall(Config.GetTurn, player)
    if not ok or type(turn) ~= 'table' or type(turn.urls) ~= 'table' or #turn.urls < 1
       or type(turn.username) ~= 'string' or turn.username == ''
       or type(turn.credential) ~= 'string' or turn.credential == '' then return end
    for _, url in ipairs(turn.urls) do
        if type(url) ~= 'string' or not url:match('^turns?:%S+$') then return end
    end
    -- Never forward additional fields from the credential provider.
    return { urls = turn.urls, username = turn.username, credential = turn.credential }
end

local function publish(sender, audience, request)
    serial = serial + 1
    local c = { id = serial, sender = sender, audience = audience, request = request, phase = 'waiting' }
    calls[sender] = c
    TriggerClientEvent('gameview:published', sender, c.id, request)
    return c
end

local function finish(c, reason, keepPublic)
    if not c or calls[c.sender] ~= c then return end
    calls[c.sender] = nil
    if c.viewer then
        calls[c.viewer] = nil
        TriggerClientEvent('gameview:end', c.viewer, c.id, reason, c.watchRequest)
    end
    if keepPublic and c.audience == 0 then
        -- A fresh stream ID also isolates delayed SDP and timeouts from the previous viewer.
        publish(c.sender, 0, c.request)
    else
        TriggerClientEvent('gameview:end', c.sender, c.id, reason, c.request)
    end
end

RegisterNetEvent('gameview:invite', function(viewer, request)
    local sender, now = tonumber(source), GetGameTimer()
    if not valid(sender, 64999) or not valid(request, 0x7fffffff) then return end
    if calls[sender] or now < (cooldown[sender] or 0) then
        return reject(sender, request, 'Already streaming or sharing too frequently.')
    end
    if viewer ~= 0 and (not valid(viewer, 64999) or sender == viewer or calls[viewer] or not GetPlayerName(viewer)) then
        return reject(sender, request, 'Viewer unavailable.')
    end
    if not turnFor(sender) then return reject(sender, request, 'Sharing requires a configured TURN relay.') end
    cooldown[sender] = now + Config.InviteCooldownMs
    local c = publish(sender, math.tointeger(viewer), request)
    if viewer == 0 then return end
    TriggerClientEvent('gameview:invited', c.audience, c.id, sender)
    TriggerClientEvent('chat:addMessage', c.audience,
        ('Player %d is sharing video. /viewwatch %d to watch.'):format(sender, sender))
    SetTimeout(Config.InviteTimeoutMs, function()
        if c.phase == 'waiting' then finish(c, 'Invitation expired.') end
    end)
end)

RegisterNetEvent('gameview:watch', function(sender, request)
    local viewer = tonumber(source)
    if not valid(viewer, 64999) or not valid(request, 0x7fffffff) then return end
    local c = valid(sender, 64999) and calls[sender]
    if calls[viewer] or not c or c.sender ~= sender or c.phase ~= 'waiting'
       or (c.audience ~= 0 and c.audience ~= viewer) then
        return reject(viewer, request, 'Stream unavailable.')
    end
    local tx, rx = turnFor(c.sender), turnFor(viewer)
    if not tx or not rx then return reject(viewer, request, 'TURN relay unavailable.') end
    c.viewer, c.watchRequest, c.phase = viewer, request, 'offer'
    calls[viewer] = c
    TriggerClientEvent('gameview:ready', viewer, c.id, c.sender, 'watch', request, rx)
    TriggerClientEvent('gameview:ready', c.sender, c.id, viewer, 'publish', c.request, tx)
    SetTimeout(20000, function()
        if c.phase ~= 'connected' then finish(c, 'Connection timed out.', true) end
    end)
end)

-- Reject direct candidates on the server as well as in the receiving browser.
-- Only the relay address is needed. The example uses zeroes in other address fields.
local function relayVideo(sdp, offer)
    if type(sdp) ~= 'string' or #sdp > 32768 or not sdp:match('^v=0\r?\n') then return false end
    local video, relay, direction = false, false, false
    for line in sdp:lower():gmatch('[^\r\n]+') do
        if line:match('^m=') then
            if video or not line:match('^m=video ') then return false end
            video = true
        elseif line == 'a=sendonly' or line == 'a=recvonly' or line == 'a=sendrecv' or line == 'a=inactive' then
            if direction or line ~= (offer and 'a=sendonly' or 'a=recvonly') then return false end
            direction = true
        elseif line:match('^a=candidate:') then
            if not line:match('^a=candidate:%S+ %d+ %S+ %d+ %S+ %d+ typ relay%f[%s%z]') then return false end
            for addr in line:gmatch('%sraddr%s+(%S+)') do if addr ~= '0.0.0.0' then return false end end
            for port in line:gmatch('%srport%s+(%S+)') do if port ~= '0' then return false end end
            relay = true
        elseif line:match('^a=remote%-candidates:') then
            return false
        elseif line:match('^o=') or line:match('^c=') or line:match('^a=rtcp:') then
            if not line:match('in ip4 0%.0%.0%.0$') then return false end
        end
    end
    return video and relay and direction
end

RegisterNetEvent('gameview:signal', function(id, kind, sdp)
    local player = tonumber(source)
    local c = calls[player]
    if not c or c.id ~= id or c.phase ~= kind then return end
    local offer = kind == 'offer' and player == c.sender
    if not offer and not (kind == 'answer' and player == c.viewer) then return end
    if not relayVideo(sdp, offer) then
        return finish(c, 'Expected one relay-only video stream.', not offer)
    end
    c.phase = offer and 'answer' or 'connected'
    TriggerLatentClientEvent('gameview:signal', offer and c.viewer or c.sender, 0, id, kind, sdp)
end)

RegisterNetEvent('gameview:stop', function(id, request)
    local player = tonumber(source)
    local c = calls[player]
    if not c then return end
    if player == c.sender and request == c.request then
        finish(c, 'Stream closed.')
    elseif player == c.viewer and request == c.watchRequest and (id == 0 or id == c.id) then
        finish(c, 'Viewer left.', true)
    end
end)

AddEventHandler('playerDropped', function()
    local player = tonumber(source)
    cooldown[player] = nil
    local c = calls[player]
    if c then finish(c, 'Player left.', c.viewer == player) end
    for _, waiting in pairs(calls) do
        if waiting.phase == 'waiting' and waiting.audience == player then finish(waiting, 'Player left.') end
    end
end)
