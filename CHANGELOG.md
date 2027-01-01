# Changes

## Next

- Steam and smoke next to a lamp are lit softly and no longer look like a lamp themselves, steam is thinner, and small `panel` lamps cost less.
- Shonit Editor checks the files of a game: Export a game, Check a game, or `editor.exe check mygame`. It names missing pictures, compressed
  models, broken animations, pictures that are too large, materials that will look wrong, and models of the wrong size or lying down
- Wet floors, puddles, streaks on walls, and rain with splashes: `wet` in a level file, or `scene.wet` and `scene.draw_rain`. Puddles mirror the
  room when rays are on
- Marks on walls and floors: rust, streaks, cracks, leaks, grime, soot, moss, warning signs and more, or signs of your own
- Steam, smoke, sparks, dust, drips and fire that the graphics card works out by itself, lit by lamps: `air` in a level file
- Water for flooded rooms, with waves, reflections, foam and rings round whoever wades: `water` in a level file
- Cloth that hangs, swings and gives way to whoever walks through: `cloth` in a level file
- A wide picture of the land far away behind the world: `scene.backdrop`
- Walls and floors that show their pictures at true size, however large they are: `assets.cover`
- Layers of sound that go on and fade into each other, for rain, rooms, and music that follows what happens: `a.layer` and `a.tune`
- Cutscenes kept in a file: shots for the camera, things that move along keys, and events at their times. A scene can wait for the game, be
  skipped, and hand over to the player without a cut. [Making cutscenes](docs/films.md) explains them
- Ladders, swimming and flying: `world.glide` holds somebody up and moves them in any direction, also straight up and down
- Ghosts: `render.Figure { ghost: 1.0 }` draws a model as a figure of light
- Mist that lies over a floor: `"air": {"what": "mist"}`
- Menus with a style of their own that moves, a page for credits, and a second, narrow typeface: `menu.look` and `scene.sign`
- Games that save by themselves: a start page with Continue and New game, `menu.checkpoint`, and "Load last checkpoint" in the pause menu

## 0.3.0

**To play**, download a game for your system, unpack the whole folder, and start the program in it. Nothing else has to be installed.
Saved games and settings from 0.2.0 stay.

New for players:

- **AI Lab**, a small game about three robots that see, hear and plan. Take the four green cells and leave by the bright door. V shows what the
  robots think

New for those who make games:

- Shonit Editor has "New game": type a name, choose 3D or 2D, and a small game that works opens, ready to be changed
- Your own games are in the editor's list, and are built with their newest code when they are opened
- Behaviour trees, kept in files that count while the game runs. [Making characters think](https://github.com/shockwave199129/shonit-engine/blob/main/docs/ai.md) explains them
- Enemies can look ahead: `engine.foresee` plays a situation through many times and picks what ends best
- Walkers start and stop softly, keep apart and get out of corners. Ways can be found for walkers of any size, anywhere in the world
- Lamps cast shadows, spotlights have beams, and lamps shine on metal. Any thing in a level can be a lamp
- Flat lamps: a ceiling panel, a tube or a visor shines from all of its face, with a beam, shadows and reflections of that shape
- "World light" in the editor sets the sun, the sky and the camera of a level. "Bright view" helps with dark ones
- The engine, its games and the editor run on Macs with Apple processors (M1 or newer, macOS 15 or newer), drawn with Metal. They have to be built
  from the source there: exporting on a Mac does not work yet, so there are no downloads for Macs

The games need Windows 10 or 11, or Linux from 2022 or newer, and a graphics card with DirectX 12 or Vulkan. Windows does not know these
programs yet and shows a warning: press "More info", then "Run anyway". We have only tried a GeForce RTX 5060 so far. If you have a Mac, or an AMD or
Intel card, please [tell us how it goes](https://github.com/shockwave199129/shonit-engine/issues).

## 0.2.0

**To play**, download a game for your system, unpack the whole folder, and start the program in it. Nothing else has to be installed.
Saved games and settings from 0.1.0 stay.

New for players:

- Dungeon has a third level, which is harder
- A game without its `SDL3.dll` says what to do, instead of not starting
- `Licences` has the engine's own licence too

New for those who make games:

- Text can be in Greek, Russian, Ukrainian, Belarusian, Bulgarian, Serbian and Macedonian
- `editor.exe export` names every game there is when it does not know the one you asked for
- Windows: `blood test` passes without copying `SDL3.dll` anywhere
- Linux: `linux.sh` says what to install on Fedora and Arch too, and Fedora finds the SDL that it builds

The games need Windows 10 or 11, or Linux from 2022 or newer, and a graphics card with DirectX 12 or Vulkan. Windows does not know these
programs yet and shows a warning: press "More info", then "Run anyway". No AMD or Intel card has been tried so far, so please
[tell us how it goes](https://github.com/shockwave199129/shonit-engine/issues/7).

## 0.1.0

The first release: the engine, its level editor, and four games to try.

**To play**, download a game for your system, unpack the whole folder, and start the program in it. Nothing else has to be installed.

| Game | What it is |
|---|---|
| **The Shrine Archer** | Guard a shrine with a bow through five waves of enemies. Mouse to aim, hold right click for a power shot |
| **Crystal Island** | A 3D platform game: collect the crystals and find the way to the sky |
| **Showroom** | Mirrors, moving boxes and a dancing robot, to try the light and the physics |
| **Dungeon** | A small 2D game with a sword and slimes |

- Windows 10 or 11, or Linux from 2022 or newer (Ubuntu 22.04, Debian 12, Fedora 36, SteamOS 3), with an Intel or AMD processor
- A graphics card with DirectX 12 or Vulkan. Ray tracing in hardware has been tried on an NVIDIA RTX 5060 only; on other cards,
  please [tell us how it goes](https://github.com/shockwave199129/shonit-engine/issues/new/choose)
- Windows does not know these programs yet and shows a warning. Press "More info", then "Run anyway"

**To make games**, get the source code instead. The [README](https://github.com/shockwave199129/shonit-engine#start) shows how to begin.

What the engine can do:

- 3D with bones and animations, realistic light, shadows, lamps, a sky, and ray tracing in shaders or in hardware (DXR and Vulkan)
- 2D with pictures, tile maps and text
- Physics, pathfinding, particles, sound, gamepads, menus, saved games, and keys that players can change
- Shonit Editor, a level editor as a program of its own
- Exporting a game into one folder, with its files locked, and crash reports

It is young: the language Blood is still changing, and so may the engine. There is no macOS version.
