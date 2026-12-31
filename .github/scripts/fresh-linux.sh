#!/bin/sh
# Inside a fresh system: installs what linux.sh asks for, builds SDL, and starts a program that uses it.
set -eu
. /etc/os-release
echo "== $PRETTY_NAME"
script=/engine/render/vendor/sdl-rays/linux.sh
[ "$ID" != debian ] || apt-get update -q
sh $script packages | tee /tmp/packages
sed 's/^sudo //' /tmp/packages > /tmp/install.sh
yes | sh /tmp/install.sh > /tmp/install.txt 2>&1 || { tail -40 /tmp/install.txt; exit 1; }
sh $script
cat > /tmp/try.c <<'END'
#include <SDL3/SDL.h>
#include <stdio.h>
int main(void) {
    int v = SDL_GetVersion();
    printf("SDL %d.%d.%d\nVideo:", v / 1000000, v / 1000 % 1000, v % 1000);
    for (int i = 0; i < SDL_GetNumVideoDrivers(); i++) printf(" %s", SDL_GetVideoDriver(i));
    printf("\nAudio:");
    for (int i = 0; i < SDL_GetNumAudioDrivers(); i++) printf(" %s", SDL_GetAudioDriver(i));
    puts("");
    SDL_SharedObject *own = SDL_LoadObject("libSDL3.so.0");
    if (!own || !SDL_LoadFunction(own, "SDL_CreateGPURayScene")) return puts("This is not our SDL"), 1;
    return 0;
}
END
# As in render/package.blood.
cc /tmp/try.c -I/engine/render/vendor/include -o /tmp/try -L/usr/local/lib -Wl,-rpath,/usr/local/lib -lSDL3
/tmp/try | tee /tmp/said
for driver in wayland x11 pipewire pulseaudio alsa; do grep -qw $driver /tmp/said || { echo "$driver is missing"; exit 1; }; done
