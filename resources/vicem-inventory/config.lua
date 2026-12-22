-- vicem-inventory configuration
-- Opens with I or /inv (Inventory), /shop (24/7 Store), or E near any shop below.
-- Paste custom shop coordinates easily from /savepos shop (saved_positions.json).

Config = {}

Config.MaxWeight = 30.0 -- kg
Config.MaxSlots = 20
Config.InteractDistance = 6.0

Config.Shops = {
    {
        id = 'vice_beach_247',
        name = 'Vice Beach 24/7',
        district = 'Ocean Beach · Convenience',
        x = -2284.0,
        y = -5924.0,
        z = 2.9,
    },
    {
        id = 'sahara_247',
        name = 'Sahara Plaza 24/7',
        district = 'Sahara District · Market',
        x = -384.5,
        y = 482.5,
        z = 5.2,
    },
}

Config.Items = {
    water = {
        id = 'water',
        label = 'Vice Spring Water',
        category = 'Consumable',
        weight = 0.5,
        price = 15,
        usable = true,
        effect = 'hydrate',
        description = 'Chilled mineral water. Restores stamina and refreshes thirst.',
    },
    burger = {
        id = 'burger',
        label = 'Leonida Smash Burger',
        category = 'Consumable',
        weight = 0.6,
        price = 25,
        usable = true,
        effect = 'food',
        description = 'Double patty street burger. Restores hunger and +15 HP.',
    },
    repair_kit = {
        id = 'repair_kit',
        label = 'Mechanic Repair Kit',
        category = 'Tool',
        weight = 3.5,
        price = 450,
        usable = true,
        effect = 'repair',
        description = 'Compact roadside toolkit. Repairs your current or nearest vehicle.',
    },
    bandage = {
        id = 'bandage',
        label = 'Sterile Bandage',
        category = 'Medical',
        weight = 0.3,
        price = 75,
        usable = true,
        effect = 'bandage',
        description = 'Medical wrap that stops bleeding and restores +25 HP.',
    },
    medkit = {
        id = 'medkit',
        label = 'Tactical Medkit',
        category = 'Medical',
        weight = 1.8,
        price = 320,
        usable = true,
        effect = 'medkit',
        description = 'Full trauma kit. Restores player health to 100%.',
    },
    lockpick = {
        id = 'lockpick',
        label = 'Titanium Lockpick',
        category = 'Utility',
        weight = 0.4,
        price = 180,
        usable = true,
        effect = 'lockpick',
        description = 'Precision tension tool for unlocking nearby vehicle doors.',
    },
}

-- Ordered list for shop display
Config.ShopCatalog = { 'water', 'burger', 'bandage', 'medkit', 'repair_kit', 'lockpick' }

-- Starter items granted once when a player creates their inventory
Config.StarterItems = {
    water = 2,
    burger = 2,
    bandage = 2,
    repair_kit = 1,
}
