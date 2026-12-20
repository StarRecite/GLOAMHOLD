#pragma once

#include <SimpleMath.h>
#include <algorithm>
#include <cmath>

namespace SpatialSound
{
    struct Mix
    {
        float Gain;
        float Pan;
    };

    inline Mix At(const DirectX::SimpleMath::Vector3& source,
        const DirectX::SimpleMath::Vector3& listener,
        const DirectX::SimpleMath::Vector3& cameraRight)
    {
        // Use the player for distance so camera collision does not pump the volume.
        const auto offset = source - listener;
        const float distance = offset.Length();
        if (!std::isfinite(distance)) return { 0.0f, 0.0f };

        constexpr float fullVolumeDistance = 5.0f;
        constexpr float audibleDistance = 30.0f;
        const float t = std::clamp((distance - fullVolumeDistance) /
            (audibleDistance - fullVolumeDistance), 0.0f, 1.0f);
        const float gain = 1.0f - t * t * (3.0f - 2.0f * t);

        // Pan in screen space. Soften the direction when a hit is very close.
        const float horizontalDistance = std::hypot(offset.x, offset.z);
        const float side = offset.x * cameraRight.x + offset.z * cameraRight.z;
        const float pan = std::isfinite(side)
            ? std::clamp(side / (std::max)(horizontalDistance, 4.0f), -1.0f, 1.0f) * .85f
            : 0.0f;
        return { gain, pan };
    }
}
