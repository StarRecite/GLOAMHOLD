#pragma once

namespace PbrEnvironment
{
    // Two shared, lazily generated studio environments. Zero unbinds them.
    bool Bind(int preset);
    void Shutdown();
    const char* Status();
}
