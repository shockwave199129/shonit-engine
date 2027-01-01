# Making a game

## Begin with a game that works

Build Shonit Editor once and start it:

```
blood build studio.main --release -o editor.exe
.\editor.exe
```

Press **New game**, type a name, choose 3D or 2D, and press **Create it**. The editor makes a small game that already works,
builds it and opens it. From then on it is in the editor's list. Without the window it is:

```
.\editor.exe new 3d "Space Cats"
.\editor.exe open space_cats
```

Its files are in `games/space_cats`, and all of them are yours to change:

| File | What it is | 3D | 2D |
|---|---|---|---|
| `levels` | The levels | Made with the mouse in the editor, F2 plays them | Maps as text. Save one while the game runs, and it changes at once |
| `things.json` | What each kind of thing looks like and how it moves | Yes | |
| The rules | Start with `update`: it runs 60 times a second. `draw` says what is seen | `game/game.blood` | `main.blood` |
| `editor` | The game's own level editor. Players never get it | Yes | |
| `game.json` | The title that players see. The code has it too, in `main.blood` | Yes | Yes |

After changing the rules, open the game from the editor's list again. That builds it with the new code, and shows what the
compiler says if there is a mistake. To give the game to others, press **Export a game**.

### A new thing, from start to end

In a 3D game, this makes hearts that throw the player into the air:

1. In `things.json`, copy the `coin` entry, call it `"heart"` and change its `color`.
2. In `game/game.blood`, below `if kind == "coin" { ... }`, add:

```blood
if kind == "heart" {
    g.world.remove(id)
    g.world.edit(me, { mut e => e.vel.y = 14.0 })
    a.play(g.art.coin)
}
```

3. Open the game in Shonit Editor, press **Add**, choose `heart`, click in the level, save, and press F2.

## The smallest game, by hand

Copy `games/dungeon` to `games/mygame`. In `package.blood`, change `dungeon` to `mygame`. Delete the
copied tests, then replace `main.blood` with:

```blood
namespace mygame

pub struct Game { x: f32 = 100.0 }

fn update(mut g: Game, i: engine.Input, mut _a: render.Audio) -> engine.Next {
    if i.pressed(.Escape) { return .Quit }
    g.x += i.axis_x() * 4.0
    .Continue
}

fn draw(g: Game, mut s: render.Scene) {
    s.rect(g.x, 200.0, 40.0, 40.0, render.rgb(0xff8844))
    s.text("Hello", 20.0, 20.0, 24.0, render.rgb(0xffffff))
}

pub fn main() -> u8 {
    provide { render.Host } {
        render.play<Game>("My game", 800, 600, [], { mut _a => Game {} }, update, draw)
    }
}
```

Run `blood pkg lock`, then `blood build mygame.main -o mygame.exe`. `update` runs 60 times a second.
`draw` only lists what to show. Load meshes, pictures and sounds in the function before `update`, as the
example games do:

```
let hero = a.pixel_file("games/mygame/assets/hero.png")   // PNG, JPG, BMP or TGA
let song = a.sound_file("games/mygame/assets/music.ogg")  // OGG or WAV
```

Then draw with `s.picture(hero, ...)`, and in `update` call `a.play(sound)` or `a.music(song, 0.4)`.

Sounds that go on all the time have layers of their own. Ask for them in every step:

```blood
a.layer(2, .Some(rain), 0.8, 0.0)            // a number for the layer, its sound, how loud, and from which side
a.tune(1, .Some(if fight { drums } else { calm }), 0.7)   // the same for music
```

Another sound on the same layer fades in while the old one fades out, and `.None` lets it fade away.
Dungeon's hero and slime are small PNG files, so you can repaint them in any picture editor.

## Use 3D models

Put `.glb` or `.gltf` files in your game's folder, such as `games/mygame/models`. Load them before the game starts:

```
let hall = a.model_file("games/mygame/models/hall.glb", 0.0)    // as large as in the file
let robot = a.model_file("games/mygame/models/robot.glb", 1.7)  // 1.7 high, standing on the ground
```

In `draw`, show one with `s.model(hall, math.Mat4.IDENTITY)`. For a character, keep an `engine.Motion` in
your game: `Motion.new("Idle")`, then in `update` call `motion.play("Run")` or
`motion.play_once("Punch", 0.7)`, and `motion.step(1.0)` once. Draw it with `s.character(robot, place,
motion)`. One animation flows into the next. A wrong name stops the game with a list of the right ones.

`s.figure(render.Figure { ... })` can do more: `arms` is a second motion for the upper body, so that a
character aims while its legs run, `lean` bends it to aim up or down, and `tint` colours it. See the hero
and the reapers in `games/archer/game/game.blood`.

For people, a material can carry the mark `"extras": {"surfaces": "..."}`. Its metal and roughness picture then
also says where there is skin (red) and hair (alpha), and those are lit as skin, hair and cloth. Pictures of
models with bones can be up to 4096 pixels wide, others up to 2048.

Models have no walls of their own. The showroom's are boxes in `games/showroom/levels/hall.json`, and `tools/hall.py` builds
its hall from those.

A model in a folder called `own`, such as `games/mygame/models/own/robot.glb`, takes the place of `robot.glb`. Git leaves
those folders out, so they are for models that you may use but not hand out. Exported games take them along instead of the usual ones.

### Check your files

In Shonit Editor: **Export a game**, **Check a game**. Or without a window:

```
.\editor.exe check mygame
```

It opens every model, picture and level of the game and says what is wrong before a player finds out:

| It looks for | For example |
|---|---|
| Missing pictures | A `.gltf` whose pictures were not copied along |
| Compression that the engine cannot read | Draco, Meshopt, WebP and KTX2 |
| Animations | No name, the same name twice, damaged, only one pose, times that go backwards |
| Pictures that are too large | More than 2048 pixels, or 4096 for a character. It also adds up what they take on the graphics card |
| Materials | Fully metallic by mistake, which looks nearly black, or a picture without a UV map |
| Things without a body | One can walk through them. That may be meant, so it is only a note |
| Size and direction | Made in centimetres, lying down, feet not on the ground, or far beside its middle |
| Levels | Kinds that do not exist, two things in the same place, things that are lost far away |

"Wrong" has to be mended. "Look" may be as you want it. The command ends with 1 when something is wrong, so a script can stop there.
Whether a model faces the right way cannot be known from its file: it should look along +z, which is towards you in Blender's front view.

## Entities

Everything on an island is an entity made of the same components. A thing in a level file can have any
of them, and takes the rest from its kind in `things.json`:

| Component | Example | What it does |
|---|---|---|
| `look` | `[{"mesh": "box", "color": "#c98b4b"}]` | What it looks like: one or more meshes. `at` and `size` place each one |
| `body` | `{"how": "solid", "size": [1, 1, 1]}` | `solid` to stand on, `mover` to fall and walk, `touch` to notice being touched |
| `path` | `{"to": [6, 0.5, -10], "seconds": 3}` | Travels there and back, carrying whoever stands on it |
| `lamp` | `{"color": "#ffb765", "strength": 5, "reach": 9}` | Shines, with shadows. [More](editor.md#the-light-of-a-level) |
| `wet` | `{"amount": 0.6, "rain": 1}` | Makes everything in its box wet, with puddles. [More](editor.md#wet-areas) |
| `air` | `{"what": "steam", "amount": 1}` | Steam, smoke, sparks, dust, drips or fire comes out of it. [More](graphics.md#steam-smoke-sparks-dust-drips-and-fire) |
| `water` | `{"clear": 0.6, "waves": 0.4}` | Its box is full of water. [More](graphics.md#water) |
| `cloth` | `{"pins": "top", "wind": 0.3}` | A cloth hangs in its box. [More](graphics.md#cloth) |
| `spin` | `115` | Turns, in degrees a second |
| `bob` | `0.08` | Floats up and down |
| `name` | `"lift"` | Lets code find this one thing |

So this turns any block into a lift: `{"kind": "block", "at": [3, 0, 3], "size": [2, 1, 2], "path":
{"to": [3, 5, 3], "seconds": 2}}`.

### Several floors, stairs and ladders

A mover climbs steps of up to 0.35 metres and slopes of up to about 45 degrees by itself, so stairs are a row of solid boxes, each a little
higher than the one before. For a ladder, for deep water or for flying, hold it up yourself:

```blood
world.glide(me, math.Vec3.new(0.0, 1.4, 0.0))   // in each step: straight up. Zero holds still
```

What stands in the way still stops it. Leave it out, and it falls and walks as before. Ways for enemies (`engine.Paths`) are worked out for one
floor at a time.

In code, `engine.World` holds the entities: `world.step()` moves them, `world.touched_by(me)` says what
was touched, `world.edit(id, ...)` changes one, and `scene.draw_world(world)` draws them all. See
`games/crystal/game/game.blood`. Dungeon is simple enough not to use it.

In your own game, pass the file names where the starter game has `[]`. Read them with `a.text(0)` while
loading, and look for `i.new_text(0)` in `update` to follow changes.

## Physics

Give a body `"how": "loose"` and it falls, stacks, tumbles and can be pushed:

```
{"kind": "ball", "look": [{"mesh": "ball"}],
 "body": {"how": "loose", "shape": "ball", "weight": 6, "bounce": 0.7, "grip": 0.6}}
```

`shape` is `box`, `ball` or `tube`, `weight` is in kilograms, `bounce` goes from 0 to 1, and `grip` from 0
(ice) up. `"tilt": [20, 0, 0]` on a thing leans it, which makes a slope out of a block. Movers walk up
slopes of up to 50 degrees and steps of up to 35 cm, ride lifts and shove loose things.

In code, add `Dep { name: "physics", allow_ffi: true }`, provide `physics.Solver` in `main`, and call
`physics.step(mut world)` in place of `world.step()`. Then:

| Call | What it does |
|---|---|
| `world.make("ball", place)` | Adds a thing of a kind from the file of kinds |
| `world.edit(id, { mut e => e.vel = ... })` | Pushes or throws it |
| `world.blast(place, 7.0, 11.0)` | An explosion |
| `world.hits` | What hit what in this step, and how hard, for sounds |
| `physics.look(world, a, b, me)` | The first thing on a line, for shots, cameras and guards |

A thousand crates in motion take about 2 ms a step.

## Particles and pathfinding

`render.Particles` holds sparks, dust, smoke and fire. Make one while loading, call
`parts.add(place, render.Burst.sparks())`, `parts.step()` in `update`, and `scene.draw_particles(parts)` after
setting the camera. Every number of a `Burst` can be changed. `a.glow(texture, 5.0)` makes anything shine.

`engine.Paths.new(world, reach, cell, wide)` makes a map of where walkers fit. `paths.lead_to(goal)` works
out the ways to one goal, and `paths.way(place)` gives the direction from any place. One map serves any
number of enemies. [Making characters think](ai.md) goes on from here, with behaviour trees and enemies that plan.

`scene.hold_mouse = true` lets the mouse turn the view without dragging. `scene.project(place)` says where a
3D place is in the window, for bars and names.

## Menu, settings and saved games

`render.GameMenu` is a ready-made menu. Keep one in your game, give it each step first with
`menu.update(input)`, and stand still while `menu.open`. It says what the player wants: `.Save { slot }`,
`.Load { slot }`, `.Restart` or `.Quit`. Draw it last with `menu.draw(mut scene)`. `audio.use(menu.settings)`
and `scene.use(menu.settings)` make the settings count.

Saving is yours, because only you know what there is to save. Put it in a struct with
`@derive(std.Json)`. `world.save()` gives every entity's place and speed for it, and `world.restore(...)`
puts a freshly loaded level back. The end of `games/crystal/game/game.blood` is a short example.

A new save is written completely before it replaces the old one, which stays as a spare, so a crash or a
power cut does not cost both. While you make a game these files
are plain text. An exported game locks them, so that players cannot change them.

### A game that saves by itself

A menu can have a style of its own, with numbered rows, a light that glides to the picked one, your game's name as a picture, and credits:

```blood
menu.look = .Some(render.MenuLook { accent: 0xff7a1c, second: 0x5fe3f0, sign: .Some(picture), sign_shape: 2.0, version: "v0.1", credits: ["#My Game", "Made by me"] })
```

`scene.sign(text, x, y, size, color)` writes in the same narrow letters as that menu.

For checkpoints in place of slots, make the menu like this:

```blood
let menu = render.GameMenu.new(false)
menu.begin_with("My Game")
```

The game then opens on a page with "Continue" and "New game". Call `menu.checkpoint(place, text)` whenever the player has got
somewhere, but not in the middle of a fight. There is only ever one saved game: "New game" asks first, throws it away and gives you
`.Restart`. "Continue", and "Load last checkpoint" in the pause menu, give you `.Load { slot }` with the slot `render.AUTO`.

While `menu.starting()`, draw your world without bars and hints. `menu.skip_start()` goes past the page at once, for tests and editors.

## Let players change the keys

Write the game with its usual keys, such as `i.pressed(.Space)`. List them once, when the game starts:

```blood
menu.let_change([
    engine.Control.new("Jump", .Space, .PadA)
    engine.Control.new("Shoot", .MouseLeft, .PadRightTrigger)
])
```

Then read the input through the menu in each step, after `menu.update`:

```blood
let i = menu.controls.translate(i)
```

"Change the controls" now appears in Settings. Whatever key the player picks for jumping, your game sees `.Space`.
For texts on the screen, `menu.controls.name_of("Jump", false)` gives the key's name, or the gamepad button's with `true`.
Escape, F3, F5, F9, F11 and the gamepad's Start keep their use.
