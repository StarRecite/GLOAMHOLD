cbuffer WorldBuffer : register(b0)
{
    matrix World;
}

cbuffer ShadowBuffer : register(b6)
{
    matrix LightViewProjection;
    float4 ShadowParameters;
}

struct VS_IN
{
    float4 pos : POSITION0;
    float4 nrm : NORMAL0;
    float4 col : COLOR0;
    float2 tex : TEXCOORD0;
};

struct ShadowVertex
{
    float4 Position : SV_POSITION;
    float2 Texcoord : TEXCOORD0;
    float4 Normal : TEXCOORD1;
    float4 Color : TEXCOORD2;
};

ShadowVertex main(VS_IN input)
{
    ShadowVertex result;
    const float4 worldPosition = mul(input.pos, World);
    result.Position = mul(worldPosition, LightViewProjection);
    result.Texcoord = input.tex;
    result.Normal = input.nrm;
    result.Color = input.col;
    return result;
}
