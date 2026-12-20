#pragma once

#include "ParameterRegistry.h"
#include "CombatAnalysis.h"
#include "PerformanceProfiler.h"
#include "PlannerSuggestion.h"
#include <optional>

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace CombatTuning
{
	enum class DebugCommandType : std::uint8_t { SetParameter, ResetCombatMetrics };
	struct DebugCommand
	{
		DebugCommandType Type = DebugCommandType::SetParameter;
		std::string Name;
		float Value = 0.0f;
	};

	struct PerformanceFrame
	{
		std::uint64_t Sequence = 0;
		double FrameMs = 0, UpdateMs = 0, DrawMs = 0, WorkMs = 0, TargetFrameMs = 0;
		int SceneId = 0;
		std::array<char, 24> Scene{};
		std::array<char, 24> Action{};
		std::array<double, static_cast<std::size_t>(PerformanceProfiler::Section::Count)> Components{};
	};

	// Producers only hold this lock while moving tiny value commands. Gameplay
	// data is deliberately never touched by a communication thread.
	class DebugCommandQueue
	{
	public:
		bool Push(DebugCommand command);
		std::vector<DebugCommand> Drain();
		std::size_t Size() const;
	private:
		mutable std::mutex m_Mutex;
		std::deque<DebugCommand> m_Commands;
		static constexpr std::size_t MaxCommands = 256;
	};

	class DebugBridge
	{
	public:
		static DebugBridge& Instance();
		void Start(std::uint16_t port = 47831);
		void UpdateOnGameThread();
		void CaptureCombatAnalysisOnGameThread(
			const Player* player, Enemy* const* enemies, std::size_t enemyCount, float deltaTime);
		void RecordDefenseOnGameThread(const Player* player, const Enemy* enemy, PlayerDefense::Result result,
			PlayerDefense::Reason reason, float damage);
		void CapturePerformanceOnGameThread(int sceneId, const char* scene, const char* action,
			double targetFps, double frameMs, double updateMs, double drawMs);
		void Stop();
		bool IsRunning() const { return m_Running.load(); }
		std::uint16_t GetPort() const { return m_Port; }
		std::size_t GetQueuedCommandCount() const { return m_Commands.Size(); }
		std::string GetLastExternalChange() const;
		CombatStateSnapshot GetCombatStateSnapshot() const;
		CombatMetricsSnapshot GetCombatMetricsSnapshot() const;
		std::vector<CombatEvent> CopyCombatEvents(std::uint64_t afterSequence, std::size_t limit) const;
		bool QueueCombatMetricsReset();

	private:
		DebugBridge() = default;
		~DebugBridge();
		DebugBridge(const DebugBridge&) = delete;
		DebugBridge& operator=(const DebugBridge&) = delete;
		void ServerMain();
		std::string HandleHttpRequest(const std::string& request, int& statusCode);
		std::string ParametersJson() const;
		std::string SearchTuningJson(const std::string& query, std::size_t limit) const;
		std::string QueueTuningSelection(const std::string& body,int& statusCode);
		std::string ParameterJson(const std::string& name) const;
		std::string CombatStateJson() const;
		std::string CombatMetricsJson() const;
		std::string CombatLogJson(std::uint64_t afterSequence, std::size_t limit) const;
		std::string PerformanceJson() const;
		std::string PerformanceFramesJson(std::uint64_t afterSequence, std::size_t limit, double minFrameMs) const;
		void PublishSnapshot();

		ParameterRegistry m_Registry;
		CombatAnalysis m_CombatAnalysis;
		DebugCommandQueue m_Commands;
		mutable std::mutex m_StateMutex;
		std::vector<ParameterInfo> m_Snapshot;
		// Metadata only: captured on the game thread once, no live value pointers.
		struct TuningSearchEntry { std::string Key,Label,Search,Category,Help,Unit,Target,Timing,Disabled,SavePath,Location; float Minimum,Maximum,Step; std::string OnEffect,OffEffect; int ToggleIndex=-1; };
		std::vector<TuningSearchEntry> m_TuningCatalog;
		std::vector<std::size_t> m_TuningToggleFields;
		std::vector<float> m_TuningToggleValues;
		std::optional<PlannerSuggestion::Selection> m_PendingTuningSelection;
		PlannerSuggestion::Selection m_DeliveredTuningSelection;
		std::uint64_t m_SelectionAccepted=0,m_SelectionApplied=0;
		CombatStateSnapshot m_CombatStateSnapshot{};
		CombatMetricsSnapshot m_CombatMetricsSnapshot{};
		static constexpr std::size_t PerformanceCapacity = 600;
		std::array<PerformanceFrame, PerformanceCapacity> m_PerformanceFrames{};
		std::uint64_t m_PerformanceSequence = 0;
		std::string m_LastExternalChange = "None";
		std::atomic<bool> m_StopRequested{ false };
		std::atomic<bool> m_Running{ false };
		std::thread m_ServerThread;
		std::uint16_t m_Port = 47831;
	};
}
