Texture2D SceneTexture : register(t0); SamplerState LinearSampler : register(s0);
cbuffer BloomConstants : register(b6) { float2 TexelSize; float Threshold; float Intensity; float BlurRadius; float BloomEnabled; float2 Padding; }
float4 main(float4 pos:SV_POSITION,float2 uv:TEXCOORD0):SV_TARGET {
    float3 c=SceneTexture.Sample(LinearSampler,uv).rgb;
    float brightness=max(c.r,max(c.g,c.b));
    return float4(c*saturate((brightness-Threshold)/max(brightness,0.0001)),1);
}
