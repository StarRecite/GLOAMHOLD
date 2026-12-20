#pragma once

#include <SimpleMath.h>

class Enemy;

// A resolved player sword contact. Damage is decided before presentation;
// additional effects can use the same contact without changing the hit test.
struct CombatHitResult
{
    Enemy* Target = nullptr;
    DirectX::SimpleMath::Vector3 Contact{};
    DirectX::SimpleMath::Vector3 BladeMotion{};
    DirectX::SimpleMath::Vector3 AttackDirection{};
    float Damage = 0.0f;
    float ChargedPower = 0.0f;
    float HitStopMultiplier = 0.0f;
    int FeedbackKind = 0;
    int ComboStage = 0;
    bool FullCharge = false;
    bool LockOnImpact = false;
    bool AllowCameraShake = false;
    bool Accepted = false;
    bool Riposte = false;
};
