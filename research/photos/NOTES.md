# The 32-photo limit (2026-12-19, updated 2026-12-20, game 1.0.2.1)

Goal: let each character keep more than 32 photos. More notes: https://github.com/DarthPotato/gta6-mod-research

**Result (2026-12-20): the phone can't show more than 32 photos per character.** The game can be made to save more
(checks 1-4 below), but the gallery and camera only show photos that are loaded, and loaded photos live in a fixed
table of 32 slots that a patch can't enlarge (see "The gallery's 32 slots"). Swapping sets of photos in and out of
the save ("albums", last section) is the way to keep more.

## How photos are kept [code]
- The game's photo list is 128 rows of `{u32 id, u32 tag}` shared by both characters (`0x1478CCE70`, count at
  `0x1478CDB80`; cleared by a 0x400-byte memset at `0x1428BE6D0`, filled from a 128-entry block at `0x142885C30`).
  **Each photo is two rows**: tag `0x8NN` (the 536x536 picture) and `0x4NN` (960x536), NN = `11` or `12` per character,
  so 128 rows are 64 photos, 32 per character. [code] [run]
- The list is saved **in each story save slot**: JSAV entry `0x996EC08E`, 128 rows
  `{"$0xf4e53011": id, "$0x475340b7": tag}`, the photo's `0x8NN` row first, packed (the game copies rows up to the
  first empty one). Different save slots list different photos. [run] (read from saves)
- On disk [run]: one file per photo in the layer's `storage` folder, `GA411_<id>` / `GA412_<id>` (318,580 bytes) plus
  `GA811_` / `GA812_` copies (213,724 bytes).
- `_GET_CURRENT_NUMBER_OF_LOCAL_PHOTOS` (`0x84E2FFF3873A9475`, handler `0x143C092F0`) counts the current
  character's entries (`0x1428C0B10` -> `0x1428BDE10`).

## The four checks [code]
| | where | what | bytes to find (the limit byte in brackets) |
|---|---|---|---|
| 1 | `0x1428C0AE6`, in the function handing out a new photo (`0x1428C0AB0`) | `cmp eax,1Fh / ja`: more than 31, no new photo | `31 c9 31 f6 e8 ?? ?? ?? ?? 89 c1 e8 ?? ?? ?? ?? 83 f8 [1f] 77 ??` |
| 2 | `0x1428BD983`, in the free-slot search (`0x1428BD910`) | after `cmp eax,80h / je` (list full): exactly 32 for this character, no slot | `3d 80 00 00 00 74 ?? 31 d2 4c 8d 05 ?? ?? ?? ?? 45 31 c9 45 31 d2 41 39 4c d0 04 41 0f 94 c2 48 ff c2 45 01 d1 48 39 d0 75 ?? 41 83 f9 [20] 75 ??` |
| 3 | `0x143C0BA05`, handler `0x143C0B9E0` of the unnamed native `0x199A58B6202B1C44` | the maximum scripts compare with: `mov qword ptr [rax],20h` | `48 8b 46 08 48 89 f9 48 c7 00 [20] 00 00 00 48 83 c4 28 5f 5e e9` |

- Check 3's users: `gamemodes` (and `gamemodes.story000`, `shared`, `saharadelivery`, `visitcow`) compare the count
  with it and show "Maximum photo storage capacity reached. The next photo taken will overwrite your last photo"
  (label `0xD71871FC`). [code]
| 4 | `0x1428C0D66`, in `0x1428C0D30` (native `0xFBD63755D7BFF6D3`, which the `shared` script calls for the gallery) | the gallery's list is made with room for exactly 32: `mov edx,20h` before the array allocation | `b1 01 e8 ?? ?? ?? ?? 4c 8d 05 ?? ?? ?? ?? 31 c9 ba [20] 00 00 00 89 c6 e8 ?? ?? ?? ?? 48 8d 54 24 28 89 f1 48 89 02 e8` |

- [run] Checks 1 and 2 raised to 64 in memory: the game saved photos past 32 (one character went from 19 to 41), but
  the scripts still said the storage was full. Check 3 too: the gallery's storage bar counted to 64 (e.g. 32/64), but
  the gallery still listed 32 and the camera went back to 32/32. Check 4 too: still 32. See the next section.
- 64 each keeps both characters inside the 128-entry list; the list-full check stays.
- The gallery's storage bar reads `UiGallery._storageCurrentValue`, `_storageTotal` and `_storageFull`
  (`data.rpf/data/ui/ui_content.rpf/phone/app_gallery/controls/gallery_app_storage_bar.zmt`). [archive]

## The gallery's 32 slots [code] [run]
- The gallery's list (`0x1428BDF90`) only takes photos whose status is loaded (`0x1428BE020` == 2). Loaded photos live
  in a fixed table of **32 slots** at `0x1478CE560` (12 bytes each), searched by `0x1428BF600` (`cmp r12,20h`).
- That table is used in over 160 places, many of them written out once per slot (unrolled code for each of the 32),
  so there's no limit byte to change, and enlarging it would mean new code for slots 33 and up.
- So with the checks raised, photos past 32 are saved on disk but never shown. Not worth shipping as a "more photos"
  patch.

## Albums instead [run]
- The photo files sit in the layer's `storage` folder; on the gallery's first use the game drops listed photos whose
  files are missing and ignores files no list names (and near 255 files it may delete unlisted ones). [code]
- Swapping a character's rows in every save slot's list (with the game closed, rebuilding the save with the GTA VI
  save editor's core) and moving the matching file pairs in and out of `storage` (keeping the others outside it)
  works on copies of real saves: lists written and read back, everything else in the saves unchanged; the album showed
  in the gallery in game. [run]
- **In game, at save load** [code] [run]: the list's persistence object has a vtable at `0x1462FBD30` whose entry +1
  is the export adapter `0x142885C00` (`add rcx,8; jmp 0x142885C90`) and entry +2 the import adapter `0x142885C10`
  (`add rcx,8; jmp 0x142885C30`); the block at rcx+8 is the 128 rows plus a u32 at +0x400. Swapping entry +2 for a
  plugin function (a pointer write, no code patched) lets a plugin rewrite the rows as a save loads. In a run on a
  copy of real saves: the import came through it at save load, about 6 s before ViceHook plugin scripts start (so
  install it when the plugin loads), and the autosave a minute later exported the swapped list (read back from the
  save: the album's photos). The game scans storage and loads the pictures itself. The import's start
  (`C7 05 ?? ?? ?? ?? 00 00 00 00 31 D2 4C 8D 05`) is unique, its `lea r8` gives the live list (`0x1478CCE70`).

## How check 3 was found
In vicerpf's script listings a native call reads `native native_<handler RVA>`, and text labels are pushed as
`push.i32 <signed decimal>`. Grepping the listings for the "storage full" label's decimal value found the script, and
the two natives it calls just before (the count and the maximum).
