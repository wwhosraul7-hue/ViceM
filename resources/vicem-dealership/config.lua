-- vicem-dealership configuration
-- Works both via /dealership from anywhere AND by pressing E near any showroom below.
-- Paste custom showroom coordinates easily from /savepos dealership (saved_positions.json).
-- GTA VI uses 64-bit model keys (verified from VI:MP SDK / vimp-derby).

Config = {}

Config.InteractDistance = 8.0
Config.TestDriveSeconds = 30

Config.Showrooms = {
    {
        id = 'ocean_beach_motors',
        name = 'Ocean Beach Motors',
        district = 'Vice Beach · Luxury Showroom',
        x = -2266.0,
        y = -5918.5,
        z = 2.9,
        testDriveSpawn = { x = -2259.0, y = -5914.0, z = 2.9, heading = 1.5708 },
    },
    {
        id = 'sahara_exotics',
        name = 'Sahara Exotics',
        district = 'Sahara District · Performance',
        x = -368.5,
        y = 486.0,
        z = 5.2,
        testDriveSpawn = { x = -362.0, y = 486.0, z = 5.2, heading = 0.0 },
    },
}

Config.Categories = { 'All', 'Super', 'Sports', 'Muscle', 'SUV', 'Bikes' }

-- Update modelKey with any 64-bit GTA VI vehicle model key from vimp-trainer/data/vehicles.lua.
Config.Vehicles = {
    {
        id = 'cheetah_vi',
        label = 'Cheetah VI Corsa',
        brand = 'Grotti',
        category = 'Super',
        price = 145000,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Flagship',
        stats = { speed = 96, accel = 94, handling = 91 },
    },
    {
        id = 'infernus_apex',
        label = 'Infernus Apex GT',
        brand = 'Pegassi',
        category = 'Super',
        price = 128000,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'New',
        stats = { speed = 94, accel = 92, handling = 88 },
    },
    {
        id = 'banshee_coast',
        label = 'Banshee Coastline',
        brand = 'Bravado',
        category = 'Sports',
        price = 68500,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Popular',
        stats = { speed = 88, accel = 85, handling = 86 },
    },
    {
        id = 'comet_vice',
        label = 'Comet Vice S2',
        brand = 'Pfister',
        category = 'Sports',
        price = 79000,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Featured',
        stats = { speed = 89, accel = 88, handling = 93 },
    },
    {
        id = 'gauntlet_keys',
        label = 'Gauntlet Keys V8',
        brand = 'Bravado',
        category = 'Muscle',
        price = 42000,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Classic',
        stats = { speed = 82, accel = 86, handling = 74 },
    },
    {
        id = 'dominator_leonida',
        label = 'Dominator Leonida',
        brand = 'Vapid',
        category = 'Muscle',
        price = 36500,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Street',
        stats = { speed = 80, accel = 83, handling = 76 },
    },
    {
        id = 'toros_palm',
        label = 'Toros Palm Edition',
        brand = 'Pegassi',
        category = 'SUV',
        price = 64000,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Luxury',
        stats = { speed = 81, accel = 79, handling = 82 },
    },
    {
        id = 'rebla_marina',
        label = 'Rebla Marina GTS',
        brand = 'Ubermacht',
        category = 'SUV',
        price = 48500,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Daily',
        stats = { speed = 77, accel = 75, handling = 84 },
    },
    {
        id = 'bati_sunset',
        label = 'Bati 901 Sunset RR',
        brand = 'Pegassi',
        category = 'Bikes',
        price = 29500,
        modelKey = 0x10B562DEC1E138AA,
        tag = 'Agile',
        stats = { speed = 91, accel = 95, handling = 90 },
    },
}
