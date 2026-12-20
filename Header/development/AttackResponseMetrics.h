#pragma once
#include <chrono>
#include <filesystem>
#include <fstream>

// Wall-clock measurements include hit stop, but menu time must not expire
// combat inputs that were already accepted before pausing.
namespace AttackResponseMetrics {
#if defined(_DEBUG)
inline double TestClock=-1; // Only deterministic tests opt in; normal gameplay uses steady_clock.
#endif
inline double MenuPauseStarted = -1.0;
inline double MenuPausedSeconds = 0.0;
inline double WallNow() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline void SetMenuPaused(bool paused) {
    if (paused && MenuPauseStarted < 0.0) MenuPauseStarted = WallNow();
    else if (!paused && MenuPauseStarted >= 0.0) {
        MenuPausedSeconds += WallNow() - MenuPauseStarted;
        MenuPauseStarted = -1.0;
    }
}
inline double Now() {
#if defined(_DEBUG)
    if(TestClock>=0)return TestClock;
#endif
    const double wall = MenuPauseStarted >= 0.0 ? MenuPauseStarted : WallNow();
    return wall - MenuPausedSeconds;
}
struct Sample {
    int step = 0;
    double input = -1, start = -1, animation = -1, active = -1, hit = -1;
    double recoveryEnd = -1, comboOpen = -1, dodgeOpen = -1;
};
inline Sample current, previous;
inline double lastInput = -1;
inline double consumedInput = -1, lastDodge = -1, consumedDodge = -1;
inline void DodgeInput() { lastDodge=Now(); }
inline bool ConsumeInput(double maxAge) { const bool fresh=lastInput>consumedInput && Now()-lastInput<=maxAge+0.001; consumedInput=lastInput; return fresh; }
inline bool ConsumeDodge(double maxAge) { const bool fresh=lastDodge>consumedDodge && Now()-lastDodge<=maxAge+0.001; consumedDodge=lastDodge; return fresh; }
inline void Log(const char* event) {
    static const bool enabled = std::filesystem::exists("attack-response-validation.enabled");
    if (!enabled) return;
    static std::ofstream file("attack-response.csv");
    file << event << ',' << current.step << ',' << (Now()-current.start)*1000.0 << ','
         << (current.input < 0 ? -1 : (Now()-current.input)*1000.0) << '\n' << std::flush;
}
inline void Input() { lastInput = Now(); }
inline void Begin(int step, double acceptedInput=-1) { previous=current; current={}; current.step=step; current.input=acceptedInput>=0?acceptedInput:lastInput; current.start=Now(); Log("start"); }
inline void Animation() { if(current.step && current.animation<0) { current.animation=Now(); Log("animation"); } }
inline void Active() { current.active=Now(); Log("active"); }
inline void Hit() { if(current.hit<0) { current.hit=Now(); Log("hit"); } }
inline void ComboOpen() { if(current.comboOpen<0) { current.comboOpen=Now(); Log("combo_available"); } }
inline void DodgeOpen() { if(current.dodgeOpen<0) { current.dodgeOpen=Now(); Log("dodge_available"); } }
inline void End() { if(current.recoveryEnd<0) { current.recoveryEnd=Now(); ComboOpen(); DodgeOpen(); Log("recovery_end"); } }
inline double Ms(double from,double to) { return from<0 || to<0 ? -1 : (to-from)*1000.0; }
}
