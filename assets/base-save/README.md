# Base save

The save slot VI:MP's freeroam starts from (`vimp play`, cli/src/main.rs `put_base_save`): one story save past the
prologue, for game version 1.0.2.1. A new game is the prologue, and the prologue locks the pause menu's map.

Before each freeroam start the launcher clears the autosaves in VI:MP's own data folder and copies the `SARC*` folders
here into it, so every player starts from the same point. Only the slot is here: each player's profile (`Player`) and
settings stay their own. Opt-in since 0.3.1: freeroam starts from a new game by default, and this save is used only
with the launcher's Settings > "Start from" > Base save (config `base_save on`) or `vimp play --base-save`. It is
past the prologue, so the pause map opens, but its story is alive: texts, calls and objectives come with it.

The slot's title in the game's load menu is the Russian name of its last mission ("Крупный улов").
