#include "pbrTuningBuffers.hlsli"
Texture2D BaseTexture : register(t0);
SamplerState MaterialSampler : register(s0);

void main(float2 uv : TEXCOORD0)
{
    const float alpha = Pbr.Maps.x > .5 && ((uint)PbrSource.y & 1u) != 0 ?
        BaseTexture.Sample(MaterialSampler, uv).a : 1;
    clip(alpha * Pbr.Occlusion.w - Pbr.Modes.z);
}
