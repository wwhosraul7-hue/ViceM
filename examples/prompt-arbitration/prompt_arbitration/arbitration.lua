-- One local prompt slot for a resource's competing interactions. No network or NUI focus changes.
PromptArbiter = {}

local function finite(n)
    return type(n) == 'number' and n == n and n > -math.huge and n < math.huge
end

-- Entries have unique stable IDs. Strict order: eligible context, then highest priority, nearest
-- centre in 3D, then lowest ID. Squared distances avoid square roots and sorting every tick.
function PromptArbiter.pick(entries, pos, context)
    local kind = type(pos)
    if kind ~= 'table' and kind ~= 'vector3' then return nil end
    if not (finite(pos.x) and finite(pos.y) and finite(pos.z)) then return nil end
    local best, bestDist
    for _, p in ipairs(entries) do
        if (p.context == nil or p.context == context)
            and type(p.id) == 'string' and finite(p.priority) and finite(p.radius) and p.radius > 0
            and type(p.label) == 'string' and finite(p.x) and finite(p.y) and finite(p.z) then
            local dx, dy, dz = pos.x - p.x, pos.y - p.y, pos.z - p.z
            local d = dx * dx + dy * dy + dz * dz
            if finite(d) and d <= p.radius * p.radius and (not best or p.priority > best.priority
                or (p.priority == best.priority and (d < bestDist or (d == bestDist and p.id < best.id)))) then
                best, bestDist = p, d
            end
        end
    end
    return best
end

-- Back end functions wrap only the first-party UI prompt natives.
-- step() returns the winning entry only for a fresh press on a prompt that was already enabled last tick.
function PromptArbiter.new(ui, control)
    local handle, activeId, activeLabel, unavailable, released
    local arbiter = {}

    local function hide()
        if activeId then
            ui.enabled(handle, false)
            ui.visible(handle, false)
        end
        activeId, activeLabel, released = nil, nil, false
    end

    function arbiter.step(entries, pos, context, blocked)
        local p = not blocked and PromptArbiter.pick(entries, pos, context) or nil
        if not p then hide(); return nil end
        if activeId ~= p.id or activeLabel ~= p.label then
            hide()
            if unavailable then return nil end
            if not handle then
                local h = ui.begin()
                if not finite(h) or h == 0 or h == -1 then unavailable = true; return nil end
                local slot = ui.control(h, control)
                if not finite(slot) or slot % 1 ~= 0 or slot < 0 or slot > 3 then
                    ui.delete(h)
                    unavailable = true
                    return nil
                end
                ui.mode(h, 1)
                ui.enabled(h, false)
                ui.visible(h, false)
                ui.finish(h)
                handle = h
            end
            ui.text(handle, p.label)
            ui.visible(handle, true)
            ui.enabled(handle, true)
            activeId, activeLabel = p.id, p.label
            return nil  -- don't transfer a press on the same frame on which the winner changes
        end
        -- Don't accept a hold that began in a different prompt or while another UI owned input.
        if not released then
            released = not ui.isPressed(handle)
            return nil
        end
        if ui.justPressed(handle) then return p end
    end

    function arbiter.clear()
        hide()
        if handle then ui.delete(handle); handle = nil end
        unavailable = false
    end

    return arbiter
end
