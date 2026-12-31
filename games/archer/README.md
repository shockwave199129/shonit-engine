# The Shrine Archer

A shrine maiden defends her courtyard with a bow, through five waves of enemies.

## The shrine

`games/archer/levels/courtyard.json` places everything in the courtyard: gates, lanterns, trees, walls,
rocks and casks. Move, turn or copy them there while the game runs. Each kind is drawn as
`games/archer/models/shrine/<kind>.glb`. `ground.glb` holds the ground and the paths, and `land.glb` the hills and the mountains.

## The enemies

Green slimes hop, slam down and split in two. Blue reapers keep away and throw fire that follows you. In wave
5 comes the purple reaper: it slams, whirls, charges and calls slimes, and grows wild below half strength. A
circle on the ground shows where a blow will land. Dashing throws everyone near you back. Heads of reapers
count double. How they act is in `Game.hop`, `Game.haunt` and `Game.reap` in `games/archer/game/game.blood`, and their
sizes are in `games/archer/things.json`.

The enemies and the fox in front of the hall are sculpted by `tools/figures.py`: change a number, run it, and start the game
to see the result.

Who made the models is in `models/CREDITS.md`.
