Texture2D SourceTexture : register(t0); SamplerState LinearSampler : register(s0);
cbuffer BloomConstants : register(b6) { float2 TexelSize; float Threshold; float Intensity; float BlurRadius; float BloomEnabled; float2 Padding; }
float4 main(float4 pos:SV_POSITION,float2 uv:TEXCOORD0):SV_TARGET {
    float2 d=TexelSize*BlurRadius; float3 c=SourceTexture.Sample(LinearSampler,uv).rgb*0.227027;
    c+=(SourceTexture.Sample(LinearSampler,uv+d*1.384615).rgb+SourceTexture.Sample(LinearSampler,uv-d*1.384615).rgb)*0.316216;
    c+=(SourceTexture.Sample(LinearSampler,uv+d*3.230769).rgb+SourceTexture.Sample(LinearSampler,uv-d*3.230769).rgb)*0.070270;
    return float4(c,1);
}
