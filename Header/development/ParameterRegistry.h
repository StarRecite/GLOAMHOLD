#pragma once

#include <string>
#include <vector>

namespace CombatTuning
{
	struct ParameterInfo
	{
		std::string Name;
		float Value = 0.0f;
		float DefaultValue = 0.0f;
		float MinValue = 0.0f;
		float MaxValue = 0.0f;
		std::string Description;
		std::string Category;
	};

	// Explicit whitelist over the existing GameTuning storage. It never owns a
	// second copy of a gameplay value, so ImGui, gameplay, and MCP stay in sync.
	class ParameterRegistry
	{
	public:
		void RegisterDefaults();
		std::vector<ParameterInfo> Snapshot() const;
		const ParameterInfo* Find(const std::string& name) const;
		bool SetFloat(const std::string& name, float value, float& previousValue, std::string& error);

	private:
		struct Entry { ParameterInfo Info; float* Value = nullptr; };
		std::vector<Entry> m_Entries;
	};
}
