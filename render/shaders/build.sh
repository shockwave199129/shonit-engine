#!/bin/sh
# Rebuilds render/shaders.h and render/shaders_metal.h, the same shaders for Macs. Only needed after changing one.
# Needs Microsoft's dxc and SDL's shadercross (https://github.com/libsdl-org/SDL_shadercross) on PATH.
set -e
cd "$(dirname "$0")"
out=../shaders.h
metal=../shaders_metal.h
echo "// Made by shaders/build.sh from the .hlsl files beside it. Do not edit." | tee $out > $metal
# File, shader model, entry point, then perhaps a name and flags for another version of the same file.
build() {
    name=${4:-$1}
    for kind in dxil spv; do
        flag=
        [ $kind = spv ] && flag=-spirv
        # Asking the card's own ray tracing needs newer SPIR-V.
        [ $kind = spv ] && [ $2 = ps_6_5 ] && flag="-spirv -fspv-target-env=vulkan1.2"
        dxc -T $2 -E $3 -O3 -Wno-ignored-attributes $flag $5 $1.hlsl -Fo built.$kind
        echo "static const unsigned char ${name}_$3_$kind[] = {" >> $out
        xxd -i < built.$kind >> $out
        echo "};" >> $out
        # Macs have no ray tracing hardware that SDL can ask, so they do without those shaders.
        case $kind$name$3 in dxil*|*hard*|*bounce*|*guide*) ;; *)
            stage=fragment
            [ $2 = vs_6_0 ] && stage=vertex
            shadercross built.spv -s SPIRV -d MSL -t $stage -e $3 --msl-version 2.3.0 -o built.metal
            echo "static const char ${name}_$3_metal[] =" >> $metal
            sed 's/\\/\\\\/g; s/"/\\"/g; s/^/"/; s/$/\\n"/' built.metal >> $metal
            echo ";" >> $metal
            rm built.metal
        esac
        rm built.$kind
    done
}
for name in lit shadow; do
    build $name vs_6_0 vs_main
    build $name vs_6_0 vs_bent
    build $name ps_6_0 fs_main
done
build lit ps_6_0 fs_main rays -DRAYS
build lit ps_6_5 fs_main hard "-DRAYS -DHARD"
build lit ps_6_0 fs_guide
build bounce ps_6_5 fs_trace bounce -DHARD
build bounce ps_6_0 fs_blur
build film vs_6_0 vs_main
build film ps_6_0 fs_main
build sky ps_6_0 fs_main
build air vs_6_0 vs_main
build air ps_6_0 fs_main
build water vs_6_0 vs_main
build water ps_6_0 fs_main
build water ps_6_0 fs_main water_rays -DRAYS
build water ps_6_5 fs_main water_hard "-DRAYS -DHARD"
build flat vs_6_0 vs_main
build flat ps_6_0 fs_main
