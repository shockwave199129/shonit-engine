# Making levels

## Shonit Editor

The editor is a program of its own. Nothing of it is in the games, so players never get it.

```
blood build studio.main --release -o editor.exe
.\editor.exe
```

"New game" makes a game of your own, as [Making a game](making-a-game.md) shows, and it comes first in the list.

Pick a level, and it opens as the game itself draws it, with the same models and light. F2, or Play, starts the
game with your changes. F2 again, or Quit in the game's menu, comes back.

| Do this | With |
|---|---|
| Look and fly | Hold the right mouse button and use the mouse, WASD, E up and Q down. Shift is faster. The wheel goes forwards |
| Pick something | Click it, or its name in the list. Ctrl+click picks more, Ctrl+A everything, Escape nothing |
| Go to it | F, or click its name twice |
| Move | Drag it over the ground, or pull an arrow after W. The arrow keys move it by one step |
| Turn, resize | Pull the ring after E, or a square after R |
| Type an exact value | Click a number on the right. Dragging it sideways changes it too |
| Add something | "Add" on the left, click a kind, then click in the level. Escape stops |
| Copy, remove | Ctrl+D, Delete |
| Undo, redo | Ctrl+Z, Ctrl+Y |
| Save | Ctrl+S. Closing the window asks first if something is not saved |

"Steps" sets how finely things move, and turns go by 5 degrees unless it is off. "Unseen walls" shows the blocks that
stop the player but are never drawn. The first save after starting the editor keeps the old file beside it, with `.bak`
added. The editor has its own settings and saved games, so trying a level does not touch your real ones.

### A game that you made by hand in the editor

Games that begin with "New game" have an editor already. Another game whose level is an `engine.Level` file can be edited too:

1. Split it as `games/showroom` is: the game in `games/mygame/game`, called `mygame.game`, and a `main.blood` beside that
   folder with only `main`. Add `"games/mygame/game"` to `workspace.blood`. A program cannot be used by another
   program, but a game without its `main` can.
2. Give the game `create`, `try_level`, `look_at`, `light` and `draw_level`, as in `games/showroom/game/game.blood`.
3. Copy `studio/showroom.blood`, change the names, and list the level in `studio/main.blood` and the game in
   `studio/package.blood`.

## Edit the levels as text

Start a game, open one of its level files in an editor such as VS Code, change it and save. The game
picks the change up within a second. If the file has a mistake, the game says which line and waits.

- `games/dungeon/levels/*.txt` are maps drawn in text: `#` wall, `.` floor, `@` hero, `s` slime, `g`
  gold, `>` stairs. To add a level, add its file to `LEVELS` at the top of `games/dungeon/main.blood`.
- `games/crystal/levels/*.json` list the things on each island. `at` is x, y (up), z of the middle of its
  underside, and `size` is width, height, depth. `"ground": false` makes an island in the sky.
- `games/crystal/things.json` says what each kind of thing is like. Change a crystal there and every
  crystal changes.
