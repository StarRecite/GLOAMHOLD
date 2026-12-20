#pragma once

#include <algorithm>
#include <array>

namespace SwordImpactShake
{
    struct Pulse
    {
        float Strength;
        float Seconds;
    };

    struct Profile
    {
        Pulse Enemy;
        Pulse Wall;
        float EnemyHitStopScale = 1.0f;
    };

    inline constexpr std::array<const char*, 5> ProfileKeys{
        "Combo1", "Combo2", "Combo3", "PartialCharge", "FullCharge"
    };

    struct Tuning
    {
        std::array<Profile, ProfileKeys.size()> Profiles{{
            {{.050f, .058f}, {.035f, .045f}},
            {{.065f, .067f}, {.048f, .055f}},
            {{.085f, .076f}, {.060f, .065f}},
            {{.100f, .080f}, {.075f, .073f}},
            {{.140f, .083f}, {.100f, .080f}},
        }};
    };

    inline Tuning& Settings()
    {
        static Tuning tuning;
        return tuning;
    }

    enum class Contact { Enemy, Wall };

    inline std::size_t ProfileIndex(int comboStage, float releasedCharge)
    {
        std::size_t index = static_cast<std::size_t>(std::clamp(comboStage, 1, 3) - 1);
        if (comboStage == 1 && releasedCharge > 0.0f)
            index = releasedCharge >= .999f ? 4 : 3;
        return index;
    }

    inline float ResolveHitStopScale(int comboStage, float releasedCharge)
    {
        return std::clamp(Settings().Profiles[ProfileIndex(comboStage, releasedCharge)].EnemyHitStopScale, 0.0f, 3.0f);
    }

    inline Pulse Resolve(int comboStage, float releasedCharge, Contact contact, float durationCap,
        float normalAttackWeight = 0.0f)
    {
        const auto& profile = Settings().Profiles[ProfileIndex(comboStage, releasedCharge)];
        Pulse pulse = contact == Contact::Wall ? profile.Wall : profile.Enemy;
        if (contact == Contact::Enemy && normalAttackWeight > 0.0f)
        {
            pulse.Strength *= 1.0f + 0.25f * normalAttackWeight;
            if (pulse.Seconds > 0.0f) pulse.Seconds += normalAttackWeight / 60.0f;
        }
        return {
            std::clamp(pulse.Strength, 0.0f, .2f),
            std::clamp(pulse.Seconds, 0.0f, std::clamp(durationCap, 0.0f, .4f))
        };
    }
}
