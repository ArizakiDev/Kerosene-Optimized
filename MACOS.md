# Kerosene on a Mac

This fork follows Kerosene's upstream (`main` is upstream's, unchanged) and adds
this note on its `macos` branch. Kerosene's own source needs no change for a
Mac. What does need one is ViceHook, the script hook Kerosene runs on: under
Wine on macOS the released `ViceHook.dll` leaves the game black, and its menu
overlay cannot draw. The fixed hook is the `mac-wine` branch of
https://github.com/baghdady92usa/vicehook-macos (its `MACOS.md` says what was
wrong and how to build it on a Mac).

## What you need

- The game running under larp on macOS (CrossOver's Wine with Apple's D3DMetal):
  https://github.com/baghdady92usa/larp-macos
- Kerosene's release for larp, `Kerosene-<version>-larp.zip`, from upstream's
  releases: https://github.com/ACDevkit/Kerosene/releases
- `ViceHook.dll` built from `vicehook-macos` (`sh build-mac.sh` there), in place
  of the one in the zip.

## Where the files go

The zip is laid out for larp's Windows folder (`bin\xinput1_4.dll`, a small
loader, and `mods\`). With larp run from its source tree on a Mac:

- the loader `xinput1_4.dll` goes beside `larp.exe`
  (`target/x86_64-pc-windows-gnullvm/release/`);
- `mods/` (with the Mac build of `ViceHook.dll`, `Kerosene.asi` and the
  `Kerosene` folder) goes in the folder above the program's
  (`target/x86_64-pc-windows-gnullvm/mods`; a link to a folder elsewhere works);
- Wine has to take the loader beside the program and not its own library of
  that name: start with `WINEDLLOVERRIDES=xinput1_4=n,b` in the environment.

Without the loader beside `larp.exe` nothing of the mod loads, so taking that
one file away is enough to play without it.

## Keys

larp keeps F5 to F10 for itself (F5 is its "force on-foot mode", F7 its
first-person view), so Kerosene's default menu key under larp, F5, clashes.
In `mods/Kerosene/settings.ini`:

```
menu_key=F1
clean_key=F2
noclip_key=F3
```

Arrow keys, Enter and Backspace move through the menu; on a pad the d-pad,
A and B.

## Known limits on a Mac

- Chinese, Japanese and Korean text shows only if the Wine prefix has a font
  for it.
- With larp's host ray tracing on, a teleport to a far place now and then
  brings a GPU fault in the first seconds after landing. That is larp on
  D3DMetal, not the mod; it is rarer once the game has been running a while.
- Teleporting into guarded places (a police station's yard) gets you arrested,
  as it would on foot.

## Tested

Kerosene 0.10.0-alpha with the `mac-wine` hook, larp-macos, on a MacBook Pro
M4 Max, macOS 27.2.1, CrossOver Wine 11: the menu opens and can be used,
teleports, the clock and weather, and native calls work. 0.10.1-alpha has not
been tried here yet.
