#pragma once
#include "GameTuning.h"
#include <string_view>

// Enemy-only members shared by migration, serialization and the tuning UI.
// PlayerActionTuning remains the legacy storage type; there is no per-frame copy.
namespace EnemyProfileFields
{
    struct Field { std::string_view Key; float PlayerActionTuning::* Member; };
    inline constexpr Field Scalars[] = {
        {"Acceleration", &PlayerActionTuning::EnemyAcceleration},
        {"AlertSec", &PlayerActionTuning::EnemyAlertSec},
        {"AnimationBlendSec", &PlayerActionTuning::EnemyAnimationBlendSec},
        {"AttackActiveSec", &PlayerActionTuning::EnemyAttackActiveSec},
        {"AttackAngleDeg", &PlayerActionTuning::EnemyAttackAngleDeg},
        {"AttackCommittedBonus", &PlayerActionTuning::EnemyAttackCommittedBonus},
        {"AttackDamage", &PlayerActionTuning::EnemyAttackDamage},
        {"AttackDirectionLockRate", &PlayerActionTuning::EnemyAttackDirectionLockRate},
        {"AttackFarDistanceReference", &PlayerActionTuning::EnemyAttackFarDistanceReference},
        {"AttackHitRate", &PlayerActionTuning::EnemyAttackHitRate},
        {"AttackHitWindowEnd", &PlayerActionTuning::EnemyAttackHitWindowEnd},
        {"AttackHitWindowStart", &PlayerActionTuning::EnemyAttackHitWindowStart},
        {"AttackIntervalSec", &PlayerActionTuning::EnemyAttackIntervalSec},
        {"AttackLateralSpeedReference", &PlayerActionTuning::EnemyAttackLateralSpeedReference},
        {"AttackLungeDistance", &PlayerActionTuning::EnemyAttackLungeDistance},
        {"AttackRandomness", &PlayerActionTuning::EnemyAttackRandomness},
        {"AttackRange", &PlayerActionTuning::EnemyAttackRange},
        {"AttackRecoverySec", &PlayerActionTuning::EnemyAttackRecoverySec},
        {"AttackRepeatPenalty", &PlayerActionTuning::EnemyAttackRepeatPenalty},
        {"AttackVariationEnabled", &PlayerActionTuning::EnemyAttackVariationEnabled},
        {"AttackVisualDirectionAlignment", &PlayerActionTuning::EnemyAttackVisualDirectionAlignment},
        {"AttackWindupSec", &PlayerActionTuning::EnemyAttackWindupSec},
        {"CollisionRadius", &PlayerActionTuning::EnemyCollisionRadius},
        {"CombatObserveSec", &PlayerActionTuning::EnemyCombatObserveSec},
        {"CombatOrbitChance", &PlayerActionTuning::EnemyCombatOrbitChance},
        {"CombatOrbitWeight", &PlayerActionTuning::EnemyCombatOrbitWeight},
        {"CombatOrbitSec", &PlayerActionTuning::EnemyCombatOrbitSec},
        {"CombatOrbitSpeed", &PlayerActionTuning::EnemyCombatOrbitSpeed},
        {"CombatPostAttackSec", &PlayerActionTuning::EnemyCombatPostAttackSec},
        {"CombatPreferredDistance", &PlayerActionTuning::EnemyCombatPreferredDistance},
        {"CombatRetreatDistance", &PlayerActionTuning::EnemyCombatRetreatDistance},
        {"CombatRetreatSpeed", &PlayerActionTuning::EnemyCombatRetreatSpeed},
        {"CombatRetreatExtraDistance", &PlayerActionTuning::EnemyCombatRetreatExtraDistance},
        {"DeathFallSec", &PlayerActionTuning::EnemyDeathFallSec},
        {"Deceleration", &PlayerActionTuning::EnemyDeceleration},
        {"DetectRange", &PlayerActionTuning::EnemyDetectRange},
        {"EarHeight", &PlayerActionTuning::EnemyEarHeight},
        {"EyeHeight", &PlayerActionTuning::EnemyEyeHeight},
        {"ForgetPlayerDistance", &PlayerActionTuning::EnemyForgetPlayerDistance},
        {"GroundFollowSpeed", &PlayerActionTuning::EnemyGroundFollowSpeed},
        {"GroundOffset", &PlayerActionTuning::EnemyGroundOffset},
        {"GroundRayLength", &PlayerActionTuning::EnemyGroundRayLength},
        {"GroundRayStartHeight", &PlayerActionTuning::EnemyGroundRayStartHeight},
        {"GroundSnapDistance", &PlayerActionTuning::EnemyGroundSnapDistance},
        {"HearingMemorySec", &PlayerActionTuning::EnemyHearingMemorySec},
        {"HearingOcclusionEnabled", &PlayerActionTuning::EnemyHearingOcclusionEnabled},
        {"HearingRange", &PlayerActionTuning::EnemyHearingRange},
        {"HearingResponseSec", &PlayerActionTuning::EnemyHearingResponseSec},
        {"HitEffectDelaySec", &PlayerActionTuning::EnemyHitEffectDelaySec},
        {"HitEffectSec", &PlayerActionTuning::EnemyHitEffectSec},
        {"HitEffectSizePx", &PlayerActionTuning::EnemyHitEffectSizePx},
        {"HitKnockbackDistance", &PlayerActionTuning::EnemyHitKnockbackDistance},
        {"HitLeanDeg", &PlayerActionTuning::EnemyHitLeanDeg},
        {"HitReactionSec", &PlayerActionTuning::EnemyHitReactionSec},
        {"HitSphereHeight", &PlayerActionTuning::EnemyHitSphereHeight},
        {"HitSphereRadius", &PlayerActionTuning::EnemyHitSphereRadius},
        {"InvestigateStopDistance", &PlayerActionTuning::EnemyInvestigateStopDistance},
        {"LoseSightSec", &PlayerActionTuning::EnemyLoseSightSec},
        {"MaxConcurrentAttackIntents", &PlayerActionTuning::EnemyMaxConcurrentAttackIntents},
        {"MaxGroundCorrection", &PlayerActionTuning::EnemyMaxGroundCorrection},
        {"MaxGroundSlopeDeg", &PlayerActionTuning::EnemyMaxGroundSlopeDeg},
        {"MaxHp", &PlayerActionTuning::EnemyMaxHp},
        {"MoveAnimationReferenceSpeed", &PlayerActionTuning::EnemyMoveAnimationReferenceSpeed},
        {"MoveSpeed", &PlayerActionTuning::EnemyMoveSpeed},
        {"WalkSpeed", &PlayerActionTuning::EnemyWalkSpeed},
        {"StopDistance", &PlayerActionTuning::EnemyStopDistance},
        {"TurnSpeed", &PlayerActionTuning::EnemyTurnSpeed},
        {"VisionAngleDeg", &PlayerActionTuning::EnemyVisionAngleDeg},
        {"VisionDistance", &PlayerActionTuning::EnemyVisionDistance},
        {"VisionRayStartForward", &PlayerActionTuning::EnemyVisionRayStartForward},
        {"VisionTargetHeight", &PlayerActionTuning::EnemyVisionTargetHeight},
    };
    inline PlayerActionTuning LegacyBoss(const PlayerActionTuning& normal)
    {
        auto boss = normal;
        boss.EnemyMaxHp *= 1.25f;
        boss.EnemyAttackDamage *= 1.15f;
        for (auto& attack : boss.EnemyAttacks) attack.Damage *= 1.15f;
        return boss;
    }
}
