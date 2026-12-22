# Native prompt arbitration example

This optional resource gives competing interactions **one native prompt per resource**, without altering the
game's input or grabbing NUI focus. It's separate from Destruction Derby and has no dependency on that mode.

1. Copy `prompt_arbitration/` into the server's `resources/` folder and add
   `ensure prompt_arbitration` to its test configuration.
2. On a supported VI:MP client, stand in open ground and type `/promptdemo arena`. Two interactions
   overlap where you stand; the nearer one wins as you move left/right, and Arena A wins an exact tie.
   Follow the game's displayed control to print the selected ID in the client console.
3. Try `/promptdemo garage`: the garage gets priority while close enough, but the arenas remain
   candidates outside that radius. Open a focused NUI page or Pause to hide and disable the example
   prompt; close it, and the prompt returns. A new or returning prompt must see the control released before it accepts a new press.
4. `/promptdemo stop` deletes the example prompt, as does stopping the resource.

The chooser uses eligibility, numeric priority, 3D distance, and then a stable string ID. Copy only the
chooser/controller and adapt its contexts to your resource; IDs must be unique. In a real Derby mode,
derive the garage/queue context from the local state and **validate any queue or garage request on
the server**. The example sends no network events, creates no entities, and never calls `SetNuiFocus`
or changes the game's Pause or Escape handling. It doesn't hide the game's prompts or arbitrate
prompts owned by another resource.

See [the first-party prompt API](../../docs/CLIENT-API.md#native-ui-prompts-uiprompt). On a build where
native prompt support is unavailable, the example has no alternative UI. Verify visibility, keyboard
and controller input in the actual game; offline tests only prove chooser and lifecycle logic.

Run offline from this example folder: `lua5.4 tests.lua`.
