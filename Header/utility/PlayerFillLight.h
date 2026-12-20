#pragma once
#include <SimpleMath.h>
#include <algorithm>
#include <cmath>

// Separate from torch slots: no flame emission or torch-shadow selection.
namespace PlayerFillLight
{
    struct alignas(16) Constants
    {
        DirectX::SimpleMath::Vector4 PositionRange{};
        DirectX::SimpleMath::Vector4 ColorIntensity{};
        // x: highlight ceiling, y: small diffuse wrap for a light inside the torso.
        DirectX::SimpleMath::Vector4 Parameters{};
    };
    static_assert(sizeof(Constants) == 48, "HLSL b8 layout");
    inline float SafeValue(float value, float fallback, float low, float high)
    {
        return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
    }
    class Follower
    {
        DirectX::SimpleMath::Vector3 position{};
        DirectX::SimpleMath::Vector3 previousTarget{};
        bool valid = false;
    public:
        void Reset() { valid = false; }
        DirectX::SimpleMath::Vector3 Update(const DirectX::SimpleMath::Vector3& target, float dt)
        {
            // Respawn/scene transition: never sweep a light across the stage.
            if (!valid || (target - previousTarget).LengthSquared() > 9.0f)
                position = target;
            else
            {
                const float step = SafeValue(dt, 0.0f, 0.0f, 0.1f);
                position += (target - position) * (1.0f - std::exp(-step / 0.035f));
                auto lag = position - target;
                const float distance = lag.Length();
                if (distance > 0.18f) position = target + lag * (0.18f / distance);
            }
            previousTarget = target;
            valid = true;
            return position;
        }
    };
}
