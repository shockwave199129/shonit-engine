# Light and graphics

## Light

All of these are set on the scene in `draw`, and are off unless you turn them on:

| Setting | What it does |
|---|---|
| `s.shadows = 45.0` | Shadows up to 45 metres from the camera |
| `s.real = true` | Light as in a photograph, with a sky and a sun. Best with models |
| `s.rays = true` | Ray tracing: exact shadows, softer further away, and true mirrors |
| `s.ray_count = 8` | Smoother edges on ray traced shadows, at a cost. The default is 4 |
| `s.hardware = true` | With `s.rays`, uses the ray tracing hardware in the graphics card, if it has any |

`a.finish(texture, metal, rough)` turns a plain texture into a mirror, gold, plastic and so on.

Ray tracing covers sunlight and what shiny surfaces mirror. There are two ways to do the same work:

- **In ordinary shaders.** This works on any graphics card that runs the engine.
- **In the card's ray tracing hardware**, through DXR 1.1 on Windows and Vulkan ray queries on Linux, but not on a Mac. It
  is meant for NVIDIA RTX, AMD RX 6000 and Intel Arc cards, and newer ones, on Windows 10 version 2004 or later.

### Ray tracing hardware in your own game

```blood
s.rays = true
s.hardware = true
```

Add `s.bounce_count = 4` in a `real` scene, and light also bounces between dull surfaces: red gates tint
what is near them, and places the sky does not reach are dark. Four rays leave each surface in a frame. What
they find is averaged with earlier frames and smoothed as far as chance explains the differences.

That is all. The engine builds what the hardware needs from your meshes and models, and characters
are built anew in each frame. If the card has no such hardware, or something goes wrong, the shaders take
over and the picture stays the same. `s.has_hardware` tells which it will be.

A game with a `GameMenu` needs nothing at all: `s.use(settings)` follows the player, who finds
"Hardware" under Settings, Ray tracing. Only cards that have it offer it.

Ship the `SDL3.dll` from the main folder with your game, not one from SDL's website. SDL cannot reach
this hardware by itself, so ours has eight functions more. With the official one a game still runs, just
without the hardware. `render/vendor/sdl-rays` holds the changes and how to build it.

If a game crashes while it tries the hardware for the first time, the next start leaves the hardware alone, so
that the player can turn it off in the menu.

## Evening light and lamps

With `real` light, a low sun turns the light orange and paints an evening sky with clouds, the first stars
and a moon. Try `scene.sun = math.Vec3.new(-0.8, 0.25, 0.4)`. `scene.lamp(place, 0xff8a34, 2.4, 7.5)` adds a
light such as a lantern: its colour, its strength and how many metres it reaches. The 16 nearest count, and
they go through walls. In a model file, a material that shines by itself (emission) glows, and one with the
mark `"extras": {"leaves": "..."}` lets the sun shine through.

### Lamps with shadows, and spotlights

```blood
scene.light(render.Lamp { at: place, color: 0xffb765, strength: 5.0, reach: 9.0 })
scene.light(render.Lamp { at: place, color: 0xdcebff, strength: 14.0, reach: 14.0, cone: 60.0, way: math.Vec3.new(0.0, -1.0, 0.0) })
```

Walls, things and characters stop this light, with rays or without. The haze in the air is lit only where the light gets to, so a
spotlight has a beam. For a flat light such as a ceiling panel, a tube or a window, give the size of its face:
`panel: math.Vec2.new(1.2, 0.3)`, and `side` for the way its width goes. Then light, haze and shine come from all of it.
`haze: false` makes a light whose place cannot be seen in the air or in shiny things, for lighting up a character. What glows by itself throws no shadow, so a lamp may stand inside its own glass. There is room for
the shadows of 5 lamps that shine all round; a spotlight needs a sixth of that. Those furthest away go without. Each lamp with
shadows draws what is around it again, up to six times, so give a small lamp a small `reach` and `shadows: false`.

`scene.sky_power` is how much light comes from the sky all round. In a closed room, set it to about 0.05 and `sun_power` to 0.

Hills and other far things in a model file can carry the mark `"extras": {"scenery": "..."}`. Rays then pass them
by, which saves a great deal of time.

When a game would fall below 60 frames a second, 3D is drawn smaller for a while and enlarged with sharp
edges. Players can turn this off with "Keep 60 frames per second" in the settings.

## How it uses the GPU

Meshes, textures and letters stay on the graphics card. Each frame the CPU sends only where things
go; the card moves, lights and draws them, and draws copies of the same mesh in one go. On Windows it
uses Direct3D 12. SDL should fall back to Windows' own software renderer when there is no graphics
card, but nobody has tried that yet.
