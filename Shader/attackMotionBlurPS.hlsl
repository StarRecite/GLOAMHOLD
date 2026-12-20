#include "common.hlsl"

float4 main(PS_IN input) : SV_Target
{
    return float4(Material.Diffuse.rgb, Material.Diffuse.a * input.col.a);
}
