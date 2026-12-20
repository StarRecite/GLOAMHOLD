cbuffer FlameConstants : register(b6) { float FlameTime; float EmissiveIntensity; float NoiseFrequency; float FluidMix; float FluidAvailable; float3 FlamePadding; }
Texture2D<float4> FluidTexture : register(t15);
struct PS_IN { float4 pos : SV_POSITION; float4 col : COLOR0; float2 uv : TEXCOORD0; nointerpolation float spark : TEXCOORD1; };
float hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
float valueNoise(float2 p) {
    float2 cell=floor(p), f=frac(p); f=f*f*(3.0-2.0*f);
    return lerp(lerp(hash(cell),hash(cell+float2(1,0)),f.x),lerp(hash(cell+float2(0,1)),hash(cell+float2(1,1)),f.x),f.y);
}
float4 main(PS_IN input) : SV_TARGET {
    if(input.spark>0.5) {
        float alpha=(1.0-smoothstep(0.15,1.0,length((input.uv-0.5)*2.0)))*input.col.a;
        return float4(input.col.rgb*EmissiveIntensity*alpha,alpha);
    }
    float2 uv = input.uv; uv.y += FlameTime * 0.55;
    float noise = valueNoise(uv * float2(7.0,12.0) + float2(FlameTime*0.23,0));
    float edgeNoise = (valueNoise(uv * float2(4.0,9.0) + 17.0) - 0.5) * 0.20;
    float silhouette = saturate(1.0 - abs(input.uv.x - 0.5 + edgeNoise) * 1.85) * saturate(1.0 - input.uv.y * 0.20);
    float alpha = saturate(silhouette * (0.68 + noise * 0.42)) * input.col.a;
    float height = saturate(1.0 - input.uv.y);
    float fluidTemperature = 0;
    if (FluidAvailable > .5)
    {
        uint width, textureHeight;
        FluidTexture.GetDimensions(width, textureHeight);
        int2 cell = int2(saturate(float2(input.uv.x, height)) * float2(width - 1, textureHeight - 1));
        float4 fluid = FluidTexture.Load(int3(cell, 0));
        float density = saturate(fluid.z);
        fluidTemperature = saturate(fluid.w);
        alpha *= lerp(1.0, saturate(density * 1.5), saturate(FluidMix));
    }
    // The original procedural mask still had alpha at a sheet's rectangular edge.
    alpha *= smoothstep(0.0,0.14,input.uv.x)*(1.0-smoothstep(0.86,1.0,input.uv.x));
    alpha *= 1.0-smoothstep(0.94,1.0,height);
    float3 flameColor;
    if (height < 0.22) flameColor = lerp(float3(1.0,0.38,0.035), float3(1.0,0.82,0.28), height / 0.22);
    else if (height < 0.72) flameColor = lerp(float3(1.0,0.82,0.28), float3(1.0,0.34,0.025), (height-0.22)/0.50);
    else if (height < 0.92) flameColor = float3(1.0,0.27,0.018);
    else flameColor = lerp(float3(1.0,0.24,0.015), float3(0.66,0.025,0.004), (height-0.92)/0.08);
    float core = exp(-abs(input.uv.x-0.5)*6.0) * (1.0-smoothstep(0.62,0.90,height));
    flameColor += float3(0.20,0.12,0.025) * core;
    flameColor = lerp(flameColor, flameColor * lerp(float3(1.0,.25,.08), float3(1.0,1.05,.58), fluidTemperature),
        saturate(FluidMix) * step(.5, FluidAvailable));
    return float4(flameColor * EmissiveIntensity * alpha, alpha);
}
