# Contributing to Shonit Engine

Help is welcome: code, fixes, tests, guides, example games, models and sounds, or a report of what went wrong on your computer.

**Nobody pushes to `main`.** Every change comes as a pull request, and only [@shockwave199129](https://github.com/shockwave199129)
merges it. You do not need to be given access to anything: work in your own copy (a fork).

## A change, step by step

1. For something large, such as a new feature or a changed file format, open an issue first, so that you don't build
   something that cannot be merged.
2. Press **Fork** on GitHub, then get your copy and make a branch:

   ```
   git clone https://github.com/YOUR-NAME/shonit-engine.git
   cd shonit-engine
   git switch -c what-it-is-about
   ```
3. Make the change. The [README](README.md#start) says how to build, and [Inside the engine](docs/inside.md) what is in which file.
4. Run every test, and play the games that your change could touch:

   ```
   blood test
   ```
5. Commit, push to your fork, and open a pull request to `main`:

   ```
   git add .
   git commit -m "Say what changed"
   git push -u origin what-it-is-about
   ```
6. If something is asked for, push more commits to the same branch. The pull request updates itself.

## What makes a change easy to merge

- One subject for each pull request. A fix and a new feature are two.
- A test for what you fixed or added, where one is possible. Tests are in the files that end in `_tests.blood`.
- A screenshot or short clip for anything that can be seen, and the graphics card, driver and system you tried it on.
- Code that looks like the code around it: short, few layers, comments that say why.
- The guides in `docs` say the same as the code.
- After changing a shader, run `render/shaders/build.sh` and commit `render/shaders.h` too.
- `ship/seal.h` and `ship/old_glibc.h` are copies of those in `render`. Change both.
- A new library only after an issue about it, and only with a licence that fits MIT.

## Models, pictures, sounds and music

Only add what you made yourself, or what its licence lets anyone hand on (such as CC0 or CC BY). "Free download" is not
enough, and neither is a model without a named licence. Add a line to the game's `models/CREDITS.md` with who made it,
where it is from, its licence, and what you changed. If a program or an AI made it, say which one.

For models that you may use but not hand on, make a folder called `own` beside the usual ones, such as
`games/archer/models/own/slime.glb`. A model there takes the place of the one with the same name on your computer only: Git leaves the folder out.

Never commit a `release.key`. It locks your exported games, and Git leaves it out too.

## Licence

Shonit Engine is under the [MIT licence](LICENSE). By opening a pull request you say that the work is yours to give, and that
it may be used under the same licence. Models and sounds may have their own licence if `CREDITS.md` names it.

## Reporting a problem

[Open an issue](https://github.com/shockwave199129/shonit-engine/issues/new/choose). For a game that stopped, add `log.txt` from
`%APPDATA%\Blood Games\<game>` (on Linux, `~/.local/share/Blood Games/<game>`). Read it first: it may name folders of your computer.

If you found a way to do harm with it, do not write it in an open issue. Use **Report a vulnerability** on the repository's Security page.
