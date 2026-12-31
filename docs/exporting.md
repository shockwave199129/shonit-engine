# Exporting a game

## Make the folder for players

In Shonit Editor, press "Export a game for players" and pick one. Or without a window:

```
.\editor.exe export archer
```

It builds the game and puts it in `finished`, for example in `finished/The Shrine Archer`:

| File | What it is |
|---|---|
| `The Shrine Archer.exe` | The game, with its icon and without a console window |
| `game.shonit` | Every level, model, picture and sound, locked |
| `SDL3.dll` | The window, graphics and sound |
| `Licences` | The names of everyone whose work is in the game. Leave them in |

On Linux the folder has `libSDL3.so.0` and `icon.png` instead, and all of it is also in `finished/<title>.tar.gz`.

Players need the whole folder. On Windows, pack it into a zip to send it. On Linux, send the `.tar.gz`: a zip often forgets
that a file is a program, and then the game does not start. Export again after each change.

Everything in the game's folder goes along (with models from `own` folders instead of those they replace), except code, `.md` files, keys, old copies and the icon. A file that lies
somewhere else does not, so keep all files of a game in `games/<game>`.

### An icon

Put a square picture, 256 pixels or larger, in `games/<game>/icon.png`. Without one the game gets Shonit's.

### Your own game

Add its package name and its title to `GAMES` in `studio/main.blood`. The title has to be the one in the game's `main`,
and it must be allowed as the name of a file, so without `:` or `?`.

## The key

The first export makes `games/<game>/release.key`. The game's files and its players' saved games are locked with it.

- **Keep a copy somewhere safe.** With a new key, players lose their saved games when they update.
- **Do not share it or put it on GitHub.** `.gitignore` leaves it out.

## How safe the lock is

Nothing can open `game.shonit` or a saved game without the key: not a zip program, not a model viewer, not a text editor. They
use ChaCha20-Poly1305, the same kind of lock as secure websites. Changing a single byte is noticed, and the game says that the
file is damaged.

But a game has to be able to open its own files, so its key is hidden inside the program. Someone with enough skill and
time can take the program apart and find it. That is so for every game, also for those with expensive protection. The lock
keeps out nearly everyone, not everyone.

Settings stay readable, so that players can repair them.

## Windows warns about new programs

Windows shows "Windows protected your PC" for programs from makers it does not know. Players can press "More info" and
"Run anyway". It goes away when you sign the program with a certificate, which costs money each year, or when many people have
run it. Shops such as Steam do not have this problem. Sign after exporting: the lock allows for that.

## For Linux players, from Windows

A game is exported for the system that the editor runs on. Windows can run Linux in a window of its own, with WSL:

1. In PowerShell as administrator: `wsl --install -d Ubuntu-24.04`, then restart the computer.
2. In Ubuntu, install Blood as its page says, and get the engine with `git clone`. Do not build in `/mnt/e`, which is slow.
3. `sh render/vendor/sdl-rays/linux.sh`, then `blood build studio.main --release -o shonit-editor`
4. `./shonit-editor export archer`

Copy `games/archer/release.key` from Windows first, so that both versions of the game have the same key.

WSL is good for exporting, but not for judging speed: games there often draw without the graphics card. For a real test, start
the computer from a USB stick with Ubuntu.

Exported games run on Ubuntu 22.04, Debian 12, Fedora 36, SteamOS 3 and newer, on computers with an Intel or AMD processor. Players
need nothing else than their graphics driver. Saved games are in `~/.local/share/Shonit Games`.

## When a game crashes

An exported game writes `log.txt` in `%APPDATA%\Shonit Games\<title>`: the computer, the graphics card and everything that
went wrong. After a crash, the next start keeps it as `crash.txt` and asks the player to send it to you. When the program itself
broke, there is also `crash.dmp`, which Visual Studio opens. Neither is ever sent by itself.

Write lines of your own into it with `render.note("Wave 3 begins")`. Games that are not exported write their log in
`%APPDATA%\Blood Games\<title>`.

## Find out what is slow

While you make a game, F3 shows where the time of each frame goes. Exported games do not have it.

| Line | Slow because of |
|---|---|
| Game rules | Your `update` |
| Listing what to draw | Your `draw` |
| Preparing and sending | Many separate things to draw, or many bones |
| Waiting for the card or screen | The graphics card has much to do: fewer rays, lower sharpness. Or the game is quick and waits for the screen, which is fine |

The white line is what 60 frames a second allow. "Slowest 1 in 100" shows stutter that the mean hides.

To see parts of your rules, name them in `update`. Each lasts until the next one:

```blood
render.part("Enemies")
for n in 0..g.enemies.len() { g.think(n) }
render.part("Physics")
physics.step(mut g.world)
```

Shift+F3 writes the last 600 frames to `profile.csv` in the game's folder in `%APPDATA%\Blood Games`, for a spreadsheet.
