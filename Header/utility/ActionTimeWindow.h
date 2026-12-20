#pragma once

#include <cmath>

namespace ActionTimeWindow
{
    // The action clock advances only with simulation. A frame may pass through
    // both ends of a short input window, while hit stop leaves it unchanged.
    inline bool Crosses(float previous, float current, float begin, float end)
    {
        return std::isfinite(previous) && std::isfinite(current) &&
            std::isfinite(begin) && std::isfinite(end) &&
            begin <= end && current >= previous &&
            current >= begin && previous <= end;
    }
}
