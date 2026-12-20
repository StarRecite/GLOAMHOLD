#pragma once
#if defined(_DEBUG)
#include <fstream>
namespace FeedbackValidation {
inline bool Enabled = false;
inline int Scenario = -1, Frame = 0;
inline int Hits[6][4]{};
inline std::ofstream Log;
void Tick();
inline void Hit(int kind, float stop) {
    if (!Enabled || Scenario < 0 || Scenario >= 6) return;
    ++Hits[Scenario][kind];
    Log << "hit scenario=" << Scenario << " frame=" << Frame << " kind=" << kind << " stop=" << stop << std::endl;
}
}
#endif
