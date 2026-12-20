#include "development/CombatAnalysis.h"

#include "Enemy.h"
#include "GameTuning.h"
#include "HunterPlayer.h"
#include "Input.h"
#include "Game.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace CombatTuning
{
	namespace
	{
		bool IsPlayerAttackState(PlayerActionState state)
		{
			return state >= PlayerActionState::Attack1Anticipation &&
				state <= PlayerActionState::Attack3Recovery;
		}
		bool IsPlayerAttackActive(PlayerActionState state)
		{
			return state == PlayerActionState::Attack1Active ||
				state == PlayerActionState::Attack2Active ||
				state == PlayerActionState::Attack3Active;
		}
		bool IsEnemyAttackState(EnemyState state)
		{
			return state == EnemyState::AttackWindup || state == EnemyState::AttackActive ||
				state == EnemyState::AttackRecovery;
		}
		CombatAttackId PlayerAttackId(int step)
		{
			switch (step) { case 1: return CombatAttackId::PlayerAttack1; case 2: return CombatAttackId::PlayerAttack2; case 3: return CombatAttackId::PlayerAttack3; default: return CombatAttackId::None; }
		}
		CombatAttackId EnemyAttackId(const Enemy& enemy)
		{
			switch (enemy.GetCurrentAttackType())
			{
			case EnemyAttackType::Quick: return CombatAttackId::EnemyQuick;
			case EnemyAttackType::Delayed: return CombatAttackId::EnemyDelayed;
			case EnemyAttackType::GapCloser: return CombatAttackId::EnemyGapCloser;
			case EnemyAttackType::Sweep: return CombatAttackId::EnemySweep;
			default: return CombatAttackId::EnemyStandard;
			}
		}
		float EnemyAttackRange(const Enemy& enemy)
		{
			const PlayerActionTuning& action = GameTuning::Action();
			if (action.EnemyAttackVariationEnabled < 0.5f) return action.EnemyAttackRange;
			const auto index = static_cast<std::size_t>(enemy.GetCurrentAttackType());
			return index < action.EnemyAttacks.size() ? action.EnemyAttacks[index].Range : action.EnemyAttackRange;
		}
		float HorizontalDistance(const Player& player, const Enemy& enemy)
		{
			auto offset = enemy.GetPosition() - player.GetPosition();
			offset.y = 0.0f;
			return offset.Length();
		}
	}

	const char* CombatEventTypeName(CombatEventType type)
	{
		switch (type)
		{
		case CombatEventType::CombatStarted: return "CombatStarted";
		case CombatEventType::PlayerAttackStarted: return "PlayerAttackStarted";
		case CombatEventType::PlayerAttackActiveStarted: return "PlayerAttackActiveStarted";
		case CombatEventType::PlayerAttackHit: return "PlayerAttackHit";
		case CombatEventType::PlayerAttackMissed: return "PlayerAttackMissed";
		case CombatEventType::PlayerAttackEnded: return "PlayerAttackEnded";
		case CombatEventType::EnemyAttackStarted: return "EnemyAttackStarted";
		case CombatEventType::EnemyAttackActiveStarted: return "EnemyAttackActiveStarted";
		case CombatEventType::EnemyAttackHit: return "EnemyAttackHit";
		case CombatEventType::EnemyAttackMissed: return "EnemyAttackMissed";
		case CombatEventType::EnemyAttackEnded: return "EnemyAttackEnded";
		case CombatEventType::DodgeStarted: return "DodgeStarted";
		case CombatEventType::DodgeInvincibleStarted: return "DodgeInvincibleStarted";
		case CombatEventType::DodgeInvincibleEnded: return "DodgeInvincibleEnded";
		case CombatEventType::DodgeEnded: return "DodgeEnded";
		case CombatEventType::PlayerDamaged: return "PlayerDamaged";
		case CombatEventType::DefenseResolved: return "DefenseResolved";
		case CombatEventType::PlayerAttackInput: return "PlayerAttackInput";
		case CombatEventType::PlayerGuardInput: return "PlayerGuardInput";
		case CombatEventType::PlayerDodgeInput: return "PlayerDodgeInput";
		case CombatEventType::EnemyDamaged: return "EnemyDamaged";
		case CombatEventType::PlayerStaminaEmpty: return "PlayerStaminaEmpty";
		case CombatEventType::PlayerStaminaRecovered: return "PlayerStaminaRecovered";
		case CombatEventType::LockOnStarted: return "LockOnStarted";
		case CombatEventType::LockOnLost: return "LockOnLost";
		case CombatEventType::EnemyDetectedPlayer: return "EnemyDetectedPlayer";
		case CombatEventType::EnemyLostPlayer: return "EnemyLostPlayer";
		case CombatEventType::PlayerDeath: return "PlayerDeath";
		case CombatEventType::EnemyDeath: return "EnemyDeath";
		case CombatEventType::CombatEnded: return "CombatEnded";
		default: return "Unknown";
		}
	}

	const char* CombatActorName(CombatActor actor)
	{
		switch (actor) { case CombatActor::Player: return "Player"; case CombatActor::Enemy: return "Enemy"; default: return "None"; }
	}

	const char* DefenseResultName(PlayerDefense::Result result)
	{
		switch (result)
		{
		case PlayerDefense::Result::Blocked: return "Blocked";
		case PlayerDefense::Result::Deflected: return "Parried";
		case PlayerDefense::Result::Evaded: return "Evaded";
		default: return "Hit";
		}
	}

	const char* DefenseReasonName(PlayerDefense::Reason reason)
	{
		switch (reason)
		{
		case PlayerDefense::Reason::Invincible: return "Invincible";
		case PlayerDefense::Reason::GuardUnavailable: return "GuardUnavailable";
		case PlayerDefense::Reason::GuardInactive: return "GuardInactive";
		case PlayerDefense::Reason::OutsideGuardAngle: return "OutsideGuardAngle";
		case PlayerDefense::Reason::InsufficientStamina: return "InsufficientStamina";
		case PlayerDefense::Reason::Guarded: return "Guarded";
		case PlayerDefense::Reason::Parried: return "Parried";
		case PlayerDefense::Reason::LethalChip: return "LethalChip";
		default: return "None";
		}
	}

	const char* CombatAttackIdName(CombatAttackId attack)
	{
		switch (attack)
		{
		case CombatAttackId::PlayerAttack1: return "Attack1";
		case CombatAttackId::PlayerAttack2: return "Attack2";
		case CombatAttackId::PlayerAttack3: return "Attack3";
		case CombatAttackId::EnemyStandard: return "Standard";
		case CombatAttackId::EnemyQuick: return "Quick";
		case CombatAttackId::EnemyDelayed: return "Delayed";
		case CombatAttackId::EnemyGapCloser: return "GapCloser";
		case CombatAttackId::EnemySweep: return "Sweep";
		default: return "";
		}
	}

	const char* PlayerStateName(int value)
	{
		switch (static_cast<PlayerActionState>(value))
		{
		case PlayerActionState::Idle: return "Idle";
		case PlayerActionState::Attack1Anticipation: return "Attack1 Anticipation";
		case PlayerActionState::Attack1Active: return "Attack1 Active";
		case PlayerActionState::Attack1Recovery: return "Attack1 Recovery";
		case PlayerActionState::Attack2Anticipation: return "Attack2 Anticipation";
		case PlayerActionState::Attack2Active: return "Attack2 Active";
		case PlayerActionState::Attack2Recovery: return "Attack2 Recovery";
		case PlayerActionState::Attack3Anticipation: return "Attack3 Anticipation";
		case PlayerActionState::Attack3Active: return "Attack3 Active";
		case PlayerActionState::Attack3Recovery: return "Attack3 Recovery";
		case PlayerActionState::HitReaction: return "HitReaction";
		case PlayerActionState::DodgeRecovery: return "Dodge";
		case PlayerActionState::Dead: return "Dead";
		default: return "Unknown";
		}
	}

	const char* EnemyStateName(int value)
	{
		switch (static_cast<EnemyState>(value))
		{
		case EnemyState::Idle: return "Idle"; case EnemyState::Investigate: return "Investigate";
		case EnemyState::Alert: return "Alert"; case EnemyState::Chase: return "Chase";
		case EnemyState::AttackWindup: return "AttackWindup"; case EnemyState::AttackActive: return "AttackActive";
		case EnemyState::AttackRecovery: return "AttackRecovery"; case EnemyState::HitStun: return "HitStun";
		case EnemyState::Dead: return "Dead"; default: return "Unknown";
		}
	}

	void CombatAnalysis::PushEvent(CombatEventType type, CombatActor actor, int enemyId,
		float damage, float distance, CombatAttackId attack,
		PlayerDefense::Result defenseResult, PlayerDefense::Reason defenseReason)
	{
		CombatEvent event{};
		event.Timestamp = m_Metrics.MeasurementDuration;
		event.Type = type;
		event.Actor = actor;
		event.EnemyId = enemyId;
		event.Damage = damage;
		event.Distance = distance;
		event.Stamina = m_State.Player.Stamina;
		event.AttackId = attack;
		event.DefenseResult = defenseResult;
		event.DefenseReason = defenseReason;
		std::scoped_lock lock(m_EventMutex);
		event.Sequence = m_NextSequence++;
		m_Events[m_EventHead] = event;
		m_EventHead = (m_EventHead + 1) % CombatEventCapacity;
		m_EventCount = (std::min)(m_EventCount + 1, CombatEventCapacity);
	}

	void CombatAnalysis::Reset(const Player* player)
	{
		const std::uint64_t nextSession = m_Metrics.AnalysisSessionId + 1;
		m_State = {};
		m_Metrics = {};
		m_Metrics.AnalysisSessionId = nextSession;
		m_Metrics.MinimumStamina = player ? player->GetStamina() : 0.0f;
		m_DistanceIntegral = 0.0;
		m_DistanceSampleTime = 0.0;
		m_HasDistanceSample = false;
		m_EnemyTrackers = {};
		m_PendingDefenseCount = 0;
		m_Initialized = false;
		m_PlayerAttackAttempt = false;
		m_PlayerAttackHit = false;
		m_IgnoreCurrentPlayerAttack = false;
		m_IgnoredPlayerAttackStep = 0;
		m_Dodging = false;
		m_Invincible = false;
		m_LockedOn = false;
		m_StaminaWasEmpty = false;
		m_CombatActive = false;
		m_DodgeSerial = 0;
		m_LastSuccessfulDodgeSerial = 0;
		{
			std::scoped_lock lock(m_EventMutex);
			m_EventHead = 0;
			m_EventCount = 0;
			m_NextSequence = 1;
		}
	}

	void CombatAnalysis::QueueDefenseOutcome(const Player* player, const Enemy* enemy, PlayerDefense::Result result,
		PlayerDefense::Reason reason, float damage)
	{
		if (!player || !enemy || m_PendingDefenseCount >= m_PendingDefense.size()) return;
		m_PendingDefense[m_PendingDefenseCount++] = {player, enemy, result, reason, damage};
	}

	CombatAnalysis::EnemyTracker* CombatAnalysis::FindOrCreateTracker(const Enemy* enemy, int id)
	{
		for (auto& tracker : m_EnemyTrackers)
		{
			if (tracker.Pointer != enemy) continue;
			tracker.SeenThisFrame = true;
			return &tracker;
		}
		for (auto& tracker : m_EnemyTrackers)
		{
			if (tracker.Pointer) continue;
			tracker.Pointer = enemy;
			tracker.Id = id;
			tracker.State = static_cast<int>(enemy->GetState());
			tracker.Hp = enemy->GetHp();
			tracker.Alive = enemy->IsAlive();
			tracker.Detected = enemy->HasDetectedPlayer();
			tracker.SeenThisFrame = true;
			tracker.IgnoreCurrentAttack = IsEnemyAttackState(enemy->GetState());
			return &tracker;
		}
		return nullptr;
	}

	void CombatAnalysis::FinishPlayerAttack()
	{
		if (!m_PlayerAttackAttempt) return;
		const CombatAttackId attack = PlayerAttackId(m_PlayerAttackStep);
		if (!m_PlayerAttackHit)
		{
			++m_Metrics.PlayerMissCount;
			PushEvent(CombatEventType::PlayerAttackMissed, CombatActor::Player, 0, 0.0f, m_State.Distance, attack);
		}
		PushEvent(CombatEventType::PlayerAttackEnded, CombatActor::Player, 0, 0.0f, m_State.Distance, attack);
		m_PlayerAttackAttempt = false;
		m_PlayerAttackHit = false;
	}

	void CombatAnalysis::FinishEnemyAttack(EnemyTracker& tracker, float distance)
	{
		if (!tracker.AttackAttempt) return;
		const CombatAttackId attack = tracker.Attack;
		if (!tracker.AttackHit)
		{
			++m_Metrics.EnemyMissCount;
			PushEvent(CombatEventType::EnemyAttackMissed, CombatActor::Enemy, tracker.Id, 0.0f, distance, attack);
			if (tracker.OverlappedDodgeSerial != 0 && tracker.OverlappedDodgeSerial != m_LastSuccessfulDodgeSerial)
			{
				++m_Metrics.SuccessfulDodgeCount;
				m_LastSuccessfulDodgeSerial = tracker.OverlappedDodgeSerial;
			}
		}
		PushEvent(CombatEventType::EnemyAttackEnded, CombatActor::Enemy, tracker.Id, 0.0f, distance, attack);
		tracker.AttackAttempt = false;
		tracker.AttackHit = false;
		tracker.OverlappedDodgeSerial = 0;
		tracker.Attack = CombatAttackId::None;
	}

	void CombatAnalysis::Update(const Player* player, Enemy* const* enemies, std::size_t enemyCount, float deltaTime)
	{
		const float dt = (std::max)(0.0f, deltaTime);
		m_Metrics.MeasurementDuration += dt;
		m_State = {};
		if (!player)
		{
			m_PendingDefenseCount = 0;
			if (m_CombatActive) { PushEvent(CombatEventType::CombatEnded, CombatActor::None); m_CombatActive = false; }
			m_EnemyTrackers = {};
			m_Initialized = false;
			m_PlayerAttackAttempt = false;
			m_IgnoreCurrentPlayerAttack = false;
			return;
		}

		const auto playerState = player->GetActionState();
		const bool playerAttack = IsPlayerAttackState(playerState);
		const bool playerActive = IsPlayerAttackActive(playerState);
		const int playerStep = player->GetAttackStep();
		const bool dodging = player->IsDodging();
		const bool invincible = player->IsInvincibleFrame();
		const bool lockedOn = player->GetLockOnTarget() != nullptr;
		const bool playerAlive = player->IsAlive();

		m_State.Player.Valid = true;
		m_State.Player.State = static_cast<int>(playerState);
		m_State.Player.Hp = player->GetHp();
		m_State.Player.MaxHp = GameTuning::Action().MaxHp;
		m_State.Player.Stamina = player->GetStamina();
		m_State.Player.MaxStamina = GameTuning::Action().MaxStamina;
		m_State.Player.CurrentSpeed = player->GetCurrentSpeed();
		m_State.Player.CurrentAttack = playerAttack ? PlayerAttackId(playerStep) : CombatAttackId::None;
		m_State.Player.ComboStep = player->GetComboStage();
		m_State.Player.IsDodging = dodging;
		m_State.Player.IsInvincible = invincible;
		m_State.Player.IsLockedOn = lockedOn;
		// Keep raw input edges even when an action rejects them, so the timeline
		// can distinguish late input from a missing hit window.
		if (Game* game = Game::GetInstance(); game && !game->IsWorldPaused())
		{
			if (Input::IsAttackPressed()) PushEvent(CombatEventType::PlayerAttackInput, CombatActor::Player);
			if (Input::IsGuardPressed()) PushEvent(CombatEventType::PlayerGuardInput, CombatActor::Player);
			if (Input::IsDodgePressed()) PushEvent(CombatEventType::PlayerDodgeInput, CombatActor::Player);
		}

		if (!m_Initialized)
		{
			m_PlayerState = static_cast<int>(playerState);
			m_PlayerHp = player->GetHp();
			m_PlayerStamina = player->GetStamina();
			m_PlayerAlive = playerAlive;
			m_Dodging = dodging;
			m_Invincible = invincible;
			m_LockedOn = lockedOn;
			m_StaminaWasEmpty = player->GetStamina() <= 0.001f;
			m_IgnoreCurrentPlayerAttack = playerAttack;
			m_IgnoredPlayerAttackStep = playerStep;
			m_Metrics.MinimumStamina = player->GetStamina();
			m_Initialized = true;
		}

		Enemy* relevant = nullptr;
		int relevantId = 0;
		int relevantPriority = -1;
		float relevantDistance = (std::numeric_limits<float>::max)();
		const Enemy* lockTarget = player->GetLockOnTarget();
		for (auto& tracker : m_EnemyTrackers) tracker.SeenThisFrame = false;
		for (std::size_t i = 0; i < enemyCount && i < CombatEnemyTrackingCapacity; ++i)
		{
			Enemy* enemy = enemies[i];
			if (!enemy) continue;
			const int id = static_cast<int>(i + 1);
			const float distance = HorizontalDistance(*player, *enemy);
			const EnemyState state = enemy->GetState();
			const bool attacking = IsEnemyAttackState(state);
			const int priority = enemy == lockTarget ? 3 : attacking ? 2 : enemy->HasDetectedPlayer() ? 1 : 0;
			if (!relevant || priority > relevantPriority || (priority == relevantPriority && distance < relevantDistance))
			{
				relevant = enemy; relevantId = id; relevantPriority = priority; relevantDistance = distance;
			}

			EnemyTracker* tracker = FindOrCreateTracker(enemy, id);
			if (!tracker) continue;
			const float damage = (std::max)(0.0f, tracker->Hp - enemy->GetHp());
			if (damage > 0.0f)
			{
				m_Metrics.PlayerDamageDealt += damage;
				PushEvent(CombatEventType::EnemyDamaged, CombatActor::Enemy, id, damage, distance, PlayerAttackId(m_PlayerAttackStep));
				PushEvent(CombatEventType::PlayerAttackHit, CombatActor::Player, id, damage, distance, PlayerAttackId(m_PlayerAttackStep));
				if (m_PlayerAttackAttempt && !m_PlayerAttackHit && !m_IgnoreCurrentPlayerAttack) ++m_Metrics.PlayerHitCount;
				m_PlayerAttackHit = true;
			}
			if (tracker->Alive && !enemy->IsAlive()) PushEvent(CombatEventType::EnemyDeath, CombatActor::Enemy, id, damage, distance, PlayerAttackId(m_PlayerAttackStep));
			if (!tracker->Detected && enemy->HasDetectedPlayer()) PushEvent(CombatEventType::EnemyDetectedPlayer, CombatActor::Enemy, id, 0.0f, distance);
			if (tracker->Detected && !enemy->HasDetectedPlayer()) PushEvent(CombatEventType::EnemyLostPlayer, CombatActor::Enemy, id, 0.0f, distance);
			if (tracker->IgnoreCurrentAttack && !IsEnemyAttackState(state)) tracker->IgnoreCurrentAttack = false;
			if (!tracker->IgnoreCurrentAttack && state == EnemyState::AttackWindup && !tracker->AttackAttempt)
			{
				tracker->AttackAttempt = true; tracker->AttackHit = false; tracker->OverlappedDodgeSerial = 0; tracker->Attack = EnemyAttackId(*enemy);
				++m_Metrics.EnemyAttackCount;
				PushEvent(CombatEventType::EnemyAttackStarted, CombatActor::Enemy, id, 0.0f, distance, EnemyAttackId(*enemy));
			}
			if (!tracker->IgnoreCurrentAttack && state == EnemyState::AttackActive && static_cast<EnemyState>(tracker->State) != EnemyState::AttackActive)
				PushEvent(CombatEventType::EnemyAttackActiveStarted, CombatActor::Enemy, id, 0.0f, distance, EnemyAttackId(*enemy));
			if (!tracker->IgnoreCurrentAttack && state == EnemyState::AttackActive && invincible && m_DodgeSerial != 0)
				tracker->OverlappedDodgeSerial = m_DodgeSerial;
			if (tracker->AttackAttempt && !IsEnemyAttackState(state)) FinishEnemyAttack(*tracker, distance);
			tracker->State = static_cast<int>(state);
			tracker->Hp = enemy->GetHp();
			tracker->Alive = enemy->IsAlive();
			tracker->Detected = enemy->HasDetectedPlayer();
		}
		for (auto& tracker : m_EnemyTrackers)
		{
			if (tracker.Pointer && !tracker.SeenThisFrame) tracker = {};
		}

		const float playerDamage = (std::max)(0.0f, m_PlayerHp - player->GetHp());
		if (playerDamage > 0.0f)
		{
			EnemyTracker* attacker = nullptr;
			float attackerDistance = (std::numeric_limits<float>::max)();
			for (auto& tracker : m_EnemyTrackers)
			{
				if (!tracker.Pointer || !tracker.AttackAttempt) continue;
				const float distance = HorizontalDistance(*player, *tracker.Pointer);
				if (distance < attackerDistance) { attacker = &tracker; attackerDistance = distance; }
			}
			if (attacker) { attacker->AttackHit = true; ++m_Metrics.EnemyHitCount; }
			m_Metrics.PlayerDamageTaken += playerDamage;
			PushEvent(CombatEventType::PlayerDamaged, CombatActor::Player, attacker ? attacker->Id : 0,
				playerDamage, attacker ? attackerDistance : 0.0f, attacker ? attacker->Attack : CombatAttackId::None);
			if (attacker) PushEvent(CombatEventType::EnemyAttackHit, CombatActor::Enemy, attacker->Id,
				playerDamage, attackerDistance, attacker->Attack);
		}
		for (std::size_t i = 0; i < m_PendingDefenseCount; ++i)
		{
			const PendingDefense& defense = m_PendingDefense[i];
			if (defense.PlayerPointer != player) continue;
			int enemyId = 0;
			for (std::size_t j = 0; j < enemyCount && j < CombatEnemyTrackingCapacity; ++j)
				if (enemies[j] == defense.EnemyPointer) { enemyId = static_cast<int>(j + 1); break; }
			const CombatAttackId attack = enemyId ? EnemyAttackId(*enemies[enemyId - 1]) : CombatAttackId::None;
			const float distance = enemyId ? HorizontalDistance(*player, *enemies[enemyId - 1]) : 0.0f;
			PushEvent(CombatEventType::DefenseResolved, CombatActor::Player, enemyId,
				defense.Damage, distance, attack, defense.Result, defense.Reason);
			switch (defense.Result)
			{
			case PlayerDefense::Result::Blocked: ++m_Metrics.GuardCount; break;
			case PlayerDefense::Result::Deflected: ++m_Metrics.ParryCount; break;
			case PlayerDefense::Result::Evaded: ++m_Metrics.InvincibleAvoidCount; break;
			case PlayerDefense::Result::Hit: ++m_Metrics.DefenseFailureCount; break;
			}
		}
		m_PendingDefenseCount = 0;

		if (m_IgnoreCurrentPlayerAttack && (!playerAttack || playerStep != m_IgnoredPlayerAttackStep))
			m_IgnoreCurrentPlayerAttack = false;
		if (!m_IgnoreCurrentPlayerAttack && playerAttack && (!m_PlayerAttackAttempt || playerStep != m_PlayerAttackStep))
		{
			FinishPlayerAttack();
			m_PlayerAttackAttempt = true; m_PlayerAttackHit = false; m_PlayerAttackStep = playerStep;
			++m_Metrics.PlayerAttackCount;
			m_Metrics.MaximumCombo = (std::max)(m_Metrics.MaximumCombo, static_cast<std::uint32_t>(m_State.Player.ComboStep));
			PushEvent(CombatEventType::PlayerAttackStarted, CombatActor::Player, relevantId, 0.0f, relevant ? relevantDistance : 0.0f, PlayerAttackId(playerStep));
		}
		if (!m_IgnoreCurrentPlayerAttack && playerActive && !IsPlayerAttackActive(static_cast<PlayerActionState>(m_PlayerState)))
			PushEvent(CombatEventType::PlayerAttackActiveStarted, CombatActor::Player, relevantId, 0.0f, relevant ? relevantDistance : 0.0f, PlayerAttackId(playerStep));
		if (!playerAttack && m_PlayerAttackAttempt) FinishPlayerAttack();

		if (dodging && !m_Dodging) { ++m_DodgeSerial; ++m_Metrics.DodgeCount; PushEvent(CombatEventType::DodgeStarted, CombatActor::Player, relevantId, 0.0f, relevant ? relevantDistance : 0.0f); }
		if (invincible && !m_Invincible) PushEvent(CombatEventType::DodgeInvincibleStarted, CombatActor::Player, relevantId, 0.0f, relevant ? relevantDistance : 0.0f);
		if (!invincible && m_Invincible) PushEvent(CombatEventType::DodgeInvincibleEnded, CombatActor::Player, relevantId, 0.0f, relevant ? relevantDistance : 0.0f);
		if (!dodging && m_Dodging) PushEvent(CombatEventType::DodgeEnded, CombatActor::Player, relevantId, 0.0f, relevant ? relevantDistance : 0.0f);
		if (lockedOn && !m_LockedOn) PushEvent(CombatEventType::LockOnStarted, CombatActor::Player, relevantId, 0.0f, relevant ? relevantDistance : 0.0f);
		if (!lockedOn && m_LockedOn) PushEvent(CombatEventType::LockOnLost, CombatActor::Player);
		const bool staminaEmpty = player->GetStamina() <= 0.001f;
		if (staminaEmpty && !m_StaminaWasEmpty) { ++m_Metrics.StaminaEmptyCount; PushEvent(CombatEventType::PlayerStaminaEmpty, CombatActor::Player); }
		if (!staminaEmpty && m_StaminaWasEmpty) PushEvent(CombatEventType::PlayerStaminaRecovered, CombatActor::Player);
		if (m_PlayerAlive && !playerAlive) PushEvent(CombatEventType::PlayerDeath, CombatActor::Player, relevantId, playerDamage, relevant ? relevantDistance : 0.0f);

		m_Metrics.MinimumStamina = (std::min)(m_Metrics.MinimumStamina, player->GetStamina());
		m_State.LockOn = lockedOn;
		if (relevant)
		{
			m_State.Enemy.Valid = true;
			m_State.Enemy.Identifier = relevantId;
			m_State.Enemy.State = static_cast<int>(relevant->GetState());
			m_State.Enemy.Hp = relevant->GetHp();
			m_State.Enemy.MaxHp = relevant->GetMaxHp();
			m_State.Enemy.DistanceToPlayer = relevantDistance;
			m_State.Enemy.CurrentAttack = IsEnemyAttackState(relevant->GetState()) ? EnemyAttackId(*relevant) : CombatAttackId::None;
			m_State.Enemy.IsPlayerDetected = relevant->HasDetectedPlayer();
			m_State.Enemy.IsAttacking = IsEnemyAttackState(relevant->GetState());
			m_State.Distance = relevantDistance;
			m_State.PlayerInEnemyAttackRange = relevantDistance <= (std::max)(EnemyAttackRange(*relevant), 0.1f);
			const float playerRange = player->GetAttackDebugRange() + player->GetAttackDebugRadius() + GameTuning::Action().EnemyHitSphereRadius;
			m_State.EnemyInPlayerAttackRange = relevantDistance <= (std::max)(playerRange, 0.1f);
		}

		const bool combatNow = relevant && (lockedOn || relevant->HasDetectedPlayer() ||
			IsEnemyAttackState(relevant->GetState()) || playerAttack || dodging || playerDamage > 0.0f);
		if (combatNow && !m_CombatActive) PushEvent(CombatEventType::CombatStarted, CombatActor::None, relevantId, 0.0f, relevantDistance);
		if (!combatNow && m_CombatActive) PushEvent(CombatEventType::CombatEnded, CombatActor::None, relevantId, 0.0f, relevant ? relevantDistance : 0.0f);
		m_CombatActive = combatNow;
		if (combatNow)
		{
			m_Metrics.CombatDuration += dt;
			m_State.CombatDuration = m_Metrics.CombatDuration;
			if (relevant)
			{
				m_DistanceIntegral += static_cast<double>(relevantDistance) * dt;
				m_DistanceSampleTime += dt;
				if (!m_HasDistanceSample) { m_Metrics.MinimumEnemyDistance = relevantDistance; m_Metrics.MaximumEnemyDistance = relevantDistance; m_HasDistanceSample = true; }
				else { m_Metrics.MinimumEnemyDistance = (std::min)(m_Metrics.MinimumEnemyDistance, relevantDistance); m_Metrics.MaximumEnemyDistance = (std::max)(m_Metrics.MaximumEnemyDistance, relevantDistance); }
				if (m_State.PlayerInEnemyAttackRange) m_Metrics.TimeInsideEnemyAttackRange += dt;
				else m_Metrics.TimeOutsideEnemyAttackRange += dt;
				if (m_State.EnemyInPlayerAttackRange) m_Metrics.TimeInsidePlayerAttackRange += dt;
			}
		}
		else m_State.CombatDuration = m_Metrics.CombatDuration;

		m_PlayerState = static_cast<int>(playerState);
		m_PlayerHp = player->GetHp();
		m_PlayerStamina = player->GetStamina();
		m_PlayerAlive = playerAlive;
		m_Dodging = dodging;
		m_Invincible = invincible;
		m_LockedOn = lockedOn;
		m_StaminaWasEmpty = staminaEmpty;
	}

	CombatMetricsSnapshot CombatAnalysis::GetMetricsSnapshot() const
	{
		CombatMetricsSnapshot result = m_Metrics;
		result.PlayerHitRate = result.PlayerAttackCount ? static_cast<float>(result.PlayerHitCount) / result.PlayerAttackCount : 0.0f;
		result.AverageEnemyDistance = m_DistanceSampleTime > 0.0 ? static_cast<float>(m_DistanceIntegral / m_DistanceSampleTime) : 0.0f;
		const double rangeTime = result.TimeInsideEnemyAttackRange + result.TimeOutsideEnemyAttackRange;
		result.TimeInsideEnemyAttackRangeRatio = rangeTime > 0.0 ? static_cast<float>(result.TimeInsideEnemyAttackRange / rangeTime) : 0.0f;
		result.TimeOutsideEnemyAttackRangeRatio = rangeTime > 0.0 ? static_cast<float>(result.TimeOutsideEnemyAttackRange / rangeTime) : 0.0f;
		{
			std::scoped_lock lock(m_EventMutex);
			result.RecordedEventCount = m_EventCount;
			result.NextSequence = m_NextSequence;
			result.LatestSequence = m_EventCount ? m_NextSequence - 1 : 0;
			result.OldestSequence = m_EventCount ? m_Events[(m_EventHead + CombatEventCapacity - m_EventCount) % CombatEventCapacity].Sequence : 0;
		}
		return result;
	}

	std::vector<CombatEvent> CombatAnalysis::CopyEvents(std::uint64_t afterSequence, std::size_t limit) const
	{
		limit = std::clamp<std::size_t>(limit, 1, 500);
		std::vector<CombatEvent> result;
		std::scoped_lock lock(m_EventMutex);
		if (!m_EventCount) return result;
		const std::size_t oldest = (m_EventHead + CombatEventCapacity - m_EventCount) % CombatEventCapacity;
		std::size_t skip = 0;
		if (afterSequence == 0 && m_EventCount > limit) skip = m_EventCount - limit;
		result.reserve((std::min)(limit, m_EventCount));
		for (std::size_t i = skip; i < m_EventCount && result.size() < limit; ++i)
		{
			const CombatEvent& event = m_Events[(oldest + i) % CombatEventCapacity];
			if (event.Sequence > afterSequence) result.push_back(event);
		}
		return result;
	}
}
