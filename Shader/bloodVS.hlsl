#include "common.hlsl"
cbuffer ShadowBuffer : register(b6) {
    matrix LightViewProjection;float4 ShadowParameters;float4 PlayerShadowParameters;float4 PlayerFootPosition;
    matrix TorchLightViewProjection[3];float4 TorchShadowParameters[3];
};
struct LIT_PS_IN {
    float4 pos:SV_POSITION;float4 col:COLOR0;float2 tex:TEXCOORD0;
    float4 shadowPosition:TEXCOORD1;float3 directLight:TEXCOORD2;
    float3 worldPosition:TEXCOORD3;float3 worldNormal:TEXCOORD4;
    float4 torchShadowPosition0:TEXCOORD5;float4 torchShadowPosition1:TEXCOORD6;float4 torchShadowPosition2:TEXCOORD7;
};
LIT_PS_IN main(VS_IN input) {
    LIT_PS_IN o=(LIT_PS_IN)0;
    const float4 world=mul(input.pos,World);
    o.pos=mul(mul(world,View),Projection);o.worldPosition=world.xyz;
    o.worldNormal=normalize(mul(float4(input.nrm.xyz,0),World).xyz);
    o.col=input.col;o.tex=input.tex;
    o.directLight=saturate(-dot(Light.Direction.xyz,o.worldNormal))*Light.Diffuse.rgb;
    o.shadowPosition=mul(world,LightViewProjection);
    o.torchShadowPosition0=mul(world,TorchLightViewProjection[0]);
    o.torchShadowPosition1=mul(world,TorchLightViewProjection[1]);
    o.torchShadowPosition2=mul(world,TorchLightViewProjection[2]);
    return o;
}
