#pragma once
#include <algorithm>
#include <cmath>

// Presentation is an explicit barrier: even a long frame cannot skip black.
class SceneTransition
{
public:
    enum class Phase { Idle, FadeOut, Black, DestinationDraw, FadeIn };
    Phase State = Phase::Idle;
    float Alpha = 0.0f;
    float OutSeconds = 0.25f, InSeconds = 0.30f;
    bool Enabled = true;
    bool Presented = false;
    bool Active() const { return State != Phase::Idle; }
    void Start(float outSeconds, float inSeconds, bool enabled)
    {
        OutSeconds = std::clamp(outSeconds, 0.0f, 5.0f);
        InSeconds = std::clamp(inSeconds, 0.0f, 5.0f);
        Enabled = enabled;
        Alpha = 0; Presented = false; State = Phase::FadeOut;
    }
    void Tick(float dt)
    {
        dt = std::isfinite(dt) ? (std::max)(0.0f, dt) : 0.0f;
        switch (State)
        {
        case Phase::FadeOut:
            Alpha = !Enabled || OutSeconds <= 0 ? 1 : (std::min)(1.0f, Alpha + dt / OutSeconds);
            if (Alpha >= 1) { State = Phase::Black; Presented = false; }
            break;
        case Phase::DestinationDraw:
            if (Presented) { State = Phase::FadeIn; Presented = false; }
            break;
        case Phase::FadeIn:
            Alpha = !Enabled || InSeconds <= 0 ? 0 : (std::max)(0.0f, Alpha - dt / InSeconds);
            if (Alpha <= 0) State = Phase::Idle;
            break;
        default: break;
        }
    }
    bool CanSwitch() const { return State == Phase::Black && Presented; }
    void Switched() { State = Phase::DestinationDraw; Presented = false; Alpha = 1; }
    void OnPresented(bool destinationReady)
    {
        if (State == Phase::Black || (State == Phase::DestinationDraw && destinationReady)) Presented = true;
    }
    float DrawAlpha() const { return Enabled ? Alpha : 0.0f; }
    const char* Name() const
    {
        switch (State) {
        case Phase::FadeOut: return "Fade out";
        case Phase::Black: return "Black / switch pending";
        case Phase::DestinationDraw: return "Destination readiness / presentation";
        case Phase::FadeIn: return "Fade in";
        default: return "Idle";
        }
    }
};
