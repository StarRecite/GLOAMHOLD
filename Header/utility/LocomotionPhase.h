#pragma once
#include <algorithm>
#include <cmath>

namespace LocomotionPhase
{
    inline float Wrap(float value)
    { return std::isfinite(value) ? value-std::floor(value) : 0.0f; }

    // A reversed source cycle traverses its support and swing windows backwards.
    // Mirroring the contact offset alone would hold the original swing foot.
    inline float ToSourceCycle(float phase,bool reversed)
    { return reversed?Wrap(1.f-phase):phase; }

    // Same-direction speed changes retain their current phase unless another
    // sample improves the displayed feet/knees fit by at least ten percent.
    // Invalid/missing samples and a perfect seed always retain that seed.
    inline float ChooseSeededCandidate(float seed,float seedCost,float candidate,float candidateCost)
    {
        const float fallback=Wrap(seed);
        if(!std::isfinite(seed) || !std::isfinite(seedCost) || seedCost<=.000001f ||
           !std::isfinite(candidate) || !std::isfinite(candidateCost) || candidateCost<0.f)
            return fallback;
        return candidateCost<=seedCost*.9f?Wrap(candidate):fallback;
    }

    // Map the left-to-right / right-to-left contact intervals independently.
    // This carries support-side phase, not raw animation seconds or root motion.
    inline float Map(float time,float sourceLeft,float sourceRight,float targetLeft,float targetRight)
    {
        const float sourceSpan=Wrap(sourceRight-sourceLeft),targetSpan=Wrap(targetRight-targetLeft);
        const float phase=Wrap(time-sourceLeft);
        if(sourceSpan<.001f || sourceSpan>.999f || targetSpan<.001f || targetSpan>.999f)
            return Wrap(time+targetLeft-sourceLeft);
        const float mapped=phase<=sourceSpan ? phase/sourceSpan*targetSpan :
            targetSpan+(phase-sourceSpan)/(1-sourceSpan)*(1-targetSpan);
        return Wrap(targetLeft+mapped);
    }
}
