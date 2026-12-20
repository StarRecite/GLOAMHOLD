#include "common.hlsl"

cbuffer ShadowBuffer : register(b6)
{
    matrix LightViewProjection;
    float4 ShadowParameters;
}

struct ShadowVertex
{
    float4 Position : SV_POSITION;
    float2 Texcoord : TEXCOORD0;
};

ShadowVertex main(float3 position : POSITION0, float3 normal : NORMAL0, float2 uv : TEXCOORD0,
    float3 minimum : WALLMIN0, float3 extent : WALLEXTENT0)
{
    ShadowVertex result;
    const float4 worldPosition = mul(float4(minimum + position * extent, 1.0), World);
    result.Position = mul(worldPosition, LightViewProjection);
    const float uExtent = normal.x != 0 ? extent.z : extent.x;
    const float vExtent = normal.y != 0 ? extent.z : extent.y;
    result.Texcoord = uv * max(float2(uExtent, vExtent) / 3.0, 0.25);
    return result;
}
