#pragma once
#include <SimpleMath.h>
#include <algorithm>
#include <cmath>

// Direction-change controls over the existing velocity solver. No input/start/stop
// clocks or animation states live here; the Player gates this to ordinary turning.
namespace PlayerTurning
{
    inline DirectX::SimpleMath::Vector3 FollowDirection(
        const DirectX::SimpleMath::Vector3& current,
        const DirectX::SimpleMath::Vector3& target,
        float followRate,
        float deltaTime)
    {
        using DirectX::SimpleMath::Vector3;
        Vector3 from(current.x, 0.0f, current.z);
        Vector3 to(target.x, 0.0f, target.z);
        if (!std::isfinite(deltaTime) || deltaTime <= 0.0f || to.LengthSquared() <= 1.0e-8f)
            return from;
        to.Normalize();
        if (from.LengthSquared() <= 1.0e-8f) return to;
        from.Normalize();
        if (!std::isfinite(followRate) || followRate <= 0.0f) return from;

        const float currentYaw = std::atan2(from.x, from.z);
        const float targetYaw = std::atan2(to.x, to.z);
        float delta = std::remainder(targetYaw - currentYaw, DirectX::XM_2PI);
        // Give an exactly opposite input one stable turn direction. Around the
        // wrap boundary remainder() still selects the shortest path.
        if (std::abs(std::abs(delta) - DirectX::XM_PI) < 1.0e-5f)
            delta = DirectX::XM_PI;
        const float alpha = 1.0f - std::exp(-std::clamp(followRate, 0.0f, 60.0f) * deltaTime);
        const float yaw = currentYaw + delta * alpha;
        return Vector3(std::sin(yaw), 0.0f, std::cos(yaw));
    }

    inline float FollowInputRate(float previousYaw, float targetYaw, float facingYaw, float deltaTime)
    {
        if (deltaTime <= 0.0f) return 0.0f;
        const float inputStep = std::remainder(targetYaw - previousYaw, DirectX::XM_2PI);
        const float error = std::remainder(targetYaw - facingYaw, DirectX::XM_2PI);
        // Track a continuously rotating input across the angle wrap. A discrete
        // change, such as pressing the opposite key, uses the normal turn.
        if (std::abs(inputStep) > DirectX::XM_PIDIV4 || inputStep * error <= 0.0f) return 0.0f;
        return (std::min)(std::abs(inputStep) / deltaTime, 4.0f * DirectX::XM_PI);
    }

    inline float AlignedStride(float angleDegrees, float minimumStride)
    {
        const float t = std::clamp((angleDegrees - 25.0f) / 125.0f, 0.0f, 1.0f);
        return std::lerp(1.0f, minimumStride, t * t * (3.0f - 2.0f * t));
    }

    inline float Inertia(float value)
    { return std::isfinite(value)?std::clamp(value,.25f,4.f):1.f; }
    inline float Braking(float value)
    { return std::isfinite(value)?std::clamp(value,0.f,3.f):1.f; }
    inline float TurnWeight(float degrees)
    {
        const float t=std::clamp((degrees-10.f)/50.f,0.f,1.f);
        return t*t*(3-2*t);
    }
    inline DirectX::SimpleMath::Vector3 ApplyVelocity(
        const DirectX::SimpleMath::Vector3& previous,
        const DirectX::SimpleMath::Vector3& target,
        const DirectX::SimpleMath::Vector3& reference,
        float referenceDelta,float inertia,float braking,float weight)
    {
        using DirectX::SimpleMath::Vector3;
        inertia=1+(Inertia(inertia)-1)*weight;
        braking=1+(Braking(braking)-1)*weight;
        // Preserve the previous calculation bit-for-bit at the authored defaults.
        if(inertia==1 && braking==1)return reference;
        const float speed=previous.Length(),targetSpeed=target.Length(),referenceSpeed=reference.Length();
        if(speed<.0001f || targetSpeed<.0001f)return reference;
        const float oldYaw=std::atan2(previous.x,previous.z),targetYaw=std::atan2(target.x,target.z);
        const float targetAngle=std::remainder(targetYaw-oldYaw,DirectX::XM_2PI);
        float referenceAngle=referenceSpeed>.0001f?
            std::abs(std::remainder(std::atan2(reference.x,reference.z)-oldYaw,DirectX::XM_2PI)):0;
        // For turns beyond 90 degrees, the old Cartesian step mostly removes
        // speed rather than steering. A chord-based angular floor keeps that
        // correction effective when the user suppresses its braking component.
        // The default early return above still uses the old solver unchanged.
        if(std::abs(targetAngle)>DirectX::XM_PIDIV2)
        {
            const float directionChord=2*std::sin(std::abs(targetAngle)*.5f);
            const float floor=referenceDelta/(std::max)(speed,.0001f)*directionChord;
            const float opposed=std::clamp((std::abs(targetAngle)-DirectX::XM_PIDIV2)/
                (DirectX::XM_PI/3),0.f,1.f);
            // Blend over 90..150 degrees; do not change steering abruptly at 90.
            const float blend=opposed*opposed*(3-2*opposed);
            referenceAngle+=(std::max)(0.f,floor-referenceAngle)*blend;
        }
        const float yaw=oldYaw+std::clamp(targetAngle,-referenceAngle/inertia,referenceAngle/inertia);
        float nextSpeed=referenceSpeed;
        if(referenceSpeed<speed)
            nextSpeed=(std::max)(0.f,speed-(speed-referenceSpeed)*braking);
        nextSpeed=(std::min)(nextSpeed,(std::max)(speed,targetSpeed));
        return Vector3(std::sin(yaw),0,std::cos(yaw))*nextSpeed;
    }
}
