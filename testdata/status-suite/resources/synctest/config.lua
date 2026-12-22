-- Private test fixture only. Do not enable on community or production servers.
Config = {
    suite = true,
    -- Vice City International Airport runway, approximate landmark by gtadb.org (CC BY 4.0).
    spot = { x = -2860.3, y = -273.1, z = 4.7, heading = 0.0 },
    length = 25.0,
    gap = 3.0,
    -- Enable only on a disposable world fixture; give the exact values to restore.
    suiteWorld = nil,
    -- Opt in to typed read-only D10 / D12 vehicle observations.
    suiteVehicleWitness = false,
}
