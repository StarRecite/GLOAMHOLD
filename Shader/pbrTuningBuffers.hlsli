#ifndef PBR_TUNING_BUFFERS
#define PBR_TUNING_BUFFERS
#define PBR_VECTOR(name) float4 name;
struct PbrMaterialSettings
{
#include "pbrTuningMaterialLayout.hlsli"
};
struct PbrSceneSettings
{
#include "pbrTuningSceneLayout.hlsli"
};
#undef PBR_VECTOR

cbuffer PbrMaterialBuffer : register(b11)
{
    PbrMaterialSettings Pbr;
    // x enables editing, y masks the loaded maps, z enables the extra BRDF
    // lobes and w requires a tangent frame. Uniform surface colors are linear.
    float4 PbrSource;
};
cbuffer PbrSceneBuffer : register(b12)
{
    PbrSceneSettings PbrScene;
};
#endif
