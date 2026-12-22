// nui_frame.hlsl: the two shaders nui_frame.cpp draws the resource pages and the page's cursor with, inside the
// game's own picture. Compiled once into nui_frame_shaders.h (no shader compiler is needed at run time):
//   fxc /nologo /T vs_5_0 /E vs_main /O3 /Qstrip_reflect /Qstrip_debug /Vn kNuiFrameVs /Fh vs.h nui_frame.hlsl
//   fxc /nologo /T ps_5_0 /E ps_main /O3 /Qstrip_reflect /Qstrip_debug /Vn kNuiFramePs /Fh ps.h nui_frame.hlsl
// One quad per draw (four vertices of a triangle strip, made from SV_VertexID: no vertex buffer). The picture is
// premultiplied BGRA (as Windows.Graphics.Capture gives it): the pipeline blends with ONE / INV_SRC_ALPHA.

cbuffer Draw : register(b0) {
    float4 rect;  // x0, y0 (top left), x1, y1 (bottom right), in clip space
    float4 opt;   // x: 1 = the target is linear (scRGB, FP16): sRGB is linearised; y: its brightness (1 = 80 nits)
};
Texture2D<float4> pic : register(t0);
SamplerState smp : register(s0);

struct V {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

V vs_main(uint id : SV_VertexID) {
    float2 uv = float2(id & 1, id >> 1);
    V o;
    o.pos = float4(lerp(rect.xy, rect.zw, uv), 0, 1);
    o.uv = uv;
    return o;
}

float3 srgbToLinear(float3 c) {
    return c <= 0.04045 ? c / 12.92 : pow(abs((c + 0.055) / 1.055), 2.4);
}

float4 ps_main(V i) : SV_Target {
    float4 c = pic.Sample(smp, i.uv);
    if (opt.x > 0.5 && c.a > 0) c.rgb = srgbToLinear(saturate(c.rgb / c.a)) * c.a * opt.y;
    return c;
}
