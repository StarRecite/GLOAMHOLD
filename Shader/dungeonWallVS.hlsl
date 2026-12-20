// The unit box is shared by all wall runs. Instance bounds reproduce the
// world-space box and its existing per-face stone texture repeat.
#define main ShadeWallVertex
#include "litTextureVS.hlsl"
#undef main

struct DUNGEON_WALL_IN
{
    float3 position : POSITION0;
    float3 normal : NORMAL0;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float3 minimum : WALLMIN0;
    float3 extent : WALLEXTENT0;
};

LIT_PS_IN main(DUNGEON_WALL_IN input)
{
    VS_IN vertex;
    vertex.pos = float4(input.minimum + input.position * input.extent, 1.0);
    vertex.nrm = float4(input.normal, 0.0);
    vertex.col = input.color;
    const float uExtent = input.normal.x != 0.0 ? input.extent.z : input.extent.x;
    const float vExtent = input.normal.y != 0.0 ? input.extent.z : input.extent.y;
    vertex.tex = input.uv * max(float2(uExtent, vExtent) / 3.0, 0.25);
    return ShadeWallVertex(vertex);
}
