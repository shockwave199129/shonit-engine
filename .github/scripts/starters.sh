#!/bin/bash
# Makes a new game of each kind with the editor, as anyone would, then tests and builds it.
#   bash .github/scripts/starters.sh ./shonit-editor
# Leaves the programs starter-3d, starter-3d-editor and starter-2d (with .exe on Windows), to be started afterwards.
set -eu
editor=$1
case $(uname -s) in MINGW* | MSYS*) exe=.exe ;; *) exe= ;; esac
for kind in 3d 2d; do
    game="starter_${kind}_try"
    "$editor" new $kind "Starter ${kind} try"
    if [ $kind = 3d ]; then inside=games/$game/game; else inside=games/$game; fi
    sed "s/mygame/$game/g" ".github/starters/${kind}_tests.blood" > "$inside/starter_tests.blood"
    if [ $kind = 3d ]; then blood test "$game.game"; else blood test "$game"; fi
    blood build "$game.main" --release -o "starter-$kind$exe"
done
blood build starter_3d_try.editor.main --release -o "starter-3d-editor$exe"
# Opening one starts it as a program of its own, which goes on after the editor has ended.
"$editor" open starter_3d_try
sleep 3
if [ -n "$exe" ]; then taskkill //F //IM starter_3d_try-editor.exe; else pkill -f finished/play/starter_3d_try-editor; fi
