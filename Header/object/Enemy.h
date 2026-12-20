#pragma once

#include "Camera.h"
#include "CpuSkinnedMesh.h"
#include "EnemySensing.h"
#include "Material.h"
#include "MeshRenderer.h"
#include "Object.h"
#include "Shader.h"
#include "StaticMesh.h"
#include "Texture.h"
#include "WeaponContact.h"
#include "utility.h"

#include <memory>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

class Player;
class PlayerWeaponVisual;
struct EnemyAttackTuning;
struct PlayerActionTuning;

enum class EnemyState
{
	Idle,
	Investigate,
	Alert,
	Chase,
	AttackWindup,
	AttackActive,
	AttackRecovery,
	HitStun,
	Kneeling,
	Dead
};

enum class EnemyAttackType
{
	Standard,
	Quick,
	Delayed,
	GapCloser,
	Sweep,
	Count
};

// 視覚・聴覚による索敵、追跡、攻撃、被弾、死亡を管理するEnemyオブジェクト。
class Enemy : public Object
{
public:
	enum class Role { Scout, Gatekeeper, DungeonBoss };
	explicit Enemy(Role role = Role::Scout, std::unique_ptr<CpuSkinnedMesh> prepared = {}) : m_Role(role)
    { if (prepared) m_AnimatedMesh = std::move(*prepared); }
	bool IsGatekeeper() const { return m_Role == Role::Gatekeeper || IsDungeonBoss(); }
	bool IsDungeonBoss() const { return m_Role == Role::DungeonBoss; }
	bool IsGatekeeperFollowUp() const { return m_GatekeeperFollowUp; }
	float GetModelSizeMultiplier() const;
    const PlayerActionTuning& GetActionTuning() const;
    void RefillHealthForTuning() { if (IsAlive()) m_Hp = GetMaxHp(); }
	struct ChargedBladeSample { WeaponContact::Blade Pose; float Age = 0.0f; };
	static constexpr std::size_t ChargedBladeTrailSamples = 8;
	bool GetChargeWindupBlade(WeaponContact::Blade& blade, float& progress);
    bool GetWeaponBlade(WeaponContact::Blade& blade);
	std::span<const ChargedBladeSample> GetChargedBladeTrail() const
	{
		return {m_ChargedBladeTrail.data(), m_ChargedBladeCount};
	}

private:
    friend struct PatrolBossReview;
    friend struct ParryRegressionReview;
    friend struct GameplayContactReview;
    friend struct FeedbackSprintReview;
    friend struct BloodImpactReview;
    friend struct BodyBloodReview;
	// FBXモデルの描画に必要な情報。
	MeshRenderer m_MeshRenderer;
	CpuSkinnedMesh m_AnimatedMesh;
	std::shared_ptr<PlayerWeaponVisual> m_WeaponVisual;
	bool m_UseAnimatedMesh = false;
	WeaponContact::Blade m_PreviousSweepBlade;
	float m_PreviousSweepRate = -1.0f;
	std::array<ChargedBladeSample, ChargedBladeTrailSamples> m_ChargedBladeTrail{};
	std::size_t m_ChargedBladeCount = 0;
	std::vector<std::unique_ptr<Material>> m_Materials;
	std::vector<SUBSET> m_Subsets;
	std::vector<std::unique_ptr<Texture>> m_Textures;
	std::vector<DirectX::SimpleMath::Vector3> m_ModelVertices;
	Role m_Role;
	std::string m_MaterialInstance;

	// 敵の現在HP。攻撃判定が当たった時に減らす。
	float m_Hp = 100.0f;
	float m_AttackCooldownSec = 0.0f;
    float m_JustGuardStunRemaining=0;
	// Parry recoil has its own full-duration pose, independent of ordinary damage.
	float m_ParryReactionElapsedSec = 999.0f;
	float m_ParryReactionDurationSec = 1.0f;
    bool m_ParryKneel = false;
	float m_ParryReleaseElapsedSec = -1.0f;
	float m_ParryReleaseWeight = 0.0f;
	float m_ParryReleaseTimeline = 0.0f;
	DirectX::SimpleMath::Vector3 m_ParryAwayDirection = DirectX::SimpleMath::Vector3::UnitZ;

	// 静的敵モデルでも被弾が読み取れるよう、方向付きの短いリアクションをTransformで再生する。
	DirectX::SimpleMath::Vector3 m_HitAwayDirection = DirectX::SimpleMath::Vector3(0.0f, 0.0f, 1.0f);
	DirectX::SimpleMath::Vector3 m_HitKnockbackStart = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_HitKnockbackEnd = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_LastHitEffectPosition = DirectX::SimpleMath::Vector3::Zero;
	float m_HitReactionElapsedSec = 999.0f;
	float m_HitEffectScale = 1.0f;
    float m_HitEffectDurationMultiplier = 1.0f;
    float m_HitEffectElapsedSec = 999.0f;
	EnemyState m_State = EnemyState::Idle;
	float m_StateElapsedSec = 0.0f;
	enum class CombatIntent { Approach, Observe, Orbit, Retreat };
	CombatIntent m_CombatIntent = CombatIntent::Approach;
	float m_CombatIntentRemainingSec = 0.0f;
	int m_OrbitDirection = 1;
	bool m_LastCombatIntentWasOrbit = false;
	bool m_HeardBeforeSight = false;
	bool m_AttackDamageApplied = false;
	bool m_AttackSwingSoundPlayed = false;
	bool m_HeavyWarningSoundPlayed = false;
	bool m_GatekeeperFollowUp = false;
	DirectX::SimpleMath::Vector3 m_AttackDirection = DirectX::SimpleMath::Vector3(0.0f, 0.0f, -1.0f);
	DirectX::SimpleMath::Vector3 m_AttackStartPosition = DirectX::SimpleMath::Vector3::Zero;
	EnemyAttackType m_CurrentAttackType = EnemyAttackType::Standard;
#if defined(_DEBUG)
	EnemyAttackType m_DebugForcedAttackType = EnemyAttackType::Count;
#endif
	EnemyAttackType m_PreviousAttackType = EnemyAttackType::Count;
	std::array<float, static_cast<std::size_t>(EnemyAttackType::Count)> m_AttackSelectionScores{};
	std::string m_AttackSelectionReason = "Legacy single attack";
	float m_PlayerRelativeAngleDeg = 0.0f;
	float m_PlayerLateralSpeed = 0.0f;
	unsigned int m_AttackRandomState = 0x6D2B79F5u;
	float m_DistanceToPlayer = 0.0f;
	float m_CurrentSpeed = 0.0f;
	float m_TargetSpeed = 0.0f;
	float m_AnimationPlaybackRate = 1.0f;
	bool m_NoticeTurnActive = false;
	std::string m_NoticeTurnClip;
	float m_NoticeTurnStartYaw = 0.0f;
	float m_NoticeTurnAngle = 0.0f;
	float m_NoticeTurnElapsedSec = 0.0f;
	float m_NoticeTurnDurationSec = 0.0f;
	float m_DeferredAnimationSec = 0.0f;
	DirectX::SimpleMath::Vector3 m_LastAnimationPosition = DirectX::SimpleMath::Vector3::Zero;
	bool m_HasLastAnimationPosition = false;

	// 視覚センサー。距離・視野角・遮蔽物Rayを個別に保持し、検知理由をDebug表示できるようにする。
	bool m_IsPlayerInVisionRange = false;
	bool m_IsPlayerInVisionCone = false;
	bool m_IsVisionOccluded = false;
	bool m_CanSeePlayer = false;
	// 視覚または聴覚で一度Playerを認識してから、忘却距離を超えるまで維持する戦闘認識。
	bool m_HasDetectedPlayer = false;
	bool m_HasAggro = false;
	bool m_HasVisualMemory = false;
	// 発見後はFOV外でも直接線を調べ、壁越しに現在座標を更新しない。
	bool m_IsKnownTargetOccluded = false;
	float m_VisionAngleToPlayerDeg = 180.0f;
	float m_LostSightElapsedSec = 999.0f;
	DirectX::SimpleMath::Vector3 m_LastSeenPosition = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_VisionRayStart = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_VisionRayEnd = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_VisionHitPosition = DirectX::SimpleMath::Vector3::Zero;
	std::string m_VisionHitName = "None";
	bool m_MovementBlocked = false;
	std::vector<DirectX::SimpleMath::Vector3> m_ChasePath;
	std::size_t m_NextChaseWaypoint = 0;
	DirectX::SimpleMath::Vector3 m_ChasePathGoal = DirectX::SimpleMath::Vector3::Zero;
	float m_ChasePathRetrySec = 0.0f;
	float m_ReacquireCooldownSec = 0.0f;

	// 聴覚は音源イベントを受け取る入口だけを先に分離しておく。
	bool m_CanHearLastNoise = false;
	bool m_LastNoiseOccluded = false;
	DirectX::SimpleMath::Vector3 m_LastHeardPosition = DirectX::SimpleMath::Vector3::Zero;
	float m_HearingResponseRemainingSec = 0.0f;
	float m_HearingMemoryRemainingSec = 0.0f;
	EnemyNoiseType m_LastNoiseType = EnemyNoiseType::Custom;

	// Distinguish footstep investigation from confirmed sight across multiple updates.
	enum class AwarenessCue { None, PendingFootstep, Footstep, Visual };
	AwarenessCue m_AwarenessCue = AwarenessCue::None;
	float m_AwarenessPoseRemainingSec = 0.0f;
	DirectX::SimpleMath::Vector3 m_FootstepCuePosition = DirectX::SimpleMath::Vector3::Zero;

	struct PatrolRoute
	{
		std::vector<DirectX::SimpleMath::Vector3> Waypoints;
		std::size_t NextWaypoint = 0;
		int Direction = 1;
		bool Loop = false;
		bool Moving = false;
		float TurnWaitSec = 0.0f;
		float WaitRemainingSec = 0.0f;
		DirectX::SimpleMath::Vector3 ResumePosition = DirectX::SimpleMath::Vector3::Zero;
		std::vector<DirectX::SimpleMath::Vector3> ReturnPath;
		std::size_t NextReturnWaypoint = 0;
		float ReturnRetrySec = 0.0f;
	};
	PatrolRoute m_Patrol;

	// Enemyのゲーム座標は足元アンカーとして扱い、地面Rayと描画側のモデル原点補正を分離する。
	bool m_IsGrounded = false;
	float m_GroundDistance = 0.0f;
	DirectX::SimpleMath::Vector3 m_GroundNormal = DirectX::SimpleMath::Vector3::UnitY;
	DirectX::SimpleMath::Vector3 m_GroundRayStart = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_GroundRayEnd = DirectX::SimpleMath::Vector3::Zero;
	DirectX::SimpleMath::Vector3 m_GroundHitPosition = DirectX::SimpleMath::Vector3::Zero;
	bool m_GroundRayHit = false;
	float m_ModelFootCorrectionY = 0.0f;

	// モデルと描画リソースを準備する。
	void LoadEnemyModel();

	// サブセットごとにマテリアルとテクスチャを設定して描画する。
	void DrawModelSubset();
	void ChangeState(EnemyState state);
	bool SelectContextualAttack(const Player& player, const DirectX::SimpleMath::Vector3& playerDirection);
	bool CanStartAttackWithOthers() const;
	bool TryGatekeeperFollowUp(const DirectX::SimpleMath::Vector3& playerDirection);
	EnemyAttackTuning GetCurrentAttackTuning() const;
	float NextAttackRandom01();
	void RotateToward(const DirectX::SimpleMath::Vector3& direction, float deltaTime);
	void UpdateGrounding(float deltaTime);
	float CalculateModelFootCorrection(const DirectX::SimpleMath::Matrix& localTransform) const;
	void UpdateAnimation(float deltaTime, bool swordHit = false);
	void EvaluateAnimation(float deltaTime, bool swordHit);
	const char* GetAttackAnimationClip() const;
	void UpdateChargedBladeTrail(float deltaTime);
	bool UsesSweepMotion() const;
	void UpdateSweepDamage(Player& player, const EnemyAttackTuning& attack, float rate);
	void ResolveAttackContact(Player& player, float damage);
	const char* SelectAnimationClipName() const;
	bool IsParryReactionActive() const;
	float GetParryReactionWeight() const;
	float GetParryReactionTimeline() const;
	bool IsInvestigatingFootstep() const;
	void UpdateVision(const Player& player, float deltaTime);
	void ForgetPlayer(bool returnToIdle = true);
	bool IsMovementBlocked(const DirectX::SimpleMath::Vector3& nextPosition) const;
	void UpdatePatrol(float deltaTime);
	void AdvancePatrolWaypoint();
	bool MovePatrolToward(const DirectX::SimpleMath::Vector3& target, float deltaTime, float& distanceBudget);

public:
    void InterruptByJustGuard();
    void ReleaseJustGuardStun();
	// Contact reaction only: never changes HP or emits blood / damage feedback.
	bool ApplyParryStagger(const DirectX::SimpleMath::Vector3& attackDirection);
	bool ApplyKneelStagger(const DirectX::SimpleMath::Vector3& attackDirection,
		bool riposteEligible = false);
	void Init() override;
	void Update() override;
	void UpdateVisibleAnimation(const CameraVisibility::ViewFrustum& view);
	void Draw(Camera* cam) override;
    DirectX::SimpleMath::Matrix GetRenderWorld();
    CpuSkinnedMesh* GetBloodMesh();
	void Uninit() override;

	// Stage側が複数Enemyを配置するための初期Transform設定。
	void SetSpawnTransform(const DirectX::SimpleMath::Vector3& position, float yawRadians);
	void SetMaterialInstance(std::string instance) { m_MaterialInstance = std::move(instance); }
	// The spawn position lies on the incoming segment to nextWaypoint.
	void SetPatrolRoute(std::vector<DirectX::SimpleMath::Vector3> waypoints, bool loop,
		std::size_t nextWaypoint, float turnWaitSec);
	bool HasPatrolRoute() const { return !m_Patrol.Waypoints.empty(); }
#if defined(_DEBUG)
	void SetDebugForcedAttackType(EnemyAttackType type) { m_DebugForcedAttackType = type; }
	EnemyAttackType GetDebugForcedAttackType() const { return m_DebugForcedAttackType; }
#endif
	float GetPatrolWaitRemainingSec() const { return m_Patrol.WaitRemainingSec; }
	std::size_t GetPatrolNextWaypoint() const { return m_Patrol.NextWaypoint; }

	// 攻撃判定やHUD表示から敵の位置を参照する。
	DirectX::SimpleMath::Vector3 GetPosition() const;

	// HUD表示用の現在HP。
	float GetHp() const;

	// HUD表示用の最大HP。
	float GetMaxHp() const;

	// プレイヤー攻撃が当たった時に、HP・方向リアクション・ノックバック・演出を開始する。
	enum class DamageSource { Other, PlayerSword };
	bool ApplyDamage(
		float damage,
		const DirectX::SimpleMath::Vector3& attackDirection,
		const DirectX::SimpleMath::Vector3& hitPosition,
		float knockbackMultiplier = 1.0f,
		float hitStopMultiplier = 1.0f, int feedbackKind = 0,
		DamageSource source = DamageSource::Other,
		bool chargedAttack = false);

	// HPが残っているかどうか。今は0でもモデルを残すが、判定や表示の条件に使う。
	bool IsAlive() const;
	bool IsHitReacting() const;
	float GetHitReactionNormalizedTime() const;
	float GetHitEffectScale() const { return m_HitEffectScale; }
    bool IsHitEffectActive() const;
	float GetHitEffectNormalizedTime() const;
	DirectX::SimpleMath::Vector3 GetLastHitEffectPosition() const;
	DirectX::SimpleMath::Vector3 GetHitAwayDirection() const;
	EnemyState GetState() const;
    bool IsParryRiposteVulnerable() const;
	const char* GetStateName() const;
	float GetStateNormalizedTime() const;
	float GetHeavyAttackWarningStrength() const;
	float GetDistanceToPlayer() const;
	bool IsAttackDamageWindowActive() const;
	bool GetSweepBlade(WeaponContact::Blade& blade);
	bool IsGrounded() const;
	float GetGroundDistance() const;
	DirectX::SimpleMath::Vector3 GetGroundNormal() const;
	DirectX::SimpleMath::Vector3 GetGroundRayStart() const;
	DirectX::SimpleMath::Vector3 GetGroundRayEnd() const;
	DirectX::SimpleMath::Vector3 GetGroundHitPosition() const;
	bool DidGroundRayHit() const;
	float GetModelFootCorrectionY() const;
	bool IsAnimationMeshEnabled() const;
	const char* GetCurrentAnimationClipName() const;
	float GetAnimationNormalizedTime() const;
	float GetAnimationPlaybackRate() const;
	float GetAnimationBlendRate() const;
	float GetCurrentSpeed() const;
	float GetTargetSpeed() const;
	bool CanSeePlayer() const;
	bool IsPlayerInVisionRange() const;
	bool IsPlayerInVisionCone() const;
	bool IsVisionOccluded() const;
	bool IsKnownTargetOccluded() const;
	bool HasDetectedPlayer() const;
	const char* GetCurrentTargetName() const;
	bool HasAggro() const;
	float GetVisionAngleToPlayerDeg() const;
	float GetLostSightElapsedSec() const;
	DirectX::SimpleMath::Vector3 GetLastSeenPosition() const;
	DirectX::SimpleMath::Vector3 GetVisionRayStart() const;
	DirectX::SimpleMath::Vector3 GetVisionRayEnd() const;
	DirectX::SimpleMath::Vector3 GetVisionHitPosition() const;
	const char* GetVisionHitName() const;
	bool IsMovementBlocked() const;
	float GetStateElapsedSec() const;
	float GetStateRemainingSec() const;
	float GetAttackCooldownSec() const;
	EnemyAttackType GetCurrentAttackType() const;
	const char* GetCurrentAttackTypeName() const;
	const char* GetPreviousAttackTypeName() const;
	const char* GetAttackSelectionReason() const;
	float GetAttackSelectionScore(int attackIndex) const;
	float GetPlayerRelativeAngleDeg() const;
	float GetPlayerLateralSpeed() const;
	float GetCurrentAttackWindupSec() const;
	float GetCurrentAttackActiveSec() const;
	float GetCurrentAttackRecoverySec() const;
	float GetCurrentAttackDirectionLockRate() const;
	float GetCurrentAttackHitWindowStart() const;
	float GetCurrentAttackHitWindowEnd() const;
	DirectX::SimpleMath::Vector3 GetForwardXZ() const;
    void FaceRiposteTarget(const DirectX::SimpleMath::Vector3& position);
	DirectX::SimpleMath::Vector3 GetAttackDirectionXZ() const;

	bool CanHearSound(const EnemyNoiseEvent& noise) const;
	bool CheckHearingOcclusion(const DirectX::SimpleMath::Vector3& noisePosition) const;
	void ReceiveNoise(const EnemyNoiseEvent& noise);
	bool CanHearLastNoise() const;
	bool WasLastNoiseOccluded() const;
	DirectX::SimpleMath::Vector3 GetLastHeardPosition() const;
	float GetHearingResponseRemainingSec() const;
	float GetHearingMemoryRemainingSec() const;
	EnemyNoiseType GetLastNoiseType() const;
};
