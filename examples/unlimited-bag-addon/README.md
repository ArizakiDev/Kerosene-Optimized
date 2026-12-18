# One Loot Bag

An optional Kerosene add-on for the Xbox Series 1.0.2.1 retail image running in VODKA. It raises stash bag capacity for normal pickup. The game still handles the inventory, trunk and sale. The switch is called **Unlimited Bag** and uses a finite ceiling of 32,000,000 internal capacity units. These units do not represent dollars.

## Use

1. Build the add-on and copy `build\OneLootBag.asi` next to `Kerosene.asi` in the VODKA mods folder.
2. Use Kerosene 0.14.12-alpha with the English and Polish locale files containing the One Loot Bag entries.
3. Restart or reload plugins with ViceHook's Reload Plugins hotkey (**Insert** by default).
4. Open **Addons → One Loot Bag → Unlimited Bag** on an empty bag. The status shows how many gameplay scripts accepted the new limit.
5. Collect, stow and sell the loot while the switch is on. Turn it off after emptying the bag. The original limits return on disable or managed unload.

The add-on is off on load and leaves the sale logic alone. The stock [Stash Bag example](../stash-bag-addon/README.md) provides inventory actions for adding loot to a carried item.

## Build and verification

From a Visual Studio x64 developer prompt, run `build.cmd` to compile the add-on or `build.cmd test` to run a standalone fixture. It covers the game image layout checks, limit writes, toggle registration and restoration.

The capacity mechanism has been observed enabling on VODKA on the target game build. A complete run should record the displayed value of one mixed-loot bag, stow it alone in a trunk, and compare the amount offered and paid by Yasmani with that value.
