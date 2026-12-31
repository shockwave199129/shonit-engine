# My Game

A 3D game made with Shonit Engine: collect every coin, then run to the flag.

| To do this | Do that |
|---|---|
| Change the level | Open the game in Shonit Editor. F2 plays it |
| Change what a thing looks like or does | `things.json` |
| Change the rules, the speed, the texts | `game/game.blood` |
| Add a model | Put a `.glb` file in `models` and load it, as `docs/making-a-game.md` says |
| Give the game to others | Shonit Editor, Export a game |

By hand, in the engine's main folder:

```
blood build mygame.main --release -o mygame.exe
```
