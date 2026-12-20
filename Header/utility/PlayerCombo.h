#pragma once
#include <array>
#include <string_view>

namespace PlayerCombo
{
    // Attack numbers identify motion and gameplay data. The order defines the chain.
    inline constexpr std::array Order{1, 3, 2};
    inline constexpr int ParryAttack = Order[1];

    inline constexpr const char* ClipName(int attack)
    {
        switch (attack)
        {
        case 1: return "Attack01";
        case 2: return "Attack02";
        case 3: return "Attack03";
        default: return "";
        }
    }

    inline constexpr int Stage(int attack)
    {
        for (std::size_t i = 0; i < Order.size(); ++i)
            if (Order[i] == attack) return static_cast<int>(i) + 1;
        return 0;
    }

    inline constexpr int NextAttack(int attack)
    {
        const int stage = Stage(attack);
        return stage > 0 && stage < static_cast<int>(Order.size()) ? Order[stage] : 0;
    }

    inline constexpr int ClipAttack(std::string_view clip)
    {
        if (clip == "Attack01") return 1;
        if (clip == "Attack02") return 2;
        if (clip == "Attack03") return 3;
        return 0;
    }

    inline constexpr int TransitionAttack(std::string_view from, std::string_view to)
    {
        const int target = ClipAttack(to);
        return NextAttack(ClipAttack(from)) == target ? target : 0;
    }
}
