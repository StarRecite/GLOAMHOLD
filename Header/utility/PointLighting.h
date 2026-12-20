#pragma once
#include <SimpleMath.h>
#include <array>
#include "../../Shader/pointLightLimits.hlsli"
namespace PointLighting {
constexpr int DefaultCount = 10;
constexpr int MaxLights = GLOAMHOLD_MAX_POINT_LIGHTS;
struct alignas(16) Light {
    DirectX::SimpleMath::Vector4 PositionRange;
    DirectX::SimpleMath::Vector4 ColorIntensity;
};
struct alignas(16) Constants { Light Lights[MaxLights]{}; int Count = 0; float Padding[3]{}; };
static_assert(sizeof(Constants) == MaxLights * 32 + 16, "HLSL b7 layout");
inline int Count = DefaultCount;
inline float Intensity = 2.1f, Range = 9.5f, Flicker = 0.025f;
// Reserved slots reuse a valid fixture recipe; they start disabled in the editor.
inline std::array<DirectX::SimpleMath::Vector3, MaxLights> ExpandSlots(
    const std::array<DirectX::SimpleMath::Vector3, DefaultCount>& defaults)
{
    std::array<DirectX::SimpleMath::Vector3, MaxLights> result{};
    for (int i = 0; i < MaxLights; ++i) result[i] = defaults[i < DefaultCount ? i : 0];
    return result;
}
inline const auto Positions = ExpandSlots({{
    {5.55f, 3.35f, -18.0f}, {-5.55f, 3.35f, -31.0f}, {5.0f, 3.35f, -46.55f},
    {40.8f, 3.55f, -43.0f}, {29.0f, 3.55f, -23.65f}, {25.8f, 3.55f, -77.0f},
    {36.2f, 3.35f, -101.0f}, {36.2f, 3.35f, -123.0f},
    {20.0f, 3.35f, -146.0f}, {-35.8f, 3.35f, -128.0f}
}});
// 壁面上の固定具中心と、壁から室内へ向く法線。炎・金具・Lightで同じ配置定義を使う。
inline const auto WallAnchors = ExpandSlots({{
    {6.48f, 2.20f, -18.0f}, {-6.48f, 2.20f, -31.0f}, {5.0f, 2.20f, -47.48f},
    {42.48f, 2.40f, -43.0f}, {29.0f, 2.40f, -22.52f}, {24.52f, 2.40f, -77.0f},
    {37.48f, 2.20f, -101.0f}, {37.48f, 2.20f, -123.0f},
    {20.0f, 2.20f, -147.48f}, {-37.48f, 2.20f, -128.0f}
}});
inline const auto WallNormals = ExpandSlots({{
    {-1,0,0}, {1,0,0}, {0,0,1}, {-1,0,0}, {0,0,-1}, {1,0,0},
    {-1,0,0}, {-1,0,0}, {0,0,1}, {1,0,0}
}});
}
