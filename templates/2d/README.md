# My Game

A 2D game made with Shonit Engine: collect every coin without touching the red ones, then go through the door.

| To do this | Do that |
|---|---|
| Change a map | Start the game, open `levels/level1.txt` in any text editor, change it and save. The game shows it at once |
| Add a map | Make `levels/level3.txt` and add it to `LEVELS` at the top of `main.blood` |
| Change the rules, the speed, the texts | `main.blood` |
| Use your own pictures | `a.pixel_file("games/mygame/hero.png")` while loading, then `f.picture(...)`, as `docs/making-a-game.md` says |
| Give the game to others | Shonit Editor, Export a game |

In the letters of a map, `#` is wall, `.` floor, `@` the player, `o` a coin, `x` an enemy and `>` the door.

By hand, in the engine's main folder:

```
blood build mygame.main --release -o mygame.exe
```
