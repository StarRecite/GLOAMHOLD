#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace LocomotionBlendSpace
{
    enum class Tier { Idle, Walk, Run };

    struct Site
    {
        const char* Clip;
        float Direction; // Degrees in the actor's facing frame, positive to the right.
        Tier Lane;
    };

    inline constexpr std::array Sites{
        Site{"Idle", 0, Tier::Idle},
        Site{"Walk", 0, Tier::Walk}, Site{"StrafeRight", 90, Tier::Walk},
        Site{"BackwardWalk", 180, Tier::Walk}, Site{"StrafeLeft", -90, Tier::Walk},
        Site{"Run", 0, Tier::Run}, Site{"StrafeRunRight", 90, Tier::Run},
        Site{"BackwardRun", 180, Tier::Run}, Site{"StrafeRunLeft", -90, Tier::Run}
    };

    inline const Site* FindSite(std::string_view clip)
    {
        for (const auto& site : Sites)
            if (site.Clip == clip) return &site;
        return nullptr;
    }

    struct Request
    {
        float Right = 0, Forward = 1;
        float Speed = 0, WalkSpeed = 6, RunSpeed = 14;
    };

    struct Sample
    {
        const char* Clip = nullptr;
        float Weight = 0, Phase = 0;
    };

    struct Weights
    {
        std::array<Sample, 4> Samples{};
        std::size_t Count = 0;
        bool UsedFallback = false;
    };

    // Interpolate adjacent angular sites on each speed tier. Missing sites
    // use the available forward clip of that tier before trying another tier.
    template<class Available>
    Weights Resolve(const Request& request, Available available)
    {
        Weights result;
        const float walkSpeed = std::isfinite(request.WalkSpeed) ? std::clamp(request.WalkSpeed, .01f, 10000.f) : 6.0f;
        const float runSpeed = std::isfinite(request.RunSpeed) ? std::clamp(request.RunSpeed, walkSpeed + .01f, 10001.f) : (std::max)(14.0f, walkSpeed + .01f);
        const float speed = std::isfinite(request.Speed) ? std::clamp(request.Speed, 0.0f, runSpeed) : 0.0f;
        const float angle = std::isfinite(request.Right) && std::isfinite(request.Forward) &&
            (request.Right != 0.0f || request.Forward != 0.0f) ? std::atan2(request.Right, request.Forward) : 0.0f;
        constexpr float HalfPi = 1.57079632679f;
        const float quadrant = angle / HalfPi;
        const int lower = static_cast<int>(std::floor(quadrant));
        const int direction = (lower + 4) % 4;
        const int neighbor = (direction + 1) % 4;
        const float fraction = std::clamp(quadrant - lower, 0.0f, 1.0f);

        auto append = [&](int index, float weight) {
            if (weight <= 0.0f) return;
            const int tier = index >= 5 ? 5 : index >= 1 ? 1 : 0;
            const int other = tier == 1 ? 5 : 1;
            int selected = -1;
            for (int candidate : {index, tier, other + (index - tier), other, 0, 5})
            {
                if (available(Sites[candidate].Clip)) { selected = candidate; break; }
            }
            result.UsedFallback |= selected != index;
            if (selected < 0) return;
            const char* name = Sites[selected].Clip;
            for (std::size_t i = 0; i < result.Count; ++i)
            {
                if (std::string_view(result.Samples[i].Clip) != name) continue;
                result.Samples[i].Weight += weight;
                return;
            }
            result.Samples[result.Count++] = {name, weight, 0.0f};
        };
        const auto directional = [&](int tier, float weight) {
            append(tier + direction, weight * (1.0f - fraction));
            append(tier + neighbor, weight * fraction);
        };
        if (speed <= walkSpeed)
        {
            const float walk = speed / walkSpeed;
            append(0, 1.0f - walk);
            directional(1, walk);
        }
        else
        {
            const float run = (speed - walkSpeed) / (runSpeed - walkSpeed);
            directional(1, 1.0f - run);
            directional(5, run);
        }
        float total = 0.0f;
        for (std::size_t i = 0; i < result.Count; ++i) total += result.Samples[i].Weight;
        for (std::size_t i = 0; i < result.Count; ++i) result.Samples[i].Weight /= total;
        return result;
    }
}
