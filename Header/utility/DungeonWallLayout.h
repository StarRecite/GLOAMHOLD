#pragma once
#include "RandomDungeon.h"

namespace RandomDungeon
{
    inline constexpr float WallThickness = .55f;

    struct WallRun
    {
        bool alongX;
        int direction, row, start, end;
        Point minimum, maximum;
        Point edgeStart, edgeEnd;
    };

    // Horizontal strips own the square at an outside corner, while vertical
    // strips own inside corners. Two boxes meet without holes or overlapping faces.
    inline std::vector<WallRun> BuildWallRuns(const Layout& layout)
    {
        std::vector<WallRun> runs;
        for (bool alongX : {true, false})
            for (int direction : {-1, 1})
                for (int row = 0; row < Side; ++row)
                {
                    const auto floor = [&](int column, int across) {
                        return alongX ? layout.IsFloor(column, across) : layout.IsFloor(across, column);
                    };
                    const auto hasWall = [&](int column) {
                        return floor(column, row) && !floor(column, row + direction);
                    };
                    for (int start = 0; start < Side;)
                    {
                        if (!hasWall(start)) { ++start; continue; }
                        int end = start + 1;
                        while (end < Side && hasWall(end)) ++end;
                        const float edge = CellBoundary(row + (direction > 0 ? 1 : 0));
                        const float outer = edge + direction * WallThickness;
                        const float low = (std::min)(edge, outer), high = (std::max)(edge, outer);
                        float first = CellBoundary(start), last = CellBoundary(end);
                        WallRun run{alongX, direction, row, start, end, {}, {}, {}, {}};
                        if (alongX)
                        {
                            run.edgeStart = {first, edge}; run.edgeEnd = {last, edge};
                            first += floor(start - 1, row) ? WallThickness : -WallThickness;
                            last += floor(end, row) ? -WallThickness : WallThickness;
                            run.minimum = {first, low}; run.maximum = {last, high};
                        }
                        else
                        {
                            run.edgeStart = {edge, first}; run.edgeEnd = {edge, last};
                            run.minimum = {low, first}; run.maximum = {high, last};
                        }
                        runs.push_back(run);
                        start = end;
                    }
                }
        return runs;
    }
}
