#include "Enemy.h"
#include "Application.h"
#include "CameraVisibility.h"
#include "BloodEffect.h"
#include "Collision.h"
#include "EnemyAnimationAssets.h"
#include "EnemyTransition.h"
#include "DungeonBossAssets.h"
#include "Game.h"
#include "GameTuning.h"
#include "HunterPlayer.h"
#include "FieldGround.h"
#include "RandomDungeon.h"
#include "Input.h"
#include "PlayerModelAssets.h"
#include "PlayerWeaponVisual.h"
#include "SceneLighting.h"
#include "development/FeedbackValidation.h"
#include "development/PerformanceProfiler.h"
#if defined(_DEBUG)
#include "development/DebugBridge.h"
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstring>
#include <iostream>
#include <utility>
#include <stdexcept>

using namespace DirectX::SimpleMath;

namespace
{
	constexpr float GatekeeperHealthScale = 1.25f;
	constexpr float GatekeeperDamageScale = 1.15f;
	constexpr float GatekeeperModelScale = 1.12f;
	constexpr float DungeonBossModelScale = 1.15f;
	constexpr float FootstepPoseSec = 0.48f;
	constexpr float SightPoseSec = 0.36f;
	constexpr float ParryReleaseSec = 0.12f;
	constexpr float PatrolReturnRetrySec = 0.6f;
	constexpr float PatrolPositionToleranceSquared = 0.00000004f;
	constexpr float PatrolStraightDirectionDot = 0.999999f;
	constexpr float NearbyAnimationDistance = 36.0f;

	Vector3 HorizontalOffset(const Vector3& from, const Vector3& to)
	{
		return Vector3(to.x - from.x, 0.0f, to.z - from.z);
	}

	float SmoothStep(float value)
	{
		value = std::clamp(value, 0.0f, 1.0f);
		return value * value * (3.0f - 2.0f * value);
	}
}

void Enemy::InterruptByJustGuard()
{
    if (m_State != EnemyState::AttackActive) return;
	ApplyParryStagger(-m_AttackDirection);
}

void Enemy::ReleaseJustGuardStun()
{
	// Releasing the gameplay lock must not pop the visible recoil to neutral.
	if (IsParryReactionActive() && m_ParryReleaseElapsedSec < 0.0f)
	{
		m_ParryReleaseWeight = GetParryReactionWeight();
		m_ParryReleaseTimeline = GetParryReactionTimeline();
		m_ParryReleaseElapsedSec = 0.0f;
	}
    m_JustGuardStunRemaining = 0.0f;
}

bool Enemy::ApplyParryStagger(const Vector3& attackDirection)
{
	if (!IsAlive()) return false;
	if (m_State == EnemyState::Kneeling) { m_ParryKneel=true; return true; }
	if (m_UseAnimatedMesh && m_AnimatedMesh.HasAnimationClip("Kneel"))
	{
        const bool applied=ApplyKneelStagger(attackDirection);
        if(applied)m_ParryKneel=true;
        return applied;
    }
	Vector3 away = attackDirection;
	away.y = 0.0f;
	if (!std::isfinite(away.LengthSquared()) || away.LengthSquared() < 0.0001f)
		away = -GetForwardXZ();
	away.Normalize();
	m_ParryAwayDirection = m_HitAwayDirection = away;
	m_JustGuardStunRemaining = m_ParryReactionDurationSec =
        PlayerDefense::ParryStunSec + PlayerDefense::ParryRiseDelaySec();
	m_ParryReactionElapsedSec = 0.0f;
	m_ParryReleaseElapsedSec = -1.0f;
	m_ParryReleaseWeight = m_ParryReleaseTimeline = 0.0f;
	m_HitReactionElapsedSec = 999.0f;
	m_HitKnockbackStart = m_HitKnockbackEnd = m_Position;
	m_CurrentSpeed = m_TargetSpeed = 0.0f;
	m_HasDetectedPlayer = m_HasAggro = true;
	ChangeState(EnemyState::HitStun);
	m_AttackDamageApplied = true;
	UpdateAnimation(0.0f);
	return true;
}

bool Enemy::ApplyKneelStagger(const Vector3& attackDirection, bool riposteEligible)
{
	if (!IsAlive() || !m_UseAnimatedMesh || !m_AnimatedMesh.HasAnimationClip("Kneel")) return false;
	if (m_State == EnemyState::Kneeling) { m_ParryKneel |= riposteEligible; return true; }
	Vector3 away = attackDirection;
	away.y = 0.0f;
	if (!std::isfinite(away.LengthSquared()) || away.LengthSquared() < 0.0001f)
		away = -GetForwardXZ();
	away.Normalize();
	m_ParryAwayDirection = m_HitAwayDirection = away;
	m_HitKnockbackStart = m_HitKnockbackEnd = m_Position;
	m_HitReactionElapsedSec = 999.0f;
	m_CurrentSpeed = m_TargetSpeed = 0.0f;
	m_HasDetectedPlayer = m_HasAggro = true;
	ChangeState(EnemyState::Kneeling);
	m_ParryKneel=riposteEligible;
	m_AttackDamageApplied = true;
	UpdateAnimation(0.0f);
	return true;
}

bool Enemy::IsParryReactionActive() const
{
	return IsAlive() && m_ParryReactionElapsedSec < m_ParryReactionDurationSec &&
		(m_ParryReleaseElapsedSec < 0.0f || m_ParryReleaseElapsedSec < ParryReleaseSec);
}

float Enemy::GetParryReactionWeight() const
{
	if (!IsParryReactionActive()) return 0.0f;
	const float base=PlayerDefense::ParryStunSec;
	const float natural = SmoothStep(m_ParryReactionElapsedSec / (base * .12f)) *
        SmoothStep((m_ParryReactionDurationSec - m_ParryReactionElapsedSec) / (base * .30f));
	return m_ParryReleaseElapsedSec < 0.0f ? natural :
		(std::min)(natural, m_ParryReleaseWeight * (1.0f - SmoothStep(m_ParryReleaseElapsedSec / ParryReleaseSec)));
}

float Enemy::GetParryReactionTimeline() const
{
	if (m_ParryReleaseElapsedSec >= 0.0f)
		return std::lerp(m_ParryReleaseTimeline, 1.0f, SmoothStep(m_ParryReleaseElapsedSec / ParryReleaseSec));
	const float base=PlayerDefense::ParryStunSec;
	// Reach the bent Hit pose promptly, keep it legible, then visibly recover.
	if (m_ParryReactionElapsedSec < base*.12f)
        return .42f * SmoothStep(m_ParryReactionElapsedSec / (base*.12f));
	return std::lerp(.42f, 1.0f, SmoothStep((m_ParryReactionElapsedSec - base*.70f -
        PlayerDefense::ParryRiseDelaySec()) / (base*.30f)));
}

namespace
{
	using EnemyAnimationAssets::SweepClip;

	bool LoadEnemyPose(CpuSkinnedMesh& mesh, const std::string& clip, bool workshop)
	{
		using namespace PlayerPoseAnimation;
		const auto path = Path(EnemyAnimationAssets::PoseModel, clip, false, false, mesh.GetClipSourcePath(clip));
		std::error_code ec;
		if (!std::filesystem::exists(FilePath(path), ec)) return false;
		Clip edit;
		std::string error;
		if (!Load(path, edit, error) || edit.Model != EnemyAnimationAssets::PoseModel || edit.Name != clip ||
			(!workshop && edit.EnabledInGame && !EnemyAnimationAssets::ValidateTimeline(edit, error)))
		{
			std::cout << "[EnemyPose] Skipped incompatible file: " << path << ' ' << error << '\n';
			return false;
		}
		if (!workshop && !edit.EnabledInGame) return false;
		if (mesh.SetPoseEdit(edit)) return true;
		std::cout << "[EnemyPose] Rig does not match: " << path << '\n';
		return false;
	}

	bool LoadEnemyAnimationMesh(CpuSkinnedMesh& mesh, bool workshop, bool dungeonBoss = false)
	{
        if (dungeonBoss) return DungeonBossAssets::Load(mesh);
		if (!PlayerModelAssets::Load(mesh, 0, EnemyAnimationAssets::BaseClips)) return false;
		for(const char* clip:EnemyAnimationAssets::NoticeTurns)
			if(!mesh.AddAnimationClip(clip,EnemyAnimationAssets::NoticeTurnFile(clip),true,true))
				std::cout << "[EnemyAnimation] Notice turn unavailable: " << clip << '\n';
		const bool kneelReady = mesh.AddAnimationClip("Kneel", "assets/CharacterOutput/Enemy_Kneel_v01/Game/Kneel.fbx", true, true);
		if (!kneelReady) std::cout << "[EnemyAnimation] Kneel clip could not be loaded\n";
		PlayerModelAssets::LoadBlendSpaceSamples(mesh, 0);
		const bool mainProfile = PlayerModelAssets::UsesMainMotionProfile(mesh, 0);
		// The enemy workshop previews the player's saved pose layer as its base,
		// including drafts that have not been opted into gameplay yet. Runtime
		// enemies keep the normal EnabledInGame gate.
		mesh.LoadPlayerPoseEdits(0, mainProfile, workshop);
		mesh.SetCompactOffHand(mainProfile);
		for (const char* clip : EnemyAnimationAssets::BaseClips)
			LoadEnemyPose(mesh, clip, workshop);
		return true;
	}

	Vector3 AttackTorso(const Vector3& feet)
	{
		return feet + Vector3(0.0f, 0.5f * std::clamp(GameTuning::BodyContact().Height, 1.0f, 6.0f), 0.0f);
	}

	bool IsAttackPathBlocked(const std::vector<FieldGround*>& grounds, const Vector3& from, const Vector3& to)
	{
		Vector3 obstacle;
		std::string name;
		return std::any_of(grounds.begin(), grounds.end(), [&](const FieldGround* ground) {
			return ground->RaycastVisionObstacle(from, to, obstacle, name);
		});
	}

	std::shared_ptr<PlayerWeaponVisual> LoadEnemyWeapon()
	{
		static std::weak_ptr<PlayerWeaponVisual> cached;
		if (auto weapon = cached.lock()) return weapon;
		auto weapon = std::make_shared<PlayerWeaponVisual>();
		if (!weapon->Load(0)) return {};
		cached = weapon;
		return weapon;
	}

	float NormalizeAngle(float angle)
	{
		while (angle > DirectX::XM_PI) angle -= DirectX::XM_2PI;
		while (angle < -DirectX::XM_PI) angle += DirectX::XM_2PI;
		return angle;
	}

	float MoveToward(float current, float target, float maximumDelta)
	{
		if (current < target) return (std::min)(current + maximumDelta, target);
		return (std::max)(current - maximumDelta, target);
	}

	float RemapPhaseNormalized(float normalizedTime, const AnimationPhaseTuning& phase)
	{
		const float aEnd = std::clamp(phase.AEnd, 0.01f, 0.97f);
		const float bEnd = std::clamp(phase.BEnd, aEnd + 0.01f, 0.99f);
		const float aDuration = aEnd / (std::max)(phase.ASpeed, 0.01f);
		const float bDuration = (bEnd - aEnd) / (std::max)(phase.BSpeed, 0.01f);
		const float cDuration = (1.0f - bEnd) / (std::max)(phase.CSpeed, 0.01f);
		const float total = aDuration + bDuration + cDuration;
		const float timeline = std::clamp(normalizedTime, 0.0f, 1.0f) * total;
		if (timeline <= aDuration) return aEnd * timeline / (std::max)(aDuration, 0.0001f);
		if (timeline <= aDuration + bDuration)
			return aEnd + (bEnd - aEnd) * (timeline - aDuration) / (std::max)(bDuration, 0.0001f);
		return bEnd + (1.0f - bEnd) * (timeline - aDuration - bDuration) / (std::max)(cDuration, 0.0001f);
	}

	float ShapePhaseProgress(float progress, float speed)
	{
		const float t = std::clamp(progress, 0.0f, 1.0f);
		return 1.0f - std::pow(1.0f - t, (std::max)(speed, 0.01f));
	}

	constexpr std::size_t AttackTypeCount = static_cast<std::size_t>(EnemyAttackType::Count);

	std::size_t AttackTypeIndex(EnemyAttackType type)
	{
		return static_cast<std::size_t>(type);
	}

	const char* AttackTypeName(EnemyAttackType type)
	{
		switch (type)
		{
		case EnemyAttackType::Standard: return "Standard";
		case EnemyAttackType::Quick: return "Quick";
		case EnemyAttackType::Delayed: return "Delayed";
		case EnemyAttackType::GapCloser: return "Gap Closer";
		case EnemyAttackType::Sweep: return "Sweep";
		case EnemyAttackType::Count:
		default: return "None";
		}
	}

	bool IsPlayerCommittedToAttack(PlayerActionState state)
	{
		switch (state)
		{
		case PlayerActionState::Attack1Anticipation:
		case PlayerActionState::Attack1Active:
		case PlayerActionState::Attack1Recovery:
		case PlayerActionState::Attack2Anticipation:
		case PlayerActionState::Attack2Active:
		case PlayerActionState::Attack2Recovery:
		case PlayerActionState::Attack3Anticipation:
		case PlayerActionState::Attack3Active:
		case PlayerActionState::Attack3Recovery:
			return true;
		default:
			return false;
		}
	}
}

void Enemy::Init()
{
    m_JustGuardStunRemaining=0;
	m_ParryReactionElapsedSec = 999.0f;
	m_ParryReleaseElapsedSec = -1.0f;
	m_AwarenessCue = AwarenessCue::None;
	m_AwarenessPoseRemainingSec = 0.0f;
	LoadEnemyModel();

	// プレイヤーの正面少し奥に配置する。今は動かない目印として置く。
	m_Position = Vector3(0.0f, 0.0f, 12.0f);
	// 初期配置では原点側のPlayerを正面に捉え、視野角テストをすぐ行える向きにする。
	m_Rotation = Vector3(0.0f, DirectX::XM_PI, 0.0f);
	m_Scale = Vector3::One * GameTuning::Player().ModelScale;
	m_Hp = GetMaxHp();
	m_AttackCooldownSec = 0.6f;
	m_HitAwayDirection = Vector3(0.0f, 0.0f, 1.0f);
	m_HitKnockbackStart = m_Position;
	m_HitKnockbackEnd = m_Position;
	m_LastHitEffectPosition = m_Position + Vector3(0.0f, 2.8f, 0.0f);
	m_HitReactionElapsedSec = 999.0f;
	m_HitEffectElapsedSec = 999.0f;
	m_State = EnemyState::Idle;
	m_StateElapsedSec = 0.0f;
	m_CombatIntent = CombatIntent::Approach;
	m_CombatIntentRemainingSec = 0.0f;
	m_OrbitDirection = 1;
	m_LastCombatIntentWasOrbit = false;
	m_Patrol = {};
	m_AttackDamageApplied = false;
	m_AttackSwingSoundPlayed = false;
	m_HeavyWarningSoundPlayed = false;
	m_GatekeeperFollowUp = false;
	m_ChargedBladeCount = 0;
	m_AttackDirection = Vector3(0.0f, 0.0f, -1.0f);
	m_AttackStartPosition = m_Position;
	m_CurrentAttackType = EnemyAttackType::Standard;
#if defined(_DEBUG)
	m_DebugForcedAttackType = EnemyAttackType::Count;
#endif
	m_PreviousAttackType = EnemyAttackType::Count;
	m_AttackSelectionScores.fill(0.0f);
	m_AttackSelectionReason = "Legacy single attack";
	m_PlayerRelativeAngleDeg = 0.0f;
	m_PlayerLateralSpeed = 0.0f;
	m_AttackRandomState ^= static_cast<unsigned int>(std::fabs(m_Position.z) * 104729.0f + 1.0f);
	m_DistanceToPlayer = 0.0f;
	m_CurrentSpeed = 0.0f;
	m_TargetSpeed = 0.0f;
	m_AnimationPlaybackRate = 1.0f;
	m_NoticeTurnActive = false;
	m_NoticeTurnClip.clear();
	m_NoticeTurnStartYaw = m_NoticeTurnAngle = m_NoticeTurnElapsedSec = m_NoticeTurnDurationSec = 0.0f;
	m_DeferredAnimationSec = 0.0f;
	m_LastAnimationPosition = m_Position;
	m_HasLastAnimationPosition = false;
	m_IsGrounded = false;
	m_GroundDistance = 0.0f;
	m_GroundNormal = Vector3::UnitY;
	m_GroundRayStart = m_Position;
	m_GroundRayEnd = m_Position;
	m_GroundHitPosition = m_Position;
	m_GroundRayHit = false;
	m_ModelFootCorrectionY = 0.0f;
	m_IsPlayerInVisionRange = false;
	m_IsPlayerInVisionCone = false;
	m_IsVisionOccluded = false;
	m_CanSeePlayer = false;
	m_HasDetectedPlayer = false;
	m_HasAggro = false;
	m_HasVisualMemory = false;
	m_IsKnownTargetOccluded = false;
	m_VisionAngleToPlayerDeg = 180.0f;
	m_LostSightElapsedSec = 999.0f;
	m_LastSeenPosition = m_Position;
	m_VisionRayStart = m_Position;
	m_VisionRayEnd = m_Position;
	m_VisionHitPosition = m_Position;
	m_VisionHitName = "None";
	m_MovementBlocked = false;
	m_CanHearLastNoise = false;
	m_HeardBeforeSight = false;
	m_LastNoiseOccluded = false;
	m_LastHeardPosition = m_Position;
	m_HearingResponseRemainingSec = 0.0f;
	m_HearingMemoryRemainingSec = 0.0f;
	m_LastNoiseType = EnemyNoiseType::Custom;
	UpdateGrounding(0.0f);
}

float Enemy::NextAttackRandom01()
{
	// Enemyごとに再現可能な軽量LCG。DebugのA/B比較で同じ入力から近い選択列を再現できる。
	m_AttackRandomState = m_AttackRandomState * 1664525u + 1013904223u;
	return static_cast<float>((m_AttackRandomState >> 8) & 0x00FFFFFFu) / 16777215.0f;
}

EnemyAttackTuning Enemy::GetCurrentAttackTuning() const
{
	const PlayerActionTuning& action = GetActionTuning();
	const float damageScale = IsGatekeeper() && !IsDungeonBoss() ? GatekeeperDamageScale : 1.0f;
	EnemyAttackTuning attack;
	if (action.EnemyAttackVariationEnabled < 0.5f)
	{
		attack.WindupSec = action.EnemyAttackWindupSec;
		attack.ActiveSec = action.EnemyAttackActiveSec;
		attack.RecoverySec = action.EnemyAttackRecoverySec;
		attack.Damage = action.EnemyAttackDamage;
		attack.Range = action.EnemyAttackRange;
		attack.LungeDistance = action.EnemyAttackLungeDistance;
		attack.AngleDeg = action.EnemyAttackAngleDeg;
		attack.HitWindowStart = action.EnemyAttackHitWindowStart;
		attack.HitWindowEnd = action.EnemyAttackHitWindowEnd;
		attack.DirectionLockRate = action.EnemyAttackDirectionLockRate;
		attack.CooldownSec = action.EnemyAttackIntervalSec;
		attack.MaxStartDistance = (std::max)(action.EnemyAttackRange, action.EnemyStopDistance);
	}
	else
	{
		const std::size_t index = (std::min)(AttackTypeIndex(m_CurrentAttackType), AttackTypeCount - 1);
		attack = action.EnemyAttacks[index];
	}
	attack.Damage *= damageScale;
	const char* clip = GetAttackAnimationClip();
	if (const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clip))
	{
		const auto& animation = GameTuning::Animation();
		const auto [a, b] = IsDungeonBoss() ? DungeonBossAssets::GetAttackRange(clip) : EnemyAnimationAssets::GetAttackRange(clip, animation);
		const auto event = [&](float originalRate, float start, float end, float shape) {
			const double begin = speed->EditedAtSource(start);
			const float source = std::lerp(start, end, ShapePhaseProgress(originalRate, shape));
			return static_cast<float>(AnimationTimeMap::InversePhase((speed->EditedAtSource(source) - begin) /
				(speed->EditedAtSource(end) - begin), shape));
		};
		attack.DirectionLockRate = event(attack.DirectionLockRate, 0.f, a, animation.EnemyAttackPhase.ASpeed);
		attack.HitWindowStart = event(attack.HitWindowStart, a, b, animation.EnemyAttackPhase.BSpeed);
		attack.HitWindowEnd = event(attack.HitWindowEnd, a, b, animation.EnemyAttackPhase.BSpeed);
		attack.WindupSec *= speed->DurationScale(0.f, a);
		attack.ActiveSec *= speed->DurationScale(a, b);
		const auto cuts = m_AnimatedMesh.GetClipCutMap(clip);
		const auto edited = m_AnimatedMesh.GetClipTimeMap(clip);
		attack.RecoverySec *= static_cast<float>((edited.Length() - edited.EditedAtSource(b)) /
			(std::max)(cuts.Length() - cuts.EditedAtSource(b), .000001));
	}
	if (m_GatekeeperFollowUp) attack.WindupSec = (std::max)(attack.WindupSec, .48f);
	return attack;
}

bool Enemy::CanStartAttackWithOthers() const
{
	const float configured = GetActionTuning().EnemyMaxConcurrentAttackIntents;
	if (!std::isfinite(configured) || configured < 0.5f) return true;
	const int limit = static_cast<int>(std::lround(std::clamp(configured, 1.0f, 4.0f)));
	Game* game = Game::GetInstance();
	if (!game) return true;
	int occupied = 0;
	game->VisitObjects([&](Object* object) {
		const auto* other = dynamic_cast<const Enemy*>(object);
		if (other && other != this && other->IsAlive() &&
			(other->m_State == EnemyState::AttackWindup || other->m_State == EnemyState::AttackActive))
			++occupied;
	});
	return occupied < limit;
}

bool Enemy::TryGatekeeperFollowUp(const Vector3& playerDirection)
{
	// A boss heavy strike must leave a dependable opening, including below 50% HP.
	// The gatekeeper's original low-health follow-up remains unchanged.
	if (IsDungeonBoss()) return false;
#if defined(_DEBUG)
	if (m_DebugForcedAttackType != EnemyAttackType::Count) return false;
#endif
	const auto& tuning = GetActionTuning();
	if (!IsGatekeeper() || m_GatekeeperFollowUp || m_Hp > GetMaxHp() * .5f || tuning.EnemyAttackVariationEnabled < .5f ||
		(m_CurrentAttackType != EnemyAttackType::Delayed && m_CurrentAttackType != EnemyAttackType::Sweep) ||
		!m_HasDetectedPlayer || !m_HasVisualMemory || m_IsKnownTargetOccluded ||
		!CanStartAttackWithOthers())
		return false;

	const auto index = AttackTypeIndex(EnemyAttackType::Quick);
	const auto& quick = tuning.EnemyAttacks[index];
	if (quick.Enabled < .5f || m_DistanceToPlayer < (std::max)(.01f, quick.MinStartDistance) ||
		m_DistanceToPlayer > (std::min)(quick.MaxStartDistance, quick.Range) || GetForwardXZ().Dot(playerDirection) < .72f)
		return false;

	m_GatekeeperFollowUp = true;
	m_CurrentAttackType = EnemyAttackType::Quick;
	m_AttackSelectionReason = "Gatekeeper close follow-up";
	m_AttackSelectionScores.fill(0.0f);
	m_AttackSelectionScores[index] = 1.0f;
	m_AttackDirection = GetActionTuning().EnemyAttackVisualDirectionAlignment >= 0.5f ? GetForwardXZ() : playerDirection;
	ChangeState(EnemyState::AttackWindup);
	return true;
}

bool Enemy::SelectContextualAttack(const Player& player, const Vector3& playerDirection)
{
	const PlayerActionTuning& action = GetActionTuning();
	m_AttackSelectionScores.fill(0.0f);

	const Vector3 forward = GetForwardXZ();
	const float facingDot = std::clamp(forward.Dot(playerDirection), -1.0f, 1.0f);
	const float signedCross = forward.x * playerDirection.z - forward.z * playerDirection.x;
	m_PlayerRelativeAngleDeg = DirectX::XMConvertToDegrees(std::atan2(signedCross, facingDot));

	Vector3 playerVelocity = player.GetMoveVelocity();
	playerVelocity.y = 0.0f;
	const Vector3 right(playerDirection.z, 0.0f, -playerDirection.x);
	m_PlayerLateralSpeed = std::fabs(playerVelocity.Dot(right));

	if (action.EnemyAttackVariationEnabled < 0.5f)
	{
		if (m_DistanceToPlayer > (std::max)(action.EnemyAttackRange, action.EnemyStopDistance)) return false;
		m_CurrentAttackType = EnemyAttackType::Standard;
		m_AttackSelectionScores[0] = 1.0f;
		m_AttackSelectionReason = "A/B OFF: legacy single attack";
		return true;
	}

#if defined(_DEBUG)
	if (m_DebugForcedAttackType != EnemyAttackType::Count)
	{
		const std::size_t index = AttackTypeIndex(m_DebugForcedAttackType);
		const EnemyAttackTuning& profile = action.EnemyAttacks[index];
		const float reachable=profile.Range+profile.LungeDistance*std::sin(
			std::clamp(profile.HitWindowStart,0.f,1.f)*DirectX::XM_PIDIV2);
		const float maxStart=m_DebugForcedAttackType==EnemyAttackType::GapCloser?
			(std::min)(profile.MaxStartDistance,reachable):profile.MaxStartDistance;
		if (maxStart < profile.MinStartDistance ||
			m_DistanceToPlayer < (std::max)(profile.MinStartDistance, 0.0f) ||
			m_DistanceToPlayer > maxStart)
			return false;
		m_CurrentAttackType = m_DebugForcedAttackType;
		m_AttackSelectionScores[index] = 1.0f;
		m_AttackSelectionReason = "Debug fixed attack";
		return true;
	}
#endif

	const bool playerCommitted = IsPlayerCommittedToAttack(player.GetActionState());
	const float lateralReference = (std::max)(action.EnemyAttackLateralSpeedReference, 0.1f);
	const float farReference = (std::max)(action.EnemyAttackFarDistanceReference, 0.1f);
	float totalScore = 0.0f;
	float bestScore = -1.0f;
	std::size_t bestIndex = 0;

	for (std::size_t i = 0; i < AttackTypeCount; ++i)
	{
		const EnemyAttackTuning& profile = action.EnemyAttacks[i];
		const bool gapCloser=static_cast<EnemyAttackType>(i)==EnemyAttackType::GapCloser;
		const float reachable=profile.Range+profile.LungeDistance*std::sin(
			std::clamp(profile.HitWindowStart,0.f,1.f)*DirectX::XM_PIDIV2);
		const float maxStart=gapCloser?(std::min)(profile.MaxStartDistance,reachable):profile.MaxStartDistance;
		if (profile.Enabled < 0.5f || maxStart < profile.MinStartDistance ||
			m_DistanceToPlayer < (std::max)(profile.MinStartDistance, 0.0f) ||
			m_DistanceToPlayer > maxStart)
		{
			continue;
		}

		float score = (std::max)(profile.BaseWeight, 0.0f);
		const EnemyAttackType type = static_cast<EnemyAttackType>(i);
		switch (type)
		{
		case EnemyAttackType::Standard:
			score *= 1.0f;
			break;
		case EnemyAttackType::Quick:
			score *= 1.0f + std::clamp((2.8f - m_DistanceToPlayer) / 2.8f, 0.0f, 1.0f) * 0.70f;
			if (playerCommitted) score += (std::max)(action.EnemyAttackCommittedBonus, 0.0f);
			break;
		case EnemyAttackType::Delayed:
			score *= 1.0f + std::clamp((m_DistanceToPlayer - 1.0f) / 3.0f, 0.0f, 1.0f) * 0.35f;
			break;
		case EnemyAttackType::GapCloser:
			score *= 0.45f + std::clamp(m_DistanceToPlayer / farReference, 0.0f, 2.0f);
			break;
		case EnemyAttackType::Sweep:
			score *= 0.60f + std::clamp(m_PlayerLateralSpeed / lateralReference, 0.0f, 1.5f) * 1.15f;
			break;
		default:
			break;
		}

		// The final guard favors readable heavy attacks. Distance eligibility and
		// the repeat penalty still apply, so its openings stay learnable.
		if (IsGatekeeper() && (type == EnemyAttackType::Delayed || type == EnemyAttackType::Sweep))
			score *= 4.0f;
		if (type == m_PreviousAttackType)
			score *= std::clamp(action.EnemyAttackRepeatPenalty, 0.0f, 1.0f);
		m_AttackSelectionScores[i] = score;
		totalScore += score;
		if (score > bestScore)
		{
			bestScore = score;
			bestIndex = i;
		}
	}

	if (totalScore <= 0.0001f) return false;

	std::size_t selectedIndex = bestIndex;
	const float randomness = std::clamp(action.EnemyAttackRandomness, 0.0f, 1.0f) *
		(IsGatekeeper() ? 0.25f : 1.0f);
	if (randomness > 0.0f && NextAttackRandom01() < randomness)
	{
		float roll = NextAttackRandom01() * totalScore;
		for (std::size_t i = 0; i < AttackTypeCount; ++i)
		{
			roll -= m_AttackSelectionScores[i];
			if (roll <= 0.0f && m_AttackSelectionScores[i] > 0.0f)
			{
				selectedIndex = i;
				break;
			}
		}
	}

	m_CurrentAttackType = static_cast<EnemyAttackType>(selectedIndex);
	switch (m_CurrentAttackType)
	{
	case EnemyAttackType::Quick:
		m_AttackSelectionReason = playerCommitted ? "Close range + player committed" : "Close-range pressure";
		break;
	case EnemyAttackType::Delayed:
		m_AttackSelectionReason = "Delay tests early dodge timing";
		break;
	case EnemyAttackType::GapCloser:
		m_AttackSelectionReason = "Player is outside normal melee range";
		break;
	case EnemyAttackType::Sweep:
		m_AttackSelectionReason = "High lateral movement / circling";
		break;
	case EnemyAttackType::Standard:
	default:
		m_AttackSelectionReason = "Reliable neutral-range option";
		break;
	}
#if defined(_DEBUG)
	std::cout << "[EnemyAttackSelect] type=" << GetCurrentAttackTypeName()
		<< " distance=" << m_DistanceToPlayer
		<< " lateral=" << m_PlayerLateralSpeed
		<< " previous=" << GetPreviousAttackTypeName()
		<< " scores=";
	for (std::size_t i = 0; i < AttackTypeCount; ++i)
		std::cout << (i == 0 ? "" : ",") << m_AttackSelectionScores[i];
	std::cout << " reason=" << m_AttackSelectionReason << std::endl;
#endif
	return true;
}

void Enemy::Update()
{
	m_Patrol.Moving = false;
	m_Scale = Vector3::One * GameTuning::Player().ModelScale;
	m_Hp = std::clamp(m_Hp, 0.0f, GetMaxHp());
	const float deltaTime = Application::GetDeltaTime();
	m_ReacquireCooldownSec = (std::max)(0.0f, m_ReacquireCooldownSec - deltaTime);
	m_ChasePathRetrySec = (std::max)(0.0f, m_ChasePathRetrySec - deltaTime);
    m_JustGuardStunRemaining=(std::max)(0.f,m_JustGuardStunRemaining-deltaTime);
	m_ParryReactionElapsedSec += deltaTime;
	if (m_ParryReleaseElapsedSec >= 0.0f) m_ParryReleaseElapsedSec += deltaTime;
	m_AttackCooldownSec = (std::max)(0.0f, m_AttackCooldownSec - deltaTime);
	const float previousHitElapsedSec = m_HitReactionElapsedSec;
	m_HitReactionElapsedSec += deltaTime;
	m_HitEffectElapsedSec += deltaTime;

	const PlayerActionTuning& action = GetActionTuning();
	m_AwarenessPoseRemainingSec = (std::max)(0.0f, m_AwarenessPoseRemainingSec - deltaTime);
	m_HearingResponseRemainingSec = (std::max)(0.0f, m_HearingResponseRemainingSec - deltaTime);
	m_HearingMemoryRemainingSec = (std::max)(0.0f, m_HearingMemoryRemainingSec - deltaTime);
	m_CanHearLastNoise = m_HearingMemoryRemainingSec > 0.0f;
	const float hitDuration = (std::max)(action.EnemyHitReactionSec, 0.05f);
	if (previousHitElapsedSec < hitDuration)
	{
		const float rate = std::clamp(m_HitReactionElapsedSec / hitDuration, 0.0f, 1.0f);
		const float smoothRate = rate * rate * (3.0f - 2.0f * rate);
		m_Position = Game::GetInstance()->ResolveCharacterMovement(this,m_Position,
			Vector3::Lerp(m_HitKnockbackStart, m_HitKnockbackEnd, smoothRate));
	}
	// AI移動・ノックバック・死亡中のどの状態でも、足元アンカーを地面へ安全に補正する。
	UpdateGrounding(deltaTime);
	m_StateElapsedSec += deltaTime;
	if (!IsAlive())
	{
		if (m_State != EnemyState::Dead)
		{
			ForgetPlayer(false);
			ChangeState(EnemyState::Dead);
		}
		m_TargetSpeed = 0.0f;
		m_CurrentSpeed = MoveToward(m_CurrentSpeed, 0.0f, action.EnemyDeceleration * deltaTime);
		UpdateAnimation(deltaTime);
		return;
	}
	if (m_State == EnemyState::Kneeling)
	{
		m_CurrentSpeed = m_TargetSpeed = 0.0f;
		if (m_StateElapsedSec >= (std::max)(m_AnimatedMesh.GetClipDurationSeconds("Kneel"), 0.2f) +
            (m_ParryKneel?PlayerDefense::ParryRiseDelaySec():0.f))
		{
			m_HitReactionElapsedSec = 999.0f;
			m_JustGuardStunRemaining = 0.0f;
			ChangeState(m_HasDetectedPlayer ? EnemyState::Chase : EnemyState::Idle);
		}
		UpdateAnimation(deltaTime);
		return;
	}
	if (IsHitReacting())
	{
		if (m_State != EnemyState::HitStun) ChangeState(EnemyState::HitStun);
		m_TargetSpeed = 0.0f;
		m_CurrentSpeed = MoveToward(m_CurrentSpeed, 0.0f, action.EnemyDeceleration * deltaTime);
		UpdateAnimation(deltaTime);
		return;
	}
	if (m_State == EnemyState::HitStun)
		ChangeState(m_HasDetectedPlayer ? EnemyState::Chase : EnemyState::Idle);
	if (!Game::GetInstance())
	{
		m_TargetSpeed = 0.0f;
		m_CurrentSpeed = MoveToward(m_CurrentSpeed, 0.0f, action.EnemyDeceleration * deltaTime);
		UpdateAnimation(deltaTime);
		return;
	}

	Player* player = Game::GetInstance()->GetFirstObject<Player>();
	if (!player)
	{
		m_TargetSpeed = 0.0f;
		m_CurrentSpeed = MoveToward(m_CurrentSpeed, 0.0f, action.EnemyDeceleration * deltaTime);
		UpdateAnimation(deltaTime);
		return;
	}
	// Keep the AI and animation running around the fallen player until the
	// game-over screen receives a retry/title input.
	Vector3 toPlayer = player->GetPosition() - m_Position;
	toPlayer.y = 0.0f;
	m_DistanceToPlayer = toPlayer.Length();
	const float forgetDistance = (std::max)(
		action.EnemyForgetPlayerDistance,
		action.EnemyVisionDistance + 0.5f);
	if (m_HasDetectedPlayer && (m_DistanceToPlayer > forgetDistance ||
		(IsInvestigatingFootstep() && m_HearingMemoryRemainingSec <= 0.0f)))
		ForgetPlayer();
	UpdateVision(*player, deltaTime);
	if (m_AwarenessCue == AwarenessCue::PendingFootstep)
	{
		// Show the listening response before the hearing delay leads to movement.
		// Confirmed sight on this frame takes priority over a pending footstep.
		m_AwarenessCue = AwarenessCue::Footstep;
		m_AwarenessPoseRemainingSec = FootstepPoseSec;
		Game::GetInstance()->PlayEnemyAwarenessSound(false, m_Position);
	}
	Vector3 playerDirection = toPlayer;
	if (playerDirection.LengthSquared() > 0.0001f) playerDirection.Normalize();

	m_TargetSpeed = 0.0f;
	m_MovementBlocked = false;
	switch (m_State)
	{
	case EnemyState::Idle:
		if (m_CanSeePlayer)
			ChangeState(EnemyState::Alert);
		else if (m_HearingMemoryRemainingSec > 0.0f && m_HearingResponseRemainingSec <= 0.0f)
			ChangeState(EnemyState::Investigate);
		else if (m_HasDetectedPlayer && m_HasVisualMemory)
			ChangeState(EnemyState::Chase);
		else if (m_HasDetectedPlayer && m_IsKnownTargetOccluded)
			ForgetPlayer();
		else if (!m_HasDetectedPlayer && m_HearingMemoryRemainingSec <= 0.0f)
			UpdatePatrol(deltaTime);
		break;

	case EnemyState::Investigate:
		if (m_CanSeePlayer)
		{
			ChangeState(EnemyState::Alert);
			break;
		}
		if (m_HasDetectedPlayer && m_HasVisualMemory && m_HearingResponseRemainingSec <= 0.0f)
		{
			ChangeState(EnemyState::Chase);
			break;
		}
		if (m_HearingMemoryRemainingSec <= 0.0f)
		{
			if (m_HasDetectedPlayer && m_IsKnownTargetOccluded) ForgetPlayer();
			else ChangeState(EnemyState::Idle);
			break;
		}
		if (m_HearingResponseRemainingSec > 0.0f) break;
		{
			Vector3 investigateOffset = m_LastHeardPosition - m_Position;
			investigateOffset.y = 0.0f;
			const float investigateDistance = investigateOffset.Length();
			Vector3 investigateDirection = investigateOffset;
			if (investigateDirection.LengthSquared() > 0.0001f) investigateDirection.Normalize();
			RotateToward(investigateDirection, deltaTime);
			if (investigateDistance > (std::max)(action.EnemyInvestigateStopDistance, 0.1f))
			{
				m_TargetSpeed = (std::max)(action.EnemyWalkSpeed, 0.0f);
				m_CurrentSpeed = MoveToward(m_CurrentSpeed, m_TargetSpeed,
					(std::max)(action.EnemyAcceleration, 0.0f) * deltaTime);
				const Vector3 nextPosition = m_Position + investigateDirection * m_CurrentSpeed * deltaTime;
				const Vector3 resolved = Game::GetInstance()->ResolveCharacterMovement(this,m_Position,nextPosition);
                m_MovementBlocked = (resolved-nextPosition).LengthSquared()>.0001f;
                m_Position = resolved;
			}
			else
			{
				m_CurrentSpeed = MoveToward(m_CurrentSpeed, 0.0f,
					(std::max)(action.EnemyDeceleration, 0.0f) * deltaTime);
			}
		}
		break;

	case EnemyState::Alert:
		RotateToward((m_HasVisualMemory && !m_IsKnownTargetOccluded) ?
			playerDirection : (m_LastSeenPosition - m_Position), deltaTime);
		if (!m_HasDetectedPlayer)
		{
			ChangeState(EnemyState::Idle);
			break;
		}
		if (m_StateElapsedSec >= (std::max)(action.EnemyAlertSec, 0.0f) && !m_NoticeTurnActive)
			ChangeState(EnemyState::Chase);
		break;

	case EnemyState::Chase:
		if (!m_HasDetectedPlayer)
		{
			ChangeState(EnemyState::Idle);
			break;
		}
		if (m_StateElapsedSec >= 6.0f)
		{
			ForgetPlayer();
			m_ReacquireCooldownSec = 2.0f;
			break;
		}
		{
			// 認識中かつ遮蔽なしならFOV外でも現在位置を追う。遮蔽中はLastSeenで止める。
			const bool canTrackCurrentPosition = m_HasVisualMemory && !m_IsKnownTargetOccluded;
			Vector3 chaseOffset = (canTrackCurrentPosition ? player->GetPosition() : m_LastSeenPosition) - m_Position;
			chaseOffset.y = 0.0f;
			const float chaseDistance = chaseOffset.Length();
			Vector3 chaseDirection = chaseOffset;
			if (chaseDirection.LengthSquared() > 0.0001f) chaseDirection.Normalize();
			RotateToward(chaseDirection, deltaTime);
			m_CombatIntentRemainingSec = (std::max)(0.0f, m_CombatIntentRemainingSec - deltaTime);
			if (canTrackCurrentPosition && m_CombatIntent == CombatIntent::Approach &&
				chaseDistance <= action.EnemyCombatPreferredDistance + 0.6f &&
				chaseDistance >= action.EnemyCombatRetreatDistance && m_CombatIntentRemainingSec <= 0.0f)
			{
				const bool orbit = NextAttackRandom01() < std::clamp(
					action.EnemyCombatOrbitChance*action.EnemyCombatOrbitWeight,0.f,1.f);
				m_CombatIntent = orbit ? CombatIntent::Orbit : CombatIntent::Observe;
				m_LastCombatIntentWasOrbit = orbit;
				m_CombatIntentRemainingSec = orbit ? action.EnemyCombatOrbitSec : action.EnemyCombatObserveSec;
				if (orbit) m_OrbitDirection = NextAttackRandom01() < 0.5f ? -1 : 1;
			}
			const bool attackReady = canTrackCurrentPosition && m_CombatIntent!=CombatIntent::Retreat && m_AttackCooldownSec <= 0.0f &&
				m_CombatIntentRemainingSec <= 0.0f && CanStartAttackWithOthers();
			if (attackReady &&
				SelectContextualAttack(*player, playerDirection))
			{
				m_AttackDirection = action.EnemyAttackVisualDirectionAlignment >= 0.5f ? GetForwardXZ() : playerDirection;
				m_AttackStartPosition = m_Position;
				ChangeState(EnemyState::AttackWindup);
			}
			else
			{
				Vector3 travelDirection = chaseDirection;
				if (m_CombatIntent == CombatIntent::Approach && chaseDistance > action.EnemyStopDistance)
				{
					const Vector3 goal = canTrackCurrentPosition ? player->GetPosition() : m_LastSeenPosition;
					if (m_ChasePathRetrySec <= 0.0f ||
						Vector3::DistanceSquared(goal, m_ChasePathGoal) > RandomDungeon::CellSize * RandomDungeon::CellSize)
					{
						m_ChasePathRetrySec = .4f;
						m_ChasePathGoal = goal;
						m_ChasePath.clear();
						m_NextChaseWaypoint = 0;
						for (const FieldGround* ground : Game::GetInstance()->GetObjects<FieldGround>())
							if (ground && ground->FindDungeonPath(m_Position, goal,
								(std::max)(action.EnemyCollisionRadius, .05f), m_ChasePath)) break;
					}
					while (m_NextChaseWaypoint < m_ChasePath.size() &&
						Vector3::DistanceSquared(m_Position, m_ChasePath[m_NextChaseWaypoint]) < .64f)
						++m_NextChaseWaypoint;
					if (m_ChasePath.size() > 1 && m_NextChaseWaypoint < m_ChasePath.size())
					{
						travelDirection = m_ChasePath[m_NextChaseWaypoint] - m_Position;
						travelDirection.y = 0.0f;
						if (travelDirection.LengthSquared() > .0001f)
						{
							travelDirection.Normalize();
							RotateToward(travelDirection, deltaTime);
						}
					}
				}
				m_TargetSpeed = (std::max)(action.EnemyMoveSpeed, 0.0f);
				if (canTrackCurrentPosition && chaseDistance < action.EnemyCombatRetreatDistance +
					(std::max)(action.EnemyCombatRetreatExtraDistance,0.f))
				{
					m_CombatIntent = CombatIntent::Retreat;
					m_CombatIntentRemainingSec = (std::max)(m_CombatIntentRemainingSec, 0.25f);
				}
				else if (canTrackCurrentPosition && m_CombatIntent!=CombatIntent::Retreat &&
					chaseDistance <= action.EnemyCombatPreferredDistance + 0.6f &&
					m_CombatIntentRemainingSec <= 0.0f)
				{
					const bool orbit = !m_LastCombatIntentWasOrbit &&
						NextAttackRandom01() < std::clamp(
							action.EnemyCombatOrbitChance*action.EnemyCombatOrbitWeight,0.f,1.f);
					m_CombatIntent = orbit ? CombatIntent::Orbit : CombatIntent::Observe;
					m_LastCombatIntentWasOrbit = orbit;
					m_CombatIntentRemainingSec = orbit ? action.EnemyCombatOrbitSec : action.EnemyCombatObserveSec;
					if (orbit) m_OrbitDirection = NextAttackRandom01() < 0.5f ? -1 : 1;
				}
				else if (!canTrackCurrentPosition || chaseDistance > action.EnemyCombatPreferredDistance + 0.6f)
				{
					m_CombatIntent = CombatIntent::Approach;
					m_CombatIntentRemainingSec = 0.0f;
				}
				if (m_CombatIntent == CombatIntent::Retreat)
				{
					if (chaseDistance >= action.EnemyCombatPreferredDistance)
					{
						m_CombatIntent = CombatIntent::Observe;
						m_CombatIntentRemainingSec = action.EnemyCombatObserveSec;
					}
					else
					{
						travelDirection = -chaseDirection;
						m_TargetSpeed = (std::max)(0.0f, action.EnemyCombatRetreatSpeed);
					}
				}
				if (m_CombatIntent == CombatIntent::Orbit)
				{
					const Vector3 tangent(chaseDirection.z * m_OrbitDirection, 0.0f,
						-chaseDirection.x * m_OrbitDirection);
					travelDirection = tangent + chaseDirection *
						std::clamp((chaseDistance - action.EnemyCombatPreferredDistance) * 0.35f, -0.3f, 0.3f);
					travelDirection.Normalize();
					m_TargetSpeed = (std::max)(0.0f, action.EnemyCombatOrbitSpeed);
				}
				if (m_CombatIntent == CombatIntent::Observe ||
					(m_CombatIntent == CombatIntent::Approach && chaseDistance <= (std::max)(action.EnemyStopDistance, 0.1f)))
					m_TargetSpeed = 0.0f;
				m_CurrentSpeed = MoveToward(m_CurrentSpeed, m_TargetSpeed,
					(m_TargetSpeed > m_CurrentSpeed ? (std::max)(action.EnemyAcceleration, 0.0f) :
						(std::max)(action.EnemyDeceleration, 0.0f)) * deltaTime);
				const Vector3 nextPosition = m_Position + travelDirection * m_CurrentSpeed * deltaTime;
				const Vector3 resolved = Game::GetInstance()->ResolveCharacterMovement(this,m_Position,nextPosition);
                m_MovementBlocked = (resolved-nextPosition).LengthSquared()>.0001f;
                m_Position = resolved;
				if (m_MovementBlocked) m_CurrentSpeed = MoveToward(m_CurrentSpeed, 0.0f,
					(std::max)(action.EnemyDeceleration, 0.0f) * deltaTime);
				if (m_MovementBlocked) m_ChasePathRetrySec = 0.0f;
				if (m_MovementBlocked && m_CombatIntent == CombatIntent::Orbit)
				{
					m_CombatIntent = CombatIntent::Observe;
					m_CombatIntentRemainingSec = (std::max)(0.3f, action.EnemyCombatObserveSec);
				}
				if (m_MovementBlocked && !m_HasVisualMemory)
					ForgetPlayer();
			}
			if (!m_HasVisualMemory && chaseDistance <= (std::max)(action.EnemyStopDistance, 0.1f))
			{
				if (m_HearingMemoryRemainingSec > 0.0f) ChangeState(EnemyState::Investigate);
				else ForgetPlayer();
			}
		}
		break;

	case EnemyState::AttackWindup:
	{
		const EnemyAttackTuning attack = GetCurrentAttackTuning();
		// 強攻撃の予兆音は判定開始より前に一度だけ鳴らす。振り始めの通常SEは残す。
		if (!m_HeavyWarningSoundPlayed && GetStateNormalizedTime() >= 0.18f &&
			(m_CurrentAttackType == EnemyAttackType::Delayed || m_CurrentAttackType == EnemyAttackType::Sweep))
		{
			if (auto* game = Game::GetInstance())
			{
				const AudioTuning& audio = GameTuning::Audio();
				game->PlayAttackSwingSound(audio.EnemyAttackSeVolume * 0.32f,
					audio.AttackSePitch * 0.72f, &m_Position);
			}
			m_HeavyWarningSoundPlayed = true;
		}
		if (m_HasDetectedPlayer && m_HasVisualMemory && !m_IsKnownTargetOccluded &&
			GetStateNormalizedTime() < std::clamp(attack.DirectionLockRate, 0.0f, 1.0f))
		{
			RotateToward(playerDirection, deltaTime);
			// Keep the committed lunge and hit cone aligned with the visible yaw.
			m_AttackDirection = action.EnemyAttackVisualDirectionAlignment >= 0.5f ? GetForwardXZ() : playerDirection;
		}
		if (m_StateElapsedSec >= (std::max)(attack.WindupSec, 0.05f))
		{
			m_AttackStartPosition = m_Position;
			m_AttackDamageApplied = false;
			ChangeState(EnemyState::AttackActive);
		}
		break;
	}

	case EnemyState::AttackActive:
	{
		const EnemyAttackTuning attack = GetCurrentAttackTuning();
		const float duration = (std::max)(attack.ActiveSec, 0.05f);
		const float rate = std::clamp(m_StateElapsedSec / duration, 0.0f, 1.0f);
		const float previousRate = std::clamp((m_StateElapsedSec - deltaTime) / duration, 0.0f, 1.0f);
		const float lungeRate = std::sin(rate * DirectX::XM_PI * 0.5f);
		const Vector3 lungePosition = m_AttackStartPosition + m_AttackDirection *
			(std::max)(attack.LungeDistance, 0.0f) * lungeRate;
		const Vector3 resolved = Game::GetInstance()->ResolveCharacterMovement(this,m_Position,lungePosition);
        m_MovementBlocked = (resolved-lungePosition).LengthSquared()>.0001f;
        m_Position = resolved;
		if (UsesSweepMotion()) break; // The sweep tests the blade from this frame's updated pose.
		const float windowStart = std::clamp(attack.HitWindowStart, 0.0f, 0.99f);
		const float windowEnd = std::clamp(attack.HitWindowEnd, windowStart + 0.01f, 1.0f);
		// Check the whole elapsed interval so a short hit window is not skipped
		// when one update crosses both its boundaries (for example at 30 FPS).
		if (!m_AttackDamageApplied && previousRate <= windowEnd && rate >= windowStart)
		{
			Vector3 currentToPlayer = player->GetPosition() - m_Position;
			currentToPlayer.y = 0.0f;
			const float currentDistance = currentToPlayer.Length();
			if (currentDistance > 0.0001f) currentToPlayer /= currentDistance;
			const float facingDot = currentDistance > 0.0001f ?
				std::clamp(m_AttackDirection.Dot(currentToPlayer), -1.0f, 1.0f) : 1.0f;
			const auto& shared = GameTuning::Action();
			const float lateral = std::clamp(shared.EnemyAttackLateralBonus, 0.0f, 1.0f);
			const float forwardBonus = std::clamp(shared.SharedAttackForwardBonus, 0.0f, 1.0f);
			const float halfAngle = DirectX::XMConvertToRadians(
				std::clamp(attack.AngleDeg, 1.0f, 179.0f)) +
				std::atan2(lateral, (std::max)(currentDistance, 0.1f));
			const float hitAngleCos = std::cos((std::min)(halfAngle, DirectX::XM_PI - 0.01f));
			if (currentDistance <= (std::max)(attack.Range, 0.1f) + forwardBonus && facingDot >= hitAngleCos)
			{
				const bool blocked = (m_CurrentAttackType == EnemyAttackType::Sweep || m_GatekeeperFollowUp) &&
					IsAttackPathBlocked(Game::GetInstance()->GetObjects<FieldGround>(), AttackTorso(m_Position),
						AttackTorso(player->GetPosition()));
				if (!blocked)
				{
					ResolveAttackContact(*player, attack.Damage);
					m_AttackDamageApplied = true;
				}
			}
		}
		if (rate >= windowEnd) m_AttackDamageApplied = true;
		if (m_State==EnemyState::AttackActive && m_StateElapsedSec >= duration) ChangeState(EnemyState::AttackRecovery);
		break;
	}

	case EnemyState::AttackRecovery:
	{
		const EnemyAttackTuning attack = GetCurrentAttackTuning();
		if (m_StateElapsedSec >= (std::max)(attack.RecoverySec, 0.05f))
		{
			if (!TryGatekeeperFollowUp(playerDirection))
				ChangeState(m_HasDetectedPlayer ? EnemyState::Chase : EnemyState::Idle);
		}
		break;
	}

	case EnemyState::HitStun:
	case EnemyState::Dead:
	default:
		break;
	}
	if (m_State != EnemyState::Chase && m_State != EnemyState::Investigate && !m_Patrol.Moving)
	{
		m_CurrentSpeed = MoveToward(m_CurrentSpeed, 0.0f,
			(std::max)(action.EnemyDeceleration, 0.0f) * deltaTime);
	}
	UpdateAnimation(deltaTime);
	if (m_State == EnemyState::AttackActive && UsesSweepMotion())
	{
		const EnemyAttackTuning attack = GetCurrentAttackTuning();
		const float rate = std::clamp(m_StateElapsedSec / (std::max)(attack.ActiveSec, 0.05f), 0.0f, 1.0f);
		UpdateSweepDamage(*player, attack, rate);
		if (m_State == EnemyState::AttackActive && rate >= 1.0f) ChangeState(EnemyState::AttackRecovery);
	}
}

void Enemy::SetSpawnTransform(const Vector3& position, float yawRadians)
{
	m_ChargedBladeCount = 0;
	m_DeferredAnimationSec = 0.0f;
	m_Position = position;
	m_Rotation.y = yawRadians;
	m_HitKnockbackStart = position;
	m_HitKnockbackEnd = position;
	m_AttackStartPosition = position;
	m_LastSeenPosition = position;
	m_LastHeardPosition = position;
	m_VisionRayStart = position;
	m_VisionRayEnd = position;
	m_VisionHitPosition = position;
	m_GroundRayStart = position;
	m_GroundRayEnd = position;
	m_GroundHitPosition = position;
	m_AttackRandomState ^= static_cast<unsigned int>(
		(std::fabs(position.x) * 73856093.0f) + (std::fabs(position.z) * 19349663.0f) + 1.0f);
	UpdateGrounding(0.0f);
}

void Enemy::SetPatrolRoute(std::vector<Vector3> waypoints, bool loop, std::size_t nextWaypoint, float turnWaitSec)
{
	m_Patrol = {};
	if (waypoints.size() < 2 || nextWaypoint >= waypoints.size()) return;
	for (const Vector3& point : waypoints)
		if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)) return;
	for (std::size_t index = 1; index < waypoints.size(); ++index)
		if (HorizontalOffset(waypoints[index - 1], waypoints[index]).LengthSquared() <= PatrolPositionToleranceSquared) return;
	if (loop && HorizontalOffset(waypoints.back(), waypoints.front()).LengthSquared() <= PatrolPositionToleranceSquared) return;

	m_Patrol.Waypoints = std::move(waypoints);
	m_Patrol.NextWaypoint = nextWaypoint;
	m_Patrol.Direction = !loop && nextWaypoint == 0 ? -1 : 1;
	m_Patrol.Loop = loop;
	m_Patrol.TurnWaitSec = std::isfinite(turnWaitSec) ? (std::max)(turnWaitSec, 0.0f) : 0.0f;
	m_Patrol.ResumePosition = m_Position;
}

void Enemy::AdvancePatrolWaypoint()
{
	const std::size_t count = m_Patrol.Waypoints.size();
	const std::size_t reached = m_Patrol.NextWaypoint;
	auto adjacent = [count](std::size_t index, int direction)
	{
		if (direction > 0) return index + 1 < count ? index + 1 : 0;
		return index > 0 ? index - 1 : count - 1;
	};
	const std::size_t previous = adjacent(reached, -m_Patrol.Direction);
	if (!m_Patrol.Loop && ((reached == 0 && m_Patrol.Direction < 0) ||
		(reached == count - 1 && m_Patrol.Direction > 0)))
		m_Patrol.Direction = -m_Patrol.Direction;
	m_Patrol.NextWaypoint = adjacent(reached, m_Patrol.Direction);
	Vector3 incoming = HorizontalOffset(m_Patrol.Waypoints[previous], m_Patrol.Waypoints[reached]);
	Vector3 outgoing = HorizontalOffset(m_Patrol.Waypoints[reached], m_Patrol.Waypoints[m_Patrol.NextWaypoint]);
	incoming.Normalize();
	outgoing.Normalize();
	if (incoming.Dot(outgoing) < PatrolStraightDirectionDot)
		m_Patrol.WaitRemainingSec = m_Patrol.TurnWaitSec;
}

bool Enemy::MovePatrolToward(const Vector3& target, float deltaTime, float& distanceBudget)
{
	const Vector3 offset = HorizontalOffset(m_Position, target);
	const float distance = offset.Length();
	if (distance == 0.0f) return true;
	if (distanceBudget <= 0.0f) return false;

	const Vector3 direction = offset / distance;
	RotateToward(direction, deltaTime);
	const float travel = (std::min)(distance, distanceBudget);
	const bool reachesTarget = travel == distance;
	const Vector3 desired = reachesTarget ? Vector3(target.x, m_Position.y, target.z) : m_Position + direction * travel;
	const Vector3 resolved = Game::GetInstance()->ResolveCharacterMovement(this, m_Position, desired);
	if (HorizontalOffset(desired, resolved).LengthSquared() > PatrolPositionToleranceSquared)
	{
		// Collision can slide a normal move sideways. A patrol waits for the
		// obstruction to clear rather than leaving its authored line.
		m_MovementBlocked = true;
		m_Patrol.Moving = false;
		m_CurrentSpeed = m_TargetSpeed = 0.0f;
		return false;
	}
	m_Position = desired;
	m_Patrol.Moving = true;
	distanceBudget -= travel;
	return reachesTarget;
}

void Enemy::UpdatePatrol(float deltaTime)
{
	if (!HasPatrolRoute()) return;
	const PlayerActionTuning& action = GetActionTuning();
	const bool returning = HorizontalOffset(m_Position, m_Patrol.ResumePosition).LengthSquared() > PatrolPositionToleranceSquared ||
		!m_Patrol.ReturnPath.empty();
	if (returning && m_Patrol.ReturnPath.empty())
	{
		m_Patrol.ReturnRetrySec = (std::max)(m_Patrol.ReturnRetrySec - deltaTime, 0.0f);
		if (m_Patrol.ReturnRetrySec > 0.0f) return;
		m_Patrol.ReturnRetrySec = PatrolReturnRetrySec;
		m_Patrol.NextReturnWaypoint = 0;
		const float radius = (std::max)(action.EnemyCollisionRadius, 0.05f);
		for (const FieldGround* ground : Game::GetInstance()->GetObjects<FieldGround>())
		{
			if (ground && ground->FindDungeonPath(m_Position, m_Patrol.ResumePosition, radius, m_Patrol.ReturnPath)) break;
			m_Patrol.ReturnPath.clear();
		}
		if (m_Patrol.ReturnPath.empty()) return;
	}

	if (!returning && m_Patrol.WaitRemainingSec > 0.0f)
	{
		// Keep the arrival facing until the final half second. Use only the
		// portion of this frame inside that window, including a boundary crossing.
		const float remaining = (std::max)(m_Patrol.WaitRemainingSec - deltaTime, 0.0f);
		const float turnDelta = (std::max)(0.0f,
			(std::min)(m_Patrol.WaitRemainingSec, .5f) - (std::min)(remaining, .5f));
		if (turnDelta > 0.0f)
		{
			const Vector3 next=HorizontalOffset(m_Position,m_Patrol.Waypoints[m_Patrol.NextWaypoint]);
			const float difference=NormalizeAngle(std::atan2(next.x,next.z)-m_Rotation.y);
			// Finish even a 180-degree reversal before walking. This deadline
			// applies only to patrol waits, never to chase or attack turn speed.
			const float fraction=std::clamp(turnDelta/(std::min)(m_Patrol.WaitRemainingSec,.5f),0.f,1.f);
			m_Rotation.y=NormalizeAngle(m_Rotation.y+difference*fraction);
		}
		m_Patrol.WaitRemainingSec = (std::max)(m_Patrol.WaitRemainingSec - deltaTime, 0.0f);
		m_CurrentSpeed = 0.0f;
		return;
	}

	m_TargetSpeed = (std::max)(action.EnemyWalkSpeed, 0.0f);
	m_CurrentSpeed = MoveToward((std::min)(m_CurrentSpeed, m_TargetSpeed), m_TargetSpeed,
		(std::max)(action.EnemyAcceleration, 0.0f) * deltaTime);
	float distanceBudget = m_CurrentSpeed * deltaTime;
	if (returning)
	{
		while (m_Patrol.NextReturnWaypoint < m_Patrol.ReturnPath.size())
		{
			if (!MovePatrolToward(m_Patrol.ReturnPath[m_Patrol.NextReturnWaypoint], deltaTime, distanceBudget))
			{
				if (m_MovementBlocked) m_Patrol.ReturnPath.clear();
				return;
			}
			++m_Patrol.NextReturnWaypoint;
		}
		m_Patrol.ReturnPath.clear();
		return;
	}

	while (distanceBudget > 0.0f)
	{
		const bool reached = MovePatrolToward(m_Patrol.Waypoints[m_Patrol.NextWaypoint], deltaTime, distanceBudget);
		m_Patrol.ResumePosition = m_Position;
		if (!reached) return;
		AdvancePatrolWaypoint();
		if (m_Patrol.WaitRemainingSec > 0.0f)
		{
			m_Patrol.Moving = false;
			m_CurrentSpeed = m_TargetSpeed = 0.0f;
			return;
		}
	}
}

void Enemy::ChangeState(EnemyState state)
{
	const EnemyState previousState = m_State;
	if (state != EnemyState::Chase)
	{
		m_ChasePath.clear();
		m_NextChaseWaypoint = 0;
		m_ChasePathRetrySec = 0.0f;
	}
	const bool enteredDead = m_State != EnemyState::Dead && state == EnemyState::Dead;
	if (m_State != EnemyState::AttackActive || state != EnemyState::AttackRecovery)
		m_ChargedBladeCount = 0;
	if (m_State == EnemyState::Idle && state != EnemyState::Idle)
	{
		m_Patrol.ReturnPath.clear();
		m_Patrol.ReturnRetrySec = 0.0f;
	}
	m_State = state;
	m_StateElapsedSec = 0.0f;
	if(state != EnemyState::Alert)m_NoticeTurnActive=false;
	if (state == EnemyState::Chase && previousState == EnemyState::AttackRecovery)
	{
		m_CombatIntent = CombatIntent::Observe;
		m_CombatIntentRemainingSec = (std::max)(0.0f, GetActionTuning().EnemyCombatPostAttackSec);
	}
	else if(state == EnemyState::Chase && m_HeardBeforeSight && m_HasVisualMemory)
	{
		m_CombatIntent=CombatIntent::Retreat;
		m_CombatIntentRemainingSec=(std::max)(0.25f,GetActionTuning().EnemyCombatObserveSec);
		m_HeardBeforeSight=false;
	}
	else if (state != EnemyState::Chase && state != EnemyState::AttackWindup &&
		state != EnemyState::AttackActive && state != EnemyState::AttackRecovery)
	{
		m_CombatIntent = CombatIntent::Approach;
		m_CombatIntentRemainingSec = 0.0f;
	}
	if (state != EnemyState::AttackWindup && state != EnemyState::AttackActive && state != EnemyState::AttackRecovery)
		m_GatekeeperFollowUp = false;
	if (state == EnemyState::HitStun && IsInvestigatingFootstep())
	{
		m_AwarenessCue = AwarenessCue::None;
		m_AwarenessPoseRemainingSec = 0.0f;
	}
	if (enteredDead && Game::GetInstance()) Game::GetInstance()->PlayEnemyDeathSound(m_Position);
	if (state == EnemyState::AttackWindup)
	{
		m_AttackSwingSoundPlayed = false;
		m_HeavyWarningSoundPlayed = false;
	}
	if (state != EnemyState::AttackActive) m_PreviousSweepRate = -1.0f;
	if (state != EnemyState::AttackActive) m_AttackDamageApplied = false;
	if (state == EnemyState::AttackActive)
	{
		if (!m_AttackSwingSoundPlayed && Game::GetInstance())
		{
			const AudioTuning& audio = GameTuning::Audio();
			Game::GetInstance()->PlayAttackSwingSound(audio.EnemyAttackSeVolume, audio.AttackSePitch, &m_Position);
			m_AttackSwingSoundPlayed = true;
		}
		m_AttackCooldownSec = (std::max)(GetCurrentAttackTuning().CooldownSec, 0.0f);
		m_PreviousAttackType = m_CurrentAttackType;
	}
}

void Enemy::RotateToward(const Vector3& direction, float deltaTime)
{
	if (direction.LengthSquared() <= 0.0001f && !m_NoticeTurnActive) return;
	const float targetYaw = std::atan2(direction.x, direction.z);
	const float difference = NormalizeAngle(targetYaw - m_Rotation.y);
	if(m_NoticeTurnActive){
		if(m_NoticeTurnElapsedSec >= m_NoticeTurnDurationSec){m_NoticeTurnActive=false;return;}
		m_NoticeTurnElapsedSec=(std::min)(m_NoticeTurnDurationSec,
			m_NoticeTurnElapsedSec+(std::max)(deltaTime,0.0f));
		const int degrees=std::abs(m_NoticeTurnAngle)>DirectX::XMConvertToRadians(37.0f)?45:30;
		const float normalized=m_NoticeTurnElapsedSec/m_NoticeTurnDurationSec;
		m_Rotation.y=NormalizeAngle(m_NoticeTurnStartYaw+m_NoticeTurnAngle*
			MainPlayerMotionPaths::TurnYawProgress(normalized,degrees));
		return;
	}
	if(m_State==EnemyState::Alert && m_AwarenessCue==AwarenessCue::Visual &&
		m_UseAnimatedMesh && m_IsGrounded && m_CurrentSpeed<=.05f && !m_Patrol.Moving){
		const float angle=std::abs(DirectX::XMConvertToDegrees(difference));
		const int degrees=angle>=37.5f && angle<=52.5f?45:
			angle>=22.5f && angle<37.5f?30:0;
		if(degrees){
			const std::string clip=std::string(difference<0?"NoticeLeft":"NoticeRight")+
				std::to_string(degrees);
			if(m_AnimatedMesh.HasAnimationClip(clip)){
				const float duration=m_AnimatedMesh.GetClipDurationSeconds(clip)*.5f;
				if(duration>.01f){
					m_NoticeTurnClip=clip;m_NoticeTurnStartYaw=m_Rotation.y;
					m_NoticeTurnAngle=std::copysign(DirectX::XMConvertToRadians(float(degrees)),difference);
					m_NoticeTurnDurationSec=duration;m_NoticeTurnElapsedSec=0.0f;
					m_NoticeTurnActive=true;return;
				}
			}
		}
	}
	const float maxStep = (std::max)(GetActionTuning().EnemyTurnSpeed, 0.0f) * deltaTime;
	m_Rotation.y = NormalizeAngle(m_Rotation.y + std::clamp(difference, -maxStep, maxStep));
}

bool Enemy::IsInvestigatingFootstep() const
{
	return m_AwarenessCue == AwarenessCue::PendingFootstep || m_AwarenessCue == AwarenessCue::Footstep;
}

void Enemy::UpdateVision(const Player& player, float deltaTime)
{
	if (m_ReacquireCooldownSec > 0.0f) return;
	const PlayerActionTuning& action = GetActionTuning();
	const Vector3 forward(std::sin(m_Rotation.y), 0.0f, std::cos(m_Rotation.y));
	const Vector3 targetPosition = player.GetPosition() + Vector3(0.0f, action.EnemyVisionTargetHeight, 0.0f);
	m_VisionRayStart = m_Position + Vector3(0.0f, action.EnemyEyeHeight, 0.0f) +
		forward * action.EnemyVisionRayStartForward;
	m_VisionRayEnd = targetPosition;
	m_VisionHitPosition = targetPosition;
	m_VisionHitName = "Player";

	Vector3 horizontalToPlayer = player.GetPosition() - m_Position;
	horizontalToPlayer.y = 0.0f;
	const float horizontalDistance = horizontalToPlayer.Length();
	if (horizontalDistance > 0.0001f) horizontalToPlayer /= horizontalDistance;
	const float dot = horizontalDistance > 0.0001f ?
		std::clamp(forward.Dot(horizontalToPlayer), -1.0f, 1.0f) : 1.0f;
	m_VisionAngleToPlayerDeg = DirectX::XMConvertToDegrees(std::acos(dot));
	m_IsPlayerInVisionRange = horizontalDistance <= (std::max)(action.EnemyVisionDistance, 0.1f);
	m_IsPlayerInVisionCone = m_VisionAngleToPlayerDeg <=
		std::clamp(action.EnemyVisionAngleDeg * 0.5f, 0.5f, 89.5f);
	m_IsVisionOccluded = false;
	m_IsKnownTargetOccluded = false;

	auto findNearestObstacle = [&](Vector3& hitPosition, std::string& hitName)
	{
		if (!Game::GetInstance()) return false;
		float nearestDistance = (m_VisionRayEnd - m_VisionRayStart).Length();
		bool blocked = false;
		for (const FieldGround* ground : Game::GetInstance()->GetObjects<FieldGround>())
		{
			if (!ground) continue;
			Vector3 candidatePosition;
			std::string candidateName;
			if (!ground->RaycastVisionObstacle(m_VisionRayStart, m_VisionRayEnd,
				candidatePosition, candidateName)) continue;
			const float candidateDistance = (candidatePosition - m_VisionRayStart).Length();
			if (candidateDistance > nearestDistance) continue;
			nearestDistance = candidateDistance;
			hitPosition = candidatePosition;
			hitName = candidateName;
			blocked = true;
		}
		return blocked;
	};

	if (m_IsPlayerInVisionRange && m_IsPlayerInVisionCone && Game::GetInstance())
	{
		m_IsVisionOccluded = findNearestObstacle(m_VisionHitPosition, m_VisionHitName);
	}
	else
	{
		m_VisionHitName = m_IsPlayerInVisionRange ? "OutsideCone" : "OutOfRange";
	}

	m_CanSeePlayer = m_IsPlayerInVisionRange && m_IsPlayerInVisionCone && !m_IsVisionOccluded;
	if (m_CanSeePlayer)
	{
		if (m_AwarenessCue != AwarenessCue::Visual)
		{
			m_AwarenessCue = AwarenessCue::Visual;
			m_AwarenessPoseRemainingSec = SightPoseSec;
			if (auto* game = Game::GetInstance()) game->PlayEnemyAwarenessSound(true, m_Position);
		}
		m_HasDetectedPlayer = true;
		m_HasVisualMemory = true;
		m_LostSightElapsedSec = 0.0f;
		m_LastSeenPosition = player.GetPosition();
	}
	else if (IsInvestigatingFootstep() || (m_HeardBeforeSight && !m_HasVisualMemory))
	{
		// Any audible cue gives a sound position, not the player's live position.
		// Keep visual memory empty until the player enters the vision cone.
		m_HasVisualMemory = false;
	}
	else if (m_HasDetectedPlayer)
	{
		// 発見後は視野角だけでTargetを失わない。ただし壁越しでは現在位置を更新しない。
		Vector3 knownHitPosition = targetPosition;
		std::string knownHitName = "Player";
		m_IsKnownTargetOccluded = findNearestObstacle(knownHitPosition, knownHitName);
		if (!m_IsKnownTargetOccluded)
		{
			m_HasVisualMemory = true;
			m_LostSightElapsedSec = 0.0f;
			m_LastSeenPosition = player.GetPosition();
		}
		else
		{
			m_VisionHitPosition = knownHitPosition;
			m_VisionHitName = knownHitName;
			m_LostSightElapsedSec += deltaTime;
			if (m_LostSightElapsedSec >= (std::max)(action.EnemyLoseSightSec, 0.0f))
				m_HasVisualMemory = false;
		}
	}
	else
	{
		m_HasVisualMemory = false;
		m_LostSightElapsedSec = 0.0f;
	}
	m_HasAggro = m_HasDetectedPlayer;
}

void Enemy::ForgetPlayer(bool returnToIdle)
{
	if (IsDungeonBoss() && IsAlive() && m_HasDetectedPlayer) return;
	m_HeardBeforeSight=false;
	m_AwarenessCue = AwarenessCue::None;
	m_AwarenessPoseRemainingSec = 0.0f;
	m_HasDetectedPlayer = false;
	m_HasAggro = false;
	m_HasVisualMemory = false;
	m_CanSeePlayer = false;
	m_IsPlayerInVisionRange = false;
	m_IsPlayerInVisionCone = false;
	m_IsVisionOccluded = false;
	m_IsKnownTargetOccluded = false;
	m_LostSightElapsedSec = 0.0f;
	m_LastSeenPosition = m_Position;
	m_LastHeardPosition = m_Position;
	m_CanHearLastNoise = false;
	m_LastNoiseOccluded = false;
	m_HearingResponseRemainingSec = 0.0f;
	m_HearingMemoryRemainingSec = 0.0f;
	m_LastNoiseType = EnemyNoiseType::Custom;
	m_VisionHitName = "None";
	m_TargetSpeed = 0.0f;
	if (returnToIdle && m_State != EnemyState::Dead && m_State != EnemyState::Idle)
		ChangeState(EnemyState::Idle);
}

bool Enemy::IsMovementBlocked(const Vector3& nextPosition) const
{
	if (!Game::GetInstance()) return false;
	for (const FieldGround* ground : Game::GetInstance()->GetObjects<FieldGround>())
	{
		if (ground && ground->IsEnemyMovementBlocked(
			nextPosition, GetActionTuning().EnemyCollisionRadius)) return true;
	}
	return false;
}

bool EnemyAnimationAssets::LoadPreview(CpuSkinnedMesh& mesh) try
{
	return LoadEnemyAnimationMesh(mesh, true);
}
catch (const std::exception& error)
{
	std::cout << "[EnemyPose] Preview load failed: " << error.what() << '\n';
	mesh.Uninit();
	return false;
}

const char* Enemy::GetAttackAnimationClip() const
{
	switch (m_CurrentAttackType)
	{
	case EnemyAttackType::Quick: return EnemyAnimationAssets::QuickClip;
	case EnemyAttackType::Sweep: return SweepClip;
	default: return "Attack01";
	}
}

bool Enemy::UsesSweepMotion() const
{
	return m_UseAnimatedMesh && (m_WeaponVisual || IsDungeonBoss()) &&
		m_AnimatedMesh.HasAnimationClip(GetAttackAnimationClip()) &&
		(IsDungeonBoss() || GameTuning::Player().UseAnimatedModel >= 0.5f);
}

bool Enemy::GetSweepBlade(WeaponContact::Blade& blade)
{
	if (!UsesSweepMotion() || std::strcmp(m_AnimatedMesh.GetCurrentClipName(), GetAttackAnimationClip()) != 0) return false;
	return GetWeaponBlade(blade);
}

bool Enemy::GetWeaponBlade(WeaponContact::Blade& blade)
{
	if (!GetBloodMesh() || !m_AnimatedMesh.IsLastPoseDrawable() ||
		m_AnimatedMesh.DidUseBasePoseFallback()) return false;
    if (IsDungeonBoss())
    {
        Matrix root, tip;
        if (!m_AnimatedMesh.GetRenderedBoneModelTransform("boss_blade_root", root) ||
            !m_AnimatedMesh.GetRenderedBoneModelTransform("boss_blade_tip", tip)) return false;
        const Matrix world = GetRenderWorld();
        blade.Tip = Vector3::Transform(tip.Translation(), world);
        blade.Root = Vector3::Lerp(Vector3::Transform(root.Translation(), world), blade.Tip, .127f);
        return std::isfinite(Vector3::DistanceSquared(blade.Root, blade.Tip)) &&
            Vector3::DistanceSquared(blade.Root, blade.Tip) > .0001f;
    }
	if (!m_WeaponVisual) return false;
	Vector3 grip;
	if (!m_WeaponVisual->GetGripAndTip(m_AnimatedMesh, GetRenderWorld(), grip, blade.Tip)) return false;
	// The weapon asset begins its cutting edge just above the hilt.
	blade.Root = Vector3::Lerp(grip, blade.Tip, 0.127f);
	return true;
}

bool Enemy::GetChargeWindupBlade(WeaponContact::Blade& blade, float& progress)
{
	if (m_CurrentAttackType != EnemyAttackType::Delayed || m_State != EnemyState::AttackWindup ||
		!GetWeaponBlade(blade)) return false;
	progress = GetStateNormalizedTime();
	return true;
}

void Enemy::UpdateChargedBladeTrail(float deltaTime)
{
	if (deltaTime <= 0.0f) return;
	const bool sampleSwing = m_CurrentAttackType == EnemyAttackType::Delayed && m_State == EnemyState::AttackActive;
	if (!sampleSwing && m_ChargedBladeCount == 0) return;

	auto end = m_ChargedBladeTrail.begin() + m_ChargedBladeCount;
	for (auto it = m_ChargedBladeTrail.begin(); it != end; ++it) it->Age += deltaTime;
	end = std::remove_if(m_ChargedBladeTrail.begin(), end, [](const ChargedBladeSample& sample) {
        return sample.Age >= std::clamp(WeaponContact::Settings().EnemyChargedBladeTrailSec,.02f,.5f);
	});
	m_ChargedBladeCount = static_cast<std::size_t>(end - m_ChargedBladeTrail.begin());

	WeaponContact::Blade blade;
	if (!sampleSwing) return;
	if (!GetWeaponBlade(blade))
	{
		m_ChargedBladeCount = 0;
		return;
	}
	if (m_ChargedBladeCount == m_ChargedBladeTrail.size())
	{
		std::move(m_ChargedBladeTrail.begin() + 1, end, m_ChargedBladeTrail.begin());
		--m_ChargedBladeCount;
	}
	m_ChargedBladeTrail[m_ChargedBladeCount++] = {blade, 0.0f};
}

void Enemy::ResolveAttackContact(Player& player, float damage)
{
#if defined(_DEBUG)
	const float hpBefore = player.GetHp();
#endif
	const PlayerDefense::Result result = player.ReceiveEnemyAttack(damage, m_Position);
#if defined(_DEBUG)
	if (damage > 0.0f && hpBefore > 0.0f)
		CombatTuning::DebugBridge::Instance().RecordDefenseOnGameThread(
			&player, this, result, player.GetLastDefenseReason(), (std::max)(0.0f, hpBefore - player.GetHp()));
#endif
	if (result == PlayerDefense::Result::Deflected) { InterruptByJustGuard(); player.SetParriedEnemy(this); }
}

void Enemy::UpdateSweepDamage(Player& player, const EnemyAttackTuning& attack, float rate)
{
	if (m_AttackDamageApplied) return;
	WeaponContact::Blade current;
	if (!GetSweepBlade(current))
	{
		m_PreviousSweepRate = -1.0f;
		return;
	}
	const float previousRate = m_PreviousSweepRate;
	const auto previous = m_PreviousSweepBlade;
	m_PreviousSweepRate = rate;
	m_PreviousSweepBlade = current;

	const float start = std::clamp(attack.HitWindowStart, 0.0f, 0.99f);
	const float end = std::clamp(attack.HitWindowEnd, start + 0.01f, 1.0f);
	const bool hasSweep = previousRate >= 0.0f && previousRate < rate;
	if (rate < start || (hasSweep ? previousRate : rate) > end) return;
	if (rate >= end) m_AttackDamageApplied = true;

	const auto playerPosition = player.GetPosition();
	Vector3 toPlayer = playerPosition - m_Position;
	toPlayer.y = 0.0f;
	// The sweep covers 270 degrees in front and to either side, but not the
	// 90-degree rear blind spot. The animated blade still determines contact.
	if (toPlayer.LengthSquared() > 0.0001f)
	{
		toPlayer.Normalize();
		if (toPlayer.Dot(GetForwardXZ()) < -0.70710678f) return;
	}

	const auto& body = GameTuning::BodyContact();
	const float height = std::clamp(body.Height, 1.0f, 6.0f);
	const float halfHeight = height * 0.5f;
	const float bodyRadius = (std::min)(std::clamp(body.PlayerRadius, 0.25f, 2.0f), halfHeight);
	const auto& shared = GameTuning::Action();
	const float hitRadius = bodyRadius + 0.15f + std::clamp(shared.EnemyAttackLateralBonus, 0.0f, 1.0f);
	const float forwardBonus = std::clamp(shared.SharedAttackForwardBonus, 0.0f, 1.0f);
	const std::array centers{bodyRadius, halfHeight, height - bodyRadius};
	const float first = hasSweep ? std::clamp((start - previousRate) / (rate - previousRate), 0.0f, 1.0f) : 1.0f;
	const float last = hasSweep ? std::clamp((end - previousRate) / (rate - previousRate), 0.0f, 1.0f) : 1.0f;
	const int samples = hasSweep ? 9 : 1;
	const auto grounds = Game::GetInstance()->GetObjects<FieldGround>();
	const auto torso = AttackTorso(m_Position);
	for (int sample = 0; sample < samples; ++sample)
	{
		const float t = samples > 1 ? std::lerp(first, last, static_cast<float>(sample) / (samples - 1)) : last;
		const Collision::Segment blade{
			Vector3::Lerp(previous.Root, current.Root, t),
			Vector3::Lerp(previous.Tip, current.Tip, t) + m_AttackDirection * forwardBonus
		};
		for (const float centerHeight : centers)
		{
			const Vector3 center = playerPosition + Vector3(0.0f, centerHeight, 0.0f);
			Vector3 contact;
			if (Collision::DistanceSquaredPointToSegment(center, blade, contact) > hitRadius * hitRadius) continue;
			// Include the arm-to-blade path when the grip itself has crossed a wall.
			if (IsAttackPathBlocked(grounds, torso, blade.start)) break;
			if (IsAttackPathBlocked(grounds, blade.start, contact) || IsAttackPathBlocked(grounds, contact, center)) continue;
			ResolveAttackContact(player, attack.Damage);
			m_AttackDamageApplied = true;
			return;
		}
	}
	// The animation may sweep short of a nearby target at the side. Keep the
	// intended sector reliable while preserving the stage occlusion check.
	if (rate >= start && rate <= end &&
		(playerPosition - m_Position).LengthSquared() <=
			std::pow((std::max)(attack.Range, 0.0f) + hitRadius, 2.0f) &&
		!IsAttackPathBlocked(grounds, torso, playerPosition + Vector3(0.0f, halfHeight, 0.0f)))
	{
		ResolveAttackContact(player, attack.Damage);
		m_AttackDamageApplied = true;
	}
}

const char* Enemy::SelectAnimationClipName() const
{
	if(m_NoticeTurnActive)return m_NoticeTurnClip.c_str();
	if (IsParryReactionActive() && (m_State == EnemyState::HitStun ||
		m_State == EnemyState::Chase || m_State == EnemyState::Idle)) return "Hit";
	switch (m_State)
	{
	case EnemyState::Investigate: return "Walk";
	case EnemyState::Chase: return m_CurrentSpeed > GetActionTuning().EnemyMoveSpeed * 0.72f ? "Run" : "Walk";
	case EnemyState::AttackWindup:
	case EnemyState::AttackActive:
	case EnemyState::AttackRecovery: return GetAttackAnimationClip();
	case EnemyState::HitStun: return "Hit";
	case EnemyState::Kneeling: return "Kneel";
	case EnemyState::Dead: return "Death";
	case EnemyState::Idle: return m_Patrol.Moving ? "Walk" : "Idle";
	case EnemyState::Alert:
	default: return "Idle";
	}
}

void Enemy::UpdateAnimation(float deltaTime, bool swordHit)
{
	if (auto* game=Game::GetInstance()) m_Position=game->ResolveCharacterMovement(this,m_Position,m_Position);
	m_DeferredAnimationSec = 0.0f;
	if (!m_UseAnimatedMesh) return;
	// Passive enemies can wait for this frame's camera. Combat poses are still
	// evaluated here because sword collision reads the updated bones.
	if (deltaTime > 0.0f && m_State == EnemyState::Idle && !m_HasAggro && m_DistanceToPlayer > NearbyAnimationDistance)
	{
		m_DeferredAnimationSec = deltaTime;
		return;
	}
	EvaluateAnimation(deltaTime, swordHit);
}

void Enemy::UpdateVisibleAnimation(const CameraVisibility::ViewFrustum& view)
{
	const float deltaTime = std::exchange(m_DeferredAnimationSec, 0.0f);
	if (deltaTime <= 0.0f) return;
	const float scale = GetModelSizeMultiplier();
	const Vector3 center = m_Position + Vector3(0.0f, 2.8f * scale, 0.0f);
	if (view.IntersectsSphere(center, 4.5f * scale))
		EvaluateAnimation(deltaTime, false);
}

void Enemy::EvaluateAnimation(float deltaTime, bool swordHit)
{
	Vector3 travel = Vector3::Zero;
	if (m_HasLastAnimationPosition && deltaTime > .00001f)
		travel = (m_Position - m_LastAnimationPosition) / deltaTime;
	travel.y = 0.0f;
	m_LastAnimationPosition = m_Position;
	m_HasLastAnimationPosition = true;
	const char* requestedClip = SelectAnimationClipName();
	const char* clip = m_AnimatedMesh.HasAnimationClip(requestedClip) ? requestedClip : "Idle";
	if (!m_AnimatedMesh.HasAnimationClip(clip)) return;
	const bool loop = std::strcmp(clip, "Idle") == 0 || std::strcmp(clip, "Walk") == 0 || std::strcmp(clip, "Run") == 0;
	const bool sameClip = std::strcmp(m_AnimatedMesh.GetCurrentClipName(), clip) == 0;
	const auto* edit = m_AnimatedMesh.GetPoseEdit(clip);
	const auto* speed = m_AnimatedMesh.GetGameplaySpeedMap(clip);
	const bool editedTimeline = speed || (edit && edit->EnabledInGame && !edit->Timeline.IsIdentity());
	const bool editedLoop = editedTimeline && loop;
	const AnimationTuning& animation = GameTuning::Animation();
	const PlayerActionTuning& action = GetActionTuning();
	m_AnimationPlaybackRate = 1.0f;
	if (std::strcmp(clip, "Walk") == 0 || std::strcmp(clip, "Run") == 0)
	{
		m_AnimationPlaybackRate = std::clamp(
			m_CurrentSpeed / (std::max)(action.EnemyMoveAnimationReferenceSpeed, 0.01f),
			0.35f, 1.8f);
	}
	const bool sweep = std::strcmp(clip, SweepClip) == 0;
	const bool attackClip = PlayerCombo::ClipAttack(clip) != 0;
	const bool hitClip = std::strcmp(clip, "Hit") == 0;
	const bool parryKneel = m_ParryKneel && std::strcmp(clip,"Kneel")==0;
	const bool noticeTurn=EnemyAnimationAssets::IsNoticeTurn(clip);
	const bool timelineDriven = attackClip || editedLoop || hitClip || parryKneel || noticeTurn || std::strcmp(clip, "Death") == 0;
	float blendSeconds = (std::max)(action.EnemyAnimationBlendSec, 0.0f);
    if (IsDungeonBoss())
    {
        const std::string_view from = m_AnimatedMesh.GetCurrentClipName();
        if (!sameClip || m_AnimatedMesh.GetBlendRate() >= 1.f)
            m_AnimatedMesh.SetCrossFadeMethod(EnemyTransition::BossMethod(from, clip, animation));
        blendSeconds = EnemyTransition::BossSeconds(from, clip, animation, action, blendSeconds);
        if (attackClip) blendSeconds = (std::min)(blendSeconds, (std::max)(.01f, GetCurrentAttackTuning().WindupSec));
    }
	if ((swordHit || IsParryReactionActive()) && hitClip && !sameClip) blendSeconds = (std::min)(blendSeconds, 0.06f);
	if(noticeTurn)blendSeconds=.02f;
	else if(EnemyAnimationAssets::IsNoticeTurn(m_AnimatedMesh.GetCurrentClipName()))
		blendSeconds=(std::min)(blendSeconds,.04f);
	m_AnimatedMesh.Play(
		clip,
		loop,
		timelineDriven ? 0.0f : m_AnimationPlaybackRate,
		false,
		blendSeconds);

	if(noticeTurn)
		m_AnimatedMesh.SetCurrentNormalizedTime(std::clamp(
			m_NoticeTurnElapsedSec/(std::max)(m_NoticeTurnDurationSec,.01f),0.f,1.f));
	else if (attackClip)
	{
		const EnemyAttackTuning attack = GetCurrentAttackTuning();
		const auto [aEnd, bEnd] = IsDungeonBoss() ? DungeonBossAssets::GetAttackRange(clip) : EnemyAnimationAssets::GetAttackRange(clip, animation);
		const float minDuration = sweep ? 0.05f : 0.01f;
		float sample = 0.0f;
		if (m_State == EnemyState::AttackWindup)
			sample = AnimationTimeMap::RetimePose(speed, 0.f, aEnd, aEnd * ShapePhaseProgress(
				m_StateElapsedSec / (std::max)(attack.WindupSec, speed ? .05f : minDuration), animation.EnemyAttackPhase.ASpeed));
		else if (m_State == EnemyState::AttackActive)
			sample = AnimationTimeMap::RetimePose(speed, aEnd, bEnd, std::lerp(aEnd, bEnd, ShapePhaseProgress(
				m_StateElapsedSec / (std::max)(attack.ActiveSec, speed ? .05f : minDuration), animation.EnemyAttackPhase.BSpeed)));
		else
		{
			float recoveryElapsed=m_StateElapsedSec;
			float recoveryDuration=(std::max)(attack.RecoverySec, speed ? .05f : minDuration);
			if(IsDungeonBoss() && (m_CurrentAttackType==EnemyAttackType::Delayed || m_CurrentAttackType==EnemyAttackType::Sweep))
			{
				// Hold the authored strike-end pose, then finish its existing recovery.
				// Keep the configured total recovery and every damage event unchanged.
				const float hold=(std::min)(.35f,recoveryDuration*.4f);
				recoveryElapsed=(std::max)(0.f,recoveryElapsed-hold);
				recoveryDuration-=hold;
			}
			const float progress = ShapePhaseProgress(
				recoveryElapsed / recoveryDuration, animation.EnemyAttackPhase.CSpeed);
			sample = std::lerp(bEnd, 1.0f, progress);
			if (editedTimeline)
			{
				const auto map = m_AnimatedMesh.GetClipTimeMap(clip);
				sample = static_cast<float>(map.SourceAtEdited(std::lerp(map.EditedAtSource(bEnd), map.Length(),
					static_cast<double>(progress))));
			}
		}
		m_AnimatedMesh.SetCurrentNormalizedTime(sample);
	}
	else if (editedLoop)
	{
		const float duration = (std::max)(m_AnimatedMesh.GetEditedClipDurationSeconds(clip), .001f);
		const auto map = m_AnimatedMesh.GetClipTimeMap(clip);
		const float previous = sameClip ?
			static_cast<float>(map.NormalizedAtSource(m_AnimatedMesh.GetVisualNormalizedTime())) : 0.0f;
		m_AnimatedMesh.SetEditedNormalizedTime(std::fmod(previous + deltaTime * m_AnimationPlaybackRate / duration, 1.0f));
	}
	else if (hitClip)
	{
		const float timeline = IsParryReactionActive() ? GetParryReactionTimeline() : std::clamp(
			m_HitReactionElapsedSec / (std::max)(action.EnemyHitReactionSec, 0.01f), 0.0f, 1.0f);
		const float sample = RemapPhaseNormalized(timeline, animation.EnemyHitPhase);
		if (editedTimeline) m_AnimatedMesh.SetEditedNormalizedTime(sample);
		else m_AnimatedMesh.SetCurrentNormalizedTime(sample);
	}
	else if (parryKneel)
	{
        const float duration=(std::max)(m_AnimatedMesh.GetClipDurationSeconds(clip),.2f);
        constexpr float holdPose=.45f; // The authored hips are level from ~.25 to .55.
        const float holdAt=duration*holdPose;
        const float sourceSeconds=m_StateElapsedSec<=holdAt?m_StateElapsedSec:
            m_StateElapsedSec<=holdAt+PlayerDefense::ParryRiseDelaySec()?holdAt:
            m_StateElapsedSec-PlayerDefense::ParryRiseDelaySec();
        const float source=std::clamp(sourceSeconds/duration,0.f,1.f);
        if(editedTimeline)
            m_AnimatedMesh.SetEditedNormalizedTime(static_cast<float>(
                m_AnimatedMesh.GetClipTimeMap(clip).NormalizedAtSource(source)));
        else m_AnimatedMesh.SetCurrentNormalizedTime(source);
	}
	else if (std::strcmp(clip, "Death") == 0)
	{
		const float timeline = std::clamp(
			m_StateElapsedSec / (std::max)(action.EnemyDeathFallSec, 0.01f), 0.0f, 1.0f);
		const float sample = RemapPhaseNormalized(timeline, animation.EnemyDeathPhase);
		if (editedTimeline) m_AnimatedMesh.SetEditedNormalizedTime(sample);
		else m_AnimatedMesh.SetCurrentNormalizedTime(sample);
	}
	if (!IsDungeonBoss() && GameTuning::Animation().UseLocomotionBlendSpace >= .5f &&
		(std::strcmp(clip, "Walk") == 0 || std::strcmp(clip, "Run") == 0) &&
		(m_State == EnemyState::Chase || m_State == EnemyState::Idle))
	{
		const Vector3 forward(std::sin(m_Rotation.y), 0.0f, std::cos(m_Rotation.y));
		const Vector3 right(forward.z, 0.0f, -forward.x);
		const float walkSpeed = (std::max)(action.EnemyWalkSpeed, .01f);
		const float runSpeed = (std::max)(action.EnemyMoveSpeed, walkSpeed + .01f);
		m_AnimatedMesh.SetLocomotionBlendSpace({travel.Dot(right), travel.Dot(forward),
			std::strcmp(clip, "Run") == 0 && action.EnemyMoveSpeed <= action.EnemyWalkSpeed
				? runSpeed : travel.Length(), walkSpeed, runSpeed});
	}
	else m_AnimatedMesh.ClearLocomotionBlendSpace();
	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::EnemyAnimation);
		m_AnimatedMesh.Update(deltaTime, IsDungeonBoss() ? 0 : static_cast<int>(GameTuning::Player().SkinningMatrixMode));
	}
	UpdateChargedBladeTrail(deltaTime);
}

void Enemy::UpdateGrounding(float deltaTime)
{
	const PlayerActionTuning& action = GetActionTuning();
	m_GroundRayStart = m_Position + Vector3(0.0f, (std::max)(action.EnemyGroundRayStartHeight, 0.01f), 0.0f);
	m_GroundRayEnd = m_GroundRayStart - Vector3(0.0f, (std::max)(action.EnemyGroundRayLength, 0.01f), 0.0f);
	m_GroundRayHit = false;
	m_IsGrounded = false;

	if (!Game::GetInstance()) return;
	const std::vector<FieldGround*> grounds = Game::GetInstance()->GetObjects<FieldGround>();
	float bestDistance = (std::numeric_limits<float>::max)();
	for (const FieldGround* ground : grounds)
	{
		if (!ground) continue;
		Vector3 hitPosition;
		Vector3 hitNormal;
		if (!ground->RaycastGround(
			m_GroundRayStart,
			(std::max)(action.EnemyGroundRayLength, 0.01f),
			hitPosition,
			hitNormal)) continue;
		const float rayDistance = (m_GroundRayStart - hitPosition).Length();
		if (rayDistance < bestDistance)
		{
			bestDistance = rayDistance;
			m_GroundHitPosition = hitPosition;
			m_GroundNormal = hitNormal;
			m_GroundRayHit = true;
		}
	}

	if (!m_GroundRayHit) return;
	const float slopeCos = std::cos(DirectX::XMConvertToRadians(
		std::clamp(action.EnemyMaxGroundSlopeDeg, 0.0f, 89.0f)));
	if (m_GroundNormal.Dot(Vector3::UnitY) < slopeCos) return;

	const float desiredY = m_GroundHitPosition.y + action.EnemyGroundOffset;
	m_GroundDistance = m_Position.y - desiredY;
	const float correction = desiredY - m_Position.y;
	const float snapDistance = (std::max)(action.EnemyGroundSnapDistance, 0.0f);
	// めり込みは即座に押し戻す。浮きはSnap範囲内だけ滑らかに追従し、大落下を吸着させない。
	if (correction > 0.0f || std::fabs(correction) <= snapDistance)
	{
		const float maxCorrection = (std::max)(action.EnemyMaxGroundCorrection, 0.001f);
		float applied = std::clamp(correction, -maxCorrection, maxCorrection);
		if (correction < 0.0f && deltaTime > 0.0f)
		{
			applied *= std::clamp(action.EnemyGroundFollowSpeed * deltaTime, 0.0f, 1.0f);
		}
		m_Position.y += applied;
		m_GroundDistance = m_Position.y - desiredY;
	}
	m_IsGrounded = std::fabs(m_GroundDistance) <= 0.03f;
}

float Enemy::CalculateModelFootCorrection(const Matrix& localTransform) const
{
	if (m_ModelVertices.empty()) return 0.0f;
	float minimumY = (std::numeric_limits<float>::max)();
	for (const Vector3& vertex : m_ModelVertices)
	{
		minimumY = (std::min)(minimumY, Vector3::Transform(vertex, localTransform).y);
	}
	return std::isfinite(minimumY) ? -minimumY : 0.0f;
}

Matrix Enemy::GetRenderWorld()
{
	const PlayerTuning& tuning = GameTuning::Player();
	const bool drawAnimatedModel = m_UseAnimatedMesh && (IsDungeonBoss() || tuning.UseAnimatedModel >= 0.5f);
	const float modelScale = IsDungeonBoss() ? .032f : (drawAnimatedModel ? tuning.AnimatedModelScale : tuning.ModelScale);
	m_Scale = Vector3::One * modelScale * GetModelSizeMultiplier();

	// Playerと同じモデル軸補正を使い、同じFBXが正しく立つようにする。
	const Matrix scale = Matrix::CreateScale(m_Scale);
	const Matrix modelAxisFix = IsDungeonBoss() ? Matrix::CreateRotationY(DirectX::XM_PI) : Matrix::CreateFromYawPitchRoll(
		DirectX::XMConvertToRadians(drawAnimatedModel ? tuning.AnimatedModelYawOffsetDeg : tuning.ModelYawOffsetDeg),
		DirectX::XMConvertToRadians(drawAnimatedModel ? tuning.AnimatedModelPitchOffsetDeg : tuning.ModelPitchOffsetDeg),
		DirectX::XMConvertToRadians(drawAnimatedModel ? tuning.AnimatedModelRollOffsetDeg : tuning.ModelRollOffsetDeg));
	const Matrix actorYaw = Matrix::CreateRotationY(m_Rotation.y);
	Matrix hitReaction = Matrix::Identity;
	const float parryWeight = GetParryReactionWeight();
	if (parryWeight > 0.0f)
	{
		const Vector3 localAway = Vector3::TransformNormal(m_ParryAwayDirection,
			Matrix::CreateRotationY(-m_Rotation.y));
		const float lean = DirectX::XMConvertToRadians(28.0f) * parryWeight;
		hitReaction = Matrix::CreateFromYawPitchRoll(DirectX::XMConvertToRadians(8.0f) * parryWeight,
			-localAway.z * lean, localAway.x * lean);
	}
	else if (!drawAnimatedModel && IsHitReacting())
	{
		const float rate = GetHitReactionNormalizedTime();
		const float pulse = std::sin(rate * DirectX::XM_PI);
		Vector3 localAway = Vector3::TransformNormal(
			m_HitAwayDirection,
			Matrix::CreateRotationY(-m_Rotation.y));
		const float lean = DirectX::XMConvertToRadians(GetActionTuning().EnemyHitLeanDeg) * pulse;
		hitReaction = Matrix::CreateFromYawPitchRoll(0.0f, -localAway.z * lean, localAway.x * lean);
	}
	Matrix actionMotion = Matrix::Identity;
	Vector3 drawPosition = m_Position;
	if (!drawAnimatedModel && m_State == EnemyState::AttackWindup)
	{
		const float rate = GetStateNormalizedTime();
		actionMotion = Matrix::CreateFromYawPitchRoll(-0.18f * rate, -0.16f * rate, 0.0f);
	}
	else if (!drawAnimatedModel && m_State == EnemyState::AttackActive)
	{
		const float pulse = std::sin(GetStateNormalizedTime() * DirectX::XM_PI);
		actionMotion = Matrix::CreateRotationX(0.30f * pulse);
	}
	else if (!drawAnimatedModel && m_State == EnemyState::Dead)
	{
		const float rate = GetStateNormalizedTime();
		actionMotion = Matrix::CreateRotationX(-DirectX::XM_PIDIV2 * rate);
	}
	float awarenessWeight = 0.0f;
	const bool listening = IsAlive() && m_AwarenessCue == AwarenessCue::Footstep &&
		m_AwarenessPoseRemainingSec > 0.0f &&
		(m_State == EnemyState::Idle || m_State == EnemyState::Investigate ||
		 m_State == EnemyState::Alert || m_State == EnemyState::Chase);
	if (listening)
	{
		const float elapsed = FootstepPoseSec - m_AwarenessPoseRemainingSec;
		awarenessWeight = SmoothStep(elapsed / 0.10f) *
			SmoothStep(m_AwarenessPoseRemainingSec / 0.19f);
		const Vector3 towardSound = m_FootstepCuePosition - m_Position;
		float turn = 0.0f;
		if (towardSound.x * towardSound.x + towardSound.z * towardSound.z > 0.0001f)
			turn = std::clamp(NormalizeAngle(std::atan2(towardSound.x, towardSound.z) - m_Rotation.y), -0.24f, 0.24f);
		// Sound awareness may turn in place, but full-body pitch/roll would tip the feet.
		actionMotion = Matrix::CreateRotationY(turn * awarenessWeight);
	}
	const Matrix modelLocal = scale * modelAxisFix * hitReaction * actionMotion * actorYaw;
	m_ModelFootCorrectionY = drawAnimatedModel
		? -m_AnimatedMesh.GetLastSkinnedMinimumY() * m_Scale.y
		: CalculateModelFootCorrection(modelLocal);
	if (drawAnimatedModel && parryWeight > 0.0f)
	{
		// Add only the height change caused by the recoil, retaining the normal
		// model's grounding calibration when the recoil fades back to zero.
		const Matrix upright = scale * modelAxisFix * actorYaw;
		const float uprightFoot = (std::min)(m_AnimatedMesh.GetFootMinimumWorldHeight(0, upright),
			m_AnimatedMesh.GetFootMinimumWorldHeight(1, upright));
		const float tiltedFoot = (std::min)(m_AnimatedMesh.GetFootMinimumWorldHeight(0, modelLocal),
			m_AnimatedMesh.GetFootMinimumWorldHeight(1, modelLocal));
		if (std::isfinite(uprightFoot) && std::isfinite(tiltedFoot) &&
			uprightFoot < (std::numeric_limits<float>::max)() && tiltedFoot < (std::numeric_limits<float>::max)())
			m_ModelFootCorrectionY += uprightFoot - tiltedFoot;
	}
	drawPosition.y += m_ModelFootCorrectionY;
	const Matrix translation = Matrix::CreateTranslation(drawPosition);
	return modelLocal * translation;

}

CpuSkinnedMesh* Enemy::GetBloodMesh()
{
    return m_UseAnimatedMesh && (IsDungeonBoss() || GameTuning::Player().UseAnimatedModel >= .5f) ? &m_AnimatedMesh : nullptr;
}

void Enemy::Draw(Camera* cam)
{
    if(!cam)return;
    const PbrTuning::ObjectScope pbrScope(m_MaterialInstance);
    cam->SetCamera();
    Matrix world=GetRenderWorld();
    Renderer::SetWorldMatrix(&world);

    const bool sweep = m_CurrentAttackType == EnemyAttackType::Sweep;
    const Vector3 heavyAccentGain = m_GatekeeperFollowUp ? Vector3(.40f, .24f, .10f) :
        sweep ? Vector3(.38f, .25f, .14f) : Vector3(.46f, .13f, .12f);
    Vector3 accentGain = heavyAccentGain;
    float accent = 0.0f;
    if (!Renderer::IsShadowPass())
    {
        accent = GetHeavyAttackWarningStrength();
        if (m_State == EnemyState::AttackWindup && accent <= 0.0f)
        {
            // Ordinary attacks use a quieter, cooler outline on the enemy and
            // weapon. Heavy warnings retain their stronger warm accent.
            accentGain = Vector3(.26f, .29f, .34f);
            accent = std::clamp(GameTuning::Light().EnemyWindupFillStrength, 0.0f, 1.0f) *
                SmoothStep(GetStateNormalizedTime() / 0.15f);
        }
        if (UsesSweepMotion() && m_State == EnemyState::AttackActive)
        {
            const float fadeEnd = std::clamp(GetCurrentAttackTuning().HitWindowStart, 0.01f, 0.25f);
            accent = SmoothStep(1.0f - GetStateNormalizedTime() / fadeEnd);
        }
    }
    if (accent > 0.0f) SceneLighting::SetEnemyAttackAccent(accent, accentGain);

    if(GetBloodMesh())
    {
        m_AnimatedMesh.Draw(ModelPbrTarget::EnemyArmor);
        if (m_WeaponVisual) m_WeaponVisual->Draw(m_AnimatedMesh, world);
    }
    else
    {
        Renderer::SetModelPbrTarget(ModelPbrTarget::EnemyArmor);
        m_Shader.SetGPU();
        DrawModelSubset();
    }
    if (accent > 0.0f) SceneLighting::SetEnemyAttackAccent(0.0f, accentGain);
}

void Enemy::Uninit()
{
	m_AnimatedMesh.Uninit();
	m_WeaponVisual.reset();
	m_Textures.clear();
	m_Materials.clear();
	m_Subsets.clear();
	m_ModelVertices.clear();
}


Vector3 Enemy::GetPosition() const
{
	return m_Position;
}

float Enemy::GetHp() const
{
	return m_Hp;
}

float Enemy::GetMaxHp() const
{
	return (std::max)(0.0f, GetActionTuning().EnemyMaxHp) * (IsGatekeeper() && !IsDungeonBoss() ? GatekeeperHealthScale : 1.0f);
}

const PlayerActionTuning& Enemy::GetActionTuning() const
{ return GameTuning::Enemy(IsDungeonBoss()); }

float Enemy::GetModelSizeMultiplier() const
{
	return IsDungeonBoss() ? DungeonBossModelScale : (IsGatekeeper() ? GatekeeperModelScale : 1.0f);
}

bool Enemy::ApplyDamage(
	float damage,
	const Vector3& attackDirection,
	const Vector3& hitPosition,
	float knockbackMultiplier,
	float hitStopMultiplier, int feedbackKind, DamageSource source, bool chargedAttack)
{
	if (damage <= 0.0f || !IsAlive()) return false;
	// Only a parry makes the boss kneel. A charged strike uses its ordinary Hit
	// reaction; an uncharged strike does not interrupt the boss's attack.
	const bool bossHitStun = IsDungeonBoss() && chargedAttack && m_State != EnemyState::Kneeling;
	if (!IsDungeonBoss() || bossHitStun)
	{
		m_JustGuardStunRemaining = 0.0f;
		m_ParryReactionElapsedSec = m_ParryReactionDurationSec;
		m_ParryReleaseElapsedSec = -1.0f;
		if (bossHitStun) m_ParryKneel = false;
	}
	m_Hp = (std::max)(0.0f, m_Hp - damage);
#if defined(_DEBUG)
	std::cout << "[Combat] Enemy damage=" << damage << ", HP=" << m_Hp
		<< "/" << GetMaxHp() << std::endl;
#endif

	Vector3 away = attackDirection;
	away.y = 0.0f;
	if (away.LengthSquared() <= 0.0001f) away = Vector3(0.0f, 0.0f, 1.0f);
	away.Normalize();
	m_HitAwayDirection = away;
	m_HitKnockbackStart = m_Position;
	m_HitKnockbackEnd = IsDungeonBoss() ? m_Position : m_Position + away *
		(std::max)(GetActionTuning().EnemyHitKnockbackDistance, 0.0f) *
		(std::max)(knockbackMultiplier, 0.0f);

	// 連続命中中は完全な先頭へ巻き戻さず、現在の反応を短くつなぎ直す。
	const float duration = (std::max)(GetActionTuning().EnemyHitReactionSec, 0.05f);
	if (!IsDungeonBoss() || bossHitStun)
	{
		if (m_HitReactionElapsedSec >= duration)
			m_HitReactionElapsedSec = 0.0f;
		else
			m_HitReactionElapsedSec = (std::min)(m_HitReactionElapsedSec, duration * 0.35f);
	}

	m_HitEffectScale = feedbackKind == 3 ? 1.45f : (feedbackKind == 2 ? 1.15f : 1.0f);
    m_HitEffectDurationMultiplier = feedbackKind == 3 ? 1.25f : 1.0f;
    m_LastHitEffectPosition = hitPosition;
	m_HitEffectElapsedSec = -std::clamp(GetActionTuning().EnemyHitEffectDelaySec, 0.0f, 0.5f);
	if (m_Hp > 0.0f && bossHitStun)
	{
		m_HasDetectedPlayer = m_HasAggro = true;
		ChangeState(EnemyState::HitStun);
	}
	else if (m_Hp > 0.0f && IsDungeonBoss())
	{
		// Keep the current attack or parry kneel while still showing damage feedback.
		if (m_State != EnemyState::HitStun) m_HitReactionElapsedSec = 999.0f;
		m_HasDetectedPlayer = m_HasAggro = true;
	}
	else if (m_Hp > 0.0f && m_State != EnemyState::Kneeling)
	{
		m_HasDetectedPlayer = true;
		m_HasAggro = true;
		ChangeState(EnemyState::HitStun);
	}
	else if (m_Hp > 0.0f)
	{
		// 追撃のダメージ・血は維持し、起き上がりまで膝姿勢を上書きしない。
		m_HitReactionElapsedSec = 999.0f;
		m_HitKnockbackStart = m_HitKnockbackEnd = m_Position;
	}
	else
	{
		ForgetPlayer(false);
		ChangeState(EnemyState::Dead);
        if(auto* game=Game::GetInstance())
            if(auto* blood=game->GetFirstObject<BloodEffect>())blood->EmitDeathBurst(*this);
	}
	const bool swordHit = source == DamageSource::PlayerSword;
	UpdateAnimation(0.0f, swordHit);
	if (Game::GetInstance())
	{
		#if defined(_DEBUG)
        FeedbackValidation::Hit(feedbackKind,GameTuning::Action().HitStopSec * hitStopMultiplier);
        std::cout << "[HitFeedback] kind=" << feedbackKind << " position=" << hitPosition.x << "," << hitPosition.y << "," << hitPosition.z
            << " stop=" << GameTuning::Action().HitStopSec * hitStopMultiplier
            << " effectScale=" << m_HitEffectScale << std::endl;
#endif
        if (!swordHit)
        {
            Game::GetInstance()->PlayHitSound(feedbackKind, &hitPosition);
            const auto& action = GameTuning::Action();
            const float shakeScale = feedbackKind == 3 ? 3.2f : (feedbackKind == 2 ? 1.8f : 1.0f);
            Game::GetInstance()->GetCamera()->RequestShake(
                action.CameraShakePower * shakeScale * std::clamp(action.Response[std::clamp(feedbackKind,0,3)].CameraShakeScale,0.0f,2.0f),
                (std::min)(action.ImpactShakeMaxSec,
                    action.CameraShakeSec * (feedbackKind == 3 ? 1.8f : (feedbackKind == 2 ? 1.3f : 1.0f))));
			Game::GetInstance()->RequestHitStop(
				action.HitStopSec * (std::max)(hitStopMultiplier, 0.0f) *
				std::clamp(action.Response[std::clamp(feedbackKind,0,3)].HitStopScale,0.0f,3.0f));
        }
	}
	if(!swordHit){
		const ControllerTuning& controller = GameTuning::Controller();
		Input::SetVibration(static_cast<int>((std::max)(controller.RumbleFrames, 0.0f)),
			std::clamp(controller.RumblePower, 0.0f, 1.0f));
	}
    return true;
}

bool Enemy::IsAlive() const
{
	return m_Hp > 0.0f;
}

bool Enemy::IsHitReacting() const
{
    if(m_JustGuardStunRemaining>0)return true;
	return m_HitReactionElapsedSec < (std::max)(GetActionTuning().EnemyHitReactionSec, 0.05f);
}

float Enemy::GetHitReactionNormalizedTime() const
{
	if (m_JustGuardStunRemaining > 0.0f)
		return std::clamp(m_ParryReactionElapsedSec / (std::max)(m_ParryReactionDurationSec, 0.01f), 0.0f, 1.0f);
	const float duration = (std::max)(GetActionTuning().EnemyHitReactionSec, 0.05f);
	return std::clamp(m_HitReactionElapsedSec / duration, 0.0f, 1.0f);
}

bool Enemy::IsHitEffectActive() const
{
	return m_HitEffectElapsedSec >= 0.0f &&
		m_HitEffectElapsedSec < (std::max)(GetActionTuning().EnemyHitEffectSec * m_HitEffectDurationMultiplier, 0.01f);
}

float Enemy::GetHitEffectNormalizedTime() const
{
	const float duration = (std::max)(GetActionTuning().EnemyHitEffectSec * m_HitEffectDurationMultiplier, 0.01f);
	return std::clamp(m_HitEffectElapsedSec / duration, 0.0f, 1.0f);
}

Vector3 Enemy::GetLastHitEffectPosition() const
{
	return m_LastHitEffectPosition;
}

Vector3 Enemy::GetHitAwayDirection() const
{
	return m_HitAwayDirection;
}

EnemyState Enemy::GetState() const
{
	return m_State;
}

bool Enemy::IsParryRiposteVulnerable() const
{
    // A parry or a fully charged rear strike grants one riposte while kneeling.
    return IsAlive() && ((m_State==EnemyState::Kneeling && m_ParryKneel) ||
        (m_State==EnemyState::HitStun && IsParryReactionActive()));
}

const char* Enemy::GetStateName() const
{
	switch (m_State)
	{
	case EnemyState::Idle: return "Idle";
	case EnemyState::Investigate: return "Investigate";
	case EnemyState::Alert: return "Alert";
	case EnemyState::Chase: return "Chase";
	case EnemyState::AttackWindup: return "Attack Windup";
	case EnemyState::AttackActive: return "Attack Active";
	case EnemyState::AttackRecovery: return "Attack Recovery";
	case EnemyState::HitStun: return "Hit Stun";
	case EnemyState::Kneeling: return "Kneeling";
	case EnemyState::Dead: return "Dead";
	default: return "Unknown";
	}
}

float Enemy::GetStateNormalizedTime() const
{
	if (m_State == EnemyState::HitStun && m_JustGuardStunRemaining > 0.0f)
		return GetHitReactionNormalizedTime();
	const PlayerActionTuning& action = GetActionTuning();
	const EnemyAttackTuning attack = GetCurrentAttackTuning();
	float duration = 1.0f;
	switch (m_State)
	{
	case EnemyState::AttackWindup: duration = attack.WindupSec; break;
	case EnemyState::AttackActive: duration = attack.ActiveSec; break;
	case EnemyState::AttackRecovery: duration = attack.RecoverySec; break;
	case EnemyState::HitStun: duration = action.EnemyHitReactionSec; break;
	case EnemyState::Kneeling: duration = m_AnimatedMesh.GetClipDurationSeconds("Kneel"); break;
	case EnemyState::Dead: duration = action.EnemyDeathFallSec; break;
	case EnemyState::Idle:
	case EnemyState::Investigate:
	case EnemyState::Alert:
	case EnemyState::Chase:
	default: return 0.0f;
	}
	return std::clamp(m_StateElapsedSec / (std::max)(duration, 0.01f), 0.0f, 1.0f);
}

float Enemy::GetHeavyAttackWarningStrength() const
{
	if (m_State != EnemyState::AttackWindup ||
		(!m_GatekeeperFollowUp && m_CurrentAttackType != EnemyAttackType::Delayed && m_CurrentAttackType != EnemyAttackType::Sweep))
		return 0.0f;
	const float progress = GetStateNormalizedTime();
	return 0.45f + 0.55f * SmoothStep((progress - 0.08f) / 0.62f);
}

float Enemy::GetDistanceToPlayer() const
{
	return m_DistanceToPlayer;
}

bool Enemy::IsAttackDamageWindowActive() const
{
	const float rate = GetStateNormalizedTime();
	const EnemyAttackTuning attack = GetCurrentAttackTuning();
	const float start = std::clamp(attack.HitWindowStart, 0.0f, 0.99f);
	const float end = std::clamp(attack.HitWindowEnd, start + 0.01f, 1.0f);
	return m_State == EnemyState::AttackActive && rate >= start && rate <= end && !m_AttackDamageApplied;
}

bool Enemy::IsGrounded() const { return m_IsGrounded; }
float Enemy::GetGroundDistance() const { return m_GroundDistance; }
Vector3 Enemy::GetGroundNormal() const { return m_GroundNormal; }
Vector3 Enemy::GetGroundRayStart() const { return m_GroundRayStart; }
Vector3 Enemy::GetGroundRayEnd() const { return m_GroundRayEnd; }
Vector3 Enemy::GetGroundHitPosition() const { return m_GroundHitPosition; }
bool Enemy::DidGroundRayHit() const { return m_GroundRayHit; }
float Enemy::GetModelFootCorrectionY() const { return m_ModelFootCorrectionY; }
bool Enemy::IsAnimationMeshEnabled() const { return m_UseAnimatedMesh && m_AnimatedMesh.IsLoaded(); }
const char* Enemy::GetCurrentAnimationClipName() const { return IsAnimationMeshEnabled() ? m_AnimatedMesh.GetCurrentClipName() : "Static Fallback"; }
float Enemy::GetAnimationNormalizedTime() const
{
	const float duration = m_AnimatedMesh.GetCurrentDurationSeconds();
	return duration > 0.0f ? std::clamp(m_AnimatedMesh.GetCurrentTimeSeconds() / duration, 0.0f, 1.0f) : 0.0f;
}
float Enemy::GetAnimationPlaybackRate() const { return m_AnimationPlaybackRate; }
float Enemy::GetAnimationBlendRate() const { return m_AnimatedMesh.GetBlendRate(); }
float Enemy::GetCurrentSpeed() const { return m_CurrentSpeed; }
float Enemy::GetTargetSpeed() const { return m_TargetSpeed; }
bool Enemy::CanSeePlayer() const { return m_CanSeePlayer; }
bool Enemy::IsPlayerInVisionRange() const { return m_IsPlayerInVisionRange; }
bool Enemy::IsPlayerInVisionCone() const { return m_IsPlayerInVisionCone; }
bool Enemy::IsVisionOccluded() const { return m_IsVisionOccluded; }
bool Enemy::IsKnownTargetOccluded() const { return m_IsKnownTargetOccluded; }
bool Enemy::HasDetectedPlayer() const { return m_HasDetectedPlayer; }
const char* Enemy::GetCurrentTargetName() const { return m_HasDetectedPlayer ? "Player" : "None"; }
bool Enemy::HasAggro() const { return m_HasAggro; }
float Enemy::GetVisionAngleToPlayerDeg() const { return m_VisionAngleToPlayerDeg; }
float Enemy::GetLostSightElapsedSec() const { return m_LostSightElapsedSec; }
Vector3 Enemy::GetLastSeenPosition() const { return m_LastSeenPosition; }
Vector3 Enemy::GetVisionRayStart() const { return m_VisionRayStart; }
Vector3 Enemy::GetVisionRayEnd() const { return m_VisionRayEnd; }
Vector3 Enemy::GetVisionHitPosition() const { return m_VisionHitPosition; }
const char* Enemy::GetVisionHitName() const { return m_VisionHitName.c_str(); }
bool Enemy::IsMovementBlocked() const { return m_MovementBlocked; }
float Enemy::GetStateElapsedSec() const { return m_StateElapsedSec; }
float Enemy::GetAttackCooldownSec() const { return m_AttackCooldownSec; }
EnemyAttackType Enemy::GetCurrentAttackType() const { return m_CurrentAttackType; }
const char* Enemy::GetCurrentAttackTypeName() const { return AttackTypeName(m_CurrentAttackType); }
const char* Enemy::GetPreviousAttackTypeName() const { return AttackTypeName(m_PreviousAttackType); }
const char* Enemy::GetAttackSelectionReason() const { return m_AttackSelectionReason.c_str(); }
float Enemy::GetAttackSelectionScore(int attackIndex) const
{
	if (attackIndex < 0 || attackIndex >= static_cast<int>(AttackTypeCount)) return 0.0f;
	return m_AttackSelectionScores[static_cast<std::size_t>(attackIndex)];
}
float Enemy::GetPlayerRelativeAngleDeg() const { return m_PlayerRelativeAngleDeg; }
float Enemy::GetPlayerLateralSpeed() const { return m_PlayerLateralSpeed; }
float Enemy::GetCurrentAttackWindupSec() const { return GetCurrentAttackTuning().WindupSec; }
float Enemy::GetCurrentAttackActiveSec() const { return GetCurrentAttackTuning().ActiveSec; }
float Enemy::GetCurrentAttackRecoverySec() const { return GetCurrentAttackTuning().RecoverySec; }
float Enemy::GetCurrentAttackDirectionLockRate() const { return GetCurrentAttackTuning().DirectionLockRate; }
float Enemy::GetCurrentAttackHitWindowStart() const { return GetCurrentAttackTuning().HitWindowStart; }
float Enemy::GetCurrentAttackHitWindowEnd() const { return GetCurrentAttackTuning().HitWindowEnd; }
Vector3 Enemy::GetForwardXZ() const { return Vector3(std::sin(m_Rotation.y), 0.0f, std::cos(m_Rotation.y)); }
void Enemy::FaceRiposteTarget(const Vector3& position)
{
    if(!IsParryReactionActive() || !IsAlive())return;
    Vector3 toward=position-m_Position;toward.y=0;
    if(toward.LengthSquared()>.0001f)m_Rotation.y=std::atan2(toward.x,toward.z);
}
Vector3 Enemy::GetAttackDirectionXZ() const { return m_AttackDirection; }

float Enemy::GetStateRemainingSec() const
{
	if (m_State == EnemyState::HitStun && m_JustGuardStunRemaining > 0.0f)
		return m_JustGuardStunRemaining;
	const PlayerActionTuning& action = GetActionTuning();
	const EnemyAttackTuning attack = GetCurrentAttackTuning();
	float duration = 0.0f;
	switch (m_State)
	{
	case EnemyState::Alert: duration = action.EnemyAlertSec; break;
	case EnemyState::AttackWindup: duration = attack.WindupSec; break;
	case EnemyState::AttackActive: duration = attack.ActiveSec; break;
	case EnemyState::AttackRecovery: duration = attack.RecoverySec; break;
	case EnemyState::HitStun: duration = action.EnemyHitReactionSec; break;
	case EnemyState::Dead: duration = action.EnemyDeathFallSec; break;
	case EnemyState::Idle:
	case EnemyState::Investigate:
	case EnemyState::Chase:
	default: return 0.0f;
	}
	return (std::max)(0.0f, duration - m_StateElapsedSec);
}

bool Enemy::CanHearSound(const EnemyNoiseEvent& noise) const
{
	const PlayerActionTuning& action = GetActionTuning();
	const float baseRadius = noise.Radius > 0.0f ? noise.Radius : action.EnemyHearingRange;
	const float radius = (std::max)(baseRadius * (std::max)(noise.Loudness, 0.0f), 0.0f);
	const Vector3 ear = m_Position + Vector3(0.0f, action.EnemyEarHeight, 0.0f);
	if ((noise.Position - ear).Length() > radius) return false;
	return !CheckHearingOcclusion(noise.Position);
}

bool Enemy::CheckHearingOcclusion(const Vector3& noisePosition) const
{
	const PlayerActionTuning& action = GetActionTuning();
	if (action.EnemyHearingOcclusionEnabled < 0.5f || !Game::GetInstance()) return false;
	const Vector3 ear = m_Position + Vector3(0.0f, action.EnemyEarHeight, 0.0f);
	for (const FieldGround* ground : Game::GetInstance()->GetObjects<FieldGround>())
	{
		if (!ground) continue;
		Vector3 hitPosition;
		std::string hitName;
		if (ground->RaycastVisionObstacle(ear, noisePosition, hitPosition, hitName)) return true;
	}
	return false;
}

void Enemy::ReceiveNoise(const EnemyNoiseEvent& noise)
{
	m_LastNoiseOccluded = CheckHearingOcclusion(noise.Position);
	const PlayerActionTuning& action = GetActionTuning();
	const float baseRadius = noise.Radius > 0.0f ? noise.Radius : action.EnemyHearingRange;
	const float effectiveRadius = (std::max)(baseRadius * (std::max)(noise.Loudness, 0.0f), 0.0f);
	const Vector3 ear = m_Position + Vector3(0.0f, action.EnemyEarHeight, 0.0f);
	m_CanHearLastNoise = !m_LastNoiseOccluded && (noise.Position - ear).Length() <= effectiveRadius;
	if (!m_CanHearLastNoise) return;
	if(!m_HasVisualMemory)m_HeardBeforeSight=true;
	if (noise.Type == EnemyNoiseType::Footstep && m_AwarenessCue == AwarenessCue::None &&
		(m_State == EnemyState::Idle || m_State == EnemyState::Investigate))
	{
		m_FootstepCuePosition = noise.Position;
		m_AwarenessCue = AwarenessCue::PendingFootstep;
	}

	m_LastHeardPosition = noise.Position;
	m_LastNoiseType = noise.Type;
	m_HearingResponseRemainingSec = (std::max)(action.EnemyHearingResponseSec, 0.0f);
	m_HearingMemoryRemainingSec = (std::max)(action.EnemyHearingMemorySec, 0.05f);
	m_HasDetectedPlayer = true;
	m_HasAggro = true;
}

bool Enemy::CanHearLastNoise() const { return m_CanHearLastNoise; }
bool Enemy::WasLastNoiseOccluded() const { return m_LastNoiseOccluded; }
Vector3 Enemy::GetLastHeardPosition() const { return m_LastHeardPosition; }
float Enemy::GetHearingResponseRemainingSec() const { return m_HearingResponseRemainingSec; }
float Enemy::GetHearingMemoryRemainingSec() const { return m_HearingMemoryRemainingSec; }
EnemyNoiseType Enemy::GetLastNoiseType() const { return m_LastNoiseType; }

void Enemy::LoadEnemyModel()
{
	m_UseAnimatedMesh = m_AnimatedMesh.IsLoaded() || LoadEnemyAnimationMesh(m_AnimatedMesh, false, IsDungeonBoss());
	if (IsDungeonBoss() && !m_UseAnimatedMesh)
		throw std::runtime_error("Dungeon boss model/animation loading failed");
	if (m_UseAnimatedMesh)
	{
		if (!IsDungeonBoss()) m_WeaponVisual = LoadEnemyWeapon();
		if (m_WeaponVisual) m_WeaponVisual->ConfigureGrip(m_AnimatedMesh);
		m_AnimatedMesh.Play("Idle", true, 1.0f, true);
		if (const auto* edit = m_AnimatedMesh.GetPoseEdit("Idle"); edit && !edit->Timeline.IsIdentity())
			m_AnimatedMesh.SetEditedNormalizedTime(0.0f);
		m_AnimatedMesh.Update(0.0f, IsDungeonBoss() ? 0 : static_cast<int>(GameTuning::Player().SkinningMatrixMode));
	}
	if (IsDungeonBoss()) return; // No unused static Paladin mesh/materials for this rig.

	StaticMesh staticMesh;

	const std::string modelFile =
		"assets/model/PaladinStatic/paladin_static_idle.fbx";
	const std::string textureDirectory = "assets/model/PaladinStatic";

	staticMesh.Load(modelFile, textureDirectory);
	m_ModelVertices.clear();
	m_ModelVertices.reserve(staticMesh.GetVertices().size());
	for (const VERTEX_3D& vertex : staticMesh.GetVertices())
	{
		m_ModelVertices.emplace_back(vertex.position);
	}
	m_MeshRenderer.Init(staticMesh);
	m_Shader.Create("Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl");

	m_Subsets = staticMesh.GetSubsets();
	m_Textures = staticMesh.GetTextures();

	const std::vector<MATERIAL>& materials = staticMesh.GetMaterials();
	for (size_t i = 0; i < materials.size(); ++i)
	{
		std::unique_ptr<Material> material = std::make_unique<Material>();
		material->Create(materials[i], staticMesh.GetPbrMaterial(i));
		m_Materials.emplace_back(std::move(material));
	}
}

void Enemy::DrawModelSubset()
{
	m_MeshRenderer.BeforeDraw();

	for (const SUBSET& subset : m_Subsets)
	{
		if (subset.MaterialIdx >= m_Materials.size()) continue;

		m_Materials[subset.MaterialIdx]->SetGPU();

		if (m_Materials[subset.MaterialIdx]->isTextureEnable() &&
			subset.MaterialIdx < m_Textures.size() &&
			m_Textures[subset.MaterialIdx])
		{
			m_Textures[subset.MaterialIdx]->SetGPU();
		}

		m_MeshRenderer.DrawSubset(subset.IndexNum, subset.IndexBase, subset.VertexBase);
	}
}
