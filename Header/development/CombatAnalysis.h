#pragma once

#include "PlayerDefense.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

class Player;
class Enemy;

namespace CombatTuning
{
	constexpr std::size_t CombatEventCapacity = 2048;
	constexpr std::size_t CombatEnemyTrackingCapacity = 64;

	enum class CombatEventType : std::uint8_t
	{
		CombatStarted,
		PlayerAttackStarted, PlayerAttackActiveStarted, PlayerAttackHit,
		PlayerAttackMissed, PlayerAttackEnded,
		EnemyAttackStarted, EnemyAttackActiveStarted, EnemyAttackHit,
		EnemyAttackMissed, EnemyAttackEnded,
		DodgeStarted, DodgeInvincibleStarted, DodgeInvincibleEnded, DodgeEnded,
		PlayerDamaged, EnemyDamaged,
		DefenseResolved,
		PlayerAttackInput, PlayerGuardInput, PlayerDodgeInput,
		PlayerStaminaEmpty, PlayerStaminaRecovered,
		LockOnStarted, LockOnLost,
		EnemyDetectedPlayer, EnemyLostPlayer,
		PlayerDeath, EnemyDeath,
		CombatEnded
	};

	enum class CombatActor : std::uint8_t { None, Player, Enemy };
	enum class CombatAttackId : std::uint8_t
	{
		None, PlayerAttack1, PlayerAttack2, PlayerAttack3,
		EnemyStandard, EnemyQuick, EnemyDelayed, EnemyGapCloser, EnemySweep
	};

	// Fixed-size, allocation-free event payload. Human-readable strings are
	// produced only when an HTTP request serializes a copied event batch.
	struct CombatEvent
	{
		std::uint64_t Sequence = 0;
		double Timestamp = 0.0;
		CombatEventType Type = CombatEventType::CombatStarted;
		CombatActor Actor = CombatActor::None;
		int EnemyId = 0;
		float Damage = 0.0f;
		float Distance = 0.0f;
		float Stamina = 0.0f;
		CombatAttackId AttackId = CombatAttackId::None;
		PlayerDefense::Result DefenseResult = PlayerDefense::Result::Hit;
		PlayerDefense::Reason DefenseReason = PlayerDefense::Reason::None;
	};

	struct PlayerCombatStateSnapshot
	{
		int State = 0;
		float Hp = 0.0f;
		float MaxHp = 0.0f;
		float Stamina = 0.0f;
		float MaxStamina = 0.0f;
		float CurrentSpeed = 0.0f;
		CombatAttackId CurrentAttack = CombatAttackId::None;
		int ComboStep = 0;
		bool Valid = false;
		bool IsDodging = false;
		bool IsInvincible = false;
		bool IsLockedOn = false;
	};

	struct EnemyCombatStateSnapshot
	{
		bool Valid = false;
		int Identifier = 0;
		int State = 0;
		float Hp = 0.0f;
		float MaxHp = 0.0f;
		float DistanceToPlayer = 0.0f;
		CombatAttackId CurrentAttack = CombatAttackId::None;
		bool IsPlayerDetected = false;
		bool IsAttacking = false;
	};

	struct CombatStateSnapshot
	{
		PlayerCombatStateSnapshot Player;
		EnemyCombatStateSnapshot Enemy;
		bool LockOn = false;
		float Distance = 0.0f;
		bool PlayerInEnemyAttackRange = false;
		bool EnemyInPlayerAttackRange = false;
		double CombatDuration = 0.0;
	};

	struct CombatMetricsSnapshot
	{
		std::uint64_t AnalysisSessionId = 0;
		double MeasurementDuration = 0.0;
		double CombatDuration = 0.0;
		float PlayerDamageTaken = 0.0f;
		float PlayerDamageDealt = 0.0f;
		std::uint32_t PlayerAttackCount = 0;
		std::uint32_t PlayerHitCount = 0;
		std::uint32_t PlayerMissCount = 0;
		float PlayerHitRate = 0.0f;
		std::uint32_t EnemyAttackCount = 0;
		std::uint32_t EnemyHitCount = 0;
		std::uint32_t EnemyMissCount = 0;
		std::uint32_t GuardCount = 0;
		std::uint32_t ParryCount = 0;
		std::uint32_t InvincibleAvoidCount = 0;
		std::uint32_t DefenseFailureCount = 0;
		std::uint32_t DodgeCount = 0;
		std::uint32_t SuccessfulDodgeCount = 0;
		float MinimumStamina = 0.0f;
		std::uint32_t StaminaEmptyCount = 0;
		float AverageEnemyDistance = 0.0f;
		float MinimumEnemyDistance = 0.0f;
		float MaximumEnemyDistance = 0.0f;
		double TimeInsideEnemyAttackRange = 0.0;
		double TimeOutsideEnemyAttackRange = 0.0;
		double TimeInsidePlayerAttackRange = 0.0;
		float TimeInsideEnemyAttackRangeRatio = 0.0f;
		float TimeOutsideEnemyAttackRangeRatio = 0.0f;
		std::uint32_t MaximumCombo = 0;
		std::size_t RecordedEventCount = 0;
		std::uint64_t OldestSequence = 0;
		std::uint64_t LatestSequence = 0;
		std::uint64_t NextSequence = 1;
		std::size_t EventCapacity = CombatEventCapacity;
	};

	class CombatAnalysis
	{
	public:
		void Reset(const Player* player);
		void Update(const Player* player, Enemy* const* enemies, std::size_t enemyCount, float deltaTime);
		void QueueDefenseOutcome(const Player* player, const Enemy* enemy, PlayerDefense::Result result,
			PlayerDefense::Reason reason, float damage);
		CombatStateSnapshot GetStateSnapshot() const { return m_State; }
		CombatMetricsSnapshot GetMetricsSnapshot() const;
		std::vector<CombatEvent> CopyEvents(std::uint64_t afterSequence, std::size_t limit) const;

	private:
		struct EnemyTracker
		{
			const Enemy* Pointer = nullptr;
			int Id = 0;
			int State = 0;
			float Hp = 0.0f;
			bool Alive = false;
			bool Detected = false;
			bool SeenThisFrame = false;
			bool AttackAttempt = false;
			bool AttackHit = false;
			bool IgnoreCurrentAttack = false;
			std::uint64_t OverlappedDodgeSerial = 0;
			CombatAttackId Attack = CombatAttackId::None;
		};
		struct PendingDefense
		{
			const Player* PlayerPointer = nullptr;
			const Enemy* EnemyPointer = nullptr;
			PlayerDefense::Result Result = PlayerDefense::Result::Hit;
			PlayerDefense::Reason Reason = PlayerDefense::Reason::None;
			float Damage = 0.0f;
		};

		void PushEvent(CombatEventType type, CombatActor actor, int enemyId = 0,
			float damage = 0.0f, float distance = 0.0f,
			CombatAttackId attack = CombatAttackId::None,
			PlayerDefense::Result defenseResult = PlayerDefense::Result::Hit,
			PlayerDefense::Reason defenseReason = PlayerDefense::Reason::None);
		EnemyTracker* FindOrCreateTracker(const Enemy* enemy, int id);
		void FinishPlayerAttack();
		void FinishEnemyAttack(EnemyTracker& tracker, float distance);

		CombatStateSnapshot m_State{};
		CombatMetricsSnapshot m_Metrics{};
		std::array<CombatEvent, CombatEventCapacity> m_Events{};
		std::size_t m_EventHead = 0;
		std::size_t m_EventCount = 0;
		std::uint64_t m_NextSequence = 1;
		mutable std::mutex m_EventMutex;
		std::array<EnemyTracker, CombatEnemyTrackingCapacity> m_EnemyTrackers{};
		std::array<PendingDefense, CombatEnemyTrackingCapacity> m_PendingDefense{};
		std::size_t m_PendingDefenseCount = 0;

		bool m_Initialized = false;
		int m_PlayerState = 0;
		float m_PlayerHp = 0.0f;
		float m_PlayerStamina = 0.0f;
		bool m_PlayerAlive = false;
		bool m_PlayerAttackAttempt = false;
		bool m_PlayerAttackHit = false;
		int m_PlayerAttackStep = 0;
		bool m_IgnoreCurrentPlayerAttack = false;
		int m_IgnoredPlayerAttackStep = 0;
		bool m_Dodging = false;
		bool m_Invincible = false;
		bool m_LockedOn = false;
		bool m_StaminaWasEmpty = false;
		bool m_CombatActive = false;
		std::uint64_t m_DodgeSerial = 0;
		std::uint64_t m_LastSuccessfulDodgeSerial = 0;
		double m_DistanceIntegral = 0.0;
		double m_DistanceSampleTime = 0.0;
		bool m_HasDistanceSample = false;
	};

	const char* CombatEventTypeName(CombatEventType type);
	const char* CombatActorName(CombatActor actor);
	const char* CombatAttackIdName(CombatAttackId attack);
	const char* DefenseResultName(PlayerDefense::Result result);
	const char* DefenseReasonName(PlayerDefense::Reason reason);
	const char* PlayerStateName(int state);
	const char* EnemyStateName(int state);
}
