# Making characters think

Four parts work together, and each can be used alone:

| Part | What it answers | Where |
|---|---|---|
| Senses | What does it see and hear? | Your game, with `physics.look` and `engine.in_view` |
| A mind | What does it want to do now? | `engine.Mind`, a behaviour tree in a file |
| Looking ahead | Which choice would end best? | `engine.foresee`, Monte Carlo tree search |
| Walking | How does it get there? | `engine.Paths` and `engine.Walker` |

To see all of them, open **AI Lab** in Shonit Editor, press F2 and then V. Its rules are in `games/ai_lab/game/game.blood`.

## A mind in a file

```json
{"first": [
    {"name": "hunting", "all": [{"when": "sees you"}, {"do": "chase"}]},
    {"name": "searching", "all": [{"when": "knows where you were"}, {"do": "go there"}, {"do": "look round"}, {"do": "forget it"}]},
    {"do": "walk the round"}
]}
```

| Part | What it does | Elsewhere it is called |
|---|---|---|
| `"first": [...]` | The first one that works out. An earlier one interrupts a later one at once | Selector |
| `"all": [...]` | One after another. Conditions in it have to stay true | Sequence |
| `"when": "..."`, `"not": "..."` | Asks your game something | Condition, inverter |
| `"do": "..."` | Tells your game to do something | Action |
| `"wait": 1.5` | Seconds of nothing | Wait |
| `"best": ["...", "..."], "every": 0.6` | Your game picks the best action, and thinks again after so many seconds | Utility or planner |
| `"name": "..."` | For you, when you look at what it thinks | |

The words are yours. The engine does not know what "chase" means; your game does it:

```blood
let mind = engine.Mind.parse(a.text(2))?
mind.check(["chase", "go there", "look round", "forget it", "walk the round"], ["sees you", "knows where you were"])?
```

`check` finds a word that is written wrongly, and says which there are. All characters of a kind share one mind, and each has a mood
of its own:

```blood
// Ten times a second.
let now = mind.think(mut robot.mood, 0.1, { asks => asks == "sees you" && robot.sees }, { _choices => 0 })

// In every step.
match robot.mood.now() {
    "chase" => walk_to(player)
    "look round" => if turned_enough { robot.mood.done() }
    _ => {}
}
```

Say `done()` or `failed()` when an action is over, and the mind goes on from there. Until then it keeps to it, unless something more important
comes up. `mood.fresh` is true when an action has just begun, and `mood.trail` is why, such as "hunting > thinks ahead".

List the file in your game's `FILES`, and changes to it count while the game runs.

## Looking ahead

Some choices cannot be written down as rules: run after the player, cut the way off, or wait? `engine.foresee` plays the situation through
many times in the imagination, tries what goes well more often, and says which first choice ended best.

```blood
let seen = engine.foresee(start, engine.Foresight { tries: 120, depth: 10 }, mut luck, 3, { mut now, choice, mut luck =>
    // Change `now` as if half a second had passed with this choice, and with what the player might do.
    // Return true when it is over.
}, { end => if end.caught { 1.0 } else { 0.0 } })
```

- `start` is a small copy of the situation, such as a few places and a clock. The real world is much too large to copy that often
- More `tries` make it cleverer, and fewer make it easier to beat, so this is a good setting for difficulty
- `seen.worth` says how good each choice looked, from 0 to 1

In AI Lab, 120 tries of 10 choices take about 0.05 ms. Use it for a "best" in a mind, and leave clear things to "when".

## Walking

```blood
let ways = engine.Paths.for_walker(world, engine.Walks { reach: 14.0, cell: 0.4, wide: 0.7 })
ways.lead_to(goal)                                              // a few times a second
let speed = walker.steer(ways, here, goal, others, engine.STEP) // in every step
world.edit(id, { mut e => e.vel = math.Vec3.new(speed.x, e.vel.y, speed.z) })
```

- Everyone with the same goal can share one map of ways. A hundred enemies then cost hardly more than one
- `Walks` also has `middle`, how high the walker steps and how tall it is, and `loose`, for crates that lie in the way. When something
  has moved, make the map again
- A `Walker` starts and stops softly, keeps away from `others`, and steps aside when it is stuck. `walker.there` and `walker.lost` say how
  it went, and `ways.metres(here)` how far it still is
- The map is flat: one floor at a time. Stairs between floors, lifts and jumps are not in it yet
