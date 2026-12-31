#!/bin/sh
# Rebuilds render/shaders.h. Needs Microsoft's dxc on PATH, and only after changing a shader.
set -e
cd "$(dirname "$0")"
out=../shaders.h
echo "// Made by shaders/build.sh from the .hlsl files beside it. Do not edit." > $out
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
build flat vs_6_0 vs_main
build flat ps_6_0 fs_main
