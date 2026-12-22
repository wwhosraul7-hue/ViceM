Config = {
    InviteCooldownMs = 10000,
    InviteTimeoutMs = 30000,
}

if IsDuplicityVersion() then
    -- This file is shared. Never put passwords or a TURN signing key in it.
    -- For a public service, read short-lived credentials from a server-side cache
    -- without yielding. These environment values are for private tests.
    function Config.GetTurn(player)
        local url = os.getenv('GAME_VIEW_TURN_URL')
        if not url then return nil end
        return {
            urls = { url },
            username = os.getenv('GAME_VIEW_TURN_USERNAME'),
            credential = os.getenv('GAME_VIEW_TURN_CREDENTIAL'),
        }
    end
end
