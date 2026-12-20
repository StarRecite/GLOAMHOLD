#include "pbrTuningBuffers.hlsli"

Texture2D g_PbrAoMap : register(t7);
Texture2D g_PbrEmissiveMap : register(t8);
Texture2D g_PbrCoatNormalMap : register(t9);
Texture2D g_PbrBentNormalMap : register(t10);

bool HasPbrMap(uint bit, float mode)
{
    return mode > 0.5 && (((uint)PbrSource.y & bit) != 0);
}

float3 PbrUnit(float3 v, float3 fallback)
{
    float lengthSquared = dot(v, v);
    return lengthSquared > 1e-20 ? v * rsqrt(lengthSquared) : fallback;
}

struct PbrTangentFrame
{
    float3 T;
    float3 B;
    float Valid;
};

PbrTangentFrame PbrFrame(float3 p, float2 uv, float3 n)
{
    const float3 dx = ddx(p), dy = ddy(p);
    const float2 tu = ddx(uv), tv = ddy(uv);
    const float3 x = cross(dy, n), y = cross(n, dx);
    const float3 t = x * tu.x + y * tv.x;
    const float3 b = x * tu.y + y * tv.y;
    const float lengthSquared = max(dot(t, t), dot(b, b));
    PbrTangentFrame frame = (PbrTangentFrame)0;
    if (abs(tu.x * tv.y - tu.y * tv.x) > 1e-12 && lengthSquared > 1e-20)
    {
        const float scale = rsqrt(lengthSquared);
        frame.T = t * scale;
        frame.B = b * scale;
        frame.Valid = 1;
    }
    return frame;
}

float3 ApplyPbrNormal(PbrTangentFrame frame, float3 n, float3 encoded, float strength)
{
    float3 decoded = encoded * 2.0 - 1.0;
    decoded.xy *= strength;
    // A zero slope must produce the geometry normal even for a malformed map.
    return PbrUnit(frame.T * decoded.x + frame.B * decoded.y + n * max(decoded.z, 1e-4), n);
}

struct TunedPbrSurface
{
    ModelSurface Brdf;
    float3 Base;
    float3 GeometricNormal;
    float3 Emission;
    float3 CoatNormal;
    float3 Tangent;
    float3 Bitangent;
    float3 BentNormal;
    float Roughness;
    float Metallic;
    float Ao;
};

float4 TunedPbrBase(float4 sampleColor)
{
    const bool useTexture = HasPbrMap(1u, Pbr.Maps.x);
    const float3 base = useTexture ? PbrToLinear(sampleColor.rgb) : 1.0.xxx;
    const float alpha = useTexture ? sampleColor.a : 1.0;
    return float4(base * Pbr.BaseColor.rgb, alpha);
}

TunedPbrSurface ReadTunedPbr(float3 base, float3 normal, float3 p, float2 uv, PbrTangentFrame frame)
{
    TunedPbrSurface s = (TunedPbrSurface)0;
    s.Base = base;
    s.GeometricNormal = normal;
    s.Brdf.Normal = normal;
    if (frame.Valid > 0 && Pbr.Shape.w > 0 && HasPbrMap(2u, Pbr.Maps.y))
        s.Brdf.Normal = ApplyPbrNormal(frame, normal, g_ModelNormalMap.Sample(g_SamplerState, uv).xyz, Pbr.Shape.w);
    s.Brdf.View = PbrUnit(ModelEyeAndEnabled.xyz - p, normal);
    float roughness = Pbr.Shape.x;
    float metallic = Pbr.Shape.y;
    if (HasPbrMap(4u, Pbr.Maps.z)) roughness *= g_ModelRoughnessMap.Sample(g_SamplerState, uv).r;
    if (HasPbrMap(8u, Pbr.Maps.w)) metallic *= g_ModelMetallicMap.Sample(g_SamplerState, uv).r;
    s.Roughness = clamp(roughness, .045, 1.0);
    s.Metallic = saturate(metallic);
    s.Brdf.Diffuse = base * (1.0 - s.Metallic);
    s.Brdf.F0 = lerp((0.16 * Pbr.Shape.z * Pbr.Shape.z).xxx, base, s.Metallic);
    const float alpha = s.Roughness * s.Roughness;
    s.Brdf.AlphaSquared = alpha * alpha;
    s.Ao = Pbr.Occlusion.x;
    if (HasPbrMap(32u, Pbr.OtherMaps.x))
        s.Ao *= lerp(1.0, g_PbrAoMap.Sample(g_SamplerState, uv).r, Pbr.Occlusion.y);
    s.Emission = Pbr.Emissive.rgb * Pbr.Emissive.w;
    if (Pbr.Emissive.w > 0 && HasPbrMap(64u, Pbr.OtherMaps.y))
        s.Emission *= PbrToLinear(g_PbrEmissiveMap.Sample(g_SamplerState, uv).rgb);
    return s;
}

float4 PbrDiagnostic(TunedPbrSurface s)
{
    if (PbrScene.Options.y < 1.5) return float4(PbrToDisplay(s.Base), 1);
    if (PbrScene.Options.y < 2.5) return float4(s.Roughness.xxx, 1);
    if (PbrScene.Options.y < 3.5) return float4(s.Metallic.xxx, 1);
    if (PbrScene.Options.y < 4.5) return float4(s.Brdf.Normal * .5 + .5, 1);
    return float4(s.Ao.xxx, 1);
}

#include "pbrTuningExtras.hlsli"
#include "pbrTuningEnvironment.hlsli"
