#include "development/DebugBridge.h"
#include "development/PlannerSearch.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>

#if defined(_DEBUG)
#define WIN32_LEAN_AND_MEAN
#include <WinSock2.h>
#include <WS2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
#include "development/PlannerTuning.h"
#endif

namespace CombatTuning
{
	namespace
	{
		constexpr const char* PerformanceSectionNames[] = {
			"Input", "DebugTools", "Scene", "Player", "Collision", "PlayerAnimation",
			"AnimationPose", "Skinning", "VertexUpload", "Enemy", "EnemyAnimation",
			"Torch", "OtherUpdate", "Camera", "Shadow", "Render", "Bloom", "Present"
		};
		static_assert(std::size(PerformanceSectionNames) == static_cast<std::size_t>(PerformanceProfiler::Section::Count));
		std::string EscapeJson(const std::string& text)
		{
			std::string out;
			for(const char c:text){
				if(c=='\n'){out+="\\n";continue;}if(c=='\r'){out+="\\r";continue;}if(c=='\t'){out+="\\t";continue;}
				if(c=='"' || c=='\\')out+='\\';if(static_cast<unsigned char>(c)>=0x20)out+=c;
			}
			return out;
		}
		std::string UrlDecode(std::string value)
		{
			std::string out;
			for (std::size_t i = 0; i < value.size(); ++i)
			{
				if (value[i] == '%' && i + 2 < value.size()) { char hex[3]{ value[i + 1], value[i + 2], 0 }; out += static_cast<char>(std::strtoul(hex, nullptr, 16)); i += 2; }
				else out += value[i] == '+' ? ' ' : value[i];
			}
			return out;
		}
		bool ExtractJsonString(const std::string& body, const std::string& key, std::string& value)
		{
			const auto keyPos = body.find('"' + key + '"'); if (keyPos == std::string::npos) return false;
			const auto colon = body.find(':', keyPos); const auto first = body.find('"', colon + 1); if (colon == std::string::npos || first == std::string::npos) return false;
			const auto last = body.find('"', first + 1); if (last == std::string::npos) return false;
			value = body.substr(first + 1, last - first - 1); return true;
		}
		bool ExtractJsonFloat(const std::string& body, const std::string& key, float& value)
		{
			const auto keyPos = body.find('"' + key + '"'); if (keyPos == std::string::npos) return false;
			const auto colon = body.find(':', keyPos); if (colon == std::string::npos) return false;
			char* end = nullptr; value = std::strtof(body.c_str() + colon + 1, &end);
			return end != body.c_str() + colon + 1 && std::isfinite(value);
		}
		bool ParseUnsignedQuery(const std::string& requestLine, const char* key,
			std::uint64_t& value, bool& present)
		{
			const std::string token = std::string(key) + "=";
			const auto position = requestLine.find(token);
			present = position != std::string::npos;
			if (!present) return true;
			const auto begin = position + token.size();
			const auto end = requestLine.find_first_of("& ", begin);
			if (begin == end) return false;
			const char* first = requestLine.data() + begin;
			const char* last = requestLine.data() + (end == std::string::npos ? requestLine.size() : end);
			const auto parsed = std::from_chars(first, last, value);
			return parsed.ec == std::errc{} && parsed.ptr == last;
		}
		bool ParseFrameThreshold(const std::string& requestLine, double& value)
		{
			const auto position = requestLine.find("min_frame_ms=");
			if (position == std::string::npos) return true;
			const auto begin = position + sizeof("min_frame_ms=") - 1;
			const auto end = requestLine.find_first_of("& ", begin);
			const auto token = requestLine.substr(begin, end - begin);
			if (token.empty()) return false;
			char* parsedEnd = nullptr;
			value = std::strtod(token.c_str(), &parsedEnd);
			return parsedEnd == token.c_str() + token.size() && std::isfinite(value) &&
				value >= 0 && value <= 10000;
		}
	}

	bool DebugCommandQueue::Push(DebugCommand command)
	{
		std::scoped_lock lock(m_Mutex);
		if (m_Commands.size() >= MaxCommands) return false;
		m_Commands.push_back(std::move(command));
		return true;
	}
	std::vector<DebugCommand> DebugCommandQueue::Drain()
	{
		std::vector<DebugCommand> result; std::scoped_lock lock(m_Mutex); result.reserve(m_Commands.size());
		while (!m_Commands.empty()) { result.push_back(std::move(m_Commands.front())); m_Commands.pop_front(); } return result;
	}
	std::size_t DebugCommandQueue::Size() const { std::scoped_lock lock(m_Mutex); return m_Commands.size(); }

	DebugBridge& DebugBridge::Instance() { static DebugBridge bridge; return bridge; }
	DebugBridge::~DebugBridge() { Stop(); }

	void DebugBridge::Start(std::uint16_t port)
	{
#if defined(_DEBUG)
		if (m_ServerThread.joinable()) return;
		if (port == 47831)
		{
			char* configured = nullptr;
			std::size_t configuredSize = 0;
			if (_dupenv_s(&configured, &configuredSize, "GLOAMHOLD_DEBUG_BRIDGE_PORT") == 0 && configured)
			{
				char* end = nullptr;
				const auto requested = std::strtoul(configured, &end, 10);
				if (end != configured && *end == '\0' && requested >= 1024 && requested <= 65535)
					port = static_cast<std::uint16_t>(requested);
				std::free(configured);
			}
		}
		m_Port = port; m_StopRequested = false; m_Registry.RegisterDefaults();
		m_CombatAnalysis.Reset(nullptr);
		{ std::scoped_lock lock(m_StateMutex); m_PerformanceSequence = 0; m_PerformanceFrames = {}; }
		PublishSnapshot();
		// Share the ImGui definitions, but publish neither mutable pointers nor
		// another writable parameter registry. Metadata stays fixed for this run.
		m_TuningCatalog.clear();
		m_TuningToggleFields.clear();m_TuningToggleValues.clear();
		for(const auto& f:PlannerTuning::Fields()){
			m_TuningCatalog.push_back({f.Key,f.Label,f.Search,f.Category,f.Help,f.Unit,f.Target,f.Timing,f.Disabled,
				PlannerTuning::SaveName(f.Storage),"F1 / すぐ調整（検索） / "+f.Category+(f.Workshop?"（アニメーション工房の共通設定からも調整可）":""),f.Minimum,f.Maximum,f.Step,f.OnEffect,f.OffEffect});
			if(f.IsToggle()){m_TuningCatalog.back().ToggleIndex=static_cast<int>(m_TuningToggleFields.size());m_TuningToggleFields.push_back(PlannerTuning::Index(f));m_TuningToggleValues.push_back(f.Read());}
		}
		m_ServerThread = std::thread(&DebugBridge::ServerMain, this);
#else
		(void)port;
#endif
	}

	void DebugBridge::UpdateOnGameThread()
	{
#if defined(_DEBUG)
		std::optional<PlannerSuggestion::Selection> selection;
		std::uint64_t selectionId=0;
		{std::scoped_lock lock(m_StateMutex);selection.swap(m_PendingTuningSelection);if(selection)selectionId=m_SelectionAccepted;}
		if(selection){
			PlannerSuggestion::Apply(std::move(*selection));GameTuning::ShowOverlay();
			std::scoped_lock lock(m_StateMutex);m_SelectionApplied=selectionId;m_DeliveredTuningSelection=PlannerSuggestion::Current().Data;
		}
		for (const auto& command : m_Commands.Drain())
		{
			if (command.Type == DebugCommandType::ResetCombatMetrics)
			{
				m_CombatAnalysis.Reset(nullptr);
				continue;
			}
			float oldValue = 0.0f; std::string error;
			if (m_Registry.SetFloat(command.Name, command.Value, oldValue, error))
			{
				std::ostringstream line; line << command.Name << ": " << oldValue << " -> " << command.Value;
				{ std::scoped_lock lock(m_StateMutex); m_LastExternalChange = line.str(); }
				std::cout << "[MCP] " << line.str() << std::endl;
			}
		}
		PublishSnapshot();
#endif
	}

	void DebugBridge::CaptureCombatAnalysisOnGameThread(
		const Player* player, Enemy* const* enemies, std::size_t enemyCount, float deltaTime)
	{
#if defined(_DEBUG)
		m_CombatAnalysis.Update(player, enemies, enemyCount, deltaTime);
		const CombatStateSnapshot state = m_CombatAnalysis.GetStateSnapshot();
		const CombatMetricsSnapshot metrics = m_CombatAnalysis.GetMetricsSnapshot();
		std::scoped_lock lock(m_StateMutex);
		m_CombatStateSnapshot = state;
		m_CombatMetricsSnapshot = metrics;
#else
		(void)player; (void)enemies; (void)enemyCount; (void)deltaTime;
#endif
	}

	void DebugBridge::RecordDefenseOnGameThread(const Player* player, const Enemy* enemy, PlayerDefense::Result result,
		PlayerDefense::Reason reason, float damage)
	{
#if defined(_DEBUG)
		m_CombatAnalysis.QueueDefenseOutcome(player, enemy, result, reason, damage);
#else
		(void)player; (void)enemy; (void)result; (void)reason; (void)damage;
#endif
	}

	void DebugBridge::CapturePerformanceOnGameThread(int sceneId, const char* scene, const char* action,
		double targetFps, double frameMs, double updateMs, double drawMs)
	{
#if defined(_DEBUG)
		PerformanceFrame frame{};
		frame.SceneId = sceneId;
		std::snprintf(frame.Scene.data(), frame.Scene.size(), "%s", scene ? scene : "Unknown");
		std::snprintf(frame.Action.data(), frame.Action.size(), "%s", action ? action : "None");
		frame.TargetFrameMs = targetFps > 0 ? 1000.0 / targetFps : 0.0;
		frame.FrameMs = (std::max)(0.0, frameMs);
		frame.UpdateMs = (std::max)(0.0, updateMs);
		frame.DrawMs = (std::max)(0.0, drawMs);
		frame.WorkMs = frame.UpdateMs + frame.DrawMs;
		const auto& components = PerformanceProfiler::GetStats();
		for (std::size_t i = 0; i < frame.Components.size(); ++i)
			frame.Components[i] = components[i].LastMs;
		std::scoped_lock lock(m_StateMutex);
		frame.Sequence = ++m_PerformanceSequence;
		m_PerformanceFrames[(frame.Sequence - 1) % PerformanceCapacity] = frame;
#else
		(void)sceneId; (void)scene; (void)action; (void)targetFps;
		(void)frameMs; (void)updateMs; (void)drawMs;
#endif
	}

	void DebugBridge::PublishSnapshot() {
		auto snapshot = m_Registry.Snapshot();std::scoped_lock lock(m_StateMutex);m_Snapshot=std::move(snapshot);
#if defined(_DEBUG)
		for(std::size_t i=0;i<m_TuningToggleFields.size();++i)m_TuningToggleValues[i]=PlannerTuning::Fields()[m_TuningToggleFields[i]].Read();
#endif
	}
	std::string DebugBridge::GetLastExternalChange() const { std::scoped_lock lock(m_StateMutex); return m_LastExternalChange; }
	CombatStateSnapshot DebugBridge::GetCombatStateSnapshot() const { std::scoped_lock lock(m_StateMutex); return m_CombatStateSnapshot; }
	CombatMetricsSnapshot DebugBridge::GetCombatMetricsSnapshot() const { std::scoped_lock lock(m_StateMutex); return m_CombatMetricsSnapshot; }
	std::vector<CombatEvent> DebugBridge::CopyCombatEvents(std::uint64_t afterSequence, std::size_t limit) const
	{
		return m_CombatAnalysis.CopyEvents(afterSequence, limit);
	}
	bool DebugBridge::QueueCombatMetricsReset()
	{
#if defined(_DEBUG)
		return m_Commands.Push({ DebugCommandType::ResetCombatMetrics, {}, 0.0f });
#else
		return false;
#endif
	}

	void DebugBridge::Stop()
	{
		m_StopRequested = true;
		if (m_ServerThread.joinable()) m_ServerThread.join();
		m_Running = false;
	}

	std::string DebugBridge::ParametersJson() const
	{
		std::scoped_lock lock(m_StateMutex); std::ostringstream out; out << std::setprecision(7) << "{\"parameters\":[";
		for (std::size_t i = 0; i < m_Snapshot.size(); ++i)
		{
			const auto& p = m_Snapshot[i]; if (i) out << ',';
			out << "{\"name\":\"" << EscapeJson(p.Name) << "\",\"value\":" << p.Value << ",\"default\":" << p.DefaultValue
				<< ",\"min\":" << p.MinValue << ",\"max\":" << p.MaxValue << ",\"category\":\"" << EscapeJson(p.Category)
				<< "\",\"description\":\"" << EscapeJson(p.Description) << "\"}";
		}
		return out.str() + "]}";
	}

	std::string DebugBridge::ParameterJson(const std::string& name) const
	{
		std::scoped_lock lock(m_StateMutex); std::ostringstream out; out << std::setprecision(7);
		for (const auto& p : m_Snapshot) if (p.Name == name) { out << "{\"name\":\"" << EscapeJson(p.Name) << "\",\"value\":" << p.Value << ",\"default\":" << p.DefaultValue << ",\"min\":" << p.MinValue << ",\"max\":" << p.MaxValue << ",\"category\":\"" << EscapeJson(p.Category) << "\"}"; return out.str(); }
		return {};
	}

	std::string DebugBridge::CombatStateJson() const
	{
		const CombatStateSnapshot state = GetCombatStateSnapshot();
		std::ostringstream out; out << std::setprecision(7) << "{\"player\":{";
		if (!state.Player.Valid) out << "\"valid\":false";
		else
		{
			out << "\"valid\":true,\"state\":\"" << PlayerStateName(state.Player.State)
				<< "\",\"hp\":" << state.Player.Hp << ",\"maxHp\":" << state.Player.MaxHp
				<< ",\"stamina\":" << state.Player.Stamina << ",\"maxStamina\":" << state.Player.MaxStamina
				<< ",\"currentSpeed\":" << state.Player.CurrentSpeed << ",\"currentAttack\":\""
				<< CombatAttackIdName(state.Player.CurrentAttack) << "\",\"comboStep\":" << state.Player.ComboStep
				<< ",\"isDodging\":" << (state.Player.IsDodging ? "true" : "false")
				<< ",\"isInvincible\":" << (state.Player.IsInvincible ? "true" : "false")
				<< ",\"isLockedOn\":" << (state.Player.IsLockedOn ? "true" : "false");
		}
		out << "},\"enemy\":{";
		if (!state.Enemy.Valid) out << "\"valid\":false";
		else
		{
			out << "\"valid\":true,\"identifier\":\"Enemy" << std::setw(2) << std::setfill('0') << state.Enemy.Identifier
				<< "\",\"state\":\"" << EnemyStateName(state.Enemy.State) << "\",\"hp\":" << state.Enemy.Hp
				<< ",\"maxHp\":" << state.Enemy.MaxHp << ",\"distanceToPlayer\":" << state.Enemy.DistanceToPlayer
				<< ",\"currentAttack\":\"" << CombatAttackIdName(state.Enemy.CurrentAttack)
				<< "\",\"isPlayerDetected\":" << (state.Enemy.IsPlayerDetected ? "true" : "false")
				<< ",\"isAttacking\":" << (state.Enemy.IsAttacking ? "true" : "false");
		}
		out << "},\"combat\":{\"lockOn\":" << (state.LockOn ? "true" : "false")
			<< ",\"distance\":" << state.Distance
			<< ",\"playerInEnemyAttackRange\":" << (state.PlayerInEnemyAttackRange ? "true" : "false")
			<< ",\"enemyInPlayerAttackRange\":" << (state.EnemyInPlayerAttackRange ? "true" : "false")
			<< ",\"combatDuration\":" << state.CombatDuration << "}}";
		return out.str();
	}

	std::string DebugBridge::CombatMetricsJson() const
	{
		const CombatMetricsSnapshot m = GetCombatMetricsSnapshot();
		std::ostringstream out; out << std::setprecision(7)
			<< "{\"analysisSessionId\":" << m.AnalysisSessionId
			<< ",\"measurementDuration\":" << m.MeasurementDuration << ",\"combatDuration\":" << m.CombatDuration
			<< ",\"playerDamageTaken\":" << m.PlayerDamageTaken << ",\"playerDamageDealt\":" << m.PlayerDamageDealt
			<< ",\"playerAttackCount\":" << m.PlayerAttackCount << ",\"playerHitCount\":" << m.PlayerHitCount
			<< ",\"playerMissCount\":" << m.PlayerMissCount << ",\"playerHitRate\":" << m.PlayerHitRate
			<< ",\"enemyAttackCount\":" << m.EnemyAttackCount << ",\"enemyHitCount\":" << m.EnemyHitCount
			<< ",\"enemyMissCount\":" << m.EnemyMissCount << ",\"dodgeCount\":" << m.DodgeCount
			<< ",\"guardCount\":" << m.GuardCount << ",\"parryCount\":" << m.ParryCount
			<< ",\"invincibleAvoidCount\":" << m.InvincibleAvoidCount
			<< ",\"defenseFailureCount\":" << m.DefenseFailureCount
			<< ",\"successfulDodgeCount\":" << m.SuccessfulDodgeCount << ",\"minimumStamina\":" << m.MinimumStamina
			<< ",\"staminaEmptyCount\":" << m.StaminaEmptyCount << ",\"averageEnemyDistance\":" << m.AverageEnemyDistance
			<< ",\"minimumEnemyDistance\":" << m.MinimumEnemyDistance << ",\"maximumEnemyDistance\":" << m.MaximumEnemyDistance
			<< ",\"timeInsideEnemyAttackRange\":" << m.TimeInsideEnemyAttackRange
			<< ",\"timeOutsideEnemyAttackRange\":" << m.TimeOutsideEnemyAttackRange
			<< ",\"timeInsidePlayerAttackRange\":" << m.TimeInsidePlayerAttackRange
			<< ",\"timeInsideEnemyAttackRangeRatio\":" << m.TimeInsideEnemyAttackRangeRatio
			<< ",\"timeOutsideEnemyAttackRangeRatio\":" << m.TimeOutsideEnemyAttackRangeRatio
			<< ",\"maximumCombo\":" << m.MaximumCombo << ",\"recordedEventCount\":" << m.RecordedEventCount
			<< ",\"eventCapacity\":" << m.EventCapacity << ",\"oldestSequence\":" << m.OldestSequence
			<< ",\"latestSequence\":" << m.LatestSequence << ",\"nextSequence\":" << m.NextSequence << '}';
		return out.str();
	}

	std::string DebugBridge::CombatLogJson(std::uint64_t afterSequence, std::size_t limit) const
	{
		const std::vector<CombatEvent> events = m_CombatAnalysis.CopyEvents(afterSequence, limit);
		const CombatMetricsSnapshot metrics = GetCombatMetricsSnapshot();
		std::ostringstream out; out << std::setprecision(7) << "{\"analysisSessionId\":" << metrics.AnalysisSessionId
			<< ",\"count\":" << events.size() << ",\"capacity\":" << CombatEventCapacity
			<< ",\"oldestSequence\":" << metrics.OldestSequence << ",\"latestSequence\":" << metrics.LatestSequence
			<< ",\"nextSequence\":" << metrics.NextSequence << ",\"events\":[";
		for (std::size_t i = 0; i < events.size(); ++i)
		{
			const CombatEvent& event = events[i]; if (i) out << ',';
			out << "{\"sequence\":" << event.Sequence << ",\"timestamp\":" << event.Timestamp
				<< ",\"type\":\"" << CombatEventTypeName(event.Type) << "\",\"actor\":\"" << CombatActorName(event.Actor)
				<< "\",\"enemyId\":" << event.EnemyId << ",\"damage\":" << event.Damage
				<< ",\"distance\":" << event.Distance << ",\"stamina\":" << event.Stamina
				<< ",\"attackId\":\"" << CombatAttackIdName(event.AttackId) << '"';
			if (event.Type == CombatEventType::DefenseResolved)
				out << ",\"defenseResult\":\"" << DefenseResultName(event.DefenseResult)
					<< "\",\"defenseReason\":\"" << DefenseReasonName(event.DefenseReason) << '"';
			out << '}';
		}
		return out.str() + "]}";
	}

	std::string DebugBridge::PerformanceJson() const
	{
		std::vector<PerformanceFrame> frames;
		{
			std::scoped_lock lock(m_StateMutex);
			const auto count = static_cast<std::size_t>((std::min)(m_PerformanceSequence, std::uint64_t{120}));
			frames.reserve(count);
			for (std::size_t i = count; i > 0; --i)
			{
				const auto sequence = m_PerformanceSequence - i + 1;
				frames.push_back(m_PerformanceFrames[(sequence - 1) % PerformanceCapacity]);
			}
		}
		if (frames.empty()) return "{\"available\":false,\"reason\":\"No completed game frame yet\"}";
		const auto& last = frames.back();
		double totalFrame = 0, totalUpdate = 0, totalDraw = 0, totalWork = 0;
		std::array<double, static_cast<std::size_t>(PerformanceProfiler::Section::Count)> componentTotals{}, componentMax{};
		std::vector<double> sortedFrames; sortedFrames.reserve(frames.size());
		for (const auto& frame : frames)
		{
			totalFrame += frame.FrameMs; totalUpdate += frame.UpdateMs;
			totalDraw += frame.DrawMs; totalWork += frame.WorkMs;
			sortedFrames.push_back(frame.FrameMs);
			for (std::size_t i = 0; i < componentTotals.size(); ++i)
			{
				componentTotals[i] += frame.Components[i];
				componentMax[i] = (std::max)(componentMax[i], frame.Components[i]);
			}
		}
		std::sort(sortedFrames.begin(), sortedFrames.end());
		const double count = static_cast<double>(frames.size());
		const double avgFrame = totalFrame / count;
		const auto p95Index = static_cast<std::size_t>(std::ceil(count * .95)) - 1;
		std::ostringstream out; out << std::fixed << std::setprecision(3)
			<< "{\"available\":true,\"sequence\":" << last.Sequence
			<< ",\"sceneId\":" << last.SceneId << ",\"scene\":\"" << EscapeJson(last.Scene.data())
			<< "\",\"action\":\"" << EscapeJson(last.Action.data())
			<< "\",\"targetFps\":" << (last.TargetFrameMs > 0 ? 1000.0 / last.TargetFrameMs : 0)
			<< ",\"currentFps\":" << (last.FrameMs > 0 ? 1000.0 / last.FrameMs : 0)
			<< ",\"currentFrameMs\":" << last.FrameMs
			<< ",\"currentUpdateMs\":" << last.UpdateMs
			<< ",\"currentDrawMs\":" << last.DrawMs
			<< ",\"currentWorkMs\":" << last.WorkMs
			<< ",\"window\":{\"frames\":" << frames.size()
			<< ",\"averageFps\":" << (avgFrame > 0 ? 1000.0 / avgFrame : 0)
			<< ",\"averageFrameMs\":" << avgFrame
			<< ",\"p95FrameMs\":" << sortedFrames[p95Index]
			<< ",\"maxFrameMs\":" << sortedFrames.back()
			<< ",\"minFps\":" << (sortedFrames.back() > 0 ? 1000.0 / sortedFrames.back() : 0)
			<< ",\"averageUpdateMs\":" << totalUpdate / count
			<< ",\"averageDrawMs\":" << totalDraw / count
			<< ",\"averageWorkMs\":" << totalWork / count
			<< ",\"cpuWorkRatio\":" << (totalFrame > 0 ? totalWork / totalFrame : 0)
			<< "},\"components\":[";
		for (std::size_t i = 0; i < componentTotals.size(); ++i)
		{
			if (i) out << ',';
			out << "{\"name\":\"" << PerformanceSectionNames[i]
				<< "\",\"lastMs\":" << last.Components[i]
				<< ",\"averageMs\":" << componentTotals[i] / count
				<< ",\"maxMs\":" << componentMax[i] << '}';
		}
		out << "],\"measurement\":\"CPU wall-clock; Draw includes CPU Present wait; GPU time is not measured; component scopes may nest\"}";
		return out.str();
	}

	std::string DebugBridge::PerformanceFramesJson(std::uint64_t afterSequence, std::size_t limit, double minFrameMs) const
	{
		std::vector<PerformanceFrame> frames;
		std::uint64_t latest = 0, oldest = 0;
		{
			std::scoped_lock lock(m_StateMutex);
			latest = m_PerformanceSequence;
			oldest = latest > PerformanceCapacity ? latest - PerformanceCapacity + 1 : (latest ? 1 : 0);
			for (auto sequence = oldest; sequence && sequence <= latest; ++sequence)
			{
				const auto& frame = m_PerformanceFrames[(sequence - 1) % PerformanceCapacity];
				if (sequence <= afterSequence || frame.FrameMs < minFrameMs) continue;
				if (afterSequence && frames.size() == limit) break;
				if (!afterSequence && frames.size() == limit) frames.erase(frames.begin());
				frames.push_back(frame);
			}
		}
		std::ostringstream out; out << std::fixed << std::setprecision(3)
			<< "{\"latestSequence\":" << latest << ",\"oldestSequence\":" << oldest
			<< ",\"capacity\":" << PerformanceCapacity << ",\"count\":" << frames.size()
			<< ",\"frames\":[";
		for (std::size_t f = 0; f < frames.size(); ++f)
		{
			const auto& frame = frames[f]; if (f) out << ',';
			out << "{\"sequence\":" << frame.Sequence << ",\"sceneId\":" << frame.SceneId
				<< ",\"scene\":\"" << EscapeJson(frame.Scene.data())
				<< "\",\"action\":\"" << EscapeJson(frame.Action.data())
				<< "\",\"targetFrameMs\":" << frame.TargetFrameMs
				<< ",\"frameMs\":" << frame.FrameMs << ",\"fps\":" << (frame.FrameMs > 0 ? 1000.0 / frame.FrameMs : 0)
				<< ",\"updateMs\":" << frame.UpdateMs << ",\"drawMs\":" << frame.DrawMs
				<< ",\"workMs\":" << frame.WorkMs << ",\"componentsMs\":{";
			for (std::size_t i = 0; i < frame.Components.size(); ++i)
			{
				if (i) out << ',';
				out << '\"' << PerformanceSectionNames[i] << "\":" << frame.Components[i];
			}
			out << "}}";
		}
		return out.str() + "]}";
	}

	std::string DebugBridge::QueueTuningSelection(const std::string& body,int& statusCode)
	{
		PlannerSuggestion::Selection selection;std::istringstream form(body);std::string parameter;
		const auto reject=[&](const char* error){statusCode=400;return std::string("{\"error\":\"")+error+"\"}";};
		if(body.size()>196608)return reject("Selection payload too large");
		while(std::getline(form,parameter,'&')){
			const auto equals=parameter.find('=');if(equals==std::string::npos)return reject("Invalid selection form");
			const auto key=parameter.substr(0,equals),value=UrlDecode(parameter.substr(equals+1));
			if(value.find('\0')!=std::string::npos)return reject("Invalid text");
			if(key=="intent" && selection.Intent.empty())selection.Intent=value;
			else if(key=="key")selection.Items.push_back({value,{},{}});
			else if(key=="reason" && !selection.Items.empty() && selection.Items.back().Reason.empty())selection.Items.back().Reason=value;
			else if(key=="group" && !selection.Items.empty() && selection.Items.back().Group.empty())selection.Items.back().Group=value;
			else return reject("Unexpected or duplicate selection property");
		}
		if(selection.Intent.empty() || selection.Intent.size()>1200 || selection.Items.empty() || selection.Items.size()>100)return reject("Intent and 1..100 items required");
		std::vector<std::string> keys;
		for(const auto& item:selection.Items){
			if(item.Reason.empty() || item.Reason.size()>1200 || item.Group.empty() || item.Group.size()>240)return reject("Each item needs a reason and a short group");
			if(std::find(keys.begin(),keys.end(),item.Key)!=keys.end())return reject("Duplicate tuning key");
			if(std::none_of(m_TuningCatalog.begin(),m_TuningCatalog.end(),[&](const auto& field){return field.Key==item.Key;}))return reject("Unknown tuning key; search the catalog first");
			keys.push_back(item.Key);
		}
		std::scoped_lock lock(m_StateMutex);
		m_PendingTuningSelection=std::move(selection);++m_SelectionAccepted;
		return "{\"accepted\":true,\"queued\":true,\"selectionId\":"+std::to_string(m_SelectionAccepted)+",\"note\":\"Only UI items will change on the next game update. No tuning values are changed or saved.\"}";
	}

	std::string DebugBridge::SearchTuningJson(const std::string& query,std::size_t limit) const
	{
#if defined(_DEBUG)
		std::vector<std::pair<int,const TuningSearchEntry*>> matches;
		const bool toggleList=PlannerSearch::ToggleList(query);const auto filter=toggleList?PlannerSearch::ToggleQuery(query):query;
		const auto category=PlannerSearch::ToggleCategory(query);
		std::vector<float> values;{std::scoped_lock lock(m_StateMutex);values=m_TuningToggleValues;}
		for(const auto& field:m_TuningCatalog){if(toggleList && field.ToggleIndex<0 || !category.empty() && field.Category!=category)continue;const int score=PlannerSearch::Score(field.Search,filter);if(score>=0)matches.push_back({score,&field});}
		std::stable_sort(matches.begin(),matches.end(),[&](const auto& a,const auto& b){if(toggleList && a.second->Category!=b.second->Category)return a.second->Category<b.second->Category;return a.first>b.first;});
		std::ostringstream out;out<<"{\"query\":\""<<EscapeJson(query)<<"\",\"readOnly\":true,\"catalogCount\":"<<m_TuningCatalog.size()
			<<",\"toggleList\":"<<(toggleList?"true":"false")<<",\"totalMatches\":"<<matches.size()<<",\"results\":[";
		for(std::size_t i=0;i<(std::min)(limit,matches.size());++i){
			if(i)out<<',';const auto& f=*matches[i].second;
			out<<"{\"key\":\""<<EscapeJson(f.Key)<<"\",\"label\":\""<<EscapeJson(f.Label)<<"\",\"category\":\""<<EscapeJson(f.Category)
				<<"\",\"description\":\""<<EscapeJson(f.Help)<<"\",\"unit\":\""<<EscapeJson(f.Unit)<<"\",\"target\":\""<<EscapeJson(f.Target)
				<<"\",\"timing\":\""<<EscapeJson(f.Timing)<<"\",\"staticDisabledReason\":\""<<EscapeJson(f.Disabled)<<"\",\"savePath\":\""<<EscapeJson(f.SavePath)
				<<"\",\"location\":\""<<EscapeJson(f.Location)<<"\",\"imguiQuery\":\""<<EscapeJson(f.Key)<<"\",\"min\":"<<f.Minimum<<",\"max\":"<<f.Maximum<<",\"step\":"<<f.Step;
			if(f.ToggleIndex>=0)out<<",\"isToggle\":true,\"currentOn\":"<<(values[f.ToggleIndex]>=.5f?"true":"false")<<",\"onEffect\":\""<<EscapeJson(f.OnEffect)<<"\",\"offEffect\":\""<<EscapeJson(f.OffEffect)<<'"';
			out<<'}';
		}
		return out.str()+"],\"note\":\"検索は設定を変更しません。currentOnは直近のゲーム更新での設定値で、親機能や対象条件を満たす必要があります。動的な有効条件は対象画面で確認してください。MCPの変更ホワイトリストは別です。\"}";
#else
		(void)query;(void)limit;return "{\"error\":\"Debug only\"}";
#endif
	}

	std::string DebugBridge::HandleHttpRequest(const std::string& request, int& statusCode)
	{
		statusCode = 200; const auto lineEnd = request.find("\r\n"); if (lineEnd == std::string::npos) { statusCode = 400; return "{\"success\":false,\"error\":\"Invalid HTTP request\"}"; }
		const std::string line = request.substr(0, lineEnd);
		if(line=="POST /tuning/selection HTTP/1.1" || line=="POST /tuning/selection HTTP/1.0"){
			const auto body=request.find("\r\n\r\n");if(body==std::string::npos){statusCode=400;return "{\"error\":\"Missing body\"}";}
			return QueueTuningSelection(request.substr(body+4),statusCode);
		}
		if(line=="GET /tuning/selection HTTP/1.1" || line=="GET /tuning/selection HTTP/1.0"){
			std::scoped_lock lock(m_StateMutex);std::ostringstream out;
			out<<"{\"acceptedId\":"<<m_SelectionAccepted<<",\"appliedId\":"<<m_SelectionApplied<<",\"pending\":"<<(m_PendingTuningSelection?"true":"false")
				<<",\"deliveredIntent\":\""<<EscapeJson(m_DeliveredTuningSelection.Intent)<<"\",\"deliveredItems\":[";
			for(std::size_t i=0;i<m_DeliveredTuningSelection.Items.size();++i){if(i)out<<',';const auto& item=m_DeliveredTuningSelection.Items[i];
				out<<"{\"key\":\""<<EscapeJson(item.Key)<<"\",\"reason\":\""<<EscapeJson(item.Reason)<<"\",\"group\":\""<<EscapeJson(item.Group)<<"\"}";}
			return out.str()+"]}";
		}
		if (line == "GET /health HTTP/1.1" || line == "GET /health HTTP/1.0") return "{\"status\":\"ok\",\"gameRunning\":true}";
		if (line == "GET /parameters HTTP/1.1" || line == "GET /parameters HTTP/1.0") return ParametersJson();
		if(line.rfind("GET /tuning/search?",0)==0){
			std::uint64_t limit=20;bool present=false;std::string query;
			const auto begin=line.find('?')+1,end=line.find(' ',begin);
			std::istringstream parameters(line.substr(begin,end-begin));std::string parameter;
			while(std::getline(parameters,parameter,'&'))if(parameter.starts_with("query="))query=UrlDecode(parameter.substr(6));
			if(query.size()>384 || !ParseUnsignedQuery(line,"limit",limit,present) || limit<1 || limit>200){statusCode=400;return "{\"error\":\"query max 384 UTF-8 bytes; limit 1..200\"}";}
			if(!present && PlannerSearch::ToggleList(query))limit=200;
			return SearchTuningJson(query,static_cast<std::size_t>(limit));
		}
		if (line == "GET /combat/state HTTP/1.1" || line == "GET /combat/state HTTP/1.0") return CombatStateJson();
		if (line == "GET /combat/metrics HTTP/1.1" || line == "GET /combat/metrics HTTP/1.0") return CombatMetricsJson();
		if (line == "GET /performance HTTP/1.1" || line == "GET /performance HTTP/1.0") return PerformanceJson();
		const std::string performanceFramesPrefix = "GET /performance/frames";
		if (line.rfind(performanceFramesPrefix, 0) == 0 && line.size() > performanceFramesPrefix.size() &&
			(line[performanceFramesPrefix.size()] == '?' || line[performanceFramesPrefix.size()] == ' '))
		{
			std::uint64_t limitValue = 20, afterSequence = 0;
			bool hasLimit = false, hasAfter = false;
			double minFrameMs = 0;
			if (!ParseUnsignedQuery(line, "limit", limitValue, hasLimit) || limitValue < 1 || limitValue > 50 ||
				!ParseUnsignedQuery(line, "after_sequence", afterSequence, hasAfter) ||
				!ParseFrameThreshold(line, minFrameMs))
			{
				statusCode = 400;
				return "{\"success\":false,\"error\":\"limit must be 1..50; after_sequence non-negative; min_frame_ms finite 0..10000\"}";
			}
			return PerformanceFramesJson(afterSequence, static_cast<std::size_t>(limitValue), minFrameMs);
		}
		if (line.rfind("GET /combat/log", 0) == 0 &&
			(line.size() > 15 && (line[15] == '?' || line[15] == ' ')))
		{
			std::uint64_t limitValue = 200, afterSequence = 0; bool hasLimit = false, hasAfter = false;
			if (!ParseUnsignedQuery(line, "limit", limitValue, hasLimit) || limitValue < 1 || limitValue > 500 ||
				!ParseUnsignedQuery(line, "after_sequence", afterSequence, hasAfter))
			{
				statusCode = 400; return "{\"success\":false,\"error\":\"limit must be 1..500 and after_sequence must be a non-negative integer\"}";
			}
			return CombatLogJson(afterSequence, static_cast<std::size_t>(limitValue));
		}
		if (line.rfind("GET /parameter?name=", 0) == 0)
		{
			const auto begin = std::string("GET /parameter?name=").size(); const auto end = line.find(' ', begin); const auto json = ParameterJson(UrlDecode(line.substr(begin, end - begin)));
			if (!json.empty()) return json; statusCode = 404; return "{\"success\":false,\"error\":\"Parameter not found\"}";
		}
		if (line.rfind("POST /parameter ", 0) == 0)
		{
			const auto bodyPos = request.find("\r\n\r\n"); std::string name; float value = 0.0f;
			if (bodyPos == std::string::npos || !ExtractJsonString(request.substr(bodyPos + 4), "name", name) || !ExtractJsonFloat(request.substr(bodyPos + 4), "value", value)) { statusCode = 400; return "{\"success\":false,\"error\":\"Invalid JSON body\"}"; }
			std::vector<ParameterInfo> snapshot; { std::scoped_lock lock(m_StateMutex); snapshot = m_Snapshot; }
			const auto it = std::find_if(snapshot.begin(), snapshot.end(), [&](const auto& p) { return p.Name == name; });
			if (it == snapshot.end()) { statusCode = 404; return "{\"success\":false,\"error\":\"Parameter not found\"}"; }
			if (!std::isfinite(value) || value < it->MinValue || value > it->MaxValue) { statusCode = 422; return "{\"success\":false,\"error\":\"Value out of range\"}"; }
			if (!m_Commands.Push({ DebugCommandType::SetParameter, name, value })) { statusCode = 503; return "{\"success\":false,\"error\":\"Command queue is full\"}"; }
			return "{\"success\":true,\"queued\":true}";
		}
		if (line == "POST /combat/metrics/reset HTTP/1.1" || line == "POST /combat/metrics/reset HTTP/1.0")
		{
			if (!QueueCombatMetricsReset()) { statusCode = 503; return "{\"accepted\":false,\"error\":\"Command queue is full\"}"; }
			return "{\"accepted\":true,\"queued\":true}";
		}
		statusCode = 404; return "{\"success\":false,\"error\":\"Endpoint not found\"}";
	}

	void DebugBridge::ServerMain()
	{
#if defined(_DEBUG)
		WSADATA data{}; if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return;
		SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); if (listener == INVALID_SOCKET) { WSACleanup(); return; }
		BOOL exclusive = TRUE; setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof(exclusive));
		sockaddr_in address{}; address.sin_family = AF_INET; address.sin_port = htons(m_Port); inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
		if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR || listen(listener, SOMAXCONN) == SOCKET_ERROR) { closesocket(listener); WSACleanup(); return; }
		m_Running = true;
		while (!m_StopRequested)
		{
			fd_set reads; FD_ZERO(&reads); FD_SET(listener, &reads); timeval timeout{ 0, 100000 };
			if (select(0, &reads, nullptr, nullptr, &timeout) <= 0) continue;
			SOCKET client = accept(listener, nullptr, nullptr); if (client == INVALID_SOCKET) continue;
			DWORD receiveTimeout = 1000; setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&receiveTimeout), sizeof(receiveTimeout));
			std::string request; char buffer[4096]; int count = 0;
			bool complete=false,invalid=false;
			while(request.size()<262144 && (count=recv(client,buffer,sizeof(buffer),0))>0){
				request.append(buffer,count);const auto headerEnd=request.find("\r\n\r\n");
				if(headerEnd==std::string::npos){if(request.size()>16384){invalid=true;break;}continue;}
				std::size_t length=0;std::istringstream headers(request.substr(0,headerEnd));std::string header;
				while(std::getline(headers,header)){
					for(char& c:header)if(c>='A' && c<='Z')c+='a'-'A';
					if(header.starts_with("content-length:")){char* end=nullptr;length=std::strtoul(header.c_str()+15,&end,10);if(end==header.c_str()+15 || (*end!='\r' && *end!='\0'))invalid=true;}
					if(header.starts_with("transfer-encoding:"))invalid=true;
				}
				if(invalid || length>196608){invalid=true;break;}
				if(request.size()>=headerEnd+4+length){complete=true;break;}
			}
			int status=200;std::string body;
			if(invalid || !complete){status=400;body="{\"error\":\"Invalid, incomplete or oversized HTTP request\"}";}
			else body=HandleHttpRequest(request,status);
			std::ostringstream response; response << "HTTP/1.1 " << status << (status == 200 ? " OK" : " Error") << "\r\nContent-Type: application/json\r\nContent-Length: " << body.size() << "\r\nConnection: close\r\n\r\n" << body;
			const auto bytes = response.str();
			std::size_t sent = 0;
			while (sent < bytes.size())
			{
				const int count = send(client, bytes.data() + sent, static_cast<int>(bytes.size() - sent), 0);
				if (count <= 0) break;
				sent += static_cast<std::size_t>(count);
			}
			shutdown(client, SD_BOTH); closesocket(client);
		}
		m_Running = false; closesocket(listener); WSACleanup();
#endif
	}
}
