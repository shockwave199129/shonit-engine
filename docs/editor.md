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

### The light of a level

**World light** shows the sun, the sky and the camera on the right. "Give this level its light" writes them into the level's file, and
from then on they count instead of what the game's code says. Drag a number, or click it and type.

| For | Try |
|---|---|
| Noon | Sun height 60, strength 3, light of the sky 1 |
| Evening | Sun height 8, strength 2.5, sky colour 7f98c4 |
| Night | Sun strength 0, sky colour 0b1220, light of the sky 0.6 |
| A dark building | Sun strength 0, light of the sky 0.05 to 0.1, and lamps |

A lamp is a thing like any other. Add one, and its strength, reach, colour and shadows are on the right, with lines that show how far it
shines. "Cone" makes a spotlight of it, which shines down until you tilt the thing. **Bright view** lights a dark level while you work on it,
and changes nothing in the game.

Any kind of thing can shine. In `things.json`:

```
{"kind": "torch", "look": [...], "lamp": {"color": "#ffb765", "strength": 5, "reach": 9, "at": [0, 2, 0]}}
```

`cone`, `"shadows": false` and `way`, where a spotlight points inside the thing, go in there too. For a flat lamp such as a ceiling panel, `"panel": [1.2, 0.28]` is how wide and deep its face is; all of it then shines. `scene.draw_world(world)` lights all of it, so a game needs no code for this.

### Wet areas

A kind with `wet` turns its box into a wet area, with puddles on the floor and streaks on the walls:

```
{"kind": "wet area", "size": [6, 3, 6], "wet": {"amount": 0.6, "rain": 0}}
```

Add one, make it as large as the place that should be wet, and set "Wet" and "Rain" on the right. To pick it again, click the small box in
the middle of its floor. The editor shows the puddles and the rings in them, but not the falling drops, which a game draws with one line:
[Wet floors, puddles and rain](graphics.md#wet-floors-puddles-and-rain).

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
