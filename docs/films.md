# Making cutscenes

A cutscene plays inside the running game: the camera goes its own way for a while, and things move. The engine reads scenes from a file and
says where everything is at each moment. Your game draws its world as always and does what the events say.

```json
{"films": [
  {"name": "arrival",
   "shots": [
     {"seconds": 5, "from": [30, 20, 50], "to": [20, 12, 44], "look": [0, 10, 0], "view": 44},
     {"seconds": 4, "from": [3, 1.5, 6], "look": [0, 1, 0], "until": "said_all"},
     {"seconds": 3, "home": true}
   ],
   "tracks": [
     {"name": "ship", "keys": [{"t": 0, "at": [0, 40, 0], "value": 1}, {"t": 5, "at": [0, 0, 0], "turn": 90}, {"t": 6, "value": 0}]}
   ],
   "cues": [{"t": 5, "does": "sound thud"}, {"t": 6, "does": "say hello", "cond": "friendly"}]}
]}
```

| In a shot | What it does |
|---|---|
| `from`, `to` | Where the camera is at the start and at the end. Without `to` it stands still |
| `look`, `look_to` | What it looks at |
| `view`, `view_to` | The width of view in degrees |
| `shake` | How much it trembles, in metres |
| `until` | Ends the shot only when your game says that this is true, such as when everybody has finished speaking |
| `home` | Goes over to the game's own camera, so that the player takes over without a cut |
| `even` | Moves evenly in place of easing in and out |

A track has keys with a time `t`, and with `at`, `turn` in degrees, `value` and `clip`, the animation from there on. What a key leaves out
stays as it was. `cut` jumps in place of going. Names of tracks, events and conditions mean only what your game makes of them.

```blood
let films = engine.read_films(text)?                 // when loading. A mistake is named
g.film = .Some(engine.Playing.new(films[0]))

// In each step, while it plays. The game itself stands still meanwhile.
for event in p.step({ cond => g.is_true(cond) }) { g.do_it(event) }
if p.done { g.film = .None }

// When drawing
let v = p.view()
scene.eye = v.eye.add(own_eye.sub(v.eye).scale(v.home))
scene.target = v.look.add(own_target.sub(v.look).scale(v.home))
if p.place("ship") is .Some((at, turn)) { scene.model(ship, math.Mat4.from_rotation_translation(math.Quat.from_rotation_y(turn), at)) }
let flames = p.value("ship")
```

`p.skip(...)` ends a scene at once and returns the events that had not happened yet, because what they change still counts.
