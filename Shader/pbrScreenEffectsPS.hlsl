Texture2D SceneTexture : register(t0);
#include "pbrTuningPost.hlsli"

float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET
{
    const float depth = ReadSceneDepth(uv);
    if (depth >= 1) return 0;
    const int2 pixel = PbrPixel(uv);
    const float3 source = PbrToLinear(SceneTexture.Load(int3(pixel, 0)).rgb);
    float3 shaded = source;
    const float3 world = PbrWorldPosition(uv, depth);
    if (PbrScene.Reflections.x > .5)
    {
        const float4 material = SurfaceGeometry.Load(int3(pixel, 0));
        if (material.a > 0)
        {
            const float4 reflected = ScreenReflection(world, material);
            shaded = lerp(shaded, reflected.rgb, reflected.a);
        }
    }
    // Only upsample the change, keeping the full-resolution scene texture sharp.
    return float4(shaded - source, 0);
}
