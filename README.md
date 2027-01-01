# Shonit Engine

[![Tests](https://github.com/shockwave199129/shonit-engine/actions/workflows/tests.yml/badge.svg?branch=main)](https://github.com/shockwave199129/shonit-engine/actions/workflows/tests.yml)

**Shonit Engine** is a 2D and 3D game engine written in [Blood](https://github.com/anomalyco/blood) 0.0.28, with a level editor and five example games.
Shonit (শোণিত) means *blood* in Bengali and Sanskrit.

![The Shrine Archer](docs/images/shrine-archer.jpg)

- **3D:** models with bones and animations, realistic light, shadows, lamps, an evening sky, and ray tracing in shaders or
  in the graphics card's own hardware (DXR on Windows, Vulkan on Linux)
- **2D:** pictures, tile maps, text and a camera
- **Physics** through Box3D, pathfinding, particles, sound, gamepads, menus, saved games and keys that players can change
- **Export** of a game into one folder for players, with all its files locked, crash reports, and a profiler
- **Shonit Editor**, a level editor as its own program, which is never part of a finished game

| | |
|---|---|
| ![Showroom](docs/images/showroom.jpg) | ![Shonit Editor](docs/images/editor.jpg) |
| ![Crystal Island](docs/images/crystal-island.jpg) | ![Dungeon](docs/images/dungeon.jpg) |

## Just play

[Download the games](https://github.com/shockwave199129/shonit-engine/releases) for Windows or Linux, unpack one, and start the program in its folder.

## Start

You need Blood 0.0.28 and, for the commands below, Windows 10 or 11. Run these from this folder. The first build downloads Blood's `math` package,
so it needs the internet.

```
blood build archer.main --release -o archer.exe
blood build showroom.main --release -o showroom.exe
blood build crystal.main -o crystal.exe
blood build dungeon.main -o dungeon.exe
blood build cube.main -o cube.exe
blood build ai_lab.main --release -o ai_lab.exe
blood build studio.main --release -o editor.exe
```

**To make a game of your own**, start `.\editor.exe` and press **New game**. [How it goes on from there](docs/making-a-game.md).

**On Linux** (Ubuntu 22.04, Debian 12, Fedora 36 or newer), build our SDL once, then the same without `.exe`:

```
sh render/vendor/sdl-rays/linux.sh
blood build archer.main --release -o archer
blood build studio.main --release -o shonit-editor
```

The script says what to install first. Ray tracing by the hardware needs a graphics card with a Vulkan driver.

**On a Mac** with an Apple processor (M1 or newer) and macOS 15 or newer, install SDL once, then build in the same way:

```
brew install sdl3
blood build archer.main --release -o archer
blood build studio.main --release -o shonit-editor
```

This is new and has only been tried on GitHub's computers, so please
[tell us how it goes](https://github.com/shockwave199129/shonit-engine/issues/14). Exporting games and ray tracing by the
hardware do not work on a Mac yet.

Then start one, such as `.\archer.exe`. `blood test` runs every test. To give a game to someone, export it:
`.\editor.exe export archer`, or the button in Shonit Editor. [More about that](docs/exporting.md).

## Folders

| Folder | What is in it |
|---|---|
| `engine` | Input, entities, levels, pathfinding, saving. No window needed |
| `render` | The window, graphics, sound, menu and settings |
| `physics` | Physics for entities |
| `editor`, `studio` | The level editor, and the program that opens each game in it |
| `ship` | Exporting |
| `templates` | What a new game begins with, one for 3D and one for 2D |
| `games` | The example games, and yours. Each has its own code, levels, models and sounds |
| `docs` | The guides |
| `tools` | Python scripts that made the enemies, the fox statue and the showroom's hall |

`SDL3.dll` is ours: SDL 3.4.22 with ray tracing added. [How and why](render/vendor/sdl-rays/README.md).

## Guides

- [Making a game](docs/making-a-game.md): a new game, models, entities, physics, menus and keys
- [Making levels](docs/editor.md): the level editor, and levels as text
- [Exporting](docs/exporting.md): a finished game for players, locked files, crash reports and the profiler
- [Making characters think](docs/ai.md): behaviour trees, looking ahead, and finding the way
- [Light and graphics](docs/graphics.md): shadows, ray tracing, lamps
- [Inside the engine](docs/inside.md): what is in which file, and the limits
- [The Shrine Archer](games/archer/README.md): how its courtyard and enemies are made

## The games

| Program | Controls |
|---|---|
| **The Shrine Archer** | WASD move, mouse looks, left click shoots, hold the right button to aim and draw then left click for a power shot, hold Shift to run while stamina lasts, Space jumps, C dashes, Escape opens the menu |
| Dungeon (2D) | WASD or arrows move, Space attacks, M mutes, R restarts, Escape opens the menu |
| AI Lab (3D) | WASD run, Shift sneaks, Space jumps, click throws a stone, V shows what the robots think, Escape opens the menu |
| Crystal Island (3D) | W/S move, A/D or the mouse turn, Space jumps, Enter goes on to the next island, M mutes, R restarts, Escape opens the menu |
| Cube test (speed) | Arrows or drag turn, wheel zooms, Space stops the spin, B adds 10,000 then 100,000 cubes, V shows the real speed, Escape quits |
| Showroom (models, physics) | WASD move, Shift walks slowly, mouse looks, wheel zooms, Space jumps, Q kicks, F or click throws balls, X blast, 1 to 7 animations, T moves the sun, Escape opens the menu |

| Gamepad | Move | Other |
|---|---|---|
| The Shrine Archer | Left stick, right stick looks | RT shoots, hold LT to aim and draw a power shot, hold LB to run, A jumps, B dashes, Start opens the menu |
| Dungeon | Left stick or cross | A or X attacks, Back mutes, Start opens the menu |
| Crystal Island | Left stick, right stick turns | A jumps, Y next island, Back mutes, Start opens the menu |
| Showroom | Left stick, right stick looks | A jumps, X kicks, RT throws, LT blast, Y dances, B waves, RB moves the sun, Start opens the menu |

Plug a gamepad in before or while playing.

These are the usual keys. Change them in the menu under Settings, Change the controls.

In every game F5 saves, F9 loads that save, and F11 switches full screen. The menu has three more slots
and the settings: volume, full screen, ray tracing, shadows, sharpness, view, looking speed and so on.
Settings and saved games are in `%APPDATA%\Blood Games\<game>`. Press Windows+R and paste that to look.

## Contributing

Help is welcome, from a typo to a new renderer. Fork the repository, make your change on a branch, and open a pull request;
the owner reviews it and merges it into `main`. [How to do that](CONTRIBUTING.md).

Good places to start: trying it on AMD and Intel graphics cards, or on Linux with a real card and sound; water; Bengali, Hindi or Arabic letters; exporting games on a Mac.

## Licences

Shonit Engine and its example games are under the [MIT licence](LICENSE), apart from the parts named here.

SDL3 (zlib licence, with our changes), stb's picture and OGG readers (public domain) and cgltf (MIT) are in `render/vendor`.
Box3D (MIT) is in `physics/vendor`. The fonts Inter and Saira Condensed are under the SIL Open Font License, in `render/font/OFL.txt` and `render/font/OFL-Saira.txt`.

**Three models were made by other people** and keep their own licences: the shrine maiden and the arrow (CC BY 4.0, so keep
[their credits](games/archer/models/CREDITS.md) when you share the game) and [the robot](games/showroom/models/CREDITS.md) (CC0).
The other models, the pictures, the music and the sounds were made for these games and are under the MIT licence too.
