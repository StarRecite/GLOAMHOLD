#include "development/ParameterRegistry.h"
#include "GameTuning.h"

#include <cmath>

namespace CombatTuning
{
	void ParameterRegistry::RegisterDefaults()
	{
		m_Entries.clear();
		auto& p = GameTuning::Player();
		auto& a = GameTuning::Action();
		const PlayerTuning pd{};
		const PlayerActionTuning ad{};
		auto add = [this](const char* name, float& value, float def, float min, float max,
			const char* category, const char* description)
		{
			m_Entries.push_back({ { name, value, def, min, max, description, category }, &value });
		};
		add("Player.WalkSpeed", p.WalkSpeed, pd.WalkSpeed, 0.1f, 80.0f, "Movement", "Player walking movement speed.");
		add("Player.RunSpeed", p.RunSpeed, pd.RunSpeed, 0.1f, 120.0f, "Movement", "Player running movement speed.");
		add("Player.DodgeDistance", a.DodgeDistance, ad.DodgeDistance, 0.0f, 20.0f, "Dodge", "Distance travelled by a dodge.");
		add("Player.DodgeDuration", a.DodgeDurationSec, ad.DodgeDurationSec, 0.05f, 3.0f, "Dodge", "Dodge movement duration in seconds.");
		add("Player.DodgeInvincibleStart", a.DodgeInvincibleStartSec, ad.DodgeInvincibleStartSec, 0.0f, 3.0f, "Dodge", "Invincibility start time in seconds.");
		add("Player.DodgeInvincibleEnd", a.DodgeInvincibleEndSec, ad.DodgeInvincibleEndSec, 0.0f, 3.0f, "Dodge", "Invincibility end time in seconds.");
		add("Player.DodgeRecovery", a.DodgeRecoverySec, ad.DodgeRecoverySec, 0.0f, 3.0f, "Dodge", "Post-dodge recovery in seconds.");
		add("Enemy.WalkSpeed", a.EnemyWalkSpeed, ad.EnemyWalkSpeed, 0.0f, 30.0f, "Enemy", "Enemy patrol and investigation speed.");
		add("Enemy.MoveSpeed", a.EnemyMoveSpeed, ad.EnemyMoveSpeed, 0.0f, 30.0f, "Enemy", "Enemy chase movement speed.");
		add("Enemy.AttackRange", a.EnemyAttackRange, ad.EnemyAttackRange, 0.1f, 30.0f, "Enemy Attack", "Maximum attack start range.");
		add("Enemy.AttackStartup", a.EnemyAttackWindupSec, ad.EnemyAttackWindupSec, 0.05f, 3.0f, "Enemy Attack", "Enemy attack windup in seconds.");
		add("Enemy.AttackActive", a.EnemyAttackActiveSec, ad.EnemyAttackActiveSec, 0.05f, 2.0f, "Enemy Attack", "Enemy attack active time in seconds.");
		add("Enemy.AttackRecovery", a.EnemyAttackRecoverySec, ad.EnemyAttackRecoverySec, 0.05f, 5.0f, "Enemy Attack", "Enemy recovery time in seconds.");
		add("Enemy.AttackInterval", a.EnemyAttackIntervalSec, ad.EnemyAttackIntervalSec, 0.0f, 10.0f, "Enemy Attack", "Minimum interval between attacks.");
		add("LockOn.MaxDistance", p.TargetAcquireDistance, pd.TargetAcquireDistance, 0.1f, 60.0f, "Lock On", "Maximum distance for acquiring a lock-on target.");
	}

	std::vector<ParameterInfo> ParameterRegistry::Snapshot() const
	{
		std::vector<ParameterInfo> result;
		result.reserve(m_Entries.size());
		for (const auto& entry : m_Entries) { auto info = entry.Info; info.Value = *entry.Value; result.push_back(std::move(info)); }
		return result;
	}

	const ParameterInfo* ParameterRegistry::Find(const std::string& name) const
	{
		for (const auto& entry : m_Entries) if (entry.Info.Name == name) return &entry.Info;
		return nullptr;
	}

	bool ParameterRegistry::SetFloat(const std::string& name, float value, float& previousValue, std::string& error)
	{
		if (name.empty()) { error = "Parameter name is empty"; return false; }
		if (!std::isfinite(value)) { error = "Value must be finite"; return false; }
		for (auto& entry : m_Entries)
		{
			if (entry.Info.Name != name) continue;
			if (value < entry.Info.MinValue || value > entry.Info.MaxValue) { error = "Value out of range"; return false; }
			previousValue = *entry.Value;
			*entry.Value = value;
			return true;
		}
		error = "Parameter not found";
		return false;
	}
}
