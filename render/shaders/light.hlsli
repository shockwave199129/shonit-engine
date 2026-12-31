// What every step that lights 3D things knows of the sun, the sky and the camera.
cbuffer Light : register(b0, space3) {
    float4x4 sun_view;  // from the world to the shadow picture
    float4 sun;         // xyz: direction towards the sun, w: ambient light for simple materials
    float4 sky;         // rgb: sky colour as on screen, w: distance where fog hides everything, or 0
    float4 from;        // xyz: where the camera is, w: 1 when the frame is in linear light
    float4 power;       // x: sun strength, y: 1 when there are shadows, z: size of a shadow pixel
    float4 rays;        // x: rays to the sun, y: its size, z: where the tree of things starts, w: rays for each pixel of a mirror
    float4 bounced;     // x: 1 when bounce.hlsl has worked out the light that bounces, yz: the size of one of our pixels,
                        // w: how strong the light of the sky is, less than 1 indoors
};
// The sun has the upper two thirds of the shadow picture. The rest is for lamps.
static const float2 SUN_PART = float2(1.0, 2.0 / 3.0);

// Directions as two numbers.
float2 pack_normal(float3 n) {
    n.xy /= abs(n.x) + abs(n.y) + abs(n.z);
    return n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * select(n.xy >= 0.0, (float2)1.0, (float2)-1.0);
}
float3 open_normal(float2 p) {
    float3 n = float3(p, 1.0 - abs(p.x) - abs(p.y));
    float t = saturate(-n.z);
    n.xy += select(n.xy >= 0.0, (float2)-t, (float2)t);
    return normalize(n);
}
