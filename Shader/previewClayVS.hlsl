#include "common.hlsl"
PS_IN main(VS_IN input)
{
    PS_IN output=(PS_IN)0;
    output.pos=mul(input.pos,mul(mul(World,View),Projection));
    float3 normal=normalize(mul(float4(input.nrm.xyz,0),World).xyz);
    float key=saturate(dot(normal,normalize(float3(-0.4,0.8,-0.4))));
    float fill=saturate(dot(normal,normalize(float3(0.6,0.4,0.5))));
    // Preview-only neutral surface, independent of game time/vertex colors.
    output.col=float4(0.65*(0.30+0.55*key+0.15*fill).xxx,1);
    output.tex=input.tex;
    return output;
}
