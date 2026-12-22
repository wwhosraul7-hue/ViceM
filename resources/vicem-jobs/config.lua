-- vicem-jobs configuration
-- Default routes start near Vice Beach (-2283.9, -5936.5, 2.9).
-- Capture your own GTA VI routes with /savepos <name> and paste them here!

Config = {}

Config.CheckpointRadius = 10.0

Config.Jobs = {
    courier = {
        label = 'Vice Courier',
        payoutMin = 280,
        payoutMax = 450,
        stops = {
            { name = 'Ocean Beach Kiosk',     x = -2245.0, y = -5910.0, z = 3.0 },
            { name = 'Boardwalk Café',        x = -2190.5, y = -5875.0, z = 3.2 },
            { name = 'Vice Marina Dropoff',   x = -2315.0, y = -5840.0, z = 3.0 },
            { name = 'Palm Strip Boutique',   x = -2260.0, y = -5985.0, z = 3.1 },
        },
    },
    taxi = {
        label = 'Vice Cab Co.',
        payoutMin = 350,
        payoutMax = 580,
        stops = {
            { name = 'Beachfront Hotel',      x = -2230.0, y = -5955.0, z = 3.0 },
            { name = 'Sunset Pier Pickup',    x = -2340.0, y = -5920.0, z = 2.9 },
            { name = 'Downtown Palms',        x = -2160.0, y = -5960.0, z = 3.3 },
            { name = 'Sahara Marina',         x = -377.9,  y = 477.1,   z = 5.2 },
        },
    },
    race = {
        label = 'Street Racer',
        payoutMin = 650,
        payoutMax = 1100,
        stops = {
            { name = 'Checkpoint 1 · Ocean Straight', x = -2220.0, y = -5900.0, z = 3.0 },
            { name = 'Checkpoint 2 · Palm Apex',      x = -2140.0, y = -5850.0, z = 3.1 },
            { name = 'Checkpoint 3 · Marina Hairpin', x = -2210.0, y = -5790.0, z = 3.0 },
            { name = 'Finish Line · Vice Beach',      x = -2283.9, y = -5936.5, z = 2.9 },
        },
    },
}
