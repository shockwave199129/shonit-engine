// Only how far away things are, seen from the sun or, before tracing rays, from the camera.

cbuffer View : register(b0, space1) { float4x4 camera; };
cbuffer Skeleton : register(b1, space1) { float4 first_bone; };
ByteAddressBuffer bones : register(t0, space0);

struct VIn {
    [[vk::location(0)]] float3 pos : TEXCOORD0;
    [[vk::location(4)]] float4 x_axis : TEXCOORD4;
    [[vk::location(5)]] float4 y_axis : TEXCOORD5;
    [[vk::location(6)]] float4 z_axis : TEXCOORD6;
    [[vk::location(7)]] float4 origin : TEXCOORD7;
};
struct Bent {
    [[vk::location(9)]] float4 joints : TEXCOORD9;
    [[vk::location(10)]] float4 weights : TEXCOORD10;
};

float4 place(VIn v) {
    precise float4 world = v.x_axis * v.pos.x + v.y_axis * v.pos.y + v.z_axis * v.pos.z + v.origin;
    precise float4 clip = mul(camera, world);
    return clip;
}

float4 vs_main(VIn v) : SV_Position { return place(v); }

// Written the same way as in lit.hlsl, so that both give the same depth to the last digit.
float4 vs_bent(VIn v, Bent b) : SV_Position {
    precise float4 rows[3] = { (float4)0, (float4)0, (float4)0 };
    for (int i = 0; i < 4; i++) {
        uint at = (uint)(first_bone.x + b.joints[i]) * 3;
        for (int r = 0; r < 3; r++) rows[r] += asfloat(bones.Load4((at + r) * 16)) * b.weights[i];
    }
    float4 p = float4(v.pos, 1.0);
    precise float3 to = float3(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p));
    v.pos = to;
    return place(v);
}

void fs_main() {}
