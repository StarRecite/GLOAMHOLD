#include "pbrColorSpace.hlsli"
#include "pbrTuningBuffers.hlsli"
#include "pbrTuningScreen.hlsli"

Texture2D<float> ScreenDepth : register(t14);
Texture2D<float4> SurfaceGeometry : register(t15);

float ReadSceneDepth(float2 uv)
{
    if (any(uv < 0) || any(uv >= 1)) return 1.0;
    return ScreenDepth.Load(int3(PbrPixel(uv), 0));
}

float ViewDistance(float3 world)
{
    return abs(mul(float4(world, 1), PbrView).z);
}

float4 ScreenReflection(float3 world, float4 material)
{
    const float3 n = PbrDecodeNormal(material.rg);
    const float roughness = material.b;
    const float3 toward = normalize(world - PbrEye.xyz);
    const float3 ray = reflect(toward, n);
    if (dot(n, toward) >= 0 || roughness > .85) return 0;
    const float3 origin = world + n * (0.04 + roughness * .08);
    const float maxDistance = PbrScene.Reflections.z;
    float frontDistance = 0.0;
    bool wasInFront = false;
    [loop] for (uint i = 1; i <= 16; ++i)
    {
        const float step = i / 16.0;
        float distance = maxDistance * step * step + .07;
        const float3 p = origin + ray * distance;
        const float2 uv = PbrScreenUv(p);
        if (any(uv <= 0) || any(uv >= 1)) return 0;
        const float depth = ReadSceneDepth(uv);
        if (depth >= 1.0)
        {
            wasInFront = true;
            frontDistance = distance;
            continue;
        }
        const float difference = ViewDistance(p) - ViewDistance(PbrWorldPosition(uv, depth));
        if (difference < 0)
        {
            wasInFront = true;
            frontDistance = distance;
            continue;
        }
        if (!wasInFront) continue;

        float2 hitUv = uv;
        float hitDifference = difference;
        [unroll] for (uint refine = 0; refine < 3; ++refine)
        {
            const float mid = (frontDistance + distance) * .5;
            const float3 q = origin + ray * mid;
            const float2 middle = PbrScreenUv(q);
            const float z = ReadSceneDepth(middle);
            const float error = z >= 1 ? -1 : ViewDistance(q) - ViewDistance(PbrWorldPosition(middle, z));
            if (error < 0) frontDistance = mid;
            else
            {
                distance = mid;
                hitUv = middle;
                hitDifference = error;
            }
        }
        if (hitDifference > PbrScene.Reflections.w) return 0;
        const float edge = min(min(hitUv.x, hitUv.y), min(1 - hitUv.x, 1 - hitUv.y));
        const float fresnel = lerp(material.a, 1.0, pow(1.0 - saturate(-dot(n, toward)), 5.0));
        const float weight = saturate(fresnel * (1 - roughness) * (1 - step) *
            smoothstep(0.0, .09, edge) * PbrScene.Reflections.y);
        const float3 color = SceneTexture.Load(int3(PbrPixel(hitUv), 0)).rgb;
        return float4(PbrToLinear(color), weight);
    }
    return 0;
}

float3 GradeScene(float3 radiance)
{
    const float warmth = PbrScene.WhiteBalanceBloom.x;
    const float tint = PbrScene.WhiteBalanceBloom.y;
    radiance *= exp2(PbrScene.Grade.x + float3(warmth * .60 - tint * .15, tint * .35, -warmth * .60 - tint * .15));
    const float gray = dot(radiance, float3(.2126, .7152, .0722));
    radiance = max(0.0, lerp(gray.xxx, radiance, PbrScene.Grade.w));
    radiance = .18 * pow(radiance / .18, PbrScene.Grade.z);
    if (PbrScene.Grade.y > 1.5)
        return saturate((radiance * (2.51 * radiance + .03)) / (radiance * (2.43 * radiance + .59) + .14));
    if (PbrScene.Grade.y > .5) return radiance / (1.0 + radiance);
    return saturate(radiance);
}
