#pragma once
#include <algorithm>
#include <cmath>
#include <string_view>

// Main-player gait policy, shared by facing and clip selection. The target
// direction is independent of the body's current yaw, so turning the body to
// walk around a locked target cannot change forward/backward classification.
namespace PlayerLocomotion
{
    inline bool MovingClip(std::string_view clip)
    {
        return clip=="Walk" || clip=="Run" || clip=="BackwardWalk" || clip=="BackwardRun";
    }
    inline bool BackwardClip(std::string_view clip)
    {
        return clip=="BackwardWalk" || clip=="BackwardRun";
    }
    inline bool BackwardTravel(float towardTarget,float sideways,bool wasBackward)
    {
        const float length=std::hypot(towardTarget,sideways);
        if(!std::isfinite(length) || length<=.0001f)return false;
        // Hysteresis around the rear cone prevents repeated direction changes
        // near a diagonal boundary. A pure lateral input is always forward gait.
        return towardTarget/length<(wasBackward?-.35f:-.55f);
    }
    inline const char* MovingClipName(bool running,bool backward)
    {
        return backward?(running?"BackwardRun":"BackwardWalk"):(running?"Run":"Walk");
    }
    inline bool NeedsPhaseMatch(std::string_view from,std::string_view to)
    {
        return MovingClip(from) && MovingClip(to) && BackwardClip(from)!=BackwardClip(to);
    }
    inline bool NeedsSeededPhaseMatch(std::string_view from,std::string_view to)
    {
        return MovingClip(from) && MovingClip(to) && from!=to && BackwardClip(from)==BackwardClip(to);
    }

    // Total travel of the original gaits at the standard model scale.
    // Keep this calibration even when a clip has no authored root displacement.
    inline constexpr float WalkCycleDistance = 4.63f;
    inline constexpr float RunCycleDistance = 9.93f;

    // Integrate the visible leg blend over the frame so reaching full blend
    // halfway through a long frame produces the same travel as short frames.
    inline float EntryTravelTime(float deltaTime, float blendDuration, float blendRate, bool smooth)
    {
        if (blendDuration <= 0.0f || blendRate >= 1.0f) return deltaTime;
        const auto integral = [smooth](float time) {
            const float t = (std::min)(time, 1.0f);
            const float area = smooth ? t * t * t * (1.0f - .5f * t) : .5f * t * t;
            return area + (std::max)(0.0f, time - 1.0f);
        };
        return blendDuration * (integral(blendRate + deltaTime / blendDuration) - integral(blendRate));
    }

    inline bool HoldReleasedIdle(bool mainProfile,bool grounded,bool normalAction,
        float movementInput,std::string_view displayedClip)
    {
        // A wall can reject all requested travel while residual speed remains.
        // Once the held input is released, one tiny collision-resolved step
        // must not restart a gait between two Idle frames. Existing moving
        // clips still decelerate normally; action exits keep their own policy.
        return mainProfile && grounded && normalAction && displayedClip=="Idle" &&
            std::isfinite(movementInput) && movementInput>=0 && movementInput<=.01f;
    }
}
