#pragma once

namespace GameVersionComparison
{
    // The comparison panel runs in its own process, so an unchanged historical
    // game executable can be compared with the current build without mixing code.
    bool TryRunPanel(int& exitCode);
    void DrawEntry(const char* tuningFilePathUtf8);
}
