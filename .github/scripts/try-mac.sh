#!/bin/bash
# Starts programs one after another on a Mac and takes a picture of the screen with each. Each has to open its
# graphics with Metal, still run after a while, and close when asked. Whether the pictures are right, a person has to see.
#   bash .github/scripts/try-mac.sh PICTURES PROGRAM...
set -u
pictures=$1; shift
mkdir -p "$pictures"
export SDL_AUDIO_DRIVER=dummy
home=
trap 'rm -rf "$home"' EXIT

bad=0
for program in "$@"; do
    name=$(basename "$program")
    home=$(mktemp -d)
    # The second name is the one that Apple's own code goes by.
    HOME=$home CFFIXED_USER_HOME=$home "$program" >"$home/out.txt" 2>&1 &
    game=$!
    why=
    for _ in $(seq 20); do sleep 1; kill -0 $game 2>/dev/null || break; done
    kill -0 $game 2>/dev/null || why="it stopped by itself"
    screencapture -x "$pictures/${name// /-}.png" || echo "no picture of $name"
    kill -TERM $game 2>/dev/null
    for _ in $(seq 60); do kill -0 $game 2>/dev/null || break; sleep 0.5; done
    kill -KILL $game 2>/dev/null && why="it did not close"
    wait $game 2>/dev/null; code=$?
    [ $code -eq 0 ] || why="${why:-it did not end well} (code $code)"
    log=$(find "$home" -name log.txt | head -1)
    [ -n "$log" ] && grep -q "Graphics: metal" "$log" || why="${why:+$why, and }it did not open its graphics"
    if [ -n "$why" ]; then bad=1; echo "FAILED  $name: $why"; else echo "ok      $name"; fi
    cat "$home/out.txt"; [ -z "$log" ] || cat "$log"
    rm -rf "$home"; home=
done
exit $bad
