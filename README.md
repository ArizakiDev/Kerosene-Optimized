# Kerosene v0.11.0-alpha

> **Kerosene-Optimized 0.12.0-alpha**: a community fork of [ACDevkit/Kerosene](https://github.com/ACDevkit/Kerosene) with
> open pull requests merged and extra options. See [CHANGELOG.md](CHANGELOG.md).

<p align="center">
  <img src="https://github.com/user-attachments/assets/eb4a60bf-39e7-4843-a749-6da4acd803c0" alt="Kerosene.gg" width="55%">
</p>

<p align="center">
  <img src="https://github.com/user-attachments/assets/e334a487-a930-4397-b0fb-c323354dacf3" alt="Kerosene menu: main menu, Player, Vehicle Mods, Vehicle Spawner and Menu Settings" width="100%">
</p>


<p align="center">
  <a href="https://www.youtube.com/watch?v=_8GTZNQ_laI"><b>▶ Watch the Kerosene 0.9.0 showcase</b></a>
</p>

A story-mode menu for **GTA VI** (Xbox Series build **1.0.2.1**) running under **VIctory**, **foxhound**, **darner**,
**larp** (CNF, and its forks: GIMZZY's build, larp-amd, Nerr, MiniXS, LarpCity, bandaid), **Ocean Drive** or **Vodka**,
built on the **ViceHook** SDK. Offline only.

**[Download the latest release](https://github.com/ArizakiDev/Kerosene-Optimized/releases/latest)** · [kerosene.gg](https://kerosene.gg) · **Source:** [GitHub](https://github.com/ACDevkit/Kerosene) (mirror: [git.kerosene.gg/ACDevKit/Kerosene](https://git.kerosene.gg/ACDevKit/Kerosene))

**Community:** [Discord](https://discord.gg/sDN7XhsYy7) · [Fluxer](https://fluxer.gg/FzUNNmdM) · [YouTube](https://www.youtube.com/@GetKerosene) · [X](https://x.com/KEROSENEGG)

| Your build | You download |
|---|---|
| **VIctory**, **foxhound**, **Ocean Drive**, **darner** | [`Kerosene-<version>-victory-darner.zip`](https://github.com/ArizakiDev/Kerosene-Optimized/releases/latest) |
| **larp** (CNF) and its forks: GIMZZY's build, **larp-amd**, **Nerr**, **MiniXS**, LarpCity, **bandaid**; also **Vodka** | `Kerosene-<version>-larp.zip` from [this repository's releases](https://github.com/ArizakiDev/Kerosene-Optimized/releases/latest) |

Not sure? Download either one and run `install.bat`: it finds your game and tells you if it's the wrong zip.

## New in 0.11.0
**New in 0.10.2: every controller with nothing to install, WASD with the menu open, darner fixed, a simpler installer,
update.bat, Vehicle Mods, MiniXS and bandaid.**
- **Controllers:** Xbox, PlayStation (DualShock 4, DualSense, Edge) and Switch Pro pads, USB or Bluetooth, work the menu
  under every layer, with labels that match the pad. In the game, no DS4Windows or Steam Input: the larp zip adds
  `SDL3.dll` where larp has none, and under VIctory, foxhound, Ocean Drive and darner a pad the layer can't read is shown
  to it as an Xbox pad. The d-pad no longer moves the game while the menu is open.
- **Keyboard:** with the menu open only its own keys are kept from the game, so **WASD still walks and drives**; in the
  driver's seat W and S are the throttle and brake on every layer.
- **darner v2026.12.08.01+** loads mods only with `DARNER_MODS=1`: `install.bat` adds it
  ([#60](https://github.com/ACDevkit/Kerosene/issues/60)).
- **Installer:** double-click it and pick [1] Find my game for me or [2] I'll paste the folder.
- **Updater:** from now on, `update.bat` (in the zip and in every install's `Kerosene` folder) updates every copy of
  Kerosene on your PC to the newest release, checked against its SHA-256 list (see [Install](#install)).
- **New layers:** **MiniXS** and **bandaid** (larp forks, menu on **F4**; see [Install](#install)).
- **Vehicle Mods** (Vehicle Options > Vehicle Mods): custom paint in any colour, live, from the game's own paints, and
  nitrous with Unlimited Nitrous ([PR #23](https://github.com/ACDevkit/Kerosene/pull/23) by [Marek-Codex](https://github.com/Marek-Codex)).
- **Hotkeys under larp:** the menu moved from F5 to **F4** (clean recording F3, Ghost Observer F1): F5 is larp's force
  on-foot toggle, so opening the menu stopped W and S driving ([#43](https://github.com/ACDevkit/Kerosene/issues/43),
  [#39](https://github.com/ACDevkit/Kerosene/issues/39); [PR #49](https://github.com/ACDevkit/Kerosene/pull/49) by
  [Marek-Codex](https://github.com/Marek-Codex)). Nerr keeps F5 and gets keys of its own.

**Become anyone and keep the story, outfits that come back 1:1, any menu row on a key, Auto Drive, Super Jump, Heat,
and the menu in eight languages.**

- **Wear Their Look:** look like any character while staying Jason or Lucia, so missions, the phone and shops keep
  working; **Restore Original Character** always brings you back exactly as you were. A model you become fights like
  your character, and **Phone Guard** stops the Contacts crash.
- **Outfits 1:1:** saved outfits come back piece for piece in about a second, 15 slots and more; all 6,311 wardrobe
  pieces are named and in the right lists, plus Extra Pieces and Jason's and Lucia's mission looks.
- **Key Bindings:** any key, a combination like Alt+E or two pad buttons run any menu row with the menu closed. Every
  hotkey can be a pad combo, and ViceHook's Reload Plugins can leave Insert.
- **Remember Options:** your switches, numbers and lists come back every time you play.
- **Player:** Heat (end the police search after a chase), Fast Health Regeneration, Armour Vest, Super Jump up to 50 m.
- **Vehicles:** Auto Drive to the waypoint or any place, Grip, Vehicle Jump, a Police Siren on any car or bike.
- **Languages:** French, German, Latin American Spanish, Brazilian Portuguese, Russian and Turkish join English and
  Chinese, with the game's own names for clothing, vehicles and weapons.
- **Also:** a reorganized menu (11 pages, each on one screen), an update check, NEW tags, a Christmas banner.

Every change, with credits, is in the [changelog](CHANGELOG.md).

## Install

1. Download the zip for your build (the table at the top) from [this repository's releases](https://github.com/ArizakiDev/Kerosene-Optimized/releases/latest).
2. Extract it and double-click **`install.bat`**: **[1]** finds your game, or **[2]** drag in the file you start the
   game with. It backs up what it replaces, needs no admin rights and nothing from the internet.
3. Start the game and press the menu key:

| Emulator | Menu key |
|---|---|
| VIctory, foxhound, Ocean Drive | **F7** |
| darner | **F6** |
| larp, GIMZZY's build, larp-amd, LarpCity, MiniXS, bandaid, Vodka | **F4** |
| Nerr | **F5** |
| Any, on a pad | **RB + d-pad left** (R1 + left) |

**Updating:** close the game and double-click **`update.bat`** (in the zip and in your `Kerosene` folder). It finds
every copy, checks the download against the release's SHA-256 list and keeps your settings. Installing by hand, per
emulator, uninstalling and troubleshooting: [release/INSTALL.txt](release/INSTALL.txt) (larp and its forks:
[release/INSTALL-larp.txt](release/INSTALL-larp.txt)), also in each zip. Keep only **one** copy of Kerosene in the mods
folder.

**Linux:** Kerosene is Windows-only, but runs on **larp / LarpCity** under Wine/Proton. Extract the `larp` zip and run `chmod +x install.sh && ./install.sh` (or `./install.sh "/path/to/Larp"`): it detects extracted LarpCity folders (containing `bin/larp.exe`) as well as Wine/Proton prefixes (`~/.local/share/larp/pfx/drive_c/users/steamuser/AppData/Local/larp`), installs `bin/xinput1_4.dll` and `mods/`, backs up replaced files to `Kerosene-backup/`, and removes duplicate copies. If Kerosene doesn't load under Proton, launch `larp` with `WINEDLLOVERRIDES="xinput1_4=n,b"`. For VIctory/darner under Wine/Proton, `install.sh` also searches `AppData/Local/{victory,darner}` inside Wine/Proton prefixes, though those launchers are untested on Linux.

## Features

- **Player:** God Mode, health regeneration, armour, No Ragdoll, Run Speed up to 5x, Super Jump, Unlimited Focus,
  invisibility, wanted level (6 stars, lock), Heat, Criminal Profile and Relationship, Noclip, First Person, cash and
  BuckMe (with locks)
- **Model Changer:** become any of 2,535 peds (310 animals, with controls to attack, jump, call and fly), Wear Their
  Look, Play as / Copy Nearest NPC, Saved NPCs, Saved Character Looks
- **Wardrobe:** the game's whole 6,311-piece catalog for Jason, Lucia and any ped, outfits 1:1, Character Looks, Take
  Off Everything, Body Shape (EXP)
- **Weapons:** every weapon by name, infinite ammo, explosive / incendiary rounds, one-hit kills, Loadouts
- **Vehicles:** all 327 models plus 20 police and service versions, repair and performance, custom paint, nitrous,
  Police Siren, Auto Drive, Grip, Vehicle Jump, fuel and keys, no trackers
- **Spawner:** vehicles, peds and bodyguards that follow you and fight for you
- **Teleport:** waypoint, undo, saved spots, 1,414 named places, coordinates; always lands on the ground
- **World:** time and every weather type, Clear Area, Reveal Map, traffic and ped density, riots, gravity
- **Director tools:** freecam, Ghost Observer, Clean Recording Mode, slow motion, speedometer, ESP and minimap blips,
  1,424 animations, NPC Inspector
- **Menu:** Favorites (F on any on/off row, then all of them on or off with one row), Remember Options,
  Key Bindings, hotkeys on keyboard or pad, 8 languages, custom themes, addons
- **Spawning:** all 327 vehicles of the game in its own categories, 20 police, coast guard, military and taxi versions
  (Police Lowline, Stanier, Buffalo, Granger, Lurepredator...), and 2,535 peds, plus a player model changer (become
  any ped and keep control), **Play as Nearest NPC** (take over a person in the street and switch back, 0.10.1), **Copy Nearest NPC**
  (become a copy of anyone near you, a story scene's cast too, 0.10.1), **Saved NPCs** (twenty people kept with their exact outfit, spawned again whenever you like, 0.10.1) and **Saved
  Character Looks** (star a model's look with Right in Character Looks, spawn or become it later, 0.10.1). 310 of the peds are animals, by class (mammals, birds, reptiles, fish...) and habitat
  (land, water, sky); as one you can attack, jump, call and, as a bird, fly (Animal Controls, 0.10.0).
  Every vehicle goes to a clear spot (never into another car), one at a time with Despawn Previous, or parked side by
  side up to a limit without it. Spawned vehicles come without a tracker (No Trackers, on by default), and Vehicle
  Options > Remove Tracker takes it off any car you're in. They start without the Key Cloner too (No Key Needed), and
  Vehicle Options has Unlock (No Key), Refuel and Infinite Fuel (0.10.1)
- **Player and weapons:** god mode, No Ragdoll (explosions included), Run Speed up to 5x, Unlimited Focus and Refill Focus (0.10.1), invisibility, the wanted level up to 6 stars with a lock, Jason's and Lucia's **Criminal Profile** and their **Relationship** (set and lock them, 0.10.1), Noclip, First Person (even in vehicles), cash and bank (with Lock Cash and Lock BuckMe), every weapon by name, infinite ammo, explosive / incendiary rounds, one-hit kills, **Loadouts**
- **Bodyguards:** armed guards that follow you, ride with you and stay and fight, and never turn on you (police outfits can't be guards in this game)
- **Wardrobe:** the game's whole 6,311-piece clothing catalog by name, for anyone: Jason and Lucia from their wardrobe,
  and since 0.10.0 any other ped (NPCs, peds you spawn, a model you became) on its live look. Put any piece on, owned or
  not, or take any piece off where they stand, see everything they wear (an NPC's own clothes too), Take Off Everything, Stay
  Undressed, Put Clothes Back, saved outfits, and copy a look between you and an NPC (the path for any ped by [nvianin](https://github.com/nvianin)).
  **Character Looks** puts any of a model's own looks on it, even ones the game never picks (Mandy's look 1; by
  [dschmidt10](https://github.com/dschmidt10)). **Body Shape** (0.10.0, EXP) reshapes Jason and Lucia: Body Fat and
  Body Muscle, 36 body sliders (chest, belly, hips and butt, legs, arms, back), Body Size, 30 face sliders, Clothes Fit
  and Bounce, each character with their own (from the [Modmee Character Editor](https://github.com/Modmee/modmee-character-editor))
- **NPC Inspector:** scan nearby peds, then freeze, clone, arm, swap outfits, **dress them** (Clothing: the whole
  wardrobe for that ped), make them flee / attack, or **play as them** (Play As Selected Ped, 0.10.1)
- **Director tools:** freecam, Ghost Observer, Clean Recording Mode for OBS, slow-mo, time of day, every
  weather type of the game (set at once and kept), rain, wind and snow (EXP), Speedometer, Visuals, Map ESP (static Open GTA 6 Map markers) and Game Minimap Blips
  weather type of the game (set at once and kept), rain, wind and snow (EXP), Speedometer, Visuals and Game Minimap Blips
- **Spooner:** place objects, vehicles and peds from a free camera, in the spirit of Menyoo's Object Spooner: point and
  click to select, hold to drag, the wheel to push and turn, exact position and rotation, freeze, collision, copy, and
  attach to vehicles so other vehicles hit them. Every key can be changed (by [Kyuhl](https://github.com/Kyuhl))
- **World:** Clear Area, Reveal Map (0.10.1), freeze traffic, riots, teleport bookmarks, 1,414 named Locations, 1,424 scenario animations.
  Every teleport lands you on the ground (or the water), never under it; a building's roof gives way to the street
  beside it, and the walk-in hotels land at their door
- **Languages:** English and Simplified Chinese (Menu Settings > Language), translated by [xuanwoa](https://github.com/xuanwoa)
- **Addons:** other people's pages in the menu. Drop an addon's `.asi` next to `Kerosene.asi` and it shows under
  **Addons**, switched on and off in Addon Settings, with every call guarded (see [Addons](#addons))
- Custom themes (`themes\*.ini`), keyboard and Xbox / PlayStation pads

Every feature, with its status, is in [docs/FEATURES.md](docs/FEATURES.md).

**Badges:** no badge = checked in the game; **EXP** = built on natives not yet confirmed in game (Settings >
Experimental Options locks them); **N/A** = no native for it in 1.0.2.1 yet (the row names the alternative).
*Settings > Advanced > Diagnostics* checks the natives live.

## Languages

English (default), 简体中文 (by [xuanwoa](https://github.com/xuanwoa)), Français, Deutsch, Español (Latinoamérica),
Português (Brasil), Русский and Türkçe: **Settings > Language**, then reload the plugins (saved as `language=fr-FR` and
so on in `Kerosene\settings.ini`). Clothing, vehicle and weapon names are the game's own in each of its languages;
anything not translated yet shows in English. To translate: [docs/TRANSLATING.md](docs/TRANSLATING.md).

## Controls

| | Keyboard | Pad (Xbox / PlayStation) |
|---|---|---|
| Open / close | F7 / F6 / F4 / F5 (see Install)* | RB + d-pad left (R1 + left)* |
| Move / change value | Arrows (or Num 8 2 4 6) | d-pad |
| Select / Back | Enter (Num 5) / Backspace or - (Num 0) | A / B (cross / circle) |
| Ghost Observer / Noclip / First Person / Clean recording | F9 / F11 / F5 / F8 under VIctory* | two buttons you pick* |
| Add / remove a favorite (on/off rows) | F, with the menu open | |
| Any row of the menu (Key Bindings) | a key or combination you pick | two buttons you pick |
| Noclip, freecam | WASD, Space/E up, Ctrl/Q down, Shift fast, Alt slow | sticks, triggers |

\* Change them in **Settings > Hotkeys** (press a row, then the key, or hold one pad button and press another; Esc
gives it no key). The automatic keys avoid each emulator's own; the full list is in
[release/INSTALL.txt](release/INSTALL.txt). Xbox, PlayStation and Switch Pro pads work over USB or Bluetooth with nothing
to install, and WASD still drives while the menu is open.
| Open / close | F7 (F6 under darner, F4 under larp and its forks and Vodka, F5 under Nerr)* | RB + d-pad left (R1 + left) |
| Move | Up / Down (or Num 8 / 2) | d-pad |
| Change value / page long lists | Left / Right (Num 4 / 6) | d-pad left / right |
| Select | Enter (Num 5) | A (cross) |
| Back | Backspace (Num 0) | B (circle) |
| Ghost Observer on / off | F9 (F1 under larp, Home under Nerr and MiniXS, F2 under Vodka)* | |
| Noclip on / off | F11* | |
| First Person on / off | F5 (F12 under larp, Nerr and Vodka, End under MiniXS: they have their own on F7)* | |
| Clean recording mode | F8 (F10 under darner, F3 under larp and Vodka, F2 under MiniXS)* | |
| Noclip | WASD (where the camera looks), Space/E up, Ctrl/Q down, Shift fast, Alt slow | left stick, triggers |
| Freecam | WASD, Space/E up, Ctrl/Q down, Shift fast, Alt slow, mouse or arrows look, Z/X zoom | left stick, triggers, right stick look |
| Spooner Mode on / off | F6 (F12 under darner, Home under larp, End under Nerr, F9 under MiniXS, F1 under Vodka)* | |
| Spooner Mode | WASD, Space/E up, Q down, mouse look; left click select (hold to drag), right click deselect, wheel nearer / farther, Shift / Alt / Ctrl + wheel turn; G ground, F freeze, R level, C copy, V spawn again, T attach, Delete. Changeable on Spooner > Controls | |

\* Hotkeys can be changed in Menu Settings > Hotkeys (press a row, then the new key) or in `Kerosene\settings.ini`
(`menu_key`, `clean_key`, `ghost_key`, `noclip_key`, `first_person_key`, `spooner_key`: F1-F12, Home, End, Page Up, Page Down, Delete, Num * / - +, Scroll Lock,
Pause, or `auto`). darner uses F1-F3, F7 and F8 for its own menus; larp F5 (force on-foot), F6 (lets the mouse go), F7
(its first-person view), F8 (vehicle camera auto-center), F9 and F10 (GIMZZY's build also F2); Nerr F1 to F4 (settings,
FPS advisor, performance and pipeline panels), F6, F7 (Menyoo), F9 (mouse) and F10; MiniXS F1, F3, F5 to F8, F10 and F12;
Vodka F5 to F10. Those can't be Kerosene hotkeys there, and a saved key that is one of them goes back to automatic with a
notification; ViceHook uses ` and Insert.
Pads, under every layer, USB or Bluetooth, with nothing to install (0.10.2): Xbox pads (and anything Steam Input,
DS4Windows or an 8BitDo in X mode shows as one), PlayStation pads (DualShock 4, DualSense, DualSense Edge) and Switch Pro
controllers (8BitDo pads in Switch mode too); under larp and its forks also every other pad the layer reads through
`SDL3.dll`.
- **In the menu:** Kerosene reads PlayStation and Switch Pro pads itself (read only: the layer's own reading, rumble and
  light bar are untouched), and the button labels follow the pad (cross / circle / R1 on a PlayStation pad). While the
  menu is open the game doesn't get the d-pad, A and B, whichever way the layer reads the pad.
- **In the game:** a larp without `SDL3.dll` (plain larp's package has none) gets the official one from the larp zip, so
  larp reads PlayStation and Switch pads itself; a layer's own `SDL3.dll` is never replaced. Under a layer that only reads
  Xbox pads (VIctory, foxhound, Ocean Drive, darner), Kerosene shows your pad to it as an Xbox pad, inside the game: only
  when the layer doesn't already read the pad itself (Kerosene checks what the game gets), only in an empty slot, and never
  while a real Xbox pad, DS4Windows or Steam Input is connected. In-game prompts then show Xbox buttons, and rumble isn't
  passed on to the pad yet. `pad_emulation=0` in `settings.ini` turns it off.

## Addons

Other plugins can add pages under **Addons**: drop the addon's `.asi` next to `Kerosene.asi`. Each can be switched off
in Settings > Advanced > Addon Settings, and one that keeps crashing is switched off for you. Only install addons you
trust. Making one takes a single C header and two functions: [docs/ADDONS.md](docs/ADDONS.md) and the examples in
`examples\` (addon API by [NaVAWU](https://github.com/NaVAWU), [pull request #30](https://github.com/ACDevkit/Kerosene/pull/30)).

## Known limits (alpha)

Liveries and part upgrades, playing a single animation clip and skipping a mission have no native in 1.0.2.1 yet. While
you play as another model the story can't find Jason or Lucia (use Wear Their Look instead). Cash is for build 1.0.2.1
only. The full list, with reasons: [docs/KNOWN-LIMITS.md](docs/KNOWN-LIMITS.md).
These need a native function GTA VI 1.0.2.1 doesn't have, or one nobody has found yet. The rows are in the menu,
marked **N/A**, and say what to use instead. The full list, with the reasons, is in [docs/KNOWN-LIMITS.md](docs/KNOWN-LIMITS.md).

- Liveries and part upgrades (engine power and top speed work; custom paint and nitrous are in Vehicle Mods since 0.10.2).
- Playing a single animation clip. On Jason and Lucia, hairstyles, hair colour, makeup and tattoos can be changed
  but not taken off. Clothing on NPCs, spawned peds and models (0.10.0) is EXP: a piece made for another body may not show,
  and the game can dress an ambient ped again when it reloads it.
- Aborting a mission or skipping a checkpoint directly, hiding the game's own HUD, revealing the map.
- Cash is EXP, for game build 1.0.2.1 only, wallet up to $20,000; Set BuckMe is greyed out. See [research/cash/NOTES.md](research/cash/NOTES.md).
- World: Clear Area works; Spare Story Missions and the game's own `CLEAR_AREA` flags aren't confirmed in game, and densities, Peds Flee, No Random Police and Gravity are EXP.
- Body Shape is EXP and for Jason and Lucia only (never a model you became); don't run it together with the Modmee
  Character Editor itself.
- Bodyguards: police outfits can't be guards (the game turns them on you when you're wanted). See [research/bodyguards/POLICE.md](research/bodyguards/POLICE.md).
- larp only: larp can stop with "GPU device removed"; the fix is the NVIDIA driver setting 0x001abc0f. larp's own first person (F7) and Kerosene's First Person (F12 there) are two ways to one view: use one. See [research/larp/NOTES.md](research/larp/NOTES.md).

## Building from source

Install Visual Studio 2022+ (or the Build Tools) with **Desktop development with C++** and double-click `build.bat`: it
writes `build\Kerosene.asi`. `release.bat` also makes the two zips and their SHA-256 list in `dist\`. Details, the code
layout and the research notes: [docs/DEVELOPING.md](docs/DEVELOPING.md).

## Credits

- [ViceHook](https://github.com/0x000NULL/vicehook) (MIT): the script hook Kerosene runs on (the zip's build is the
  [`larp-support`](https://github.com/ACDevkit/vicehook/tree/larp-support) branch). ScriptHook VI's GTA VI NativeDB
  (CC BY 4.0): native names. ViceViewerVI / OpenVI-CE name list (MIT): model names. vicerpf: the data scripts' archive
  tool. [GTA VI Landmarks Data](https://map.gtadb.org) (CC BY 4.0) by gtadb.org and contributors: the positions in
  `locations.txt` (reformatted, regions and categories added).
- Code and pull requests: [xuanwoa](https://github.com/xuanwoa) (#15, the translation system and Chinese),
  [wangziyi12939](https://github.com/wangziyi12939) (#15, CJK wrapping), [NaVAWU](https://github.com/NaVAWU) (#30, addons),
  [woxa99](https://github.com/woxa99) (#20, Vodka, Play as Nearest NPC, Saved Character Looks, Add Cash from $0),
  [Gamen0ut](https://github.com/Gamen0ut) (#54-#59, #62, #67, #70-#72, #109: fuel and keys, Criminal Profile, Focus,
  Relationship, Wanted Level, locks, Remember Options, Heat, Super Jump, Police Siren, Grip, Vehicle Jump, Key Bindings),
  [SixEyedVixen](https://github.com/SixEyedVixen) (#68, health regeneration and armour),
  [akarakalp](https://github.com/akarakalp) (#94, #92, #51: Auto Drive, hotkeys, Turkish), [urattems](https://github.com/urattems)
  (#80, French), Guilherme (#73, Brazilian Portuguese), [lixiangwuxian](https://github.com/lixiangwuxian) (#35,
  Criminal Profile), [Kyuhl](https://github.com/Kyuhl) (#48, Reveal Map), [Marek-Codex](https://github.com/Marek-Codex)
  (#49, #23: larp keys, Vehicle Mods), [lemonteaau](https://github.com/lemonteaau) (#16, No Ragdoll),
  [dschmidt10](https://github.com/dschmidt10) (#26, Character Looks), [nvianin](https://github.com/nvianin) (#1, wardrobe
  for any ped), [arcalone](https://github.com/arcalone) (#13, Take Off Everything).
- Reports and ideas: [BrianFinch-1](https://github.com/BrianFinch-1) (#75), [Shametal](https://github.com/Shametal) (#25),
  [IAmZT90](https://github.com/IAmZT90) (#76), [xiaomingwa](https://github.com/xiaomingwa) (#89),
  [kleokaye-del](https://github.com/kleokaye-del) (#40), [0x4D6174](https://github.com/0x4D6174) and
  [joe85](https://github.com/joe85) (#41), [gtxyy](https://github.com/gtxyy) (#77, #78), TreehunterAPP (Discord), a
  Fluxer community user (the Reload Plugins key).
- Research (no code taken unless noted): [Modmee Character Editor](https://github.com/Modmee/modmee-character-editor)
  (GPL-3.0-or-later, used with permission; KLVS and Z-ROX's research) for Body Shape; SixNG by holdmysocks (body-control
  names); the [Protagonist Swap Mod](https://github.com/Sweet-Victory/protagonist-swap-mod) by Sweet-Victory; VISE by
  letilav0 and [KillianG/gta6-mod-sdk](https://github.com/KillianG/gta6-mod-sdk) (MIT); [VIper](https://github.com/viper-community/viper);
  [DurtyFree's GTA VI data dumps](https://github.com/DurtyFree/gta-vi-data-dumps); worldsmith by worldsmithh;
  [first-person-native](https://github.com/ChuangHoward902/first-person-native) (MIT); [openrage](https://github.com/ragetools/openrage)
  (MIT); [oakboat/gta6master](https://github.com/oakboat/gta6master) (MIT); and the emulators' own sources (LarpCity,
  larp-amd, MiniXS, Vodka, larp-dilih, foxhound, kilo-nvidia, darner, Ocean Drive).
- [ViceHook](https://github.com/0x000NULL/vicehook) (MIT): the script hook Kerosene runs on. Its SDK headers ship in
  `sdk\vicehook` (with its licence and notices). The zip's `ViceHook.dll` and larp loader are built from the
  [`larp-support`](https://github.com/ACDevkit/vicehook/tree/larp-support) branch: upstream 0.3.2 (which merged the
  darner support, [pull request #3](https://github.com/0x000NULL/vicehook/pull/3)) plus larp support and SDL 3 pads
  (read from what the layer itself reads, so a controller that drops can't stall the game),
  offered upstream as a pull request.
- ScriptHook VI's GTA VI NativeDB (CC BY 4.0): native names and signatures, through ViceHook's `natives.h`.
- ViceViewerVI / OpenVI-CE public name list (MIT): model names.
- vicerpf: archive tool used by the data scripts in `tools/`.
- [arcalone](https://github.com/arcalone) ([issue #13](https://github.com/ACDevkit/Kerosene/issues/13)): found why Take
  Off Everything failed and the game's MetaPed removal routine and base-body layers behind the new one, and tested it.
- [nvianin](https://github.com/nvianin) ([issue #1](https://github.com/ACDevkit/Kerosene/issues/1)): the CMetaPed
  load-and-equip path (item key, all-LOD mask, loading, RemoveMetaPedItem, ped checks) behind the wardrobe for NPCs,
  spawned peds and models, tested under larp, and the crash to avoid with the game's own async equip.
- [dschmidt10](https://github.com/dschmidt10) ([pull request #26](https://github.com/ACDevkit/Kerosene/pull/26)): Character
  Looks, any ped in one of its model's own looks, tested in game. The game routines and their order come from the
  [Protagonist Swap Mod](https://github.com/Sweet-Victory/protagonist-swap-mod) by Sweet-Victory (GPL-3.0-or-later;
  Kerosene's `looks.cpp` is its own code calling the game).
- [lemonteaau](https://github.com/lemonteaau) ([pull request #16](https://github.com/ACDevkit/Kerosene/pull/16)): No Ragdoll that holds against explosions, and the
  high-fall recovery, tested in game.
- [NaVAWU](https://github.com/NaVAWU) ([pull request #30](https://github.com/ACDevkit/Kerosene/pull/30)): the addon API
  (`include/kerosene_addon.h`, `src/addons.cpp`, `docs/ADDONS.md`, the two examples and their simulator test).
- [woxa99](https://github.com/woxa99) ([pull request #20](https://github.com/ACDevkit/Kerosene/pull/20)): the Vodka port
  (Vodka's keys, the layer, the loader change in `release/vicehook-vodka-loader.patch`), Play as Nearest NPC, Saved
  Character Looks, Select Nearest Ped on the Clothing page, the addresses behind Add Cash from $0, Unlimited Focus, the idea of Saved NPCs, the Right action on menu rows and the game-session check in `state.ini` (0.10.1). Vodka itself is by
  [skuza](https://github.com/skuza-oss/vodka).
- [Gamen0ut](https://github.com/Gamen0ut) (pull requests [#54](https://github.com/ACDevkit/Kerosene/pull/54),
  [#55](https://github.com/ACDevkit/Kerosene/pull/55), [#56](https://github.com/ACDevkit/Kerosene/pull/56),
  [#57](https://github.com/ACDevkit/Kerosene/pull/57), [#58](https://github.com/ACDevkit/Kerosene/pull/58)): No Key Needed,
  Refuel and Infinite Fuel; Irredeemable and the Criminal Profile lock; Refill Focus and the natives behind Unlimited
  Focus; Relationship; the Wanted Level page, 6 stars, Lock Wanted Level, Lock Cash and Lock BuckMe. Each checked in game
  with its research notes (0.10.1).
- [lixiangwuxian](https://github.com/lixiangwuxian) ([pull request #35](https://github.com/ACDevkit/Kerosene/pull/35)): the
  Criminal Profile research (the temperament score, its bands and the game's own setter) and the profile editor (0.10.1).
- [Kyuhl](https://github.com/Kyuhl) ([pull request #48](https://github.com/ACDevkit/Kerosene/pull/48)): Reveal Map, by
  finding the game's one fog map in the running game (0.10.1).
- [Modmee](https://github.com/Modmee) ([Modmee Character Editor](https://github.com/Modmee/modmee-character-editor),
  GPL-3.0-or-later, used with its author's permission): how Body Shape works, the body controls, size, the pose hook,
  face shape, clothes fit, bounce and standing height. Kerosene's `bodyshape.cpp` is its own code written from it.
- KLVS and Z-ROX: the research and data the Modmee Character Editor is built on (the body-control store, the setter and
  the bone look-up).
- SixNG by holdmysocks, the library behind OpenVI by TheoBIET (GPL-3.0): the game's own
  names of the body controls.
- [xuanwoa](https://github.com/xuanwoa) ([pull request #15](https://github.com/ACDevkit/Kerosene/pull/15)): the translation system (`src/i18n.cpp`, `data/locales`,
  `docs/TRANSLATING.md`, `tools/validate_locales.py`) and the Simplified Chinese translation.
- [wangziyi12939](https://github.com/wangziyi12939): an independent zh-CN implementation shared on pull request #15
  (CJK text width and wrapping, non-Latin titles in the normal font), which the Chinese wrapping follows.
- [GTA VI Landmarks Data](https://map.gtadb.org) (CC BY 4.0) by gtadb.org and contributors: the positions in
  `locations.txt`. Changes: reformatted for Kerosene, regions and categories added, only places with a position kept.
- [KillianG/gta6-mod-sdk](https://github.com/KillianG/gta6-mod-sdk) and [letilav0/VISE](https://github.com/letilav0/VISE)
  (MIT): how to reach the wallet (Add / Set Cash, BuckMe); VISE and KillianG's gta6-cheat-menu: the weapon carry limits
  behind Loadouts; VISE: the vehicle mod component the `vmod` probe reads, and the petrol natives behind Refuel and Infinite
  Fuel (0.10.1).
- worldsmith by worldsmithh and the worldsmith contributors (GPL-3.0-or-later, used as research, no code taken): how to pay
  a character's own inventory through the game's transaction, behind Add Cash from $0 and for the character you control
  (0.10.1; the 1.0.2.1 addresses found by woxa99). Also its way of clearing the wanted level and the heat (the calls and
  their order), behind Clear Wanted Level.
  (0.10.1; the 1.0.2.1 addresses found by woxa99); the idea of switching each layer of the body off and on (its Skin
  pieces) and its list of the pubic hair items, behind Wardrobe > Body Layers.
  (0.10.1; the 1.0.2.1 addresses found by woxa99). Also which of the game's stats hold muscle and weight, and its body
  type table, behind Fitness.
- [ChuangHoward902/first-person-native](https://github.com/ChuangHoward902/first-person-native) (MIT): the camera fields
  and call behind First Person.
- [openrage](https://github.com/ragetools/openrage) (MIT): the blip natives and names behind Game Minimap Blips.
- [oakboat/gta6master](https://github.com/oakboat/gta6master) (MIT): the `CLEAR_AREA` flags and the ambient ped density
  native used by World; the unlock behind No Key Needed, the way the Relationship is set past the story's range, and the
  scores Criminal Profile picks (0.10.1).

Each finding was checked against the game exe, and Kerosene's code is its own; `release\THIRD-PARTY.txt` has the
details and licences. Not affiliated with Rockstar Games or Take-Two. Story mode only; Kerosene never touches online
play. This repository contains no game files: the scripts in `tools/` read your own copy.

## Licence

Kerosene is MIT-licensed (`LICENSE`), copyright (c) 2026 ACDevkit and the Kerosene contributors. The official source is
[github.com/ACDevkit/Kerosene](https://github.com/ACDevkit/Kerosene) (mirrored at [git.kerosene.gg/ACDevKit/Kerosene](https://git.kerosene.gg/ACDevKit/Kerosene)) and the official site is [kerosene.gg](https://kerosene.gg).
Forks and rebuilds are welcome under the MIT terms: keep the copyright and permission notice in `LICENSE`, and keep the
third-party credits above and in `release\THIRD-PARTY.txt`, which carry their own terms (the NativeDB and the landmarks
data need attribution under CC BY 4.0). Third-party parts keep their own licences.
