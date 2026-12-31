#!/bin/bash
# Starts programs one after another on a screen that nobody sees, with the graphics worked out by the processor.
# Each has to open its graphics, draw more than a plain window or a message, and close when asked.
#   bash .github/scripts/try.sh PICTURES PROGRAM...
set -u
pictures=$1; shift
mkdir -p "$pictures"; pictures=$(cd "$pictures" && pwd)
export DISPLAY=:97 SDL_AUDIO_DRIVER=dummy
Xvfb :97 -screen 0 1280x800x24 >/dev/null 2>&1 &
screen=$!
home=
trap 'kill $screen 2>/dev/null; rm -rf "$home"' EXIT
for _ in $(seq 50); do xdpyinfo >/dev/null 2>&1 && break; sleep 0.1; done

bad=0
for program in "$@"; do
    name=$(basename "$program")
    home=$(mktemp -d)
    picture="$pictures/${name// /-}.png"
    HOME=$home XDG_DATA_HOME=$home "$program" >"$home/out.txt" 2>&1 &
    game=$!
    # A processor needs its time for this. Look until there is something to see.
    colors=0
    for _ in $(seq 45); do
        sleep 2
        kill -0 $game 2>/dev/null || break
        import -window root "$picture"
        colors=$(identify -format %k "$picture")
        [ "$colors" -gt 400 ] && break
    done
    kill -TERM $game 2>/dev/null
    for _ in $(seq 60); do kill -0 $game 2>/dev/null || break; sleep 0.5; done
    kill -KILL $game 2>/dev/null && late=yes || late=
    wait $game 2>/dev/null; code=$?
    log=$(find "$home" -name log.txt | head -1)
    why=
    [ $code -eq 0 ] || why="it ended with code $code"
    [ -z "$late" ] || why="it did not close"
    [ "$colors" -gt 400 ] || why="it drew only $colors colours"
    [ -n "$log" ] && grep -q "Graphics: vulkan" "$log" || why="it did not open its graphics"
    if [ -n "$why" ]; then
        bad=1
        echo "FAILED  $name: $why"
        cat "$home/out.txt"; [ -z "$log" ] || cat "$log"
    else echo "ok      $name: $colors colours"; fi
    rm -rf "$home"; home=
done
exit $bad
