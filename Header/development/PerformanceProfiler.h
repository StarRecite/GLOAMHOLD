#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>

namespace PerformanceProfiler
{
	enum class Section : std::size_t
	{
		Input,
		DebugTools,
		Scene,
		Player,
		Collision,
		PlayerAnimation,
		AnimationPose,
		Skinning,
		VertexUpload,
		Enemy,
		EnemyAnimation,
		Torch,
		OtherUpdate,
		Camera,
		Shadow,
		Render,
		Bloom,
		Present,
		Count
	};

	struct SectionStats
	{
		double LastMs = 0.0;
		double TotalMs = 0.0;
		double MaxMs = 0.0;
		unsigned long long Frames = 0;
	};

	inline bool Enabled = false;
	inline std::array<double, static_cast<std::size_t>(Section::Count)> CurrentMs{};
	inline std::array<SectionStats, static_cast<std::size_t>(Section::Count)> Stats{};

	inline void SetEnabled(bool enabled) { Enabled = enabled; }
	inline void BeginFrame() { if (Enabled) CurrentMs.fill(0.0); }
	inline void EndFrame()
	{
		if (!Enabled) return;
		for (std::size_t i = 0; i < Stats.size(); ++i)
		{
			Stats[i].LastMs = CurrentMs[i];
			Stats[i].TotalMs += CurrentMs[i];
			Stats[i].MaxMs = (std::max)(Stats[i].MaxMs, CurrentMs[i]);
			++Stats[i].Frames;
		}
	}
	inline void Reset() { Stats = {}; CurrentMs = {}; }
	inline const auto& GetStats() { return Stats; }

	class Scope
	{
	public:
		explicit Scope(Section section) : m_Section(section)
		{
			if (Enabled) m_Begin = std::chrono::steady_clock::now();
		}
		~Scope()
		{
			if (!Enabled) return;
			const auto end = std::chrono::steady_clock::now();
			CurrentMs[static_cast<std::size_t>(m_Section)] +=
				std::chrono::duration<double, std::milli>(end - m_Begin).count();
		}
	private:
		Section m_Section;
		std::chrono::steady_clock::time_point m_Begin{};
	};
}
