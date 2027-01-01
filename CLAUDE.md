# FNF in Dark Cloud 2

A fork of ChronicleTwo (the PC port of Dark Cloud 2 / Dark Chronicle) that adds Friday Night Funkin' rhythm battles.
Follow the existing code style: doc comment blocks on functions, braces on every `if`.

## Two parts
1. **The datapack** `fnf`, kept outside this repository in `~/Downloads/dc2fnfmod/pack` on the Steam Deck. It holds the gameplay (Luau), art and songs.
   `python3 add_song.py [SONG]` in `dc2fnfmod` rebuilds songs and copies the pack to
   `~/.var/app/org.themoonpeople.ChronicleTwo/data/chronicletwo/datapacks/fnf`. The game must be restarted afterwards.
   - `scripts/lib/fnf.luau`: gameplay, text pages and song menu
   - `scripts/lib/fnf_settings.luau`: delay, no-fail, spacing (the player's own; never overwrite it)
   - `scripts/lib/fnf_songs/`: generated from Psyche Engine charts; do not edit by hand
   - `scripts/map/i/i03/h06/i03h06.luau`: the hub map's script
2. **This source tree**, for what scripts cannot do. So far: FNF Freeplay in the title screen's Extras (`port/src/object/menu/title.cpp`), listed while the `fnf` pack is enabled. It opens map `i03h06` in extra mode; the hub leaves with `set_scene_exit_flag(1)`, which returns to the title.

## Engine facts
- `vm.wait(n)` always waits one tick (n is a label). Event scripts tick 30 times a second. `os.clock` works.
- 48 event sprites, 0 to 47 (`EVENT_SPRITE2_NUM`).
- Memory stacks: 0 belongs to the player character; characters go in 5, images in 6. Clearing a stack frees what was loaded into it and above it.
- `chara/c01_base.gltf` (Max) and `chara/c02_base.gltf` (Monica) are one-triangle placeholders until dressed with `load_equipment_model(5, member, kind, "info", slot[, extra_slot])`; kind 4 clothes, 3 shoes, 2 hat or accessory.
- The keyboard drops opposite D-pad directions, so the lanes also accept Square, Cross, Triangle, Circle (bound to D F J K).
- `docs/MODS.md` and "Datapacks" in `docs/PC.md` describe packs, hooks and adding items.

## Building
The Linux workflow (`.github/workflows/linux.yml`, "Run workflow") builds the Flatpak. Locally: `port/flatpak.sh`.

## Goals, roughly in order
1. Note handling at 60 updates a second in C++ instead of the 30-tick script, for smoother scrolling and tighter timing.
2. An FNF Settings page beside PC Settings (delay, scroll speed, downscroll, keys).
3. Separate player vocals that cut out on a miss.
4. Chart events: character changes (GlitchyMax is Max loaded without `load_equipment_model`), image flash, hiding the HUD, shaders.
5. An in-game song editor: stage, camera, characters, their animations and positions.
6. Weapons as rewards for beating weeks (a hammer for Max, a ring for Monica); see "Adding items" in `docs/MODS.md`.
7. Boyfriend and Girlfriend models made in Blender.

Never commit game data, disc images or song audio.
