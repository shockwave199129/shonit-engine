# Inside Shonit Engine

## What is in the engine

| File | Contents |
|---|---|
| `engine/input.blood` | keys held or just pressed, mouse, wheel, gamepad |
| `engine/entity.blood` | entities, their components, moving platforms and touching |
| `engine/paths.blood` | finding the way round walls |
| `engine/save.blood` | saving a world and putting it back |
| `engine/anim.blood` | which animation a character is in |
| `engine/level.blood` | the JSON form of 3D levels |
| `engine/controls.blood` | which key does what, and changing it |
| `engine/world.blood` | tile maps, 2D and 3D collisions, dice and random numbers |
| `studio` | the editor program, and how each game is shown in it |
| `ship` | exporting: building, locking, icon and licences |
| `editor/editor.blood` | the level editor: camera, picking, changing and undoing |
| `editor/panels.blood` | what the editor shows, its handles, buttons and keys |
| `render/render.blood` | the window and game loop, 3D camera, sunlight, fog, see-through things |
| `render/flat.blood` | 2D: camera, rectangles, circles, lines, pictures, text |
| `engine/film.blood` | cutscenes: shots, keys and events |
| `render/audio.blood` | sounds, music, and making sounds in code |
| `render/shapes.blood` | building boxes, tubes, balls, floors, `.obj` models, pixel art and textures |
| `render/particles.blood` | sparks, dust, smoke and fire |
| `render/rain.blood` | falling rain |
| `render/marks.blood` | rust, cracks and signs on walls |
| `render/air.blood` | steam, smoke, sparks, dust, drips, fire, and water |
| `render/cloth.blood` | cloth |
| `render/menu.blood` | the menu |
| `render/settings.blood` | settings, and files kept on the player's computer |
| `render/profile.blood` | the profiler |
| `render/world.blood` | drawing entities, and the names level files can use |
| `render/render_host.c` | the thin C layer over SDL3 |
| `render/render_media.c` | reading picture and sound files, and the sound mixer |
| `render/render_model.c` | reading model files, and working out animations |
| `render/render_rays.c` | ray tracing: sorting triangles into trees, and handing them to the card's hardware |
| `render/render_ship.c` | what an exported game does: locked files and saves, the log and crash reports |
| `render/seal.h` | the lock: ChaCha20-Poly1305 |
| `render/old_glibc.h` | lets programs built on a new Linux run on older ones |
| `render/shaders/lamps.hlsli` | the light, shadows and haze of lamps |
| `render/shaders/wet.hlsli` | wet surfaces, puddles and the rings in them |
| `render/shaders/air.hlsl`, `render/shaders/water.hlsl` | specks worked out on the graphics card, and the surface of water |
| `render/shaders/bounce.hlsl` | light that bounces, and taking the grain out of it |
| `render/shaders` | the GPU programs; run `build.sh` after changing one (needs Microsoft's `dxc` and SDL's `shadercross`) |
| `render/font` | the fonts (Inter, and Saira Condensed for signs) and `bake.py` and `bake_signs.py`, which turn them into the letter atlas |
| `engine/minds.blood` | behaviour trees |
| `engine/foresee.blood` | looking ahead: Monte Carlo tree search |
| `physics/physics.blood` | physics for entities |
| `physics/physics_host.c` | the thin C layer over Box3D, and how movers walk |
| `studio/own_games.blood` | making a new game from `templates`, building it and opening it |
| `studio/check.blood` | looking through the files of a game for mistakes |
| `templates` | the starters for new games. `mygame` and `My Game` in them become the new game's name |
| `tools/figures.py` | sculpts the enemies and the fox statue, with their bones and movements |
| `tools/hall.py` | builds the showroom's hall from the walls in its level |

## Limits

- The font covers Western European, Greek and Cyrillic letters and a few symbols. Others show as `?`. To add some, put them
  in `CODES` in `render/font/bake.py` and run it. Bengali, Hindi and Arabic need more than that: their letters join and change places.
- Sounds are loaded whole, so an hour-long OGG would use over a gigabyte of memory.
- One sun, and 16 lamps, of which about 5 can cast shadows at a time (or 32 spotlights). All gamepads control the same player.
- Model pictures larger than 2,048 pixels are made smaller. Models compressed with Draco or meshopt, and
  faces that move by morph targets, are not read.
- Hardware ray tracing has only been tried on the cards listed in `render/vendor/sdl-rays/README.md`.
- See-through things, and holes in pictures of leaves, are not seen properly by rays or shadows.
- At most 1,024 meshes, 1,024 textures and 512 sounds, loaded before the game starts. Up to 64 sounds
  play at once.
- Without `physics.step`, bodies are upright boxes that do not push each other. Movers are always upright.
- Models have no physics shape of their own yet, so walls in a model need boxes in the level.
- Walking and looking with the gamepad's sticks cannot be moved to other sticks; every key and button can be changed.
- Games are exported for the system that the editor runs on, Windows or Linux. A Mac runs the engine, but cannot export yet.
- The editor works on 3D level files. The dungeon's maps are still edited as text.
- Blood is pre-alpha, so a newer version may need changes here.
