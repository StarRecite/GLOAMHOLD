#pragma once
#include <algorithm>

namespace PlayerDefense
{
    enum class Phase { None, Enter, Hold, Deflect, Counter, Exit };
    enum class Result { Hit, Blocked, Deflected, Evaded };
    enum class Reason { None, Invincible, GuardUnavailable, GuardInactive,
        OutsideGuardAngle, InsufficientStamina, Guarded, Parried, LethalChip };
    // Prototype rules: separate from animation authoring and original tuning.
    struct Tuning {
        bool Enabled=true;
        float JustWindow=.13f, RearmSec=.30f, BlockCost=12.f, JustCost=3.f;
        float ChipRatio=.15f, FrontDot=.5f, CounterCost=10.f, EnemyStunSec=.65f, CounterWindowSec=.65f;
    };
    inline Tuning& Settings(){static Tuning value;return value;}
    inline constexpr float ParryStunSec = 1.0f;
    inline constexpr float DefaultParryRiseDelaySec = .8f;
    inline float& ParryRiseDelaySec(){static float value=DefaultParryRiseDelaySec;return value;}
    inline constexpr float RiposteDamageMultiplier=1.5f;
    inline constexpr float DefaultParryCueSec=.12f;
    inline constexpr float DefaultParryBlendSec=.10f;
    inline float& ParryCueSec(){static float value=DefaultParryCueSec;return value;}
    inline float& ParryBlendSec(){static float value=DefaultParryBlendSec;return value;}

    inline float ParryCueDuration(float clipDuration)
    {
        return (std::min)(clipDuration,std::clamp(ParryCueSec(),.04f,.25f));
    }
}
