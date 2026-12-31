// 2D things in window pixels: plain shapes, text and pictures. All of them blend with what is below.

cbuffer Window : register(b0, space1) {
    float4 size;  // xy: width and height in pixels
};

struct VIn {
    float2 pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 color : TEXCOORD2;
    float kind : TEXCOORD3;  // 0: plain, 1: text, 2: picture
};

struct VOut {
    float4 clip : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    nointerpolation float kind : TEXCOORD2;
};

VOut vs_main(VIn v) {
    VOut o;
    o.clip = float4(v.pos.x * 2.0 / size.x - 1.0, 1.0 - v.pos.y * 2.0 / size.y, 0.0, 1.0);
    o.uv = v.uv;
    o.color = v.color;
    o.kind = v.kind;
    return o;
}

[[vk::combinedImageSampler]] Texture2D<float4> picture : register(t0, space2);
[[vk::combinedImageSampler]] SamplerState how : register(s0, space2);

float4 fs_main(VOut i) : SV_Target0 {
    float4 c = picture.Sample(how, i.uv);
    // For text the texture holds the distance to the letter's edge, which is at 0.5. Spreading the
    // step over one screen pixel keeps letters sharp at every size.
    float cover = saturate((c.r - 0.5) / max(fwidth(c.r), 0.0001) + 0.5);
    if (i.kind < 0.5) return i.color;
    if (i.kind < 1.5) return float4(i.color.rgb, i.color.a * cover);
    return c * i.color;
}
