#include "pbrColorSpace.hlsli"
Texture2D g_ModelNormalMap : register(t3);
Texture2D g_ModelRoughnessMap : register(t4);
Texture2D g_ModelMetallicMap : register(t5);
Texture2D g_ModelSpecularMap : register(t6);

cbuffer ModelLightingBuffer : register(b9)
{
    float4 ModelEyeAndEnabled;
    float ModelRoughnessOffset;
    float ModelMetallicOffset;
    float ModelAmbientFactor;
    // 0=stage, 1=player, 2=enemy, 3=sword; shared with the rim pass.
    float ModelRimRole;
};

struct ModelSurface
{
    float3 Normal;
    float3 View;
    float3 Diffuse;
    float3 F0;
    float AlphaSquared;
};

ModelSurface ReadModelSurface(uint flags, float3 albedo, float3 normal, float3 worldPosition, float2 uv)
{
    // Calculate gradients before the per-material texture choice. Mirrored
    // UV islands retain their own tangent orientation without changing skinning.
    float3 positionX = ddx(worldPosition);
    float3 positionY = ddy(worldPosition);
    float2 uvX = ddx(uv);
    float2 uvY = ddy(uv);
    if ((flags & 1u) != 0u)
    {
        const float3 frameX = cross(positionY, normal);
        const float3 frameY = cross(normal, positionX);
        const float3 tangent = frameX * uvX.x + frameY * uvY.x;
        const float3 bitangent = frameX * uvX.y + frameY * uvY.y;
        const float basisLength = max(dot(tangent, tangent), dot(bitangent, bitangent));
        const float3 mapNormal = g_ModelNormalMap.Sample(g_SamplerState, uv).xyz * 2.0f - 1.0f;
        if (basisLength > 1e-16f)
            normal = normalize((tangent * mapNormal.x + bitangent * mapNormal.y) * rsqrt(basisLength) + normal * mapNormal.z);
    }

    const float roughness = (flags & 2u) != 0u ? g_ModelRoughnessMap.Sample(g_SamplerState, uv).r : Material.Pbr.y;
    const float materialMetalness = (flags & 4u) != 0u ? g_ModelMetallicMap.Sample(g_SamplerState, uv).r : Material.Pbr.z;
    const float metalness = saturate(materialMetalness + ModelMetallicOffset);
    const float3 dielectricF0 = (flags & 8u) != 0u ?
        lerp(float3(0.025f, 0.025f, 0.025f), float3(0.16f, 0.16f, 0.16f),
            g_ModelSpecularMap.Sample(g_SamplerState, uv).rgb) : float3(0.04f, 0.04f, 0.04f);
    const float adjustedRoughness = clamp(clamp(roughness, 0.22f, 1.0f) + ModelRoughnessOffset, 0.22f, 1.0f);
    const float alpha = adjustedRoughness * adjustedRoughness;
    const float3 toEye = ModelEyeAndEnabled.xyz - worldPosition;

    ModelSurface surface;
    surface.Normal = normal;
    surface.View = toEye * rsqrt(max(dot(toEye, toEye), 1e-8f));
    surface.Diffuse = albedo * (1.0f - metalness);
    surface.F0 = lerp(dielectricF0, albedo, metalness);
    surface.AlphaSquared = alpha * alpha;
    return surface;
}

// GGX microfacet distribution, height-correlated Smith visibility and Schlick Fresnel.
float3 EvaluateModelLight(ModelSurface surface, float3 lightDirection)
{
    const float3 halfVector = surface.View + lightDirection;
    const float3 h = halfVector * rsqrt(max(dot(halfVector, halfVector), 1e-8f));
    const float noL = saturate(dot(surface.Normal, lightDirection));
    const float noV = max(saturate(dot(surface.Normal, surface.View)), 0.001f);
    const float noH = saturate(dot(surface.Normal, h));
    const float loH = saturate(dot(lightDirection, h));
    const float a2 = surface.AlphaSquared;
    const float ndf = lerp(1.0f, a2, noH * noH);
    const float distribution = a2 / max(ndf * ndf, 1e-7f);
    const float masking = noL * sqrt(lerp(a2, 1.0f, noV * noV)) + noV * sqrt(lerp(a2, 1.0f, noL * noL));
    const float geometry = 0.5f / max(masking, 1e-5f);
    const float3 fresnel = lerp(surface.F0, 1.0f, pow(1.0f - loH, 5.0f));
    // The existing scene's direct-light intensities use irradiance units with
    // the shared 1/pi factor absorbed, preserving legacy diffuse brightness.
    return ((1.0f - fresnel) * surface.Diffuse + distribution * geometry * fresnel) * noL;
}
