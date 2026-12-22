-- vicem-garage configuration
-- Paste new garage coordinates easily from /savepos <name> (saved_positions.json).
-- GTA VI uses 64-bit model keys (verified from VI:MP SDK / vimp-derby).

Config = {}

Config.InteractDistance = 8.0

Config.Garages = {
    {
        id = 'vice_beach',
        name = 'Vice Beach Garage',
        district = 'Ocean Beach · Default Spawn',
        x = -2278.5,
        y = -5931.0,
        z = 2.9,
        spawn = { x = -2272.0, y = -5926.5, z = 2.9, heading = 1.5708 },
    },
    {
        id = 'sahara_hub',
        name = 'Sahara Marina Garage',
        district = 'Sahara District',
        x = -377.9,
        y = 477.1,
        z = 5.2,
        spawn = { x = -371.5, y = 477.1, z = 5.2, heading = 0.0 },
    },
}

-- Default starter vehicles given to every player.
-- Update modelKey with any 64-bit GTA VI vehicle model key from vimp-trainer/data/vehicles.lua.
Config.StarterVehicles = {
    {
        id = 'buggy_01',
        label = 'Dominator Buggy',
        category = 'Off-Road',
        plate = 'VICEM01',
        modelKey = 0x10B562DEC1E138AA,
        fuel = 94,
        engine = 100,
        stored = true,
    },
    {
        id = 'coupe_02',
        label = 'Vice GT Coupe',
        category = 'Sports',
        plate = 'LEONIDA',
        modelKey = 0x10B562DEC1E138AA,
        fuel = 82,
        engine = 96,
        stored = true,
    },
    {
        id = 'cruiser_03',
        label = 'Ocean Boulevard Cruiser',
        category = 'Classic',
        plate = 'MIAMI86',
        modelKey = 0x10B562DEC1E138AA,
        fuel = 76,
        engine = 91,
        stored = true,
    },
    {
        id = 'muscle_04',
        label = 'Starfish V8 Interceptor',
        category = 'Muscle',
        plate = 'VICE6RP',
        modelKey = 0x10B562DEC1E138AA,
        fuel = 100,
        engine = 100,
        stored = false,
    },
}
