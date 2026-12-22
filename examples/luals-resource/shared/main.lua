-- A shared script must not depend on client-only or server-only globals.
CreateThread(function()
    Wait(0)
    print(('[%s] common script ready'):format(GetCurrentResourceName()))
end)
