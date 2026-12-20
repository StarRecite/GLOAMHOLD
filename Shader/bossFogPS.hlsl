#include "common.hlsl"

cbuffer BossFogTime : register(b10)
{
    float4 FogTime;
}

// A depth-tested veil at the arena entrance. The two triangles on each side
// share the same UVs, so the gate has the same appearance from either room.
float4 main(in PS_IN input) : SV_Target
{
    float2 uv = input.tex;
    float edge = smoothstep(0.0f, 0.15f, uv.x) * smoothstep(0.0f, 0.15f, 1.0f - uv.x);
    float wisps = sin(uv.x * 29.0f + uv.y * 12.0f + FogTime.x * 0.7f) *
        sin(uv.y * 23.0f - uv.x * 9.0f - FogTime.x * 0.45f);
    float glow = 0.5f + 0.5f * wisps;
    float3 color = lerp(float3(0.055f, 0.063f, 0.085f), float3(0.24f, 0.27f, 0.33f), glow);
    return float4(color, (0.78f + 0.12f * glow) * lerp(0.8f, 1.0f, edge) * FogTime.y);
}
