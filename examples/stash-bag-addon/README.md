# Stash Bag for Kerosene

A story-mode add-on for [Kerosene](https://github.com/ACDevkit/Kerosene). It adds loot to one stash bag that Jason or Lucia is carrying on Xbox game build **1.0.2.1**. It uses Kerosene's add-on API 1.1 and ViceHook.

## Use the add-on

1. Copy `build\StashBag.asi` next to `Kerosene.asi` in your mods folder.
2. Restart the game or use ViceHook's Reload Plugins hotkey. The default is **Insert**.
3. Equip a stash bag that already contains loot. Open **Addons → Stash Bag** in Kerosene. The default menu key on LarpCity is **F4**.
4. Choose **Inspect Equipped Bag** or add **1, 10, 50, 100, or 1,000** units. The add-on checks the same bag and reports how many units the game added. The dollar value depends on the loot.

The add actions carry Kerosene's **EXP** badge. Enable **Experimental Options** in Kerosene if the rows are locked. To uninstall, close the game and remove `StashBag.asi`.

## Build from source

Install the Visual Studio **Desktop development with C++** workload and clone the [Kerosene source](https://github.com/ACDevkit/Kerosene). Put this directory next to the `Kerosene` checkout, or set `KEROSENE_SDK` to the checkout's root. The build also works from `examples\stash-bag-addon` within Kerosene.

```bat
build.cmd
build.cmd test
```

The first command builds `build\StashBag.asi`. The second checks menu quantities, bag selection, and full and partial additions without launching the game.

## Verification

Tested with LarpCity 1.3.1 and Kerosene 0.11.0-alpha on a copied save. All five amounts applied in full to the same test bag. A separate equipped-bag check raised its displayed value from $4,200 to $4,230 when one unit was added.

The add-on uses the game's inventory transaction and checks the executable signatures for build 1.0.2.1 before submitting it. [VISE's inventory notes](https://github.com/letilav0/VISE/blob/main/docs/re-deep/inventory-weapons-combat-1.0.2.1.md) describe the inventory API used to locate carried items.
