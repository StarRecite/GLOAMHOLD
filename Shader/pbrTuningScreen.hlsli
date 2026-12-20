#ifndef PBR_TUNING_SCREEN
#define PBR_TUNING_SCREEN
cbuffer PbrScreenBuffer : register(b13)
{
    matrix PbrViewProjection;
    matrix PbrInverseViewProjection;
    matrix PbrView;
    float4 PbrEye;
    float4 PbrViewport;
    float4 PbrScreenOptions;
};

float2 PbrScreenUv(float3 world)
{
    const float4 clipPosition = mul(float4(world, 1), PbrViewProjection);
    if (clipPosition.w <= 1e-4) return -1.0.xx;
    return clipPosition.xy / clipPosition.w * float2(.5, -.5) + .5;
}

float3 PbrWorldPosition(float2 uv, float depth)
{
    const float4 clip = float4(uv * float2(2, -2) + float2(-1, 1), depth, 1);
    const float4 world = mul(clip, PbrInverseViewProjection);
    return world.xyz / max(world.w, 1e-5);
}

int2 PbrPixel(float2 uv)
{
    return int2(PbrViewport.xy + uv * PbrViewport.zw);
}

float2 PbrEncodeNormal(float3 n)
{
    const float3 oct = n / max(dot(abs(n), 1.0.xxx), 1e-5);
    const float2 axes = step(0.0, oct.xy) * 2.0 - 1.0;
    const float2 folded = oct.z < 0 ? (1.0 - abs(oct.yx)) * axes : oct.xy;
    return folded * .5 + .5;
}

float3 PbrDecodeNormal(float2 rg)
{
    float2 oct = rg * 2.0 - 1.0;
    float3 n = float3(oct, 1 - abs(oct.x) - abs(oct.y));
    n.xy -= (step(0.0, n.xy) * 2.0 - 1.0) * saturate(-n.z);
    return normalize(n);
}
#endif
