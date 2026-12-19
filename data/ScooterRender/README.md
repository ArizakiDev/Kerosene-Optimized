# ScooterBros vehicle pictures

Open **Settings → Appearance** in Kerosene. **ScooterBros Preview** turns the phone card on or off. It starts on. **ScooterBros Images** chooses the source.

- **Example Pictures** is the default. It reuses Kerosene's built-in vehicle pictures. No additional tools are required.
- **My Vehicles** builds a local preview from the highlighted vehicle's recorded parts. Two cars of the same model can have different pictures. The result is an approximation. Lighting, glass, wheel finishes, decals and some attachments may differ from the car in the world.

These settings apply to the phone list and request screen. The Vehicle Spawner keeps its own **Picture Previews** switch and its normal pictures.

## Optional setup for My Vehicles

Tested with the Windows x64 MSVC build of Kerosene, its matching ViceHook and Xbox Series build 1.0.2.1 (1794606036). You can leave this folder alone to keep using Example Pictures.

1. With the game closed, put the Windows x64 [Node.js executable](https://nodejs.org/dist/v24.12.0/win-x64/node.exe) in this folder as `node.exe`. The test build used Node.js 24.12.0. [Official checksums](https://nodejs.org/dist/v24.12.0/SHASUMS256.txt)
2. Download [OpenRage 0.2.0 for Windows x64](https://github.com/ragetools/openrage/releases/tag/v0.2.0). Extract only `openrage-cli.exe` from the Windows x64 archive into this folder. You do not need the OpenRage mod loader, an installer or a global Node installation.
3. Check that `node.exe`, `openrage-cli.exe`, `render.mjs` and `catalog.json` are together in `Kerosene/ScooterRender` next to this file. Keep the two executables from trusted sources. Kerosene never downloads them and does not search the system PATH.
4. Start the game, choose **My Vehicles** and highlight a vehicle in ScooterBros. No delivery is needed. Leave the selection on the car for a moment the first time.

The renderer reads the game's local vehicle assets. It does not need a save editor, exported saves or an Internet connection. The trainer reads the selected record in memory. It sends a copy of the model and part IDs to the helper, with the local game folder and cache key. The helper does not attach to the game. It creates temporary work files inside its cache. No changes to the garage, save or original game archives are needed.

## When pictures are made

- A matching picture in memory can be displayed immediately. After a reload, the trainer can load it from disk. A short wait on a disk lookup avoids flashing the example picture during an ordinary cache hit.
- With no match, the worker waits about 205 ms to skip rows you scroll past. The example picture can appear while a new image renders. A render already in progress may finish and cache its result, but only the currently selected record can display it.
- Reopening the app or requesting a vehicle normally reuses its picture. The key includes the vehicle identity and the ordered part IDs that the renderer understands, including assemblies. Delivery-only state is ignored. A different record, a relevant part change or a new renderer, catalog or game archive stamp can cause a cache miss. The picture is then made the next time you highlight that car.
- The worker keeps up to 12 personal textures in memory. On disk, `Cache` keeps up to 48 completed 1024 × 512 images (about 96 MiB plus temporary work files). The oldest files are pruned on new renders. With the game closed, deleting the generated `.s3d` files here is safe. They will be regenerated on demand.
- Missing tools, an unsupported model or an invalid record fall back to the example picture where available. If neither source has a picture, the previous car's picture is not reused. Look for `ScooterBros 3D` entries in `ViceHook.log` to distinguish a new render, a disk hit and a failed render. Memory hits do not launch the helper or log a render.

## For maintainers

`catalog.json` is a generated lookup table for one game build. It contains model and part IDs, archive offsets, material parameters and texture references. It contains no meshes, textures, player data or cached previews. Its first field, `imageKeys`, is the sorted concatenation of the eight-digit lowercase hexadecimal keys of the part maps. The trainer reads that prefix once to filter the cache key. If the prefix cannot be read, it hashes the entire parts list. Keep the index in sync with the renderer when changing the tables. Run `node tests/scooter_catalog_test.mjs` from the repository root to verify it.

The catalog and helper ship as data through the existing release copy step. The two optional executables are obtained separately. This feature adds no compiler, library or network dependency to the default build.
