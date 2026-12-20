#include "GameTuning.h"
#include "DebugTuningOverlay.h"
#include "EnemyProfileFields.h"
#include "PbrTuning.h"
#include "Input.h"
#include "PlayerDefense.h"
#include "WeaponContact.h"
#include "PlayerGrounding.h"
#include "SwordImpactShake.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <cmath>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <vector>

namespace
{
	// グローバルな調整値本体。外からはGameTuningの関数経由で触る。
	PlayerTuning g_PlayerTuning;
	constexpr auto ModelPbrTargetCount = static_cast<std::size_t>(ModelPbrTarget::Count);
	using ModelPbrGroups = std::array<ModelPbrTuning, ModelPbrTargetCount>;
	ModelPbrGroups g_ModelPbr;
	constexpr std::array<std::string_view, ModelPbrTargetCount> ModelPbrTargetKeys{
		"PlayerArmor", "EnemyArmor", "Sword"
	};
	constexpr std::string_view ModelPbrPrefix = "ModelPbr.";
	constexpr std::string_view LegacyModelPbrPrefix = "Player.ModelPbr";
	struct ModelPbrField
	{
		std::string_view Key;
		float ModelPbrTuning::* Member;
		float Min;
		float Max;
	};
	constexpr ModelPbrField ModelPbrFields[] = {
		{"Enabled", &ModelPbrTuning::Enabled, 0.0f, 1.0f},
		{"RoughnessOffset", &ModelPbrTuning::RoughnessOffset, -1.0f, 1.0f},
		{"MetallicOffset", &ModelPbrTuning::MetallicOffset, -1.0f, 1.0f},
		{"AmbientFactor", &ModelPbrTuning::AmbientFactor, 0.0f, 1.0f}
	};
	std::string g_LastModelPbrFileMessage;
	PlayerActionTuning g_PlayerActionTuning;
    PlayerActionTuning g_BossActionTuning = EnemyProfileFields::LegacyBoss(PlayerActionTuning{});
	SceneLightTuning g_LightTuning;
	ShadowTuning g_ShadowTuning;
	TorchTuning g_TorchTuning;
	DungeonTorchTuning g_DungeonTorchTuning;
    Blood::Tuning g_BloodTuning;
	CameraTuning g_CameraTuning;
	ControllerTuning g_ControllerTuning;
	AudioTuning g_AudioTuning;
	SceneTransitionTuning g_TransitionTuning;
	BodyContactTuning g_BodyContactTuning;
	AnimationTuning g_AnimationTuning;
    using TransitionTrimEntry=GameTuning::TransitionTrimEntry;
    std::vector<TransitionTrimEntry> g_TransitionTrims;
    constexpr std::string_view TransitionTrimPrefix="Animation.PairTrim.";
    constexpr const char* LocomotionBlendSpaceKey="Animation.UseLocomotionBlendSpace";
    constexpr std::string_view SwordImpactShakePrefix = "SwordImpactShake.";

    auto FindTransitionTrimEntry(std::string_view from,std::string_view to)
    {
        return std::find_if(g_TransitionTrims.begin(),g_TransitionTrims.end(),
            [&](const TransitionTrimEntry& entry){return entry.From==from && entry.To==to;});
    }

    void LoadTransitionTrims(const std::vector<std::pair<std::string,float>>& values)
    {
        std::map<std::pair<std::string,std::string>,AnimationTransition::Trim> pairs;
        for(const auto& [key,value]:values)
        {
            std::string_view suffix=key;
            if(!suffix.starts_with(TransitionTrimPrefix))continue;
            suffix.remove_prefix(TransitionTrimPrefix.size());
            const auto fromEnd=suffix.find('.');
            if(fromEnd==std::string_view::npos)continue;
            const auto toEnd=suffix.find('.',fromEnd+1);
            if(toEnd==std::string_view::npos)continue;
            const auto from=suffix.substr(0,fromEnd),to=suffix.substr(fromEnd+1,toEnd-fromEnd-1);
            const auto field=suffix.substr(toEnd+1);
            if(!AnimationTransition::SupportsGameplayTrim(from,to) ||
                (field!="SourceEnd" && field!="TargetStart"))continue;
            // A lone value must not opt a transition in with an implicit second cut.
            auto& trim=pairs.try_emplace({std::string(from),std::string(to)},AnimationTransition::Trim{-1,-1}).first->second;
            if(field=="SourceEnd")trim.SourceEnd=value;
            else trim.TargetStart=value;
        }
        g_TransitionTrims.clear();
        for(const auto& [pair,trim]:pairs)GameTuning::SetTransitionTrim(pair.first,pair.second,trim);
    }

	// Save/Loadの結果をDebug画面へ出すためのメッセージ。
	std::string g_LastFileMessage = "Tuning file is not loaded yet.";

	// F1で切り替えるデバッグツール表示フラグ。
	// Release起動時の見栄えを優先して非表示から開始する。F1で従来どおり開ける。
	bool g_ShowOverlay = false;

	// 調整値の正本はProjectのassets配下に置く。Debug/Releaseの出力先ごとに
	// 別々の相対Pathを参照すると保存値が分岐するため、実行ファイル位置から解決する。
	constexpr const wchar_t* TuningRelativePath = L"assets/config/DebugTuning.ini";
	constexpr const wchar_t* ProjectFileName = L"Syusyokusakuhinn.vcxproj";

	std::filesystem::path GetExecutableDirectory()
	{
		std::array<wchar_t, 32768> pathBuffer{};
		const DWORD pathLength = GetModuleFileNameW(
			nullptr, pathBuffer.data(), static_cast<DWORD>(pathBuffer.size()));
		if (pathLength == 0 || pathLength >= pathBuffer.size())
		{
			return std::filesystem::current_path();
		}
		return std::filesystem::path(pathBuffer.data()).parent_path();
	}

	const std::filesystem::path& ResolveTuningFilePath()
	{
		static const std::filesystem::path resolvedPath = []
		{
			const std::filesystem::path executableDirectory = GetExecutableDirectory();
			std::filesystem::path searchDirectory = executableDirectory;

			// 開発環境ではProjectのassetsを正本にする。x64/Debugとx64/Releaseの
			// どちらから起動しても同じファイルへSave/Loadされる。
			for (int depth = 0; depth < 6 && !searchDirectory.empty(); ++depth)
			{
				if (std::filesystem::exists(searchDirectory / ProjectFileName))
				{
					return searchDirectory / TuningRelativePath;
				}
				// Visual Studio's solution-level x64 output is beside the project folder.
				const auto nestedProject = searchDirectory / std::filesystem::path(ProjectFileName).stem();
				if (std::filesystem::exists(nestedProject / ProjectFileName))
					return nestedProject / TuningRelativePath;
				const std::filesystem::path parent = searchDirectory.parent_path();
				if (parent == searchDirectory) break;
				searchDirectory = parent;
			}

			// 提出版ではProject fileが存在しないため、exeと一緒にコピーされた
			// assetsを読む。個人PC固有の絶対Pathは保持しない。
			return executableDirectory / TuningRelativePath;
		}();
		return resolvedPath;
	}

	std::string PathToUtf8(const std::filesystem::path& path)
	{
		const std::u8string utf8Path = path.generic_u8string();
		return std::string(
			reinterpret_cast<const char*>(utf8Path.data()), utf8Path.size());
	}

	const std::string& GetResolvedTuningFilePathText()
	{
		static const std::string pathText = PathToUtf8(ResolveTuningFilePath());
		return pathText;
	}

	void LogLoadedTuning(int loadedCount,const std::string& actualPath={})
	{
		std::ostringstream log;
		log << "[Tuning] Config loaded successfully.\n"
			<< "[Tuning] Path: " << (actualPath.empty()?GetResolvedTuningFilePathText():actualPath) << '\n'
			<< "[Tuning] Loaded values: " << loadedCount << '\n'
			<< "[Tuning] Player: Walk=" << g_PlayerTuning.WalkSpeed
			<< " Run=" << g_PlayerTuning.RunSpeed
			<< " WalkAccel=" << g_PlayerTuning.WalkAcceleration
			<< " WalkDecel=" << g_PlayerTuning.WalkDeceleration << '\n'
			<< "[Tuning] Camera: Yaw=" << g_CameraTuning.YawSpeed
			<< " Pitch=" << g_CameraTuning.PitchSpeed
			<< " LockOnFocus=" << g_CameraTuning.LockOnFocusSpeed << '\n'
			<< "[Tuning] LockOn: Start=" << g_PlayerTuning.TargetAcquireDistance
			<< " Break=" << g_PlayerTuning.TargetBreakDistance
			<< " Grace=" << g_PlayerTuning.LockOnOcclusionGraceTime << '\n'
			<< "[Tuning] Attack1: Startup=" << g_PlayerActionTuning.AttackAnticipationSec
			<< " Active=" << g_PlayerActionTuning.AttackActiveSec
			<< " Recovery=" << g_PlayerActionTuning.AttackRecoverySec << '\n'
			<< "[Tuning] Dodge: Distance=" << g_PlayerActionTuning.DodgeDistance
			<< " Duration=" << g_PlayerActionTuning.DodgeDurationSec << '\n'
			<< "[Tuning] EnemyVision: Angle=" << g_PlayerActionTuning.EnemyVisionAngleDeg
			<< " Distance=" << g_PlayerActionTuning.EnemyVisionDistance << '\n'
			<< "[Tuning] Audio: BgmVolume=" << g_AudioTuning.BgmVolume
			<< " PlayerSwing=" << g_AudioTuning.PlayerAttackSeVolume
			<< " EnemySwing=" << g_AudioTuning.EnemyAttackSeVolume
			<< " Dodge=" << g_AudioTuning.DodgeSeVolume << '\n';
		const std::string message = log.str();
		std::cout << message << std::flush;
		OutputDebugStringA(message.c_str());
	}

	void LogTuningFailure(const char* reason,const std::string& actualPath={})
	{
		std::ostringstream log;
		log << "[Tuning] Config load failed: " << reason << '\n'
			<< "[Tuning] Path: " << (actualPath.empty()?GetResolvedTuningFilePathText():actualPath) << '\n'
			<< "[Tuning] Current/default tuning remains in use.\n";
		const std::string message = log.str();
		std::cout << message << std::flush;
		OutputDebugStringA(message.c_str());
	}

	bool AssignAnimationPhaseFloat(
		const std::string& key,
		const char* phaseName,
		AnimationPhaseTuning& phase,
		float value)
	{
		const std::string prefix = std::string("AnimationPhase.") + phaseName + ".";
		if (key.rfind(prefix, 0) != 0) return false;
		const std::string field = key.substr(prefix.size());
		if (field == "AEnd") phase.AEnd = value;
		else if (field == "BEnd") phase.BEnd = value;
		else if (field == "ASpeed") phase.ASpeed = value;
		else if (field == "BSpeed") phase.BSpeed = value;
		else if (field == "CSpeed") phase.CSpeed = value;
		else return false;
		return true;
	}

	bool AssignAttackHitboxFloat(
		const std::string& key,
		const char* attackName,
		AttackHitboxTuning& hitbox,
		float value)
	{
		const std::string prefix = std::string("AttackHitbox.") + attackName + ".";
		if (key.rfind(prefix, 0) != 0) return false;
		const std::string field = key.substr(prefix.size());
		if (field == "WindowStart") hitbox.WindowStart = value;
		else if (field == "WindowEnd") hitbox.WindowEnd = value;
		else if (field == "Reach") hitbox.Reach = value;
		else if (field == "Radius") hitbox.Radius = value;
		else if (field == "ArcStartDeg") hitbox.ArcStartDeg = value;
		else if (field == "ArcEndDeg") hitbox.ArcEndDeg = value;
		else if (field == "HeightStart") hitbox.HeightStart = value;
		else if (field == "HeightEnd") hitbox.HeightEnd = value;
		else if (field == "RootForward") hitbox.RootForward = value;
		else if (field == "RootHeight") hitbox.RootHeight = value;
		else return false;
		return true;
	}

	constexpr std::array<const char*, 5> EnemyAttackProfileNames
	{
		"Standard", "Quick", "Delayed", "GapCloser", "Sweep"
	};

	bool AssignEnemyAttackProfileFloat(const std::string& key, float value,
        PlayerActionTuning& target = g_PlayerActionTuning, const char* group = "EnemyAttackProfile.")
	{
		for (std::size_t i = 0; i < EnemyAttackProfileNames.size(); ++i)
		{
			const std::string prefix = std::string(group) + EnemyAttackProfileNames[i] + ".";
			if (key.rfind(prefix, 0) != 0) continue;
			EnemyAttackTuning& profile = target.EnemyAttacks[i];
			const std::string field = key.substr(prefix.size());
			if (field == "Enabled") profile.Enabled = value;
			else if (field == "BaseWeight") profile.BaseWeight = value;
			else if (field == "MinStartDistance") profile.MinStartDistance = value;
			else if (field == "MaxStartDistance") profile.MaxStartDistance = value;
			else if (field == "WindupSec") profile.WindupSec = value;
			else if (field == "ActiveSec") profile.ActiveSec = value;
			else if (field == "RecoverySec") profile.RecoverySec = value;
			else if (field == "Damage") profile.Damage = value;
			else if (field == "Range") profile.Range = value;
			else if (field == "LungeDistance") profile.LungeDistance = value;
			else if (field == "AngleDeg") profile.AngleDeg = value;
			else if (field == "HitWindowStart") profile.HitWindowStart = value;
			else if (field == "HitWindowEnd") profile.HitWindowEnd = value;
			else if (field == "DirectionLockRate") profile.DirectionLockRate = value;
			else if (field == "CooldownSec") profile.CooldownSec = value;
			else return false;
			return true;
		}
		return false;
	}

	bool AssignLockAndHitFloat(const std::string& key, float value)
	{
		// この設定は巨大な既存 else-if 連鎖から分離し、MSVC の入れ子上限を超えないようにする。
		if (key == "Action.EnemyAttackVisualDirectionAlignment") { g_PlayerActionTuning.EnemyAttackVisualDirectionAlignment = std::clamp(value, 0.0f, 1.0f); return true; }
		if (key == "Action.EnemyMaxConcurrentAttackIntents") { g_PlayerActionTuning.EnemyMaxConcurrentAttackIntents = std::clamp(value, 0.0f, 4.0f); return true; }
		if (key == "Action.EnemyCombatPreferredDistance") { g_PlayerActionTuning.EnemyCombatPreferredDistance = std::clamp(value, 1.0f, 12.0f); return true; }
		if (key == "Action.EnemyCombatRetreatDistance") { g_PlayerActionTuning.EnemyCombatRetreatDistance = std::clamp(value, .5f, 8.0f); return true; }
		if (key == "Action.EnemyCombatOrbitSpeed") { g_PlayerActionTuning.EnemyCombatOrbitSpeed = std::clamp(value, 0.0f, 10.0f); return true; }
		if (key == "Action.EnemyCombatRetreatSpeed") { g_PlayerActionTuning.EnemyCombatRetreatSpeed = std::clamp(value, 0.0f, 10.0f); return true; }
		if (key == "Action.EnemyCombatObserveSec") { g_PlayerActionTuning.EnemyCombatObserveSec = std::clamp(value, .05f, 3.0f); return true; }
		if (key == "Action.EnemyCombatOrbitSec") { g_PlayerActionTuning.EnemyCombatOrbitSec = std::clamp(value, .05f, 3.0f); return true; }
		if (key == "Action.EnemyCombatPostAttackSec") { g_PlayerActionTuning.EnemyCombatPostAttackSec = std::clamp(value, 0.0f, 2.0f); return true; }
		if (key == "Action.EnemyCombatOrbitChance") { g_PlayerActionTuning.EnemyCombatOrbitChance = std::clamp(value, 0.0f, 1.0f); return true; }
		if (key == "Action.EnemyCombatOrbitWeight") { g_PlayerActionTuning.EnemyCombatOrbitWeight = std::clamp(value, 0.0f, 2.0f); return true; }
		if (key == "Action.EnemyCombatRetreatExtraDistance") { g_PlayerActionTuning.EnemyCombatRetreatExtraDistance = std::clamp(value, 0.0f, 2.0f); return true; }
		if (key == "BodyContact.PlayerRadius") g_BodyContactTuning.PlayerRadius = std::clamp(value,.25f,2.0f);
		else if (key == "BodyContact.EnemyRadius") g_BodyContactTuning.EnemyRadius = std::clamp(value,.25f,2.0f);
		else if (key == "BodyContact.Height") g_BodyContactTuning.Height = std::clamp(value,1.0f,6.0f);
		else if (key == "Transition.Enabled") g_TransitionTuning.Enabled = value;
		else if (key == "Transition.FadeOutSeconds") g_TransitionTuning.FadeOutSeconds = std::clamp(value, 0.0f, 5.0f);
		else if (key == "Transition.FadeInSeconds") g_TransitionTuning.FadeInSeconds = std::clamp(value, 0.0f, 5.0f);
		else if (key == "Audio.BgmVolume") g_AudioTuning.BgmVolume = std::clamp(value, 0.0f, 1.0f);
		else if (key == "Audio.PlayerAttackSeVolume") g_AudioTuning.PlayerAttackSeVolume = value;
		else if (key == "Audio.EnemyAttackSeVolume") g_AudioTuning.EnemyAttackSeVolume = value;
		else if (key == "Audio.AttackSePitch") g_AudioTuning.AttackSePitch = value;
		else if (key == "Audio.DodgeSeVolume") g_AudioTuning.DodgeSeVolume = value;
		else if (key == "Audio.DodgeSePitch") g_AudioTuning.DodgeSePitch = value;
		else if (key == "Audio.DodgeSeNormalizedTime") g_AudioTuning.DodgeSeNormalizedTime = value;
		else if (key == "Player.StopSpeedThreshold") g_PlayerTuning.StopSpeedThreshold = value;
		else if (key == "Player.GroundRayStartHeight") g_PlayerTuning.GroundRayStartHeight = value;
		else if (key == "Player.GroundRayLength") g_PlayerTuning.GroundRayLength = value;
		else if (key == "Player.GroundFollowSpeed") g_PlayerTuning.GroundFollowSpeed = value;
		else if (key == "Player.TargetAcquireDistance") g_PlayerTuning.TargetAcquireDistance = value;
		else if (key == "Player.TargetBreakDistance") g_PlayerTuning.TargetBreakDistance = value;
		else if (key == "Player.TargetAcquireAngleDeg") g_PlayerTuning.TargetAcquireAngleDeg = value;
		else if (key == "Player.TargetFacingSpeed") g_PlayerTuning.TargetFacingSpeed = value;
		else if (key == "Player.LockOnMaxHeightDifference") g_PlayerTuning.LockOnMaxHeightDifference = value;
		else if (key == "Player.LockOnRayOriginHeight") g_PlayerTuning.LockOnRayOriginHeight = value;
		else if (key == "Player.LockOnOcclusionGraceTime") g_PlayerTuning.LockOnOcclusionGraceTime = value;
		else if (key == "Player.LockOnRayTargetHeight") g_PlayerTuning.LockOnRayTargetHeight = value;
		else if (key == "Player.EnemyHPDisplayDistance") g_PlayerTuning.EnemyHPDisplayDistance = value;
		else if (key == "Player.EnemyHPHideDistance") g_PlayerTuning.EnemyHPHideDistance = value;
		else if (key == "Player.EnemyHPBarHeight") g_PlayerTuning.EnemyHPBarHeight = value;
		else if (key == "Player.EnemyHPBarScale") g_PlayerTuning.EnemyHPBarScale = value;
		else if (key == "Action.EnemyAttackDamage") g_PlayerActionTuning.EnemyAttackDamage = value;
		else if (key == "Action.EnemyAttackRange") g_PlayerActionTuning.EnemyAttackRange = value;
		else if (key == "Action.EnemyAttackIntervalSec") g_PlayerActionTuning.EnemyAttackIntervalSec = value;
		else if (key == "Action.EnemyDetectRange") g_PlayerActionTuning.EnemyDetectRange = value;
		else if (key == "Action.EnemyVisionDistance") g_PlayerActionTuning.EnemyVisionDistance = value;
		else if (key == "Action.EnemyForgetPlayerDistance") g_PlayerActionTuning.EnemyForgetPlayerDistance = value;
		else if (key == "Action.EnemyVisionAngleDeg") g_PlayerActionTuning.EnemyVisionAngleDeg = value;
		else if (key == "Action.EnemyEyeHeight") g_PlayerActionTuning.EnemyEyeHeight = value;
		else if (key == "Action.EnemyVisionTargetHeight") g_PlayerActionTuning.EnemyVisionTargetHeight = value;
		else if (key == "Action.EnemyVisionRayStartForward") g_PlayerActionTuning.EnemyVisionRayStartForward = value;
		else if (key == "Action.EnemyLoseSightSec") g_PlayerActionTuning.EnemyLoseSightSec = value;
		else if (key == "Action.EnemyHearingRange") g_PlayerActionTuning.EnemyHearingRange = value;
		else if (key == "Action.EnemyEarHeight") g_PlayerActionTuning.EnemyEarHeight = value;
		else if (key == "Action.EnemyHearingOcclusionEnabled") g_PlayerActionTuning.EnemyHearingOcclusionEnabled = value;
		else if (key == "Action.EnemyHearingResponseSec") g_PlayerActionTuning.EnemyHearingResponseSec = value;
		else if (key == "Action.EnemyHearingMemorySec") g_PlayerActionTuning.EnemyHearingMemorySec = value;
		else if (key == "Action.EnemyInvestigateStopDistance") g_PlayerActionTuning.EnemyInvestigateStopDistance = value;
		else if (key == "Action.WalkLeftFootNormalizedTime") g_PlayerActionTuning.WalkLeftFootNormalizedTime = value;
		else if (key == "Action.WalkRightFootNormalizedTime") g_PlayerActionTuning.WalkRightFootNormalizedTime = value;
		else if (key == "Action.RunLeftFootNormalizedTime") g_PlayerActionTuning.RunLeftFootNormalizedTime = value;
		else if (key == "Action.RunRightFootNormalizedTime") g_PlayerActionTuning.RunRightFootNormalizedTime = value;
		else if (key == "Action.WalkFootstepVolume") g_PlayerActionTuning.WalkFootstepVolume = value;
		else if (key == "Action.RunFootstepVolume") g_PlayerActionTuning.RunFootstepVolume = value;
		else if (key == "Action.FootstepPitchMin") g_PlayerActionTuning.FootstepPitchMin = value;
		else if (key == "Action.FootstepPitchMax") g_PlayerActionTuning.FootstepPitchMax = value;
		else if (key == "Action.RunNoiseRadius") g_PlayerActionTuning.RunNoiseRadius = value;
		else if (key == "Action.DodgeNoiseRadius") g_PlayerActionTuning.DodgeNoiseRadius = value;
		else if (key == "Action.AttackNoiseRadius") g_PlayerActionTuning.AttackNoiseRadius = value;
		else if (key == "Action.NoiseIntensity") g_PlayerActionTuning.NoiseIntensity = value;
		else if (key == "Action.DodgeNoiseNormalizedTime") g_PlayerActionTuning.DodgeNoiseNormalizedTime = value;
		else if (key == "Action.EnemyGroundOffset") g_PlayerActionTuning.EnemyGroundOffset = value;
		else if (key == "Action.EnemyGroundRayStartHeight") g_PlayerActionTuning.EnemyGroundRayStartHeight = value;
		else if (key == "Action.EnemyGroundRayLength") g_PlayerActionTuning.EnemyGroundRayLength = value;
		else if (key == "Action.EnemyGroundSnapDistance") g_PlayerActionTuning.EnemyGroundSnapDistance = value;
		else if (key == "Action.EnemyGroundFollowSpeed") g_PlayerActionTuning.EnemyGroundFollowSpeed = value;
		else if (key == "Action.EnemyMaxGroundCorrection") g_PlayerActionTuning.EnemyMaxGroundCorrection = value;
		else if (key == "Action.EnemyMaxGroundSlopeDeg") g_PlayerActionTuning.EnemyMaxGroundSlopeDeg = value;
		else if (key == "Action.EnemyMoveSpeed") g_PlayerActionTuning.EnemyMoveSpeed = value;
		else if (key == "Action.EnemyAcceleration") g_PlayerActionTuning.EnemyAcceleration = value;
		else if (key == "Action.EnemyDeceleration") g_PlayerActionTuning.EnemyDeceleration = value;
		else if (key == "Action.EnemyTurnSpeed") g_PlayerActionTuning.EnemyTurnSpeed = value;
		else if (key == "Action.EnemyStopDistance") g_PlayerActionTuning.EnemyStopDistance = value;
		else if (key == "Action.EnemyAlertSec") g_PlayerActionTuning.EnemyAlertSec = value;
		else if (key == "Action.EnemyAnimationBlendSec") g_PlayerActionTuning.EnemyAnimationBlendSec = value;
		else if (key == "Action.EnemyMoveAnimationReferenceSpeed") g_PlayerActionTuning.EnemyMoveAnimationReferenceSpeed = value;
		else if (key == "Action.EnemyAttackWindupSec") g_PlayerActionTuning.EnemyAttackWindupSec = value;
		else if (key == "Action.EnemyAttackActiveSec") g_PlayerActionTuning.EnemyAttackActiveSec = value;
		else if (key == "Action.EnemyAttackHitRate") g_PlayerActionTuning.EnemyAttackHitRate = value;
		else if (key == "Action.EnemyAttackHitWindowStart") g_PlayerActionTuning.EnemyAttackHitWindowStart = value;
		else if (key == "Action.EnemyAttackHitWindowEnd") g_PlayerActionTuning.EnemyAttackHitWindowEnd = value;
		else if (key == "Action.EnemyAttackDirectionLockRate") g_PlayerActionTuning.EnemyAttackDirectionLockRate = value;
		else if (key == "Action.EnemyAttackRecoverySec") g_PlayerActionTuning.EnemyAttackRecoverySec = value;
		else if (key == "Action.EnemyAttackLungeDistance") g_PlayerActionTuning.EnemyAttackLungeDistance = value;
		else if (key == "Action.EnemyAttackAngleDeg") g_PlayerActionTuning.EnemyAttackAngleDeg = value;
		else if (key == "Action.EnemyAttackVariationEnabled") g_PlayerActionTuning.EnemyAttackVariationEnabled = value;
		else if (key == "Action.EnemyAttackRepeatPenalty") g_PlayerActionTuning.EnemyAttackRepeatPenalty = value;
		else if (key == "Action.EnemyAttackRandomness") g_PlayerActionTuning.EnemyAttackRandomness = value;
		else if (key == "Action.EnemyAttackLateralSpeedReference") g_PlayerActionTuning.EnemyAttackLateralSpeedReference = value;
		else if (key == "Action.EnemyAttackFarDistanceReference") g_PlayerActionTuning.EnemyAttackFarDistanceReference = value;
		else if (key == "Action.EnemyAttackCommittedBonus") g_PlayerActionTuning.EnemyAttackCommittedBonus = value;
		else if (key == "Action.EnemyCollisionRadius") g_PlayerActionTuning.EnemyCollisionRadius = value;
		else if (key == "Action.EnemyDeathFallSec") g_PlayerActionTuning.EnemyDeathFallSec = value;
		else if (key == "Action.EnemyHitReactionSec") g_PlayerActionTuning.EnemyHitReactionSec = value;
		else if (key == "Action.EnemyHitKnockbackDistance") g_PlayerActionTuning.EnemyHitKnockbackDistance = value;
		else if (key == "Action.EnemyHitLeanDeg") g_PlayerActionTuning.EnemyHitLeanDeg = value;
		else if (key == "Action.EnemyHitEffectSec") g_PlayerActionTuning.EnemyHitEffectSec = value;
		else if (key == "Action.EnemyHitEffectDelaySec") g_PlayerActionTuning.EnemyHitEffectDelaySec = std::clamp(value,0.f,.5f);
		else if (key == "Action.EnemyHitEffectSizePx") g_PlayerActionTuning.EnemyHitEffectSizePx = value;
		else if (key == "Action.HitReactionDurationSec") g_PlayerActionTuning.HitReactionDurationSec = value;
		else if (key == "Action.HitKnockbackDistance") g_PlayerActionTuning.HitKnockbackDistance = value;
		else if (key == "Action.HitKnockbackDurationSec") g_PlayerActionTuning.HitKnockbackDurationSec = value;
		else if (key == "Camera.LockOnCameraYawSpeed") g_CameraTuning.LockOnCameraYawSpeed = value;
		else if (key == "Camera.LockOnCameraMaxYawSpeed") g_CameraTuning.LockOnCameraMaxYawSpeed = value;
		else if (key == "Camera.LockOnCameraYawAcceleration") g_CameraTuning.LockOnCameraYawAcceleration = value;
		else if (key == "Camera.LockOnTargetYawSmoothingSpeed") g_CameraTuning.LockOnTargetYawSmoothingSpeed = value;
		else if (key == "Camera.LockOnYawDeadZoneDeg") g_CameraTuning.LockOnYawDeadZoneDeg = value;
		else if (key == "Camera.LockOnYawSlowThresholdDeg") g_CameraTuning.LockOnYawSlowThresholdDeg = value;
		else if (key == "Camera.LockOnYawFastThresholdDeg") g_CameraTuning.LockOnYawFastThresholdDeg = value;
		else if (key == "Camera.LockOnYawSlowSpeedScale") g_CameraTuning.LockOnYawSlowSpeedScale = value;
		else if (key == "Camera.LockOnYawNormalSpeedScale") g_CameraTuning.LockOnYawNormalSpeedScale = value;
		else if (key == "Camera.LockOnCameraPitchSpeed") g_CameraTuning.LockOnCameraPitchSpeed = value;
		else if (key == "Camera.LockOnCameraPitchAcceleration") g_CameraTuning.LockOnCameraPitchAcceleration = value;
		else if (key == "Camera.LockOnPitchHeightDeadZone") g_CameraTuning.LockOnPitchHeightDeadZone = value;
		else if (key == "Camera.LockOnPitchHeightInfluence") g_CameraTuning.LockOnPitchHeightInfluence = value;
		else if (key == "Camera.LockOnCloseDistance") g_CameraTuning.LockOnCloseDistance = value;
		else if (key == "Camera.LockOnCloseYawSpeedScale") g_CameraTuning.LockOnCloseYawSpeedScale = value;
		else if (key == "Camera.LockOnManualReturnDelaySec") g_CameraTuning.LockOnManualReturnDelaySec = value;
		else if (key == "Camera.LockOnFocusSpeed") g_CameraTuning.LockOnFocusSpeed = value;
		else if (key == "Camera.LockOnTargetHeight") g_CameraTuning.LockOnTargetHeight = value;
		else if (key == "Camera.LockOnTargetScreenYOffset") g_CameraTuning.LockOnTargetScreenYOffset = value;
		else if (key == "Camera.LockOnViewHorizontalSmoothTimeSec") g_CameraTuning.LockOnViewHorizontalSmoothTimeSec = value;
		else if (key == "Camera.LockOnViewVerticalSmoothTimeSec") g_CameraTuning.LockOnViewVerticalSmoothTimeSec = value;
		else if (key == "Camera.LockOnEnemyScreenRightDeg") g_CameraTuning.LockOnEnemyScreenRightDeg = value;
		else if (key == "Camera.LockOnFocusWeight") g_CameraTuning.LockOnFocusWeight = value;
		else return false;
		return true;
	}

	bool AssignAttack1SplitFloat(const std::string& key, float value)
	{
		if (key == "Action.Attack1WindupSec") g_PlayerActionTuning.Attack1WindupSec = value;
		else if (key == "Action.Attack1RaiseSec") g_PlayerActionTuning.Attack1RaiseSec = value;
		else if (key == "Action.Attack1ChargeSec") g_PlayerActionTuning.Attack1ChargeSec = value;
		else if (key == "Action.Attack1ChargeThresholdSec") g_PlayerActionTuning.Attack1ChargeThresholdSec = value;
		else if (key == "Action.ChargedAttackStaminaCost") g_PlayerActionTuning.ChargedAttackStaminaCost = value;
		else if (key == "Action.ChargedDamageMultiplier") g_PlayerActionTuning.ChargedDamageMultiplier = value;
		else if (key == "Action.ChargedKnockbackMultiplier") g_PlayerActionTuning.ChargedKnockbackMultiplier = value;
		else if (key == "Action.ChargedHitStopMultiplier") g_PlayerActionTuning.ChargedHitStopMultiplier = value;
		else if (key == "Action.ChargedMoveMultiplier") g_PlayerActionTuning.ChargedMoveMultiplier = value;
		else if (key == "Action.FullChargeEffectDurationSec") g_PlayerActionTuning.FullChargeEffectDurationSec = value;
		else if (key == "Action.FullChargeEffectDelaySec") g_PlayerActionTuning.FullChargeEffectDelaySec = std::clamp(value,0.f,.5f);
		else if (key == "Action.FullChargeEffectScale") g_PlayerActionTuning.FullChargeEffectScale = value;
		else if (key == "Action.Attack1FullChargeLoopRangeNormalized") g_PlayerActionTuning.Attack1FullChargeLoopRangeNormalized = value;
		else if (key == "Action.Attack1FullChargeLoopHz") g_PlayerActionTuning.Attack1FullChargeLoopHz = value;
		else if (key == "Action.Attack1ReverseArcDirection") g_PlayerActionTuning.Attack1ReverseArcDirection = value;
		else if (key == "Animation.Attack1RaiseEndNormalizedTime") g_AnimationTuning.Attack1RaiseEndNormalizedTime = value;
		else if (key == "Animation.Attack1RaisePlaybackSpeed") g_AnimationTuning.Attack1RaisePlaybackSpeed = value;
		else if (key == "Animation.Attack1RaiseDecelStart") g_AnimationTuning.Attack1RaiseDecelStart = std::clamp(value,0.50f,0.90f);
		else if (key == "Animation.Attack1RaiseDecelStrength") g_AnimationTuning.Attack1RaiseDecelStrength = std::clamp(value,0.0f,0.15f);
		else if (key == "Animation.Attack1ChargePlaybackSpeed") g_AnimationTuning.Attack1ChargePlaybackSpeed = value;
		else if (key == "Animation.Attack1FullBodyEnabled") g_AnimationTuning.Attack1FullBodyEnabled = std::clamp(value,0.0f,1.0f);
		else if (key == "Animation.Attack1ChargeTwistDeg") g_AnimationTuning.Attack1ChargeTwistDeg = std::clamp(value,0.0f,12.0f);
		else if (key == "Animation.Attack1ReleaseTwistDeg") g_AnimationTuning.Attack1ReleaseTwistDeg = std::clamp(value,0.0f,10.0f);
		else if (key == "Animation.Attack1TwistReleaseRate") g_AnimationTuning.Attack1TwistReleaseRate = std::clamp(value,0.25f,0.85f);
		else if (key == "Animation.Attack1StepStartRate") g_AnimationTuning.Attack1StepStartRate = std::clamp(value,0.0f,0.25f);
		else if (key == "Animation.Attack1StepPlantRate") g_AnimationTuning.Attack1StepPlantRate = std::clamp(value,0.35f,0.85f);
		else if (key == "Animation.Attack1StepLead") g_AnimationTuning.Attack1StepLead = std::clamp(value,0.2f,1.60f);
		else if (key == "Animation.Attack1StepLift") g_AnimationTuning.Attack1StepLift = std::clamp(value,0.1f,0.5f);
		else if (key == "Animation.Attack1HipShift") g_AnimationTuning.Attack1HipShift = std::clamp(value,0.0f,0.85f);
		else if (key == "Animation.Attack1PelvisHeight") g_AnimationTuning.Attack1PelvisHeight = std::clamp(value,0.0f,0.40f);
		else if (key == "Animation.Attack1LeftSupportEnd") g_AnimationTuning.Attack1LeftSupportEnd = std::clamp(value,0.10f,0.40f);
		else if (key == "Animation.Attack1LowerBodyRevision") g_AnimationTuning.Attack1LowerBodyRevision = std::clamp(value,0.0f,1.0f);
		else if (key == "Animation.ChargeDrawbackEnabled") g_AnimationTuning.ChargeDrawbackEnabled = value;
		else if (key == "Animation.ChargeDrawbackStrength") g_AnimationTuning.ChargeDrawbackStrength = std::clamp(value,0.0f,1.5f);
		else if (key == "Animation.ChargeDrawbackCurve") g_AnimationTuning.ChargeDrawbackCurve = std::clamp(value,0.5f,3.0f);
		else if (key == "Animation.ChargeDrawbackReleaseSec") g_AnimationTuning.ChargeDrawbackReleaseSec = std::clamp(value,0.001f,0.11f);
		else if (key == "Animation.Attack1NoChargeSpeed") g_AnimationTuning.Attack1NoChargeSpeed = value;
		else return false;
		return true;
	}

	bool AssignControllerFloat(const std::string& key, float value)
	{
		if (key == "Controller.LeftStickDeadZone") g_ControllerTuning.LeftStickDeadZone = value;
		else if (key == "Controller.RightStickDeadZone") g_ControllerTuning.RightStickDeadZone = value;
		else if (key == "Controller.RunEnterThreshold") g_ControllerTuning.RunEnterThreshold = value;
		else if (key == "Controller.RunExitThreshold") g_ControllerTuning.RunExitThreshold = value;
		else if (key == "Controller.InvertCameraY") g_ControllerTuning.InvertCameraY = value;
		else if (key == "Controller.RumblePower") g_ControllerTuning.RumblePower = value;
		else if (key == "Controller.RumbleFrames") g_ControllerTuning.RumbleFrames = value;
		else return false;
		return true;
	}

	bool AssignReverseTurnFloat(const std::string& key, float value)
	{
		if (key == "Player.DirectionChangeInertia") g_PlayerTuning.DirectionChangeInertia = value;
		else if (key == "Player.DirectionChangeDecelerationScale") g_PlayerTuning.DirectionChangeDecelerationScale = value;
		else if (key == "Player.RunCurveTurnResponsiveness") g_PlayerTuning.RunCurveTurnResponsiveness = value;
		else if (key == "Player.MoveDirectionFollowRate") g_PlayerTuning.MoveDirectionFollowRate = value;
		else if (key == "Player.MoveFacingTurnSpeed") g_PlayerTuning.MoveFacingTurnSpeed = value;
		else if (key == "Player.AttackFacingTurnSpeed") g_PlayerTuning.AttackFacingTurnSpeed = value;
		else if (key == "Player.ReverseTurnEnterAngleDeg") g_PlayerTuning.ReverseTurnEnterAngleDeg = value;
		else if (key == "Player.ReverseTurnExitAngleDeg") g_PlayerTuning.ReverseTurnExitAngleDeg = value;
		else if (key == "Player.ReverseTurnDecelerationScale") g_PlayerTuning.ReverseTurnDecelerationScale = value;
		else if (key == "Player.ReverseTurnReleaseSpeedRatio") g_PlayerTuning.ReverseTurnReleaseSpeedRatio = value;
		else if (key == "Player.ReverseTurnSpeedScale") g_PlayerTuning.ReverseTurnSpeedScale = value;
		else return false;
		return true;
	}

	bool AssignStartStopFloat(const std::string& key, float value)
	{
		if (key == "Player.StartInitialAccelerationScale") g_PlayerTuning.StartInitialAccelerationScale = value;
		else if (key == "Player.StartHighSpeedAccelerationScale") g_PlayerTuning.StartHighSpeedAccelerationScale = value;
		else if (key == "Player.StopHighSpeedDecelerationScale") g_PlayerTuning.StopHighSpeedDecelerationScale = value;
		else if (key == "Player.StopLowSpeedDecelerationScale") g_PlayerTuning.StopLowSpeedDecelerationScale = value;
		else if (key == "Player.RunAnimationEnterSpeedRatio") g_PlayerTuning.RunAnimationEnterSpeedRatio = value;
		else if (key == "Player.RunAnimationExitSpeedRatio") g_PlayerTuning.RunAnimationExitSpeedRatio = value;
		else return false;
		return true;
	}

	bool AssignShadowFloat(const std::string& key, float value)
	{
		if (key == "Shadow.Enabled") g_ShadowTuning.Enabled = value;
		else if (key == "Shadow.StageCasterEnabled") g_ShadowTuning.StageCasterEnabled = value;
		else if (key == "Shadow.Strength") g_ShadowTuning.Strength = value;
		else if (key == "Shadow.PlayerShadowLengthScale") g_ShadowTuning.PlayerShadowLengthScale = value;
		else if (key == "Shadow.TorchDirectionInfluence") g_ShadowTuning.TorchDirectionInfluence = value;
		else if (key == "Shadow.TorchLightShadowAmount") g_ShadowTuning.TorchLightShadowAmount = value;
		else if (key == "Shadow.ContactShadowStrength") g_ShadowTuning.ContactShadowStrength = value;
		else if (key == "Shadow.ContactShadowRadius") g_ShadowTuning.ContactShadowRadius = value;
		else if (key == "Shadow.DirectionSmoothSec") g_ShadowTuning.DirectionSmoothSec = value;
		else if (key == "Shadow.TorchCharacterShadowEnabled") g_ShadowTuning.TorchCharacterShadowEnabled = value;
		else if (key == "Shadow.TorchCharacterShadowMaxLights") g_ShadowTuning.TorchCharacterShadowMaxLights = value;
		else if (key == "Shadow.TorchCharacterShadowOpacity") g_ShadowTuning.TorchCharacterShadowOpacity = value;
		else if (key == "Shadow.TorchCharacterShadowStrengthMultiplier") g_ShadowTuning.TorchCharacterShadowStrengthMultiplier = value;
		else if (key == "Shadow.TorchCharacterShadowMaxOpacity") g_ShadowTuning.TorchCharacterShadowMaxOpacity = value;
		else if (key == "Shadow.TorchCharacterShadowMaxCombinedOpacity") g_ShadowTuning.TorchCharacterShadowMaxCombinedOpacity = value;
		else if (key == "Shadow.TorchCharacterShadowReceiverDarkening") g_ShadowTuning.TorchCharacterShadowReceiverDarkening = value;
		else if (key == "Shadow.TorchCharacterShadowBorderFade") g_ShadowTuning.TorchCharacterShadowBorderFade = value;
		else if (key == "Shadow.TorchCharacterShadowDepthBias") g_ShadowTuning.TorchCharacterShadowDepthBias = value;
		else if (key == "Shadow.TorchCharacterShadowSlopeBias") g_ShadowTuning.TorchCharacterShadowSlopeBias = value;
		else if (key == "Shadow.TorchCharacterShadowMinLength") g_ShadowTuning.TorchCharacterShadowMinLength = value;
		else if (key == "Shadow.TorchCharacterShadowMaxLength") g_ShadowTuning.TorchCharacterShadowMaxLength = value;
		else if (key == "Shadow.TorchCharacterShadowWidth") g_ShadowTuning.TorchCharacterShadowWidth = value;
		else if (key == "Shadow.TorchCharacterShadowFadeStart") g_ShadowTuning.TorchCharacterShadowFadeStart = value;
		else if (key == "Shadow.TorchCharacterShadowDebugDraw") g_ShadowTuning.TorchCharacterShadowDebugDraw = value;
		else if (key == "Shadow.MapSize") g_ShadowTuning.MapSize = value;
		else if (key == "Shadow.ForwardOffset") g_ShadowTuning.ForwardOffset = value;
		else if (key == "Shadow.AreaSize") g_ShadowTuning.AreaSize = value;
		else if (key == "Shadow.NearPlane") g_ShadowTuning.NearPlane = value;
		else if (key == "Shadow.FarPlane") g_ShadowTuning.FarPlane = value;
		else if (key == "Shadow.DepthBias") g_ShadowTuning.DepthBias = value;
		else if (key == "Shadow.SlopeScaledDepthBias") g_ShadowTuning.SlopeScaledDepthBias = value;
		else if (key == "Shadow.PcfEnabled") g_ShadowTuning.PcfEnabled = value;
		else if (key == "Shadow.PcfRadius") g_ShadowTuning.PcfRadius = value;
		else return false;
		return true;
	}

	bool AssignTorchFloat(const std::string& key, float value)
	{
        if (key == "Blood.Enabled") { g_BloodTuning.Enabled = value; return true; }
        if (key == "Blood.Amount") { g_BloodTuning.Amount = value; return true; }
        if (key == "Blood.Speed") { g_BloodTuning.Speed = value; return true; }
        if (key == "Blood.Spread") { g_BloodTuning.Spread = value; return true; }
        if (key == "Blood.DropSize") { g_BloodTuning.DropSize = value; return true; }
        if (key == "Blood.ChargedAmount") { g_BloodTuning.ChargedAmount = value; return true; }
        if (key == "Blood.ChargedSpeed") { g_BloodTuning.ChargedSpeed = value; return true; }
        if (key == "Blood.ChargedSpread") { g_BloodTuning.ChargedSpread = value; return true; }
        if (key == "Blood.StainSize") { g_BloodTuning.StainSize = value; return true; }
        if (key == "Blood.StainOpacity") { g_BloodTuning.StainOpacity = value; return true; }
        if (key == "Blood.StainLife") { g_BloodTuning.StainLife = value; return true; }
        if (key == "Blood.Gravity") { g_BloodTuning.Gravity = value; return true; }
        if (key == "Blood.Drag") { g_BloodTuning.Drag = value; return true; }
        if (key == "Blood.Radius") { g_BloodTuning.Radius = value; return true; }
        if (key == "Blood.MaxDrops") { g_BloodTuning.MaxDrops = value; return true; }
        if (key == "Blood.MaxStains") { g_BloodTuning.MaxStains = value; return true; }
        if (key == "Blood.DebugDraw") { g_BloodTuning.DebugDraw = value; return true; }
        if (key == "Blood.BodyEnabled") { g_BloodTuning.BodyEnabled = value; return true; }
        if (key == "Blood.BodySize") { g_BloodTuning.BodySize = value; return true; }
        if (key == "Blood.BodyOpacity") { g_BloodTuning.BodyOpacity = value; return true; }
        if (key == "Blood.BodyDropAmount") { g_BloodTuning.BodyDropAmount = value; return true; }
        if (key == "Blood.BodyLife") { g_BloodTuning.BodyLife = value; return true; }
        if (key == "Blood.DeathAmount") { g_BloodTuning.DeathAmount = value; return true; }
        if (key == "Blood.DeathSpeed") { g_BloodTuning.DeathSpeed = value; return true; }
        if (key == "Blood.HitDelaySec") { g_BloodTuning.HitDelaySec = std::clamp(value,0.f,.5f); return true; }
        if (key == "Blood.DeathDelaySec") { g_BloodTuning.DeathDelaySec = std::clamp(value,0.f,.5f); return true; }
        if (key == "Blood.DropLifeScale") { g_BloodTuning.DropLifeScale = std::clamp(value,.1f,3.f); return true; }
        if (key == "Blood.WetRoughness") { g_BloodTuning.WetRoughness=std::clamp(value,.06f,1.f);return true; }
        if (key == "Blood.DryRoughness") { g_BloodTuning.DryRoughness=std::clamp(value,.06f,1.f);return true; }
        if (key == "Blood.NormalFollow") { g_BloodTuning.NormalFollow=std::clamp(value,0.f,1.f);return true; }
        if (key == "Blood.SurfaceBulge") { g_BloodTuning.SurfaceBulge=std::clamp(value,0.f,.3f);return true; }
        if (key == "Blood.DrySeconds") { g_BloodTuning.DrySeconds=std::clamp(value,.1f,90.f);return true; }
		if (key == "Torch.HeightOffset") g_TorchTuning.TorchHeightOffset = value;
		else if (key == "Torch.SpringCoefficient") g_TorchTuning.SpringCoefficient = value;
		else if (key == "Torch.Damping") g_TorchTuning.Damping = value;
		else if (key == "Torch.UpwardForce") g_TorchTuning.UpwardForce = value;
		else if (key == "Torch.NaturalNoiseStrength") g_TorchTuning.NaturalNoiseStrength = value;
		else if (key == "Torch.NoiseFrequency") g_TorchTuning.NoiseFrequency = value;
		else if (key == "Torch.PlayerWindPower") g_TorchTuning.PlayerWindPower = value;
		else if (key == "Torch.WalkWindMultiplier") g_TorchTuning.WalkWindMultiplier = value;
		else if (key == "Torch.RunWindMultiplier") g_TorchTuning.RunWindMultiplier = value;
		else if (key == "Torch.DodgeWindMultiplier") g_TorchTuning.DodgeWindMultiplier = value;
		else if (key == "Torch.InfluenceRadius") g_TorchTuning.InfluenceRadius = value;
		else if (key == "Torch.FlameWidth") g_TorchTuning.FlameWidth = value;
		else if (key == "Torch.FlameHeight") g_TorchTuning.FlameHeight = value;
		else if (key == "Torch.EmissiveIntensity") g_TorchTuning.EmissiveIntensity = value;
		else if (key == "Torch.BloomEnabled") g_TorchTuning.BloomEnabled = value;
		else if (key == "Torch.BloomThreshold") g_TorchTuning.BloomThreshold = value;
		else if (key == "Torch.BloomIntensity") g_TorchTuning.BloomIntensity = value;
		else if (key == "Torch.BlurRadius") g_TorchTuning.BlurRadius = value;
		else if (key == "Torch.LightIntensity") g_TorchTuning.LightIntensity = value;
		else if (key == "Torch.LightRadius") g_TorchTuning.LightRadius = value;
		else if (key == "Torch.FlickerStrength") g_TorchTuning.FlickerStrength = value;
		else if (key == "Torch.FlickerSpeed") g_TorchTuning.FlickerSpeed = value;
		else if (key == "Torch.ParticleAmount") g_TorchTuning.ParticleAmount = value;
		else if (key == "Torch.DebugDraw") g_TorchTuning.DebugDraw = value;
		else if (key == "Torch.FluidEnabled") g_TorchTuning.FluidEnabled = value >= .5f ? 1.f : 0.f;
		else if (key == "Torch.FluidResolution") g_TorchTuning.FluidResolution = value < 48.f ? 32.f : value < 96.f ? 64.f : 128.f;
		else if (key == "Torch.FluidHz") g_TorchTuning.FluidHz = std::clamp(value, 10.f, 60.f);
		else if (key == "Torch.FluidPressureIterations") g_TorchTuning.FluidPressureIterations = std::clamp(value, 4.f, 40.f);
		else if (key == "Torch.FluidDensitySource") g_TorchTuning.FluidDensitySource = std::clamp(value, 0.f, 20.f);
		else if (key == "Torch.FluidTemperatureSource") g_TorchTuning.FluidTemperatureSource = std::clamp(value, 0.f, 20.f);
		else if (key == "Torch.FluidBuoyancy") g_TorchTuning.FluidBuoyancy = std::clamp(value, 0.f, 8.f);
		else if (key == "Torch.FluidUpwardSpeed") g_TorchTuning.FluidUpwardSpeed = std::clamp(value, 0.f, 4.f);
		else if (key == "Torch.FluidVorticity") g_TorchTuning.FluidVorticity = std::clamp(value, 0.f, 4.f);
		else if (key == "Torch.FluidDensityDecay") g_TorchTuning.FluidDensityDecay = std::clamp(value, 0.f, 8.f);
		else if (key == "Torch.FluidTemperatureDecay") g_TorchTuning.FluidTemperatureDecay = std::clamp(value, 0.f, 8.f);
		else if (key == "Torch.FluidMix") g_TorchTuning.FluidMix = std::clamp(value, 0.f, 1.f);
		else if (key == "DungeonTorch.MountAlong") g_DungeonTorchTuning.MountOffset.x = value;
		else if (key == "DungeonTorch.MountHeight") g_DungeonTorchTuning.MountOffset.y = value;
		else if (key == "DungeonTorch.MountDepth") g_DungeonTorchTuning.MountOffset.z = value;
		else if (key == "DungeonTorch.PitchDeg") g_DungeonTorchTuning.MountRotationDeg.x = value;
		else if (key == "DungeonTorch.YawDeg") g_DungeonTorchTuning.MountRotationDeg.y = value;
		else if (key == "DungeonTorch.RollDeg") g_DungeonTorchTuning.MountRotationDeg.z = value;
		else if (key == "DungeonTorch.LightRed") g_DungeonTorchTuning.LightColor.x = value;
		else if (key == "DungeonTorch.LightGreen") g_DungeonTorchTuning.LightColor.y = value;
		else if (key == "DungeonTorch.LightBlue") g_DungeonTorchTuning.LightColor.z = value;
		else if (key == "DungeonTorch.LightIntensity") g_DungeonTorchTuning.LightIntensity = value;
		else if (key == "DungeonTorch.LightRange") g_DungeonTorchTuning.LightRange = value;
		else return false;
		return true;
	}

	// boolを返す代わりに、読み込めたキーだけ値へ反映する小さな代入ヘルパー。
	void AssignFloat(const std::string& key, float value)
	{
        if (key == "Action.EnemyWalkSpeed") { g_PlayerActionTuning.EnemyWalkSpeed = value; return; }
        std::string_view shakeKey = key;
        if (shakeKey.starts_with(SwordImpactShakePrefix))
        {
            shakeKey.remove_prefix(SwordImpactShakePrefix.size());
            const auto separator = shakeKey.find('.');
            if (separator == std::string_view::npos) return;
            const auto name = shakeKey.substr(0, separator);
            const auto field = shakeKey.substr(separator + 1);
            for (std::size_t i = 0; i < SwordImpactShake::ProfileKeys.size(); ++i)
            {
                if (name != SwordImpactShake::ProfileKeys[i]) continue;
                auto& profile = SwordImpactShake::Settings().Profiles[i];
                if (field == "EnemyStrength") profile.Enemy.Strength = std::clamp(value, 0.0f, 0.2f);
                else if (field == "EnemySeconds") profile.Enemy.Seconds = std::clamp(value, 0.0f, 0.4f);
                else if (field == "WallStrength") profile.Wall.Strength = std::clamp(value, 0.0f, 0.2f);
                else if (field == "WallSeconds") profile.Wall.Seconds = std::clamp(value, 0.0f, 0.4f);
                else if (field == "EnemyHitStopScale") profile.EnemyHitStopScale = std::clamp(value, 0.0f, 3.0f);
                break;
            }
            return;
        }
        auto& feet=PlayerGrounding::Settings();
        if (key == "Action.AttackMotionBlurEnabled") { g_PlayerActionTuning.AttackMotionBlurEnabled = value >= 0.5f ? 1.0f : 0.0f; return; }
        if (key == "Action.AttackPostEnabled") { g_PlayerActionTuning.AttackPostEnabled = value >= .5f ? 1.f : 0.f; return; }
        if (key == "Action.AttackPostStrength") { g_PlayerActionTuning.AttackPostStrength = std::clamp(value,0.f,1.f); return; }
        if (key == "Action.AttackPostDurationSec") { g_PlayerActionTuning.AttackPostDurationSec = std::clamp(value,0.f,.6f); return; }
        if (key == "Action.HitPostEnabled") { g_PlayerActionTuning.HitPostEnabled = value >= .5f ? 1.f : 0.f; return; }
        if (key == "Action.HitPostStrength") { g_PlayerActionTuning.HitPostStrength = std::clamp(value,0.f,1.f); return; }
        if (key == "Action.HitPostDurationSec") { g_PlayerActionTuning.HitPostDurationSec = std::clamp(value,0.f,.6f); return; }
        if (key == "Action.RipostePostEnabled") { g_PlayerActionTuning.RipostePostEnabled = value >= .5f ? 1.f : 0.f; return; }
        if (key == "Action.RipostePostStrength") { g_PlayerActionTuning.RipostePostStrength = std::clamp(value,0.f,1.f); return; }
        if (key == "Action.RipostePostDurationSec") { g_PlayerActionTuning.RipostePostDurationSec = std::clamp(value,0.f,.6f); return; }
        if (key == "Action.ParryPostEnabled") { g_PlayerActionTuning.ParryPostEnabled = value >= .5f ? 1.f : 0.f; return; }
        if (key == "Action.ParryPostStrength") { g_PlayerActionTuning.ParryPostStrength = std::clamp(value,0.f,1.f); return; }
        if (key == "Action.ParryPostDurationSec") { g_PlayerActionTuning.ParryPostDurationSec = std::clamp(value,0.f,.6f); return; }
        if (key == "Action.AttackMotionBlurSwordStrength") { g_PlayerActionTuning.AttackMotionBlurSwordStrength = std::clamp(value, 0.0f, 1.0f); return; }
        if (key == "Action.AttackMotionBlurBodyStrength") { g_PlayerActionTuning.AttackMotionBlurBodyStrength = std::clamp(value, 0.0f, 1.0f); return; }
        if (key == "Action.AttackMotionBlurDurationSec") { g_PlayerActionTuning.AttackMotionBlurDurationSec = std::clamp(value, 0.025f, 0.15f); return; }
        if(key=="Action.ImpactShakeMaxSec"){g_PlayerActionTuning.ImpactShakeMaxSec=std::clamp(value,0.f,.4f);return;}
        if(key=="Action.ParryHitStopSec"){g_PlayerActionTuning.ParryHitStopSec=std::clamp(value,0.f,.3f);return;}
        if(key=="Action.ParryCameraShakePower"){g_PlayerActionTuning.ParryCameraShakePower=std::clamp(value,0.f,.2f);return;}
        if(key=="Action.ParryCameraShakeSec"){g_PlayerActionTuning.ParryCameraShakeSec=std::clamp(value,0.f,.4f);return;}
        if(key=="Grounding.Enabled"){feet.Enabled=value>=.5f;return;}
        if(key=="Grounding.RecoveryPlant"){feet.RecoveryPlant=value>=.5f;return;}
        if(key=="Grounding.PlantStrength"){feet.PlantStrength=std::clamp(value,0.f,1.f);return;}
        if(key=="Grounding.PlantMaxDistance"){feet.PlantMaxDistance=std::clamp(value,.05f,.8f);return;}
        if(key=="Grounding.Strength"){feet.Strength=std::clamp(value,0.f,1.f);return;}
        if(key=="Grounding.MaxCorrection"){feet.MaxCorrection=std::clamp(value,0.f,.8f);return;}
        if(key=="Grounding.ActivationHeight"){feet.ActivationHeight=std::clamp(value,.01f,1.f);return;}
        auto& defense=PlayerDefense::Settings();auto& contact=WeaponContact::Settings();
        if(key=="Defense.Enabled"){defense.Enabled=value>=.5f;return;}
        if(key=="Defense.JustWindowSec"){defense.JustWindow=std::clamp(value,.03f,.25f);return;}
        if(key=="Defense.RearmSec"){defense.RearmSec=std::clamp(value,.15f,.60f);return;}
        if(key=="Defense.BlockCost"){defense.BlockCost=std::clamp(value,0.f,30.f);return;}
        if(key=="Defense.JustCost"){defense.JustCost=std::clamp(value,0.f,15.f);return;}
        if(key=="Defense.ChipRatio"){defense.ChipRatio=std::clamp(value,0.f,1.f);return;}
        if(key=="Defense.FrontDot"){defense.FrontDot=std::clamp(value,0.f,1.f);return;}
        if(key=="Defense.CounterCost"){defense.CounterCost=std::clamp(value,0.f,30.f);return;}
        if(key=="Defense.EnemyStunSec"){defense.EnemyStunSec=std::clamp(value,.35f,1.f);return;}
        if(key=="Defense.CounterWindowSec"){defense.CounterWindowSec=std::clamp(value,.35f,1.f);return;}
        if(key=="Defense.ParryCueSec"){PlayerDefense::ParryCueSec()=std::clamp(value,.04f,.25f);return;}
        if(key=="Defense.ParryBlendSec"){PlayerDefense::ParryBlendSec()=std::clamp(value,.02f,.20f);return;}
        if(key=="Defense.ParryRiseDelaySec"){PlayerDefense::ParryRiseDelaySec()=std::clamp(value,0.f,3.f);return;}
        if(key=="WeaponContact.WallsEnabled"){contact.WallsEnabled=value>=.5f;return;}
        if(key=="WeaponContact.SparksEnabled"){contact.SparksEnabled=value>=.5f;return;}
        if(key=="WeaponContact.ArmIKEnabled"){contact.ArmIKEnabled=value>=.5f;return;}
        if(key=="WeaponContact.Radius"){contact.Radius=std::clamp(value,0.f,.12f);return;}
        if(key=="WeaponContact.RecoilSec"){contact.RecoilSec=std::clamp(value,.16f,.65f);return;}
        if(key=="WeaponContact.ReverseEnabled"){contact.ReverseEnabled=value>=.5f;return;}
        if(key=="WeaponContact.ReverseSec"){contact.ReverseSec=std::clamp(value,.04f,.25f);return;}
        if(key=="WeaponContact.ReverseLookbackSec"){contact.ReverseLookbackSec=std::clamp(value,.04f,.25f);return;}
        if(key=="WeaponContact.SparkScale"){contact.SparkScale=std::clamp(value,0.f,2.f);return;}
        if(key=="WeaponContact.SparkAmount"){contact.SparkAmount=std::clamp(value,0.f,4.f);return;}
        if(key=="WeaponContact.WallSparkDelaySec"){contact.WallSparkDelaySec=std::clamp(value,0.f,.5f);return;}
        if(key=="WeaponContact.GuardSparkDelaySec"){contact.GuardSparkDelaySec=std::clamp(value,0.f,.5f);return;}
        if(key=="WeaponContact.ParrySparkDelaySec"){contact.ParrySparkDelaySec=std::clamp(value,0.f,.5f);return;}
        if(key=="WeaponContact.FollowUpSparkDelaySec"){contact.FollowUpSparkDelaySec=std::clamp(value,0.f,.5f);return;}
        if(key=="WeaponContact.SparkLifeScale"){contact.SparkLifeScale=std::clamp(value,.1f,3.f);return;}
        if(key=="WeaponContact.EnemyChargedBladeTrailSec"){contact.EnemyChargedBladeTrailSec=std::clamp(value,.02f,.5f);return;}
        if(key=="WeaponContact.EnemyChargeHaloStartRate"){contact.EnemyChargeHaloStartRate=std::clamp(value,0.f,.95f);return;}
        if(key=="WeaponContact.EnemyChargeHaloFullRate"){contact.EnemyChargeHaloFullRate=std::clamp(value,.01f,1.f);return;}
        if(key=="WeaponContact.ArmPush"){contact.ArmPush=std::clamp(value,0.f,.2f);return;}
        if(key=="Player.UseMainMotionSet")
        {g_PlayerTuning.UseMainMotionSet=value>=.5f?1.f:0.f;return;}
        if(key=="Player.UseMainTurnMotions")
        {g_PlayerTuning.UseMainTurnMotions=value>=.5f?1.f:0.f;return;}
        for(int transition=0;transition<7;++transition)
            if(key==std::string("Animation.Transition.")+AnimationTransition::Keys[transition]+".Method"){
                g_AnimationTuning.TransitionBlendMethod[transition]=std::round(std::clamp(value,-1.f,
                    static_cast<float>(AnimationTransition::IncomingMotionOffset)));return;
            }
        if(key=="Animation.Attack3To2VisualBlendSec"){
            g_AnimationTuning.Attack3To2VisualBlendSec=std::clamp(value,-1.f,1.f);return;
        }
        if(key==LocomotionBlendSpaceKey){g_AnimationTuning.UseLocomotionBlendSpace=value>=.5f?1.f:0.f;return;}
        if(key=="Animation.Timeline.MinimumRecoverySec"){g_AnimationTuning.TimelineMinimumRecoverySec=std::clamp(value,.04f,.4f);return;}
        for(int step=0;step<3;++step)
            if(key=="Animation.Timeline.Attack"+std::to_string(step+1)+".SpliceBlendSec"){
                g_AnimationTuning.TimelineSpliceBlendSec[step]=std::clamp(value,0.f,.2f);return;
            }
        if(key=="AttackResponse.Attack1.ComboBufferSec"){g_PlayerActionTuning.Response[0].ComboBufferSec=std::clamp(value,0.f,.40f);return;}
        if(key=="AttackResponse.Attack2.ComboBufferSec"){g_PlayerActionTuning.Response[1].ComboBufferSec=std::clamp(value,0.f,.40f);return;}
        if(key=="AttackResponse.Attack3.ComboBufferSec"){g_PlayerActionTuning.Response[2].ComboBufferSec=std::clamp(value,0.f,.40f);return;}
        if(key=="AttackResponse.Charge.ComboBufferSec"){g_PlayerActionTuning.Response[3].ComboBufferSec=std::clamp(value,0.f,.40f);return;}
		if (key == "Player.ShowSwordModel")
		{
			g_PlayerTuning.ShowSwordModel = value >= 0.5f ? 1.0f : 0.0f;
			return;
		}
		// Keep this independent of the legacy else-if chain (MSVC nesting limit).
		if (key == "Light.OverallBrightness") { g_LightTuning.OverallBrightness = std::clamp(value,.35f,1.5f); return; }
		if (key == "Player.AnimationSourceMode") { g_PlayerTuning.AnimationSourceMode = value>=.5f?1.f:0.f; return; }
		if (key == "Camera.CollisionEnabled") { g_CameraTuning.CollisionEnabled = value; return; }
		if (key == "Action.EnemyAttackLateralBonus") { g_PlayerActionTuning.EnemyAttackLateralBonus = std::clamp(value, 0.0f, 1.0f); return; }
		if (key == "Action.SharedAttackForwardBonus") { g_PlayerActionTuning.SharedAttackForwardBonus = std::clamp(value, 0.0f, 1.0f); return; }
		if (key == "Camera.WallFadeEnabled") { g_CameraTuning.WallFadeEnabled = value; return; }
		if (key == "Camera.WallPassThroughEnabled") { g_CameraTuning.WallPassThroughEnabled = value >= .5f ? 1.f : 0.f; return; }
		if (key == "Camera.WallOpacity") { g_CameraTuning.WallOpacity = std::clamp(value,0.f,1.f); return; }
		if (key == "Camera.RiposteCameraDistance") { g_CameraTuning.RiposteCameraDistance = std::clamp(value,.6f,8.f); return; }
		if (key == "Camera.RiposteCameraOrbitDeg") { g_CameraTuning.RiposteCameraOrbitDeg = std::clamp(value,-140.f,140.f); return; }
		if (key == "Camera.RiposteCameraEyeHeight") { g_CameraTuning.RiposteCameraEyeHeight = std::clamp(value,1.f,7.f); return; }
		if (key == "Camera.RiposteCameraFocusHeight") { g_CameraTuning.RiposteCameraFocusHeight = std::clamp(value,1.f,7.f); return; }
		if (key == "Camera.RiposteCameraBlendSec") { g_CameraTuning.RiposteCameraBlendSec = std::clamp(value,.05f,1.f); return; }
		if (key == "Camera.TorchFadeOpacity") { g_CameraTuning.TorchFadeOpacity = std::clamp(value,0.f,1.f); return; }
		if (key == "Camera.WallFadeInSec") { g_CameraTuning.WallFadeInSec = std::clamp(value,.01f,2.f); return; }
		if (key == "Camera.WallFadeOutSec") { g_CameraTuning.WallFadeOutSec = std::clamp(value,.01f,2.f); return; }
		if (key == "Camera.WallFadeRadius") { g_CameraTuning.WallFadeRadius = std::clamp(value,0.f,3.f); return; }
		if (key == "Camera.WallFadeEnemyRange") { g_CameraTuning.WallFadeEnemyRange = std::clamp(value,1.f,80.f); return; }
		if (key == "Light.PlayerFillEnabled") { g_LightTuning.PlayerFillEnabled = value; return; }
		if (key == "Light.PlayerFillIntensity") { g_LightTuning.PlayerFillIntensity = value; return; }
		if (key == "Light.PlayerFillRange") { g_LightTuning.PlayerFillRange = value; return; }
		if (key == "Light.PlayerFillHeight") { g_LightTuning.PlayerFillHeight = value; return; }
		if (key == "Light.PlayerFillColorR") { g_LightTuning.PlayerFillColor.x = std::clamp(value, 0.0f, 1.0f); return; }
		if (key == "Light.PlayerFillColorG") { g_LightTuning.PlayerFillColor.y = std::clamp(value, 0.0f, 1.0f); return; }
		if (key == "Light.PlayerFillColorB") { g_LightTuning.PlayerFillColor.z = std::clamp(value, 0.0f, 1.0f); return; }
		if (key == "Light.PlayerFillCeiling") { g_LightTuning.PlayerFillCeiling = std::clamp(value, 0.3f, 0.95f); return; }
		if (key == "Light.PlayerFillWrap") { g_LightTuning.PlayerFillWrap = std::clamp(value, 0.0f, 1.0f); return; }
		if (key == "Light.EnemyWindupFillStrength") { g_LightTuning.EnemyWindupFillStrength = std::clamp(value, 0.0f, 1.0f); return; }
		if (AssignTorchFloat(key, value)) return;
		if (AssignLockAndHitFloat(key, value)) return;
		if (AssignAttack1SplitFloat(key, value)) return;
		if (AssignControllerFloat(key, value)) return;
		if (AssignReverseTurnFloat(key, value)) return;
		if (AssignStartStopFloat(key, value)) return;
				if (key == "AttackResponse.Attack1.StartupRate") { g_PlayerActionTuning.Response[0].StartupRate = value; return; }
		if (key == "AttackResponse.Attack1.SwingRate") { g_PlayerActionTuning.Response[0].SwingRate = value; return; }
		if (key == "AttackResponse.Attack1.RecoveryRate") { g_PlayerActionTuning.Response[0].RecoveryRate = value; return; }
		if (key == "AttackResponse.Attack1.InputBufferSec") { g_PlayerActionTuning.Response[0].InputBufferSec = value; return; }
		if (key == "AttackResponse.Attack1.ComboRecoveryOpen") { g_PlayerActionTuning.Response[0].ComboRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack1.DodgeRecoveryOpen") { g_PlayerActionTuning.Response[0].DodgeRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack1.MoveRecoveryOpen") { g_PlayerActionTuning.Response[0].MoveRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack1.HitStopScale") { g_PlayerActionTuning.Response[0].HitStopScale = value; return; }
		if (key == "AttackResponse.Attack1.CameraShakeScale") { g_PlayerActionTuning.Response[0].CameraShakeScale = value; return; }
		if (key == "AttackResponse.Attack1.ForwardAssist") { g_PlayerActionTuning.Response[0].ForwardAssist = value; return; }
		if (key == "AttackResponse.Attack1.TurnAssistDeg") { g_PlayerActionTuning.Response[0].TurnAssistDeg = value; return; }
		if (key == "AttackResponse.Attack1.DirectionSteerEndRate") { g_PlayerActionTuning.Response[0].DirectionSteerEndRate = value; return; }
		if (key == "AttackResponse.Attack2.StartupRate") { g_PlayerActionTuning.Response[1].StartupRate = value; return; }
		if (key == "AttackResponse.Attack2.SwingRate") { g_PlayerActionTuning.Response[1].SwingRate = value; return; }
		if (key == "AttackResponse.Attack2.RecoveryRate") { g_PlayerActionTuning.Response[1].RecoveryRate = value; return; }
		if (key == "AttackResponse.Attack2.InputBufferSec") { g_PlayerActionTuning.Response[1].InputBufferSec = value; return; }
		if (key == "AttackResponse.Attack2.ComboRecoveryOpen") { g_PlayerActionTuning.Response[1].ComboRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack2.DodgeRecoveryOpen") { g_PlayerActionTuning.Response[1].DodgeRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack2.MoveRecoveryOpen") { g_PlayerActionTuning.Response[1].MoveRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack2.HitStopScale") { g_PlayerActionTuning.Response[1].HitStopScale = value; return; }
		if (key == "AttackResponse.Attack2.CameraShakeScale") { g_PlayerActionTuning.Response[1].CameraShakeScale = value; return; }
		if (key == "AttackResponse.Attack2.ForwardAssist") { g_PlayerActionTuning.Response[1].ForwardAssist = value; return; }
		if (key == "AttackResponse.Attack2.TurnAssistDeg") { g_PlayerActionTuning.Response[1].TurnAssistDeg = value; return; }
		if (key == "AttackResponse.Attack2.DirectionSteerEndRate") { g_PlayerActionTuning.Response[1].DirectionSteerEndRate = value; return; }
		if (key == "AttackResponse.Attack3.StartupRate") { g_PlayerActionTuning.Response[2].StartupRate = value; return; }
		if (key == "AttackResponse.Attack3.SwingRate") { g_PlayerActionTuning.Response[2].SwingRate = value; return; }
		if (key == "AttackResponse.Attack3.RecoveryRate") { g_PlayerActionTuning.Response[2].RecoveryRate = value; return; }
		if (key == "AttackResponse.Attack3.InputBufferSec") { g_PlayerActionTuning.Response[2].InputBufferSec = value; return; }
		if (key == "AttackResponse.Attack3.ComboRecoveryOpen") { g_PlayerActionTuning.Response[2].ComboRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack3.DodgeRecoveryOpen") { g_PlayerActionTuning.Response[2].DodgeRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack3.MoveRecoveryOpen") { g_PlayerActionTuning.Response[2].MoveRecoveryOpen = value; return; }
		if (key == "AttackResponse.Attack3.HitStopScale") { g_PlayerActionTuning.Response[2].HitStopScale = value; return; }
		if (key == "AttackResponse.Attack3.CameraShakeScale") { g_PlayerActionTuning.Response[2].CameraShakeScale = value; return; }
		if (key == "AttackResponse.Attack3.ForwardAssist") { g_PlayerActionTuning.Response[2].ForwardAssist = value; return; }
		if (key == "AttackResponse.Attack3.TurnAssistDeg") { g_PlayerActionTuning.Response[2].TurnAssistDeg = value; return; }
		if (key == "AttackResponse.Attack3.DirectionSteerEndRate") { g_PlayerActionTuning.Response[2].DirectionSteerEndRate = value; return; }
		if (key == "AttackResponse.Charge.StartupRate") { g_PlayerActionTuning.Response[3].StartupRate = value; return; }
		if (key == "AttackResponse.Charge.SwingRate") { g_PlayerActionTuning.Response[3].SwingRate = value; return; }
		if (key == "AttackResponse.Charge.RecoveryRate") { g_PlayerActionTuning.Response[3].RecoveryRate = value; return; }
		if (key == "AttackResponse.Charge.InputBufferSec") { g_PlayerActionTuning.Response[3].InputBufferSec = value; return; }
		if (key == "AttackResponse.Charge.ComboRecoveryOpen") { g_PlayerActionTuning.Response[3].ComboRecoveryOpen = value; return; }
		if (key == "AttackResponse.Charge.DodgeRecoveryOpen") { g_PlayerActionTuning.Response[3].DodgeRecoveryOpen = value; return; }
		if (key == "AttackResponse.Charge.MoveRecoveryOpen") { g_PlayerActionTuning.Response[3].MoveRecoveryOpen = value; return; }
		if (key == "AttackResponse.Charge.HitStopScale") { g_PlayerActionTuning.Response[3].HitStopScale = value; return; }
		if (key == "AttackResponse.Charge.CameraShakeScale") { g_PlayerActionTuning.Response[3].CameraShakeScale = value; return; }
		if (key == "AttackResponse.Charge.ForwardAssist") { g_PlayerActionTuning.Response[3].ForwardAssist = value; return; }
		if (key == "AttackResponse.Charge.TurnAssistDeg") { g_PlayerActionTuning.Response[3].TurnAssistDeg = value; return; }
		if (key == "AttackResponse.Charge.DirectionSteerEndRate") { g_PlayerActionTuning.Response[3].DirectionSteerEndRate = value; return; }
		if (key == "AttackResponse.IdleAttackBlendSec") { g_PlayerActionTuning.IdleAttackBlendSec = value; return; }
		if (key == "AttackResponse.WalkAttackBlendSec") { g_PlayerActionTuning.WalkAttackBlendSec = value; return; }
		if (key == "AttackResponse.RunAttackBlendSec") { g_PlayerActionTuning.RunAttackBlendSec = value; return; }
		if (key == "AttackResponse.AttackIdleBlendSec") { g_PlayerActionTuning.AttackIdleBlendSec = value; return; }
		if (key == "AttackResponse.AttackDodgeBlendSec") { g_PlayerActionTuning.AttackDodgeBlendSec = value; return; }
		if (AssignShadowFloat(key, value)) return;
		if (AssignEnemyAttackProfileFloat(key, value)) return;
		if (key == "Animation.CrossFadeMethod")
		{
			g_AnimationTuning.CrossFadeMethod = value;
			return;
		}
		if (AssignAttackHitboxFloat(key, "Attack1", g_PlayerActionTuning.Attack1Hitbox, value) ||
			AssignAttackHitboxFloat(key, "Attack2", g_PlayerActionTuning.Attack2Hitbox, value) ||
			AssignAttackHitboxFloat(key, "Attack3", g_PlayerActionTuning.Attack3Hitbox, value)) return;
		if (AssignAnimationPhaseFloat(key, "Idle", g_AnimationTuning.IdlePhase, value) ||
			AssignAnimationPhaseFloat(key, "Walk", g_AnimationTuning.WalkPhase, value) ||
			AssignAnimationPhaseFloat(key, "Run", g_AnimationTuning.RunPhase, value) ||
			AssignAnimationPhaseFloat(key, "Jump", g_AnimationTuning.JumpPhase, value) ||
			AssignAnimationPhaseFloat(key, "Attack1", g_AnimationTuning.Attack1Phase, value) ||
			AssignAnimationPhaseFloat(key, "Attack2", g_AnimationTuning.Attack2Phase, value) ||
			AssignAnimationPhaseFloat(key, "Attack3", g_AnimationTuning.Attack3Phase, value) ||
			AssignAnimationPhaseFloat(key, "EnemyAttack", g_AnimationTuning.EnemyAttackPhase, value) ||
			AssignAnimationPhaseFloat(key, "EnemyHit", g_AnimationTuning.EnemyHitPhase, value) ||
			AssignAnimationPhaseFloat(key, "EnemyDeath", g_AnimationTuning.EnemyDeathPhase, value) ||
			AssignAnimationPhaseFloat(key, "Step", g_AnimationTuning.StepPhase, value) ||
			AssignAnimationPhaseFloat(key, "Dodge", g_AnimationTuning.DodgePhase, value) ||
			AssignAnimationPhaseFloat(key, "Hit", g_AnimationTuning.HitPhase, value) ||
			AssignAnimationPhaseFloat(key, "Death", g_AnimationTuning.DeathPhase, value))
		{
			return;
		}

		if (key == "Player.MoveSpeed") g_PlayerTuning.MoveSpeed = value;
		else if (key == "Player.WalkSpeed") g_PlayerTuning.WalkSpeed = value;
		else if (key == "Player.RunSpeed") g_PlayerTuning.RunSpeed = value;
		else if (key == "Player.WalkAcceleration") g_PlayerTuning.WalkAcceleration = value;
		else if (key == "Player.RunAcceleration") g_PlayerTuning.RunAcceleration = value;
		else if (key == "Player.WalkDeceleration") g_PlayerTuning.WalkDeceleration = value;
		else if (key == "Player.RunDeceleration") g_PlayerTuning.RunDeceleration = value;
		else if (key == "Player.TurnSpeed") g_PlayerTuning.TurnSpeed = value;
		else if (key == "Player.TurnSpeedIdle") g_PlayerTuning.TurnSpeedIdle = value;
		else if (key == "Player.TurnSpeedWalk") g_PlayerTuning.TurnSpeedWalk = value;
		else if (key == "Player.TurnSpeedRun") g_PlayerTuning.TurnSpeedRun = value;
		else if (key == "Player.ModelScale") g_PlayerTuning.ModelScale = value;
		else if (key == "Player.AnimatedModelScale") g_PlayerTuning.AnimatedModelScale = value;
		else if (key == "Player.UseTemporaryPlayerModel") g_PlayerTuning.UseTemporaryPlayerModel = value;
		else if (key == "Player.UseAnimatedModel") g_PlayerTuning.UseAnimatedModel = value;
		else if (key == "Player.SkinningMatrixMode") g_PlayerTuning.SkinningMatrixMode = value;
		else if (key == "Player.JumpPower") g_PlayerTuning.JumpPower = value;
		else if (key == "Player.Gravity") g_PlayerTuning.Gravity = value;
		else if (key == "Player.ModelPitchOffsetDeg") g_PlayerTuning.ModelPitchOffsetDeg = value;
		else if (key == "Player.ModelYawOffsetDeg") g_PlayerTuning.ModelYawOffsetDeg = value;
		else if (key == "Player.ModelRollOffsetDeg") g_PlayerTuning.ModelRollOffsetDeg = value;
		else if (key == "Player.AnimatedModelPitchOffsetDeg") g_PlayerTuning.AnimatedModelPitchOffsetDeg = value;
		else if (key == "Player.AnimatedModelYawOffsetDeg") g_PlayerTuning.AnimatedModelYawOffsetDeg = value;
		else if (key == "Player.AnimatedModelRollOffsetDeg") g_PlayerTuning.AnimatedModelRollOffsetDeg = value;
		else if (key == "Action.MaxHp") g_PlayerActionTuning.MaxHp = value;
		else if (key == "Action.MaxStamina") g_PlayerActionTuning.MaxStamina = value;
		else if (key == "Action.AttackStaminaCost") g_PlayerActionTuning.AttackStaminaCost = value;
		else if (key == "Action.DodgeStaminaCost") g_PlayerActionTuning.DodgeStaminaCost = value;
		else if (key == "Action.DodgeDistance") g_PlayerActionTuning.DodgeDistance = value;
		else if (key == "Action.StaminaRegenDelaySec") g_PlayerActionTuning.StaminaRegenDelaySec = value;
		else if (key == "Action.StaminaRegenFullSec") g_PlayerActionTuning.StaminaRegenFullSec = value;
		else if (key == "Action.AttackAnticipationSec") g_PlayerActionTuning.AttackAnticipationSec = value;
		else if (key == "Action.Attack1HoldSec") g_PlayerActionTuning.Attack1HoldSec = value;
		else if (key == "Action.AttackActiveSec") g_PlayerActionTuning.AttackActiveSec = value;
		else if (key == "Action.AttackRecoverySec") g_PlayerActionTuning.AttackRecoverySec = value;
		else if (key == "Action.Attack2AnticipationSec") g_PlayerActionTuning.Attack2AnticipationSec = value;
		else if (key == "Action.Attack2ActiveSec") g_PlayerActionTuning.Attack2ActiveSec = value;
		else if (key == "Action.Attack2RecoverySec") g_PlayerActionTuning.Attack2RecoverySec = value;
		else if (key == "Action.Attack3AnticipationSec") g_PlayerActionTuning.Attack3AnticipationSec = value;
		else if (key == "Action.Attack3ActiveSec") g_PlayerActionTuning.Attack3ActiveSec = value;
		else if (key == "Action.Attack3RecoverySec") g_PlayerActionTuning.Attack3RecoverySec = value;
		else if (key == "Action.EnemyHitSphereRadius") g_PlayerActionTuning.EnemyHitSphereRadius = value;
		else if (key == "Action.EnemyHitSphereHeight") g_PlayerActionTuning.EnemyHitSphereHeight = value;
		else if (key == "Action.ComboInputStartRate") g_PlayerActionTuning.ComboInputStartRate = value;
		else if (key == "Action.ComboInputEndRate") g_PlayerActionTuning.ComboInputEndRate = value;
		else if (key == "Action.Combo1TransitionRate") g_PlayerActionTuning.Combo1TransitionRate = value;
		else if (key == "Action.Combo2InputStartRate") g_PlayerActionTuning.Combo2InputStartRate = value;
		else if (key == "Action.Combo2InputEndRate") g_PlayerActionTuning.Combo2InputEndRate = value;
		else if (key == "Action.Combo2TransitionRate") g_PlayerActionTuning.Combo2TransitionRate = value;
		else if (key == "Action.DodgeDurationSec") g_PlayerActionTuning.DodgeDurationSec = value;
		else if (key == "Action.DodgeInvincibleStartSec") g_PlayerActionTuning.DodgeInvincibleStartSec = value;
		else if (key == "Action.DodgeInvincibleEndSec") g_PlayerActionTuning.DodgeInvincibleEndSec = value;
		else if (key == "Action.DodgeRecoverySec") g_PlayerActionTuning.DodgeRecoverySec = value;
		else if (key == "Action.AttackDamage") g_PlayerActionTuning.AttackDamage = value;
		else if (key == "Action.AttackMoveDistance") g_PlayerActionTuning.AttackMoveDistance = value;
		else if (key == "Action.Attack2MoveDistance") g_PlayerActionTuning.Attack2MoveDistance = value;
		else if (key == "Action.Attack3MoveDistance") g_PlayerActionTuning.Attack3MoveDistance = value;
		else if (key == "Action.AttackRange") g_PlayerActionTuning.AttackRange = value;
		else if (key == "Action.AttackRadius") g_PlayerActionTuning.AttackRadius = value;
		else if (key == "Action.EnemyMaxHp") g_PlayerActionTuning.EnemyMaxHp = value;
		else if (key == "Action.HitSEVolume") g_PlayerActionTuning.HitSEVolume = value;
		else if (key == "Action.HitStopSec") g_PlayerActionTuning.HitStopSec = value;
		else if (key == "Action.CameraShakePower") g_PlayerActionTuning.CameraShakePower = value;
		else if (key == "Action.CameraShakeSec") g_PlayerActionTuning.CameraShakeSec = value;
		else if (key == "Light.DirectionX") g_LightTuning.Direction.x = value;
		else if (key == "Light.DirectionY") g_LightTuning.Direction.y = value;
		else if (key == "Light.DirectionZ") g_LightTuning.Direction.z = value;
		else if (key == "Light.DiffuseR") g_LightTuning.Diffuse.x = value;
		else if (key == "Light.DiffuseG") g_LightTuning.Diffuse.y = value;
		else if (key == "Light.DiffuseB") g_LightTuning.Diffuse.z = value;
		else if (key == "Light.AmbientR") g_LightTuning.Ambient.x = value;
		else if (key == "Light.AmbientG") g_LightTuning.Ambient.y = value;
		else if (key == "Light.AmbientB") g_LightTuning.Ambient.z = value;
		else if (key == "Light.ClearR") g_LightTuning.ClearColor.x = value;
		else if (key == "Light.ClearG") g_LightTuning.ClearColor.y = value;
		else if (key == "Light.ClearB") g_LightTuning.ClearColor.z = value;
		else if (key == "Camera.MouseSensitivity") g_CameraTuning.MouseSensitivity = value;
		else if (key == "Camera.Distance") g_CameraTuning.Distance = value;
		else if (key == "Camera.Height") g_CameraTuning.Height = value;
		else if (key == "Camera.FollowSpeed") g_CameraTuning.FollowSpeed = value;
		else if (key == "Camera.PositionSmoothTimeSec") g_CameraTuning.PositionSmoothTimeSec = value;
		else if (key == "Camera.YawSpeed") g_CameraTuning.YawSpeed = value;
		else if (key == "Camera.PitchSpeed") g_CameraTuning.PitchSpeed = value;
		else if (key == "Camera.StickYawSpeed") g_CameraTuning.StickYawSpeed = value;
		else if (key == "Camera.StickPitchSpeed") g_CameraTuning.StickPitchSpeed = value;
		else if (key == "Camera.MinPitchDeg") g_CameraTuning.MinPitchDeg = value;
		else if (key == "Camera.MaxPitchDeg") g_CameraTuning.MaxPitchDeg = value;
		else if (key == "Camera.CollisionRecoverySpeed") g_CameraTuning.CollisionRecoverySpeed = value;
		else if (key == "Camera.CollisionRadius") g_CameraTuning.CollisionRadius = value;
		else if (key == "Animation.IdleSpeed") g_AnimationTuning.IdleSpeed = value;
		// 旧キーはNormal値として読み、保存済みiniとの互換性を保つ。
		else if (key == "Animation.WalkSpeed") g_AnimationTuning.WalkSpeedNormal = value;
		else if (key == "Animation.RunSpeed") g_AnimationTuning.RunSpeedNormal = value;
		else if (key == "Animation.WalkSpeedMin") g_AnimationTuning.WalkSpeedMin = value;
		else if (key == "Animation.WalkSpeedNormal") g_AnimationTuning.WalkSpeedNormal = value;
		else if (key == "Animation.WalkSpeedMax") g_AnimationTuning.WalkSpeedMax = value;
		else if (key == "Animation.RunSpeedMin") g_AnimationTuning.RunSpeedMin = value;
		else if (key == "Animation.RunSpeedNormal") g_AnimationTuning.RunSpeedNormal = value;
		else if (key == "Animation.RunSpeedMax") g_AnimationTuning.RunSpeedMax = value;
		else if (key == "Animation.JumpSpeed") g_AnimationTuning.JumpSpeed = value;
		else if (key == "Animation.JumpPrepareSec") g_AnimationTuning.JumpPrepareSec = value;
		else if (key == "Animation.JumpTakeOffNormalizedTime") g_AnimationTuning.JumpPhase.AEnd = value;
		else if (key == "Animation.JumpLandingNormalizedTime") g_AnimationTuning.JumpPhase.BEnd = value;
		else if (key == "Animation.JumpLandingSec") g_AnimationTuning.JumpLandingSec = value;
		else if (key == "Animation.JumpBlendSec") g_AnimationTuning.JumpBlendSec = value;
		else if (key == "Animation.Attack1Speed") g_AnimationTuning.Attack1Speed = value;
		else if (key == "Animation.Attack1HoldStartNormalizedTime") g_AnimationTuning.Attack1HoldStartNormalizedTime = value;
		else if (key == "Animation.Attack1HoldEndNormalizedTime") g_AnimationTuning.Attack1HoldEndNormalizedTime = value;
		else if (key == "Animation.Attack1HoldPlaybackSpeed") g_AnimationTuning.Attack1HoldPlaybackSpeed = value;
		else if (key == "Animation.Attack1ActivePlaybackSpeed") g_AnimationTuning.Attack1ActivePlaybackSpeed = value;
		else if (key == "Animation.Attack2Speed") g_AnimationTuning.Attack2Speed = value;
		else if (key == "Animation.Attack3Speed") g_AnimationTuning.Attack3Speed = value;
		else if (key == "Animation.DodgeSpeed") g_AnimationTuning.DodgeSpeed = value;
		else if (key == "Animation.BlendSec") g_AnimationTuning.BlendSec = value;
		else if (key == "Animation.LocomotionBlendSec") g_AnimationTuning.LocomotionBlendSec = value;
		else if (key == "Animation.ActionEnterBlendSec") g_AnimationTuning.ActionEnterBlendSec = value;
		else if (key == "Animation.ActionExitBlendSec") g_AnimationTuning.ActionExitBlendSec = value;
		else if (key == "Animation.DodgeEnterBlendSec") g_AnimationTuning.DodgeEnterBlendSec = value;
		else if (key == "Animation.DodgeExitBlendSec") g_AnimationTuning.DodgeExitBlendSec = value;
		else if (key == "Animation.JumpExitBlendSec") g_AnimationTuning.JumpExitBlendSec = value;
		else if (key == "Animation.Attack1To2BlendSec") g_AnimationTuning.Attack1To2BlendSec = value;
		else if (key == "Animation.Attack2To3BlendSec") g_AnimationTuning.Attack2To3BlendSec = value;
		else if (key == "Animation.Attack2StartNormalizedTime") g_AnimationTuning.Attack2StartNormalizedTime = value;
		else if (key == "Animation.Attack3StartNormalizedTime") g_AnimationTuning.Attack3StartNormalizedTime = value;
	}

	// SaveToFile用の1行出力。キー名を固定することで、後から項目を増やしても古いファイルを読める。
	void WriteFloat(std::ostream& file, std::string_view key, float value)
	{
		file << key << '=' << value << '\n';
	}
	using TuningValues = std::vector<std::pair<std::string, float>>;

    bool ReadTuningValues(std::istream& input,TuningValues& values,bool allowEmpty=false){
        if(!input)return false;
        std::string line;
        while(std::getline(input,line)){
            if(line.starts_with("\xEF\xBB\xBF"))line.erase(0,3);
            const auto first=line.find_first_not_of(" \t\r");
            if(first==std::string::npos || line[first]=='#' || line[first]==';')continue;
            line.erase(0,first);
            const auto equal=line.find('=');
            if(line.empty() || line.front()=='#' || equal==std::string::npos)continue;
            std::istringstream stream(line.substr(equal+1));stream.imbue(std::locale::classic());
            float value=0;if(!(stream>>value) || !std::isfinite(value))return false;
            stream>>std::ws;
            if(!stream.eof() && stream.peek()!='#' && stream.peek()!=';')return false;
            std::string key=line.substr(0,equal);
            const auto last=key.find_last_not_of(" \t\r");if(last==std::string::npos)return false;
            key.resize(last+1);values.emplace_back(std::move(key),value);
        }
        return input.eof() && !input.bad() && (allowEmpty || !values.empty());
    }

	bool ReadTuningValues(const std::filesystem::path& path, TuningValues& values)
	{
		std::ifstream input(path);
		return ReadTuningValues(input, values);
	}

	void AssignModelPbrField(ModelPbrTuning& tuning, std::string_view key, float value)
	{
		for (const auto& field : ModelPbrFields)
			if (field.Key == key) tuning.*field.Member = std::clamp(value, field.Min, field.Max);
	}

	ModelPbrGroups ResolveModelPbrValues(const TuningValues& values)
	{
		ModelPbrTuning legacy;
		for (const auto& [key, value] : values)
			if (key.starts_with(LegacyModelPbrPrefix))
				AssignModelPbrField(legacy, std::string_view(key).substr(LegacyModelPbrPrefix.size()), value);

		ModelPbrGroups groups;
		groups.fill(legacy);
		for (const auto& [key, value] : values)
		{
			if (!key.starts_with(ModelPbrPrefix)) continue;
			const std::string_view suffix = std::string_view(key).substr(ModelPbrPrefix.size());
			const auto dot = suffix.find('.');
			if (dot == std::string_view::npos) continue;
			const auto target = std::find(ModelPbrTargetKeys.begin(), ModelPbrTargetKeys.end(), suffix.substr(0, dot));
			if (target != ModelPbrTargetKeys.end())
				AssignModelPbrField(groups[target - ModelPbrTargetKeys.begin()], suffix.substr(dot + 1), value);
		}
		return groups;
	}

	void WriteModelPbrValues(std::ostream& output)
	{
		for (std::size_t target = 0; target < ModelPbrTargetKeys.size(); ++target)
		{
			const std::string prefix = std::string(ModelPbrPrefix) + std::string(ModelPbrTargetKeys[target]) + '.';
			for (const auto& field : ModelPbrFields)
				WriteFloat(output, prefix + std::string(field.Key), g_ModelPbr[target].*field.Member);
		}
	}

	std::string MergeModelPbrText(std::string_view original, const std::string& settings)
	{
		struct Replacement { std::string Value; bool Written = false; };
		std::map<std::string, Replacement, std::less<>> replacements;
		std::istringstream newValues(settings);
		for (std::string line; std::getline(newValues, line);)
		{
			const auto equal = line.find('=');
			replacements.emplace(line.substr(0, equal), Replacement{line.substr(equal + 1)});
		}

		const std::string_view newline = original.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
		std::string merged;
		merged.reserve(original.size() + settings.size());
		if (original.starts_with("\xEF\xBB\xBF"))
		{
			merged += original.substr(0, 3);
			original.remove_prefix(3);
		}
		while (!original.empty())
		{
			const auto end = original.find('\n');
			const auto count = end == std::string_view::npos ? original.size() : end + 1;
			const std::string_view line = original.substr(0, count);
			original.remove_prefix(count);
			const auto equal = line.find('=');
			const auto nameStart = line.find_first_not_of(" \t");
			if (nameStart != std::string_view::npos && equal != std::string_view::npos && equal > nameStart)
			{
				const auto nameEnd = line.find_last_not_of(" \t", equal - 1);
				const auto replacement = replacements.find(line.substr(nameStart, nameEnd - nameStart + 1));
				if (replacement != replacements.end())
				{
					const auto valueStart = line.find_first_not_of(" \t", equal + 1);
					const auto valueEnd = line.find_first_of(" \t\r\n#;", valueStart);
					merged += line.substr(0, valueStart);
					merged += replacement->second.Value;
					if (valueEnd != std::string_view::npos) merged += line.substr(valueEnd);
					replacement->second.Written = true;
					continue;
				}
			}
			merged += line;
		}
		for (const auto& [key, replacement] : replacements)
		{
			if (replacement.Written) continue;
			if (!merged.empty() && merged.back() != '\n') merged += newline;
			merged += key + '=' + replacement.Value;
			merged += newline;
		}
		return merged;
	}

	void WriteAttackHitbox(
		std::ofstream& file,
		const char* attackName,
		const AttackHitboxTuning& hitbox)
	{
		const std::string prefix = std::string("AttackHitbox.") + attackName + ".";
		file << prefix << "WindowStart=" << hitbox.WindowStart << '\n';
		file << prefix << "WindowEnd=" << hitbox.WindowEnd << '\n';
		file << prefix << "Reach=" << hitbox.Reach << '\n';
		file << prefix << "Radius=" << hitbox.Radius << '\n';
		file << prefix << "ArcStartDeg=" << hitbox.ArcStartDeg << '\n';
		file << prefix << "ArcEndDeg=" << hitbox.ArcEndDeg << '\n';
		file << prefix << "HeightStart=" << hitbox.HeightStart << '\n';
		file << prefix << "HeightEnd=" << hitbox.HeightEnd << '\n';
		file << prefix << "RootForward=" << hitbox.RootForward << '\n';
		file << prefix << "RootHeight=" << hitbox.RootHeight << '\n';
	}

	void WriteEnemyAttackProfile(
		std::ofstream& file,
		const char* profileName,
		const EnemyAttackTuning& profile, const char* group = "EnemyAttackProfile.")
	{
		const std::string prefix = std::string(group) + profileName + ".";
		file << prefix << "Enabled=" << profile.Enabled << '\n';
		file << prefix << "BaseWeight=" << profile.BaseWeight << '\n';
		file << prefix << "MinStartDistance=" << profile.MinStartDistance << '\n';
		file << prefix << "MaxStartDistance=" << profile.MaxStartDistance << '\n';
		file << prefix << "WindupSec=" << profile.WindupSec << '\n';
		file << prefix << "ActiveSec=" << profile.ActiveSec << '\n';
		file << prefix << "RecoverySec=" << profile.RecoverySec << '\n';
		file << prefix << "Damage=" << profile.Damage << '\n';
		file << prefix << "Range=" << profile.Range << '\n';
		file << prefix << "LungeDistance=" << profile.LungeDistance << '\n';
		file << prefix << "AngleDeg=" << profile.AngleDeg << '\n';
		file << prefix << "HitWindowStart=" << profile.HitWindowStart << '\n';
		file << prefix << "HitWindowEnd=" << profile.HitWindowEnd << '\n';
		file << prefix << "DirectionLockRate=" << profile.DirectionLockRate << '\n';
		file << prefix << "CooldownSec=" << profile.CooldownSec << '\n';
	}

	void WriteAnimationPhase(
		std::ofstream& file,
		const char* phaseName,
		const AnimationPhaseTuning& phase)
	{
		const std::string prefix = std::string("AnimationPhase.") + phaseName + ".";
		file << prefix << "AEnd=" << phase.AEnd << '\n';
		file << prefix << "BEnd=" << phase.BEnd << '\n';
		file << prefix << "ASpeed=" << phase.ASpeed << '\n';
		file << prefix << "BSpeed=" << phase.BSpeed << '\n';
		file << prefix << "CSpeed=" << phase.CSpeed << '\n';
	}
}

void GameTuning::InitDefaults()
{
	// 構造体のデフォルト値へ戻す。Resetも同じ初期値を使う。
	g_PlayerTuning = PlayerTuning{};
	g_ModelPbr = {};
	g_LastModelPbrFileMessage.clear();
	g_PlayerActionTuning = PlayerActionTuning{};
    g_BossActionTuning = EnemyProfileFields::LegacyBoss(g_PlayerActionTuning);
	g_LightTuning = SceneLightTuning{};
	g_ShadowTuning = ShadowTuning{};
	g_TorchTuning = TorchTuning{};
	g_DungeonTorchTuning = DungeonTorchTuning{};
    g_BloodTuning = Blood::Tuning{};
	g_CameraTuning = CameraTuning{};
	g_ControllerTuning = ControllerTuning{};
	g_AudioTuning = AudioTuning{};
	g_TransitionTuning = SceneTransitionTuning{};
	g_BodyContactTuning = BodyContactTuning{};
	g_AnimationTuning = AnimationTuning{};
    g_TransitionTrims.clear();
    PlayerDefense::Settings()=PlayerDefense::Tuning{};WeaponContact::Settings()=WeaponContact::Tuning{};
    PlayerDefense::ParryCueSec()=PlayerDefense::DefaultParryCueSec;
    PlayerDefense::ParryBlendSec()=PlayerDefense::DefaultParryBlendSec;
    PlayerDefense::ParryRiseDelaySec()=PlayerDefense::DefaultParryRiseDelaySec;
    PlayerGrounding::Settings()=PlayerGrounding::Tuning{};
    SwordImpactShake::Settings() = SwordImpactShake::Tuning{};

	// ライト方向は長さ1で使うため、初期化時にも正規化しておく。
	g_LightTuning.Direction.Normalize();
	// 実行時調整機能は維持しつつ、通常起動ではポートフォリオ画面を隠さない。
	g_ShowOverlay = false;
#if defined(_DEBUG)
	// Opt-in local review launch; regular launches still start with F1 tools hidden.
	g_ShowOverlay = std::filesystem::exists("attack-polish-ui.enabled");
#endif
	g_LastFileMessage = "Tuning reset to defaults.";
}

void GameTuning::UpdateFromKeyboard()
{
#if defined(_DEBUG)
	// F1で表示を切り替え。画面を見たい時に邪魔にならないようにする。
	if (Input::IsDebugOverlayTogglePressed())
	{
		g_ShowOverlay = !g_ShowOverlay;
	}

	// ツールの数値入力欄に文字を入れている間は、同じキー入力でゲーム側の
	// ショートカット調整が走らないようにする。今後ツールを増やす時もここで守れる。
	if (DebugTuningOverlay::WantsKeyboardCapture())
	{
		return;
	}

	// Shiftを押しながらだと大きく変える。細かい調整と大まかな調整を両立する。
	const bool fastEdit = Input::GetKeyPress(VK_SHIFT);
	const float speedStep = fastEdit ? 0.10f : 0.02f;
	const float scaleStep = fastEdit ? 0.50f : 0.05f;
	const float jumpStep = fastEdit ? 1.0f : 0.1f;
	const float gravityStep = fastEdit ? 2.0f : 0.2f;
	const float angleStep = fastEdit ? 5.0f : 1.0f;
	const float lightStep = fastEdit ? 0.05f : 0.01f;

	// Playerの基本操作感をキーボードでも触れるようにする。
	// ImGuiが使えない状況でも最低限の調整ができる保険。
	if (Input::GetKeyPress(VK_OEM_4)) AddFloat(g_PlayerTuning.RunSpeed, -speedStep * 10.0f, 1.0f, 80.0f); // [
	if (Input::GetKeyPress(VK_OEM_6)) AddFloat(g_PlayerTuning.RunSpeed,  speedStep * 10.0f, 1.0f, 80.0f); // ]
	if (Input::GetKeyPress(VK_OEM_1)) AddFloat(g_PlayerTuning.ModelScale, -scaleStep, 0.1f, 30.0f); // ;
	if (Input::GetKeyPress(VK_OEM_7)) AddFloat(g_PlayerTuning.ModelScale,  scaleStep, 0.1f, 30.0f); // '
	if (Input::GetKeyPress(VK_OEM_COMMA)) AddFloat(g_PlayerTuning.JumpPower, -jumpStep, 1.0f, 40.0f); // ,
	if (Input::GetKeyPress(VK_OEM_PERIOD)) AddFloat(g_PlayerTuning.JumpPower,  jumpStep, 1.0f, 40.0f); // .
	if (Input::GetKeyPress(VK_OEM_MINUS)) AddFloat(g_PlayerTuning.Gravity, -gravityStep, 1.0f, 100.0f); // -
	if (Input::GetKeyPress(VK_OEM_PLUS)) AddFloat(g_PlayerTuning.Gravity,  gravityStep, 1.0f, 100.0f); // =
	if (Input::GetKeyPress(VK_5)) AddFloat(g_PlayerTuning.ModelPitchOffsetDeg, -angleStep, -180.0f, 180.0f);
	if (Input::GetKeyPress(VK_6)) AddFloat(g_PlayerTuning.ModelPitchOffsetDeg,  angleStep, -180.0f, 180.0f);
	if (Input::GetKeyPress(VK_7)) AddFloat(g_PlayerTuning.ModelYawOffsetDeg, -angleStep, -180.0f, 180.0f);
	if (Input::GetKeyPress(VK_8)) AddFloat(g_PlayerTuning.ModelYawOffsetDeg,  angleStep, -180.0f, 180.0f);

	// ライトは暗い雰囲気の画作りを詰めるため、環境光と拡散光をすぐ触れるようにする。
	if (Input::GetKeyPress(VK_1)) AddFloat(g_LightTuning.Ambient.x, -lightStep, 0.0f, 1.0f);
	if (Input::GetKeyPress(VK_2)) AddFloat(g_LightTuning.Ambient.x,  lightStep, 0.0f, 1.0f);
	if (Input::GetKeyPress(VK_3)) AddFloat(g_LightTuning.Diffuse.x, -lightStep, 0.0f, 3.0f);
	if (Input::GetKeyPress(VK_4)) AddFloat(g_LightTuning.Diffuse.x,  lightStep, 0.0f, 3.0f);
#endif
}

PlayerTuning& GameTuning::Player()
{
	// PlayerとDebugTuningOverlayの両方が同じ値を見るため、参照で返す。
	return g_PlayerTuning;
}

ModelPbrTuning& GameTuning::ModelPbr(ModelPbrTarget target)
{
	return g_ModelPbr[static_cast<std::size_t>(target)];
}

PlayerActionTuning& GameTuning::Action()
{
	// Playerのスタミナ処理とDebugTuningOverlayの両方が同じ値を見るため、参照で返す。
	return g_PlayerActionTuning;
}

PlayerActionTuning& GameTuning::Enemy(bool boss)
{ return boss ? g_BossActionTuning : g_PlayerActionTuning; }

SceneLightTuning& GameTuning::Light()
{
	// SceneLighting::Applyがここを読んでRendererへ渡す。
	return g_LightTuning;
}

ShadowTuning& GameTuning::Shadow()
{
	return g_ShadowTuning;
}

Blood::Tuning& GameTuning::BloodImpact() { return g_BloodTuning; }

TorchTuning& GameTuning::Torch()
{
	return g_TorchTuning;
}

DungeonTorchTuning& GameTuning::DungeonTorch()
{
    return g_DungeonTorchTuning;
}

CameraTuning& GameTuning::Camera()
{
	// Camera::Updateがここを読んでマウス感度を即反映する。
	return g_CameraTuning;
}

ControllerTuning& GameTuning::Controller()
{
	return g_ControllerTuning;
}

BodyContactTuning& GameTuning::BodyContact() { return g_BodyContactTuning; }

SceneTransitionTuning& GameTuning::Transition() { return g_TransitionTuning; }

AudioTuning& GameTuning::Audio()
{
	return g_AudioTuning;
}

AnimationTuning& GameTuning::Animation()
{
	// アニメーション本実装前でも、速度調整UIと保存機能を先に動かせるよう参照で返す。
	return g_AnimationTuning;
}

const AnimationTransition::Trim* GameTuning::FindTransitionTrim(std::string_view from,std::string_view to)
{
    const auto entry=FindTransitionTrimEntry(from,to);
    return entry==g_TransitionTrims.end()?nullptr:&entry->Value;
}

bool GameTuning::SetTransitionTrim(std::string_view from,std::string_view to,AnimationTransition::Trim trim)
{
    const auto valid=[](float value){return std::isfinite(value) && value>=0.f && value<=1.f;};
    if(!AnimationTransition::SupportsGameplayTrim(from,to) || !valid(trim.SourceEnd) || !valid(trim.TargetStart))
        return false;
    const auto entry=FindTransitionTrimEntry(from,to);
    if(entry!=g_TransitionTrims.end())entry->Value=trim;
    else g_TransitionTrims.push_back({std::string(from),std::string(to),trim});
    return true;
}

bool GameTuning::RemoveTransitionTrim(std::string_view from,std::string_view to)
{
    const auto entry=FindTransitionTrimEntry(from,to);
    if(entry==g_TransitionTrims.end())return false;
    g_TransitionTrims.erase(entry);
    return true;
}

bool GameTuning::SaveToFile()
{return SaveToFile(ResolveTuningFilePath());}

bool GameTuning::SaveToFile(const std::filesystem::path& tuningFilePath)
{
	try
	{
		std::filesystem::create_directories(tuningFilePath.parent_path());
        auto temporary=tuningFilePath;temporary+=L".tmp."+std::to_wstring(GetCurrentProcessId());
		std::ofstream file(temporary, std::ios::trunc);
        file.imbue(std::locale::classic());file<<std::setprecision(9);
		if (!file)
		{
			g_LastFileMessage = "Save failed: file open error: " + GetResolvedTuningFilePathText();
			return false;
		}

				WriteFloat(file, "AttackResponse.Attack1.StartupRate", g_PlayerActionTuning.Response[0].StartupRate);
		WriteFloat(file, "AttackResponse.Attack1.SwingRate", g_PlayerActionTuning.Response[0].SwingRate);
		WriteFloat(file, "AttackResponse.Attack1.RecoveryRate", g_PlayerActionTuning.Response[0].RecoveryRate);
		WriteFloat(file, "AttackResponse.Attack1.InputBufferSec", g_PlayerActionTuning.Response[0].InputBufferSec);
        WriteFloat(file,"AttackResponse.Attack1.ComboBufferSec",g_PlayerActionTuning.Response[0].ComboBufferSec);
		WriteFloat(file, "AttackResponse.Attack1.ComboRecoveryOpen", g_PlayerActionTuning.Response[0].ComboRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack1.DodgeRecoveryOpen", g_PlayerActionTuning.Response[0].DodgeRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack1.MoveRecoveryOpen", g_PlayerActionTuning.Response[0].MoveRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack1.HitStopScale", g_PlayerActionTuning.Response[0].HitStopScale);
		WriteFloat(file, "AttackResponse.Attack1.CameraShakeScale", g_PlayerActionTuning.Response[0].CameraShakeScale);
		WriteFloat(file, "AttackResponse.Attack1.ForwardAssist", g_PlayerActionTuning.Response[0].ForwardAssist);
		WriteFloat(file, "AttackResponse.Attack1.TurnAssistDeg", g_PlayerActionTuning.Response[0].TurnAssistDeg);
		WriteFloat(file, "AttackResponse.Attack1.DirectionSteerEndRate", g_PlayerActionTuning.Response[0].DirectionSteerEndRate);
		WriteFloat(file, "AttackResponse.Attack2.StartupRate", g_PlayerActionTuning.Response[1].StartupRate);
		WriteFloat(file, "AttackResponse.Attack2.SwingRate", g_PlayerActionTuning.Response[1].SwingRate);
		WriteFloat(file, "AttackResponse.Attack2.RecoveryRate", g_PlayerActionTuning.Response[1].RecoveryRate);
		WriteFloat(file, "AttackResponse.Attack2.InputBufferSec", g_PlayerActionTuning.Response[1].InputBufferSec);
        WriteFloat(file,"AttackResponse.Attack2.ComboBufferSec",g_PlayerActionTuning.Response[1].ComboBufferSec);
		WriteFloat(file, "AttackResponse.Attack2.ComboRecoveryOpen", g_PlayerActionTuning.Response[1].ComboRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack2.DodgeRecoveryOpen", g_PlayerActionTuning.Response[1].DodgeRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack2.MoveRecoveryOpen", g_PlayerActionTuning.Response[1].MoveRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack2.HitStopScale", g_PlayerActionTuning.Response[1].HitStopScale);
		WriteFloat(file, "AttackResponse.Attack2.CameraShakeScale", g_PlayerActionTuning.Response[1].CameraShakeScale);
		WriteFloat(file, "AttackResponse.Attack2.ForwardAssist", g_PlayerActionTuning.Response[1].ForwardAssist);
		WriteFloat(file, "AttackResponse.Attack2.TurnAssistDeg", g_PlayerActionTuning.Response[1].TurnAssistDeg);
		WriteFloat(file, "AttackResponse.Attack2.DirectionSteerEndRate", g_PlayerActionTuning.Response[1].DirectionSteerEndRate);
		WriteFloat(file, "AttackResponse.Attack3.StartupRate", g_PlayerActionTuning.Response[2].StartupRate);
		WriteFloat(file, "AttackResponse.Attack3.SwingRate", g_PlayerActionTuning.Response[2].SwingRate);
		WriteFloat(file, "AttackResponse.Attack3.RecoveryRate", g_PlayerActionTuning.Response[2].RecoveryRate);
		WriteFloat(file, "AttackResponse.Attack3.InputBufferSec", g_PlayerActionTuning.Response[2].InputBufferSec);
        WriteFloat(file,"AttackResponse.Attack3.ComboBufferSec",g_PlayerActionTuning.Response[2].ComboBufferSec);
		WriteFloat(file, "AttackResponse.Attack3.ComboRecoveryOpen", g_PlayerActionTuning.Response[2].ComboRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack3.DodgeRecoveryOpen", g_PlayerActionTuning.Response[2].DodgeRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack3.MoveRecoveryOpen", g_PlayerActionTuning.Response[2].MoveRecoveryOpen);
		WriteFloat(file, "AttackResponse.Attack3.HitStopScale", g_PlayerActionTuning.Response[2].HitStopScale);
		WriteFloat(file, "AttackResponse.Attack3.CameraShakeScale", g_PlayerActionTuning.Response[2].CameraShakeScale);
		WriteFloat(file, "AttackResponse.Attack3.ForwardAssist", g_PlayerActionTuning.Response[2].ForwardAssist);
		WriteFloat(file, "AttackResponse.Attack3.TurnAssistDeg", g_PlayerActionTuning.Response[2].TurnAssistDeg);
		WriteFloat(file, "AttackResponse.Attack3.DirectionSteerEndRate", g_PlayerActionTuning.Response[2].DirectionSteerEndRate);
		WriteFloat(file, "AttackResponse.Charge.StartupRate", g_PlayerActionTuning.Response[3].StartupRate);
		WriteFloat(file, "AttackResponse.Charge.SwingRate", g_PlayerActionTuning.Response[3].SwingRate);
		WriteFloat(file, "AttackResponse.Charge.RecoveryRate", g_PlayerActionTuning.Response[3].RecoveryRate);
		WriteFloat(file, "AttackResponse.Charge.InputBufferSec", g_PlayerActionTuning.Response[3].InputBufferSec);
        WriteFloat(file,"AttackResponse.Charge.ComboBufferSec",g_PlayerActionTuning.Response[3].ComboBufferSec);
		WriteFloat(file, "AttackResponse.Charge.ComboRecoveryOpen", g_PlayerActionTuning.Response[3].ComboRecoveryOpen);
		WriteFloat(file, "AttackResponse.Charge.DodgeRecoveryOpen", g_PlayerActionTuning.Response[3].DodgeRecoveryOpen);
		WriteFloat(file, "AttackResponse.Charge.MoveRecoveryOpen", g_PlayerActionTuning.Response[3].MoveRecoveryOpen);
		WriteFloat(file, "AttackResponse.Charge.HitStopScale", g_PlayerActionTuning.Response[3].HitStopScale);
		WriteFloat(file, "AttackResponse.Charge.CameraShakeScale", g_PlayerActionTuning.Response[3].CameraShakeScale);
		WriteFloat(file, "AttackResponse.Charge.ForwardAssist", g_PlayerActionTuning.Response[3].ForwardAssist);
		WriteFloat(file, "AttackResponse.Charge.TurnAssistDeg", g_PlayerActionTuning.Response[3].TurnAssistDeg);
		WriteFloat(file, "AttackResponse.Charge.DirectionSteerEndRate", g_PlayerActionTuning.Response[3].DirectionSteerEndRate);
		WriteFloat(file, "AttackResponse.IdleAttackBlendSec", g_PlayerActionTuning.IdleAttackBlendSec);
		WriteFloat(file, "AttackResponse.WalkAttackBlendSec", g_PlayerActionTuning.WalkAttackBlendSec);
		WriteFloat(file, "AttackResponse.RunAttackBlendSec", g_PlayerActionTuning.RunAttackBlendSec);
		WriteFloat(file, "AttackResponse.AttackIdleBlendSec", g_PlayerActionTuning.AttackIdleBlendSec);
		WriteFloat(file, "AttackResponse.AttackDodgeBlendSec", g_PlayerActionTuning.AttackDodgeBlendSec);
		WriteFloat(file, "Player.MoveSpeed", g_PlayerTuning.MoveSpeed);
		WriteFloat(file, "BodyContact.PlayerRadius", g_BodyContactTuning.PlayerRadius);
		WriteFloat(file, "BodyContact.EnemyRadius", g_BodyContactTuning.EnemyRadius);
		WriteFloat(file, "BodyContact.Height", g_BodyContactTuning.Height);
		WriteFloat(file, "Transition.Enabled", g_TransitionTuning.Enabled);
		WriteFloat(file, "Transition.FadeOutSeconds", g_TransitionTuning.FadeOutSeconds);
		WriteFloat(file, "Transition.FadeInSeconds", g_TransitionTuning.FadeInSeconds);
		WriteFloat(file, "Audio.BgmVolume", g_AudioTuning.BgmVolume);
		WriteFloat(file, "Audio.PlayerAttackSeVolume", g_AudioTuning.PlayerAttackSeVolume);
		WriteFloat(file, "Audio.EnemyAttackSeVolume", g_AudioTuning.EnemyAttackSeVolume);
		WriteFloat(file, "Audio.AttackSePitch", g_AudioTuning.AttackSePitch);
		WriteFloat(file, "Audio.DodgeSeVolume", g_AudioTuning.DodgeSeVolume);
		WriteFloat(file, "Audio.DodgeSePitch", g_AudioTuning.DodgeSePitch);
		WriteFloat(file, "Audio.DodgeSeNormalizedTime", g_AudioTuning.DodgeSeNormalizedTime);
        WriteFloat(file,"Blood.Enabled",g_BloodTuning.Enabled);
        WriteFloat(file,"Blood.Amount",g_BloodTuning.Amount);
        WriteFloat(file,"Blood.Speed",g_BloodTuning.Speed);
        WriteFloat(file,"Blood.Spread",g_BloodTuning.Spread);
        WriteFloat(file,"Blood.DropSize",g_BloodTuning.DropSize);
        WriteFloat(file,"Blood.ChargedAmount",g_BloodTuning.ChargedAmount);
        WriteFloat(file,"Blood.ChargedSpeed",g_BloodTuning.ChargedSpeed);
        WriteFloat(file,"Blood.ChargedSpread",g_BloodTuning.ChargedSpread);
        WriteFloat(file,"Blood.StainSize",g_BloodTuning.StainSize);
        WriteFloat(file,"Blood.StainOpacity",g_BloodTuning.StainOpacity);
        WriteFloat(file,"Blood.StainLife",g_BloodTuning.StainLife);
        WriteFloat(file,"Blood.Gravity",g_BloodTuning.Gravity);
        WriteFloat(file,"Blood.Drag",g_BloodTuning.Drag);
        WriteFloat(file,"Blood.Radius",g_BloodTuning.Radius);
        WriteFloat(file,"Blood.MaxDrops",g_BloodTuning.MaxDrops);
        WriteFloat(file,"Blood.MaxStains",g_BloodTuning.MaxStains);
        WriteFloat(file,"Blood.DebugDraw",g_BloodTuning.DebugDraw);
        WriteFloat(file,"Blood.BodyEnabled",g_BloodTuning.BodyEnabled);
        WriteFloat(file,"Blood.BodySize",g_BloodTuning.BodySize);
        WriteFloat(file,"Blood.BodyOpacity",g_BloodTuning.BodyOpacity);
        WriteFloat(file,"Blood.BodyDropAmount",g_BloodTuning.BodyDropAmount);
        WriteFloat(file,"Blood.BodyLife",g_BloodTuning.BodyLife);
        WriteFloat(file,"Blood.DeathAmount",g_BloodTuning.DeathAmount);
        WriteFloat(file,"Blood.DeathSpeed",g_BloodTuning.DeathSpeed);
        WriteFloat(file,"Blood.HitDelaySec",g_BloodTuning.HitDelaySec);
        WriteFloat(file,"Blood.DeathDelaySec",g_BloodTuning.DeathDelaySec);
        WriteFloat(file,"Blood.DropLifeScale",g_BloodTuning.DropLifeScale);
        WriteFloat(file,"Blood.WetRoughness",g_BloodTuning.WetRoughness);
        WriteFloat(file,"Blood.DryRoughness",g_BloodTuning.DryRoughness);
        WriteFloat(file,"Blood.NormalFollow",g_BloodTuning.NormalFollow);
        WriteFloat(file,"Blood.SurfaceBulge",g_BloodTuning.SurfaceBulge);
        WriteFloat(file,"Blood.DrySeconds",g_BloodTuning.DrySeconds);
		WriteFloat(file, "Torch.HeightOffset", g_TorchTuning.TorchHeightOffset);
		WriteFloat(file, "Torch.SpringCoefficient", g_TorchTuning.SpringCoefficient);
		WriteFloat(file, "Torch.Damping", g_TorchTuning.Damping);
		WriteFloat(file, "Torch.UpwardForce", g_TorchTuning.UpwardForce);
		WriteFloat(file, "Torch.NaturalNoiseStrength", g_TorchTuning.NaturalNoiseStrength);
		WriteFloat(file, "Torch.NoiseFrequency", g_TorchTuning.NoiseFrequency);
		WriteFloat(file, "Torch.PlayerWindPower", g_TorchTuning.PlayerWindPower);
		WriteFloat(file, "Torch.WalkWindMultiplier", g_TorchTuning.WalkWindMultiplier);
		WriteFloat(file, "Torch.RunWindMultiplier", g_TorchTuning.RunWindMultiplier);
		WriteFloat(file, "Torch.DodgeWindMultiplier", g_TorchTuning.DodgeWindMultiplier);
		WriteFloat(file, "Torch.InfluenceRadius", g_TorchTuning.InfluenceRadius);
		WriteFloat(file, "Torch.FlameWidth", g_TorchTuning.FlameWidth);
		WriteFloat(file, "Torch.FlameHeight", g_TorchTuning.FlameHeight);
		WriteFloat(file, "Torch.EmissiveIntensity", g_TorchTuning.EmissiveIntensity);
		WriteFloat(file, "Torch.BloomEnabled", g_TorchTuning.BloomEnabled);
		WriteFloat(file, "Torch.BloomThreshold", g_TorchTuning.BloomThreshold);
		WriteFloat(file, "Torch.BloomIntensity", g_TorchTuning.BloomIntensity);
		WriteFloat(file, "Torch.BlurRadius", g_TorchTuning.BlurRadius);
		WriteFloat(file, "Torch.LightIntensity", g_TorchTuning.LightIntensity);
		WriteFloat(file, "Torch.LightRadius", g_TorchTuning.LightRadius);
		WriteFloat(file, "Torch.FlickerStrength", g_TorchTuning.FlickerStrength);
		WriteFloat(file, "Torch.FlickerSpeed", g_TorchTuning.FlickerSpeed);
		WriteFloat(file, "Torch.ParticleAmount", g_TorchTuning.ParticleAmount);
		WriteFloat(file, "Torch.DebugDraw", g_TorchTuning.DebugDraw);
		WriteFloat(file, "Torch.FluidEnabled", g_TorchTuning.FluidEnabled);
		WriteFloat(file, "Torch.FluidResolution", g_TorchTuning.FluidResolution);
		WriteFloat(file, "Torch.FluidHz", g_TorchTuning.FluidHz);
		WriteFloat(file, "Torch.FluidPressureIterations", g_TorchTuning.FluidPressureIterations);
		WriteFloat(file, "Torch.FluidDensitySource", g_TorchTuning.FluidDensitySource);
		WriteFloat(file, "Torch.FluidTemperatureSource", g_TorchTuning.FluidTemperatureSource);
		WriteFloat(file, "Torch.FluidBuoyancy", g_TorchTuning.FluidBuoyancy);
		WriteFloat(file, "Torch.FluidUpwardSpeed", g_TorchTuning.FluidUpwardSpeed);
		WriteFloat(file, "Torch.FluidVorticity", g_TorchTuning.FluidVorticity);
		WriteFloat(file, "Torch.FluidDensityDecay", g_TorchTuning.FluidDensityDecay);
		WriteFloat(file, "Torch.FluidTemperatureDecay", g_TorchTuning.FluidTemperatureDecay);
		WriteFloat(file, "Torch.FluidMix", g_TorchTuning.FluidMix);
		WriteFloat(file, "DungeonTorch.MountAlong", g_DungeonTorchTuning.MountOffset.x);
		WriteFloat(file, "DungeonTorch.MountHeight", g_DungeonTorchTuning.MountOffset.y);
		WriteFloat(file, "DungeonTorch.MountDepth", g_DungeonTorchTuning.MountOffset.z);
		WriteFloat(file, "DungeonTorch.PitchDeg", g_DungeonTorchTuning.MountRotationDeg.x);
		WriteFloat(file, "DungeonTorch.YawDeg", g_DungeonTorchTuning.MountRotationDeg.y);
		WriteFloat(file, "DungeonTorch.RollDeg", g_DungeonTorchTuning.MountRotationDeg.z);
		WriteFloat(file, "DungeonTorch.LightRed", g_DungeonTorchTuning.LightColor.x);
		WriteFloat(file, "DungeonTorch.LightGreen", g_DungeonTorchTuning.LightColor.y);
		WriteFloat(file, "DungeonTorch.LightBlue", g_DungeonTorchTuning.LightColor.z);
		WriteFloat(file, "DungeonTorch.LightIntensity", g_DungeonTorchTuning.LightIntensity);
		WriteFloat(file, "DungeonTorch.LightRange", g_DungeonTorchTuning.LightRange);
		WriteFloat(file, "Player.WalkSpeed", g_PlayerTuning.WalkSpeed);
		WriteFloat(file, "Player.RunSpeed", g_PlayerTuning.RunSpeed);
		WriteFloat(file, "Player.WalkAcceleration", g_PlayerTuning.WalkAcceleration);
		WriteFloat(file, "Player.RunAcceleration", g_PlayerTuning.RunAcceleration);
		WriteFloat(file, "Player.WalkDeceleration", g_PlayerTuning.WalkDeceleration);
		WriteFloat(file, "Player.RunDeceleration", g_PlayerTuning.RunDeceleration);
		WriteFloat(file, "Player.StartInitialAccelerationScale", g_PlayerTuning.StartInitialAccelerationScale);
		WriteFloat(file, "Player.StartHighSpeedAccelerationScale", g_PlayerTuning.StartHighSpeedAccelerationScale);
		WriteFloat(file, "Player.StopHighSpeedDecelerationScale", g_PlayerTuning.StopHighSpeedDecelerationScale);
		WriteFloat(file, "Player.StopLowSpeedDecelerationScale", g_PlayerTuning.StopLowSpeedDecelerationScale);
		WriteFloat(file, "Player.RunAnimationEnterSpeedRatio", g_PlayerTuning.RunAnimationEnterSpeedRatio);
		WriteFloat(file, "Player.RunAnimationExitSpeedRatio", g_PlayerTuning.RunAnimationExitSpeedRatio);
		WriteFloat(file, "Player.StopSpeedThreshold", g_PlayerTuning.StopSpeedThreshold);
		WriteFloat(file, "Player.GroundRayStartHeight", g_PlayerTuning.GroundRayStartHeight);
		WriteFloat(file, "Player.GroundRayLength", g_PlayerTuning.GroundRayLength);
		WriteFloat(file, "Player.GroundFollowSpeed", g_PlayerTuning.GroundFollowSpeed);
		WriteFloat(file, "Player.TurnSpeed", g_PlayerTuning.TurnSpeed);
		WriteFloat(file, "Player.TurnSpeedIdle", g_PlayerTuning.TurnSpeedIdle);
		WriteFloat(file, "Player.TurnSpeedWalk", g_PlayerTuning.TurnSpeedWalk);
		WriteFloat(file, "Player.TurnSpeedRun", g_PlayerTuning.TurnSpeedRun);
		WriteFloat(file, "Player.MoveDirectionFollowRate", g_PlayerTuning.MoveDirectionFollowRate);
		WriteFloat(file, "Player.MoveFacingTurnSpeed", g_PlayerTuning.MoveFacingTurnSpeed);
		WriteFloat(file, "Player.AttackFacingTurnSpeed", g_PlayerTuning.AttackFacingTurnSpeed);
		WriteFloat(file, "Player.DirectionChangeInertia", g_PlayerTuning.DirectionChangeInertia);
		WriteFloat(file, "Player.DirectionChangeDecelerationScale", g_PlayerTuning.DirectionChangeDecelerationScale);
		WriteFloat(file, "Player.RunCurveTurnResponsiveness", g_PlayerTuning.RunCurveTurnResponsiveness);
		WriteFloat(file, "Player.ReverseTurnEnterAngleDeg", g_PlayerTuning.ReverseTurnEnterAngleDeg);
		WriteFloat(file, "Player.ReverseTurnExitAngleDeg", g_PlayerTuning.ReverseTurnExitAngleDeg);
		WriteFloat(file, "Player.ReverseTurnDecelerationScale", g_PlayerTuning.ReverseTurnDecelerationScale);
		WriteFloat(file, "Player.ReverseTurnReleaseSpeedRatio", g_PlayerTuning.ReverseTurnReleaseSpeedRatio);
		WriteFloat(file, "Player.ReverseTurnSpeedScale", g_PlayerTuning.ReverseTurnSpeedScale);
		WriteFloat(file, "Player.ModelScale", g_PlayerTuning.ModelScale);
		WriteFloat(file, "Player.AnimatedModelScale", g_PlayerTuning.AnimatedModelScale);
		WriteFloat(file, "Player.UseTemporaryPlayerModel", g_PlayerTuning.UseTemporaryPlayerModel);
        WriteFloat(file, "Player.UseMainMotionSet", g_PlayerTuning.UseMainMotionSet);
        WriteFloat(file, "Player.UseMainTurnMotions", g_PlayerTuning.UseMainTurnMotions);
		WriteFloat(file, "Player.ShowSwordModel", g_PlayerTuning.ShowSwordModel);
		WriteFloat(file, "Player.UseAnimatedModel", g_PlayerTuning.UseAnimatedModel);
		WriteModelPbrValues(file);
		WriteFloat(file, "Player.SkinningMatrixMode", g_PlayerTuning.SkinningMatrixMode);
		WriteFloat(file, "Player.JumpPower", g_PlayerTuning.JumpPower);
		WriteFloat(file, "Player.Gravity", g_PlayerTuning.Gravity);
		WriteFloat(file, "Player.ModelPitchOffsetDeg", g_PlayerTuning.ModelPitchOffsetDeg);
		WriteFloat(file, "Player.ModelYawOffsetDeg", g_PlayerTuning.ModelYawOffsetDeg);
		WriteFloat(file, "Player.ModelRollOffsetDeg", g_PlayerTuning.ModelRollOffsetDeg);
		WriteFloat(file, "Player.AnimatedModelPitchOffsetDeg", g_PlayerTuning.AnimatedModelPitchOffsetDeg);
		WriteFloat(file, "Player.AnimatedModelYawOffsetDeg", g_PlayerTuning.AnimatedModelYawOffsetDeg);
		WriteFloat(file, "Player.AnimatedModelRollOffsetDeg", g_PlayerTuning.AnimatedModelRollOffsetDeg);
		WriteFloat(file, "Player.TargetAcquireDistance", g_PlayerTuning.TargetAcquireDistance);
		WriteFloat(file, "Player.TargetBreakDistance", g_PlayerTuning.TargetBreakDistance);
		WriteFloat(file, "Player.TargetAcquireAngleDeg", g_PlayerTuning.TargetAcquireAngleDeg);
		WriteFloat(file, "Player.TargetFacingSpeed", g_PlayerTuning.TargetFacingSpeed);
		WriteFloat(file, "Player.LockOnMaxHeightDifference", g_PlayerTuning.LockOnMaxHeightDifference);
		WriteFloat(file, "Player.LockOnRayOriginHeight", g_PlayerTuning.LockOnRayOriginHeight);
		WriteFloat(file, "Player.LockOnOcclusionGraceTime", g_PlayerTuning.LockOnOcclusionGraceTime);
		WriteFloat(file, "Player.LockOnRayTargetHeight", g_PlayerTuning.LockOnRayTargetHeight);
		WriteFloat(file, "Player.EnemyHPDisplayDistance", g_PlayerTuning.EnemyHPDisplayDistance);
		WriteFloat(file, "Player.EnemyHPHideDistance", g_PlayerTuning.EnemyHPHideDistance);
		WriteFloat(file, "Player.EnemyHPBarHeight", g_PlayerTuning.EnemyHPBarHeight);
		WriteFloat(file, "Player.EnemyHPBarScale", g_PlayerTuning.EnemyHPBarScale);
		WriteFloat(file, "Action.MaxHp", g_PlayerActionTuning.MaxHp);
		WriteFloat(file, "Action.MaxStamina", g_PlayerActionTuning.MaxStamina);
		WriteFloat(file, "Action.AttackStaminaCost", g_PlayerActionTuning.AttackStaminaCost);
		WriteFloat(file, "Action.DodgeStaminaCost", g_PlayerActionTuning.DodgeStaminaCost);
		WriteFloat(file, "Action.DodgeDistance", g_PlayerActionTuning.DodgeDistance);
		WriteFloat(file, "Action.StaminaRegenDelaySec", g_PlayerActionTuning.StaminaRegenDelaySec);
		WriteFloat(file, "Action.StaminaRegenFullSec", g_PlayerActionTuning.StaminaRegenFullSec);
		WriteFloat(file, "Action.AttackAnticipationSec", g_PlayerActionTuning.AttackAnticipationSec);
		WriteFloat(file, "Action.Attack1HoldSec", g_PlayerActionTuning.Attack1HoldSec);
		WriteFloat(file, "Action.Attack1WindupSec", g_PlayerActionTuning.Attack1WindupSec);
		WriteFloat(file, "Action.Attack1RaiseSec", g_PlayerActionTuning.Attack1RaiseSec);
		WriteFloat(file, "Action.Attack1ChargeSec", g_PlayerActionTuning.Attack1ChargeSec);
		WriteFloat(file, "Action.Attack1ChargeThresholdSec", g_PlayerActionTuning.Attack1ChargeThresholdSec);
		WriteFloat(file, "Action.ChargedAttackStaminaCost", g_PlayerActionTuning.ChargedAttackStaminaCost);
		WriteFloat(file, "Action.ChargedDamageMultiplier", g_PlayerActionTuning.ChargedDamageMultiplier);
		WriteFloat(file, "Action.ChargedKnockbackMultiplier", g_PlayerActionTuning.ChargedKnockbackMultiplier);
		WriteFloat(file, "Action.ChargedHitStopMultiplier", g_PlayerActionTuning.ChargedHitStopMultiplier);
		WriteFloat(file, "Action.ChargedMoveMultiplier", g_PlayerActionTuning.ChargedMoveMultiplier);
		WriteFloat(file, "Action.FullChargeEffectDurationSec", g_PlayerActionTuning.FullChargeEffectDurationSec);
		WriteFloat(file, "Action.FullChargeEffectDelaySec", g_PlayerActionTuning.FullChargeEffectDelaySec);
		WriteFloat(file, "Action.FullChargeEffectScale", g_PlayerActionTuning.FullChargeEffectScale);
		WriteFloat(file, "Action.Attack1FullChargeLoopRangeNormalized", g_PlayerActionTuning.Attack1FullChargeLoopRangeNormalized);
		WriteFloat(file, "Action.Attack1FullChargeLoopHz", g_PlayerActionTuning.Attack1FullChargeLoopHz);
		WriteFloat(file, "Action.Attack1ReverseArcDirection", g_PlayerActionTuning.Attack1ReverseArcDirection);
		WriteFloat(file, "Action.AttackActiveSec", g_PlayerActionTuning.AttackActiveSec);
		WriteFloat(file, "Action.AttackRecoverySec", g_PlayerActionTuning.AttackRecoverySec);
		WriteFloat(file, "Action.Attack2AnticipationSec", g_PlayerActionTuning.Attack2AnticipationSec);
		WriteFloat(file, "Action.Attack2ActiveSec", g_PlayerActionTuning.Attack2ActiveSec);
		WriteFloat(file, "Action.Attack2RecoverySec", g_PlayerActionTuning.Attack2RecoverySec);
		WriteFloat(file, "Action.Attack3AnticipationSec", g_PlayerActionTuning.Attack3AnticipationSec);
		WriteFloat(file, "Action.Attack3ActiveSec", g_PlayerActionTuning.Attack3ActiveSec);
		WriteFloat(file, "Action.Attack3RecoverySec", g_PlayerActionTuning.Attack3RecoverySec);
		WriteAttackHitbox(file, "Attack1", g_PlayerActionTuning.Attack1Hitbox);
		WriteAttackHitbox(file, "Attack2", g_PlayerActionTuning.Attack2Hitbox);
		WriteAttackHitbox(file, "Attack3", g_PlayerActionTuning.Attack3Hitbox);
		WriteFloat(file, "Action.EnemyHitSphereRadius", g_PlayerActionTuning.EnemyHitSphereRadius);
		WriteFloat(file, "Action.EnemyHitSphereHeight", g_PlayerActionTuning.EnemyHitSphereHeight);
		WriteFloat(file, "Action.ComboInputStartRate", g_PlayerActionTuning.ComboInputStartRate);
		WriteFloat(file, "Action.ComboInputEndRate", g_PlayerActionTuning.ComboInputEndRate);
		WriteFloat(file, "Action.Combo1TransitionRate", g_PlayerActionTuning.Combo1TransitionRate);
		WriteFloat(file, "Action.Combo2InputStartRate", g_PlayerActionTuning.Combo2InputStartRate);
		WriteFloat(file, "Action.Combo2InputEndRate", g_PlayerActionTuning.Combo2InputEndRate);
		WriteFloat(file, "Action.Combo2TransitionRate", g_PlayerActionTuning.Combo2TransitionRate);
		WriteFloat(file, "Action.DodgeDurationSec", g_PlayerActionTuning.DodgeDurationSec);
		WriteFloat(file, "Action.DodgeInvincibleStartSec", g_PlayerActionTuning.DodgeInvincibleStartSec);
		WriteFloat(file, "Action.DodgeInvincibleEndSec", g_PlayerActionTuning.DodgeInvincibleEndSec);
		WriteFloat(file, "Action.DodgeRecoverySec", g_PlayerActionTuning.DodgeRecoverySec);
		WriteFloat(file, "Action.AttackDamage", g_PlayerActionTuning.AttackDamage);
		WriteFloat(file, "Action.AttackMoveDistance", g_PlayerActionTuning.AttackMoveDistance);
		WriteFloat(file, "Action.Attack2MoveDistance", g_PlayerActionTuning.Attack2MoveDistance);
		WriteFloat(file, "Action.Attack3MoveDistance", g_PlayerActionTuning.Attack3MoveDistance);
		WriteFloat(file, "Action.AttackRange", g_PlayerActionTuning.AttackRange);
		WriteFloat(file, "Action.AttackRadius", g_PlayerActionTuning.AttackRadius);
		WriteFloat(file, "Action.EnemyAttackLateralBonus", g_PlayerActionTuning.EnemyAttackLateralBonus);
		WriteFloat(file, "Action.SharedAttackForwardBonus", g_PlayerActionTuning.SharedAttackForwardBonus);
		WriteFloat(file, "Action.EnemyMaxHp", g_PlayerActionTuning.EnemyMaxHp);
		WriteFloat(file, "Action.EnemyHitReactionSec", g_PlayerActionTuning.EnemyHitReactionSec);
		WriteFloat(file, "Action.EnemyHitKnockbackDistance", g_PlayerActionTuning.EnemyHitKnockbackDistance);
		WriteFloat(file, "Action.EnemyHitLeanDeg", g_PlayerActionTuning.EnemyHitLeanDeg);
		WriteFloat(file, "Action.EnemyHitEffectSec", g_PlayerActionTuning.EnemyHitEffectSec);
		WriteFloat(file, "Action.EnemyHitEffectDelaySec", g_PlayerActionTuning.EnemyHitEffectDelaySec);
		WriteFloat(file, "Action.EnemyHitEffectSizePx", g_PlayerActionTuning.EnemyHitEffectSizePx);
		WriteFloat(file, "Action.HitSEVolume", g_PlayerActionTuning.HitSEVolume);
		WriteFloat(file, "Action.HitStopSec", g_PlayerActionTuning.HitStopSec);
		WriteFloat(file, "Action.AttackMotionBlurEnabled", g_PlayerActionTuning.AttackMotionBlurEnabled);
		WriteFloat(file, "Action.AttackPostEnabled", g_PlayerActionTuning.AttackPostEnabled);
		WriteFloat(file, "Action.AttackPostStrength", g_PlayerActionTuning.AttackPostStrength);
		WriteFloat(file, "Action.AttackPostDurationSec", g_PlayerActionTuning.AttackPostDurationSec);
		WriteFloat(file, "Action.HitPostEnabled", g_PlayerActionTuning.HitPostEnabled);
		WriteFloat(file, "Action.HitPostStrength", g_PlayerActionTuning.HitPostStrength);
		WriteFloat(file, "Action.HitPostDurationSec", g_PlayerActionTuning.HitPostDurationSec);
		WriteFloat(file, "Action.RipostePostEnabled", g_PlayerActionTuning.RipostePostEnabled);
		WriteFloat(file, "Action.RipostePostStrength", g_PlayerActionTuning.RipostePostStrength);
		WriteFloat(file, "Action.RipostePostDurationSec", g_PlayerActionTuning.RipostePostDurationSec);
		WriteFloat(file, "Action.ParryPostEnabled", g_PlayerActionTuning.ParryPostEnabled);
		WriteFloat(file, "Action.ParryPostStrength", g_PlayerActionTuning.ParryPostStrength);
		WriteFloat(file, "Action.ParryPostDurationSec", g_PlayerActionTuning.ParryPostDurationSec);
		WriteFloat(file, "Action.AttackMotionBlurSwordStrength", g_PlayerActionTuning.AttackMotionBlurSwordStrength);
		WriteFloat(file, "Action.AttackMotionBlurBodyStrength", g_PlayerActionTuning.AttackMotionBlurBodyStrength);
		WriteFloat(file, "Action.AttackMotionBlurDurationSec", g_PlayerActionTuning.AttackMotionBlurDurationSec);
		WriteFloat(file, "Action.CameraShakePower", g_PlayerActionTuning.CameraShakePower);
		WriteFloat(file, "Action.CameraShakeSec", g_PlayerActionTuning.CameraShakeSec);
		WriteFloat(file, "Action.ImpactShakeMaxSec", g_PlayerActionTuning.ImpactShakeMaxSec);
		WriteFloat(file, "Action.ParryHitStopSec", g_PlayerActionTuning.ParryHitStopSec);
		WriteFloat(file, "Action.ParryCameraShakePower", g_PlayerActionTuning.ParryCameraShakePower);
		WriteFloat(file, "Action.ParryCameraShakeSec", g_PlayerActionTuning.ParryCameraShakeSec);
		for (std::size_t i = 0; i < SwordImpactShake::ProfileKeys.size(); ++i)
		{
			const std::string prefix = std::string(SwordImpactShakePrefix) + SwordImpactShake::ProfileKeys[i] + '.';
			const auto& profile = SwordImpactShake::Settings().Profiles[i];
			WriteFloat(file, (prefix + "EnemyStrength").c_str(), profile.Enemy.Strength);
			WriteFloat(file, (prefix + "EnemySeconds").c_str(), profile.Enemy.Seconds);
			WriteFloat(file, (prefix + "WallStrength").c_str(), profile.Wall.Strength);
			WriteFloat(file, (prefix + "WallSeconds").c_str(), profile.Wall.Seconds);
			WriteFloat(file, (prefix + "EnemyHitStopScale").c_str(), profile.EnemyHitStopScale);
		}
		WriteFloat(file, "Action.EnemyAttackDamage", g_PlayerActionTuning.EnemyAttackDamage);
		WriteFloat(file, "Action.EnemyAttackRange", g_PlayerActionTuning.EnemyAttackRange);
		WriteFloat(file, "Action.EnemyAttackIntervalSec", g_PlayerActionTuning.EnemyAttackIntervalSec);
		WriteFloat(file, "Action.EnemyDetectRange", g_PlayerActionTuning.EnemyDetectRange);
		WriteFloat(file, "Action.EnemyVisionDistance", g_PlayerActionTuning.EnemyVisionDistance);
		WriteFloat(file, "Action.EnemyForgetPlayerDistance", g_PlayerActionTuning.EnemyForgetPlayerDistance);
		WriteFloat(file, "Action.EnemyVisionAngleDeg", g_PlayerActionTuning.EnemyVisionAngleDeg);
		WriteFloat(file, "Action.EnemyEyeHeight", g_PlayerActionTuning.EnemyEyeHeight);
		WriteFloat(file, "Action.EnemyVisionTargetHeight", g_PlayerActionTuning.EnemyVisionTargetHeight);
		WriteFloat(file, "Action.EnemyVisionRayStartForward", g_PlayerActionTuning.EnemyVisionRayStartForward);
		WriteFloat(file, "Action.EnemyLoseSightSec", g_PlayerActionTuning.EnemyLoseSightSec);
		WriteFloat(file, "Action.EnemyHearingRange", g_PlayerActionTuning.EnemyHearingRange);
		WriteFloat(file, "Action.EnemyEarHeight", g_PlayerActionTuning.EnemyEarHeight);
		WriteFloat(file, "Action.EnemyHearingOcclusionEnabled", g_PlayerActionTuning.EnemyHearingOcclusionEnabled);
		WriteFloat(file, "Action.EnemyHearingResponseSec", g_PlayerActionTuning.EnemyHearingResponseSec);
		WriteFloat(file, "Action.EnemyHearingMemorySec", g_PlayerActionTuning.EnemyHearingMemorySec);
		WriteFloat(file, "Action.EnemyInvestigateStopDistance", g_PlayerActionTuning.EnemyInvestigateStopDistance);
		WriteFloat(file, "Action.WalkLeftFootNormalizedTime", g_PlayerActionTuning.WalkLeftFootNormalizedTime);
		WriteFloat(file, "Action.WalkRightFootNormalizedTime", g_PlayerActionTuning.WalkRightFootNormalizedTime);
		WriteFloat(file, "Action.RunLeftFootNormalizedTime", g_PlayerActionTuning.RunLeftFootNormalizedTime);
		WriteFloat(file, "Action.RunRightFootNormalizedTime", g_PlayerActionTuning.RunRightFootNormalizedTime);
		WriteFloat(file, "Action.WalkFootstepVolume", g_PlayerActionTuning.WalkFootstepVolume);
		WriteFloat(file, "Action.RunFootstepVolume", g_PlayerActionTuning.RunFootstepVolume);
		WriteFloat(file, "Action.FootstepPitchMin", g_PlayerActionTuning.FootstepPitchMin);
		WriteFloat(file, "Action.FootstepPitchMax", g_PlayerActionTuning.FootstepPitchMax);
		WriteFloat(file, "Action.RunNoiseRadius", g_PlayerActionTuning.RunNoiseRadius);
		WriteFloat(file, "Action.DodgeNoiseRadius", g_PlayerActionTuning.DodgeNoiseRadius);
		WriteFloat(file, "Action.AttackNoiseRadius", g_PlayerActionTuning.AttackNoiseRadius);
		WriteFloat(file, "Action.NoiseIntensity", g_PlayerActionTuning.NoiseIntensity);
		WriteFloat(file, "Action.DodgeNoiseNormalizedTime", g_PlayerActionTuning.DodgeNoiseNormalizedTime);
		WriteFloat(file, "Action.EnemyGroundOffset", g_PlayerActionTuning.EnemyGroundOffset);
		WriteFloat(file, "Action.EnemyGroundRayStartHeight", g_PlayerActionTuning.EnemyGroundRayStartHeight);
		WriteFloat(file, "Action.EnemyGroundRayLength", g_PlayerActionTuning.EnemyGroundRayLength);
		WriteFloat(file, "Action.EnemyGroundSnapDistance", g_PlayerActionTuning.EnemyGroundSnapDistance);
		WriteFloat(file, "Action.EnemyGroundFollowSpeed", g_PlayerActionTuning.EnemyGroundFollowSpeed);
		WriteFloat(file, "Action.EnemyMaxGroundCorrection", g_PlayerActionTuning.EnemyMaxGroundCorrection);
		WriteFloat(file, "Action.EnemyMaxGroundSlopeDeg", g_PlayerActionTuning.EnemyMaxGroundSlopeDeg);
		WriteFloat(file, "Action.EnemyMoveSpeed", g_PlayerActionTuning.EnemyMoveSpeed);
		WriteFloat(file, "Action.EnemyWalkSpeed", g_PlayerActionTuning.EnemyWalkSpeed);
		WriteFloat(file, "Action.EnemyAcceleration", g_PlayerActionTuning.EnemyAcceleration);
		WriteFloat(file, "Action.EnemyDeceleration", g_PlayerActionTuning.EnemyDeceleration);
		WriteFloat(file, "Action.EnemyTurnSpeed", g_PlayerActionTuning.EnemyTurnSpeed);
		WriteFloat(file, "Action.EnemyStopDistance", g_PlayerActionTuning.EnemyStopDistance);
		WriteFloat(file, "Action.EnemyCombatPreferredDistance", g_PlayerActionTuning.EnemyCombatPreferredDistance);
		WriteFloat(file, "Action.EnemyCombatRetreatDistance", g_PlayerActionTuning.EnemyCombatRetreatDistance);
		WriteFloat(file, "Action.EnemyCombatOrbitSpeed", g_PlayerActionTuning.EnemyCombatOrbitSpeed);
		WriteFloat(file, "Action.EnemyCombatRetreatSpeed", g_PlayerActionTuning.EnemyCombatRetreatSpeed);
		WriteFloat(file, "Action.EnemyCombatObserveSec", g_PlayerActionTuning.EnemyCombatObserveSec);
		WriteFloat(file, "Action.EnemyCombatOrbitSec", g_PlayerActionTuning.EnemyCombatOrbitSec);
		WriteFloat(file, "Action.EnemyCombatPostAttackSec", g_PlayerActionTuning.EnemyCombatPostAttackSec);
		WriteFloat(file, "Action.EnemyCombatOrbitChance", g_PlayerActionTuning.EnemyCombatOrbitChance);
		WriteFloat(file, "Action.EnemyCombatOrbitWeight", g_PlayerActionTuning.EnemyCombatOrbitWeight);
		WriteFloat(file, "Action.EnemyCombatRetreatExtraDistance", g_PlayerActionTuning.EnemyCombatRetreatExtraDistance);
		WriteFloat(file, "Action.EnemyMaxConcurrentAttackIntents", g_PlayerActionTuning.EnemyMaxConcurrentAttackIntents);
		WriteFloat(file, "Action.EnemyAlertSec", g_PlayerActionTuning.EnemyAlertSec);
		WriteFloat(file, "Action.EnemyAnimationBlendSec", g_PlayerActionTuning.EnemyAnimationBlendSec);
		WriteFloat(file, "Action.EnemyMoveAnimationReferenceSpeed", g_PlayerActionTuning.EnemyMoveAnimationReferenceSpeed);
		WriteFloat(file, "Action.EnemyAttackWindupSec", g_PlayerActionTuning.EnemyAttackWindupSec);
		WriteFloat(file, "Action.EnemyAttackActiveSec", g_PlayerActionTuning.EnemyAttackActiveSec);
		WriteFloat(file, "Action.EnemyAttackHitRate", g_PlayerActionTuning.EnemyAttackHitRate);
		WriteFloat(file, "Action.EnemyAttackHitWindowStart", g_PlayerActionTuning.EnemyAttackHitWindowStart);
		WriteFloat(file, "Action.EnemyAttackHitWindowEnd", g_PlayerActionTuning.EnemyAttackHitWindowEnd);
		WriteFloat(file, "Action.EnemyAttackDirectionLockRate", g_PlayerActionTuning.EnemyAttackDirectionLockRate);
		WriteFloat(file, "Action.EnemyAttackVisualDirectionAlignment", g_PlayerActionTuning.EnemyAttackVisualDirectionAlignment);
		WriteFloat(file, "Action.EnemyAttackRecoverySec", g_PlayerActionTuning.EnemyAttackRecoverySec);
		WriteFloat(file, "Action.EnemyAttackLungeDistance", g_PlayerActionTuning.EnemyAttackLungeDistance);
		WriteFloat(file, "Action.EnemyAttackAngleDeg", g_PlayerActionTuning.EnemyAttackAngleDeg);
		WriteFloat(file, "Action.EnemyAttackVariationEnabled", g_PlayerActionTuning.EnemyAttackVariationEnabled);
		WriteFloat(file, "Action.EnemyAttackRepeatPenalty", g_PlayerActionTuning.EnemyAttackRepeatPenalty);
		WriteFloat(file, "Action.EnemyAttackRandomness", g_PlayerActionTuning.EnemyAttackRandomness);
		WriteFloat(file, "Action.EnemyAttackLateralSpeedReference", g_PlayerActionTuning.EnemyAttackLateralSpeedReference);
		WriteFloat(file, "Action.EnemyAttackFarDistanceReference", g_PlayerActionTuning.EnemyAttackFarDistanceReference);
		WriteFloat(file, "Action.EnemyAttackCommittedBonus", g_PlayerActionTuning.EnemyAttackCommittedBonus);
		for (std::size_t i = 0; i < EnemyAttackProfileNames.size(); ++i)
			WriteEnemyAttackProfile(file, EnemyAttackProfileNames[i], g_PlayerActionTuning.EnemyAttacks[i]);
        for (const auto& field : EnemyProfileFields::Scalars)
            WriteFloat(file, std::string("Boss.") + std::string(field.Key), g_BossActionTuning.*field.Member);
        for (std::size_t i=0;i<EnemyAttackProfileNames.size();++i)
            WriteEnemyAttackProfile(file, EnemyAttackProfileNames[i], g_BossActionTuning.EnemyAttacks[i], "Boss.AttackProfile.");
		WriteFloat(file, "Action.EnemyCollisionRadius", g_PlayerActionTuning.EnemyCollisionRadius);
		WriteFloat(file, "Action.EnemyDeathFallSec", g_PlayerActionTuning.EnemyDeathFallSec);
		WriteFloat(file, "Action.HitReactionDurationSec", g_PlayerActionTuning.HitReactionDurationSec);
		WriteFloat(file, "Action.HitKnockbackDistance", g_PlayerActionTuning.HitKnockbackDistance);
		WriteFloat(file, "Action.HitKnockbackDurationSec", g_PlayerActionTuning.HitKnockbackDurationSec);
		WriteFloat(file, "Player.AnimationSourceMode", g_PlayerTuning.AnimationSourceMode);
		WriteFloat(file, "Light.OverallBrightness", g_LightTuning.OverallBrightness);
		WriteFloat(file, "Light.PlayerFillEnabled", g_LightTuning.PlayerFillEnabled);
		WriteFloat(file, "Light.PlayerFillIntensity", g_LightTuning.PlayerFillIntensity);
		WriteFloat(file, "Light.PlayerFillRange", g_LightTuning.PlayerFillRange);
		WriteFloat(file, "Light.PlayerFillHeight", g_LightTuning.PlayerFillHeight);
		WriteFloat(file, "Light.PlayerFillColorR", g_LightTuning.PlayerFillColor.x);
		WriteFloat(file, "Light.PlayerFillColorG", g_LightTuning.PlayerFillColor.y);
		WriteFloat(file, "Light.PlayerFillColorB", g_LightTuning.PlayerFillColor.z);
		WriteFloat(file, "Light.PlayerFillCeiling", g_LightTuning.PlayerFillCeiling);
		WriteFloat(file, "Light.PlayerFillWrap", g_LightTuning.PlayerFillWrap);
		WriteFloat(file, "Light.EnemyWindupFillStrength", g_LightTuning.EnemyWindupFillStrength);
		WriteFloat(file, "Light.DirectionX", g_LightTuning.Direction.x);
		WriteFloat(file, "Light.DirectionY", g_LightTuning.Direction.y);
		WriteFloat(file, "Light.DirectionZ", g_LightTuning.Direction.z);
		WriteFloat(file, "Light.DiffuseR", g_LightTuning.Diffuse.x);
		WriteFloat(file, "Light.DiffuseG", g_LightTuning.Diffuse.y);
		WriteFloat(file, "Light.DiffuseB", g_LightTuning.Diffuse.z);
		WriteFloat(file, "Light.AmbientR", g_LightTuning.Ambient.x);
		WriteFloat(file, "Light.AmbientG", g_LightTuning.Ambient.y);
		WriteFloat(file, "Light.AmbientB", g_LightTuning.Ambient.z);
		WriteFloat(file, "Light.ClearR", g_LightTuning.ClearColor.x);
		WriteFloat(file, "Light.ClearG", g_LightTuning.ClearColor.y);
		WriteFloat(file, "Light.ClearB", g_LightTuning.ClearColor.z);
		WriteFloat(file, "Shadow.Enabled", g_ShadowTuning.Enabled);
		WriteFloat(file, "Shadow.StageCasterEnabled", g_ShadowTuning.StageCasterEnabled);
		WriteFloat(file, "Shadow.Strength", g_ShadowTuning.Strength);
		WriteFloat(file, "Shadow.PlayerShadowLengthScale", g_ShadowTuning.PlayerShadowLengthScale);
		WriteFloat(file, "Shadow.TorchDirectionInfluence", g_ShadowTuning.TorchDirectionInfluence);
		WriteFloat(file, "Shadow.TorchLightShadowAmount", g_ShadowTuning.TorchLightShadowAmount);
		WriteFloat(file, "Shadow.ContactShadowStrength", g_ShadowTuning.ContactShadowStrength);
		WriteFloat(file, "Shadow.ContactShadowRadius", g_ShadowTuning.ContactShadowRadius);
		WriteFloat(file, "Shadow.DirectionSmoothSec", g_ShadowTuning.DirectionSmoothSec);
		WriteFloat(file, "Shadow.TorchCharacterShadowEnabled", g_ShadowTuning.TorchCharacterShadowEnabled);
		WriteFloat(file, "Shadow.TorchCharacterShadowMaxLights", g_ShadowTuning.TorchCharacterShadowMaxLights);
		WriteFloat(file, "Shadow.TorchCharacterShadowOpacity", g_ShadowTuning.TorchCharacterShadowOpacity);
		WriteFloat(file, "Shadow.TorchCharacterShadowStrengthMultiplier", g_ShadowTuning.TorchCharacterShadowStrengthMultiplier);
		WriteFloat(file, "Shadow.TorchCharacterShadowMaxOpacity", g_ShadowTuning.TorchCharacterShadowMaxOpacity);
		WriteFloat(file, "Shadow.TorchCharacterShadowMaxCombinedOpacity", g_ShadowTuning.TorchCharacterShadowMaxCombinedOpacity);
		WriteFloat(file, "Shadow.TorchCharacterShadowReceiverDarkening", g_ShadowTuning.TorchCharacterShadowReceiverDarkening);
		WriteFloat(file, "Shadow.TorchCharacterShadowBorderFade", g_ShadowTuning.TorchCharacterShadowBorderFade);
		WriteFloat(file, "Shadow.TorchCharacterShadowDepthBias", g_ShadowTuning.TorchCharacterShadowDepthBias);
		WriteFloat(file, "Shadow.TorchCharacterShadowSlopeBias", g_ShadowTuning.TorchCharacterShadowSlopeBias);
		WriteFloat(file, "Shadow.TorchCharacterShadowMinLength", g_ShadowTuning.TorchCharacterShadowMinLength);
		WriteFloat(file, "Shadow.TorchCharacterShadowMaxLength", g_ShadowTuning.TorchCharacterShadowMaxLength);
		WriteFloat(file, "Shadow.TorchCharacterShadowWidth", g_ShadowTuning.TorchCharacterShadowWidth);
		WriteFloat(file, "Shadow.TorchCharacterShadowFadeStart", g_ShadowTuning.TorchCharacterShadowFadeStart);
		WriteFloat(file, "Shadow.TorchCharacterShadowDebugDraw", g_ShadowTuning.TorchCharacterShadowDebugDraw);
		WriteFloat(file, "Shadow.MapSize", g_ShadowTuning.MapSize);
		WriteFloat(file, "Shadow.AreaSize", g_ShadowTuning.AreaSize);
		WriteFloat(file, "Shadow.ForwardOffset", g_ShadowTuning.ForwardOffset);
		WriteFloat(file, "Shadow.NearPlane", g_ShadowTuning.NearPlane);
		WriteFloat(file, "Shadow.FarPlane", g_ShadowTuning.FarPlane);
		WriteFloat(file, "Shadow.DepthBias", g_ShadowTuning.DepthBias);
		WriteFloat(file, "Shadow.SlopeScaledDepthBias", g_ShadowTuning.SlopeScaledDepthBias);
		WriteFloat(file, "Shadow.PcfEnabled", g_ShadowTuning.PcfEnabled);
		WriteFloat(file, "Shadow.PcfRadius", g_ShadowTuning.PcfRadius);
		WriteFloat(file, "Camera.MouseSensitivity", g_CameraTuning.MouseSensitivity);
		WriteFloat(file, "Camera.Distance", g_CameraTuning.Distance);
		WriteFloat(file, "Camera.Height", g_CameraTuning.Height);
		WriteFloat(file, "Camera.FollowSpeed", g_CameraTuning.FollowSpeed);
		WriteFloat(file, "Camera.PositionSmoothTimeSec", g_CameraTuning.PositionSmoothTimeSec);
		WriteFloat(file, "Camera.YawSpeed", g_CameraTuning.YawSpeed);
		WriteFloat(file, "Camera.PitchSpeed", g_CameraTuning.PitchSpeed);
		WriteFloat(file, "Camera.StickYawSpeed", g_CameraTuning.StickYawSpeed);
		WriteFloat(file, "Camera.StickPitchSpeed", g_CameraTuning.StickPitchSpeed);
		WriteFloat(file, "Camera.MinPitchDeg", g_CameraTuning.MinPitchDeg);
		WriteFloat(file, "Camera.MaxPitchDeg", g_CameraTuning.MaxPitchDeg);
		WriteFloat(file, "Camera.CollisionRecoverySpeed", g_CameraTuning.CollisionRecoverySpeed);
		WriteFloat(file, "Camera.CollisionRadius", g_CameraTuning.CollisionRadius);
		WriteFloat(file, "Camera.CollisionEnabled", g_CameraTuning.CollisionEnabled);
		WriteFloat(file, "Camera.WallFadeEnabled", g_CameraTuning.WallFadeEnabled);
		WriteFloat(file, "Camera.WallPassThroughEnabled", g_CameraTuning.WallPassThroughEnabled);
		WriteFloat(file, "Camera.WallOpacity", g_CameraTuning.WallOpacity);
		WriteFloat(file, "Camera.TorchFadeOpacity", g_CameraTuning.TorchFadeOpacity);
		WriteFloat(file, "Camera.WallFadeInSec", g_CameraTuning.WallFadeInSec);
		WriteFloat(file, "Camera.WallFadeOutSec", g_CameraTuning.WallFadeOutSec);
		WriteFloat(file, "Camera.WallFadeRadius", g_CameraTuning.WallFadeRadius);
		WriteFloat(file, "Camera.WallFadeEnemyRange", g_CameraTuning.WallFadeEnemyRange);
		WriteFloat(file, "Camera.RiposteCameraDistance", g_CameraTuning.RiposteCameraDistance);
		WriteFloat(file, "Camera.RiposteCameraOrbitDeg", g_CameraTuning.RiposteCameraOrbitDeg);
		WriteFloat(file, "Camera.RiposteCameraEyeHeight", g_CameraTuning.RiposteCameraEyeHeight);
		WriteFloat(file, "Camera.RiposteCameraFocusHeight", g_CameraTuning.RiposteCameraFocusHeight);
		WriteFloat(file, "Camera.RiposteCameraBlendSec", g_CameraTuning.RiposteCameraBlendSec);
		WriteFloat(file, "Camera.LockOnCameraYawSpeed", g_CameraTuning.LockOnCameraYawSpeed);
		WriteFloat(file, "Camera.LockOnCameraMaxYawSpeed", g_CameraTuning.LockOnCameraMaxYawSpeed);
		WriteFloat(file, "Camera.LockOnCameraYawAcceleration", g_CameraTuning.LockOnCameraYawAcceleration);
		WriteFloat(file, "Camera.LockOnTargetYawSmoothingSpeed", g_CameraTuning.LockOnTargetYawSmoothingSpeed);
		WriteFloat(file, "Camera.LockOnYawDeadZoneDeg", g_CameraTuning.LockOnYawDeadZoneDeg);
		WriteFloat(file, "Camera.LockOnYawSlowThresholdDeg", g_CameraTuning.LockOnYawSlowThresholdDeg);
		WriteFloat(file, "Camera.LockOnYawFastThresholdDeg", g_CameraTuning.LockOnYawFastThresholdDeg);
		WriteFloat(file, "Camera.LockOnYawSlowSpeedScale", g_CameraTuning.LockOnYawSlowSpeedScale);
		WriteFloat(file, "Camera.LockOnYawNormalSpeedScale", g_CameraTuning.LockOnYawNormalSpeedScale);
		WriteFloat(file, "Camera.LockOnCameraPitchSpeed", g_CameraTuning.LockOnCameraPitchSpeed);
		WriteFloat(file, "Camera.LockOnCameraPitchAcceleration", g_CameraTuning.LockOnCameraPitchAcceleration);
		WriteFloat(file, "Camera.LockOnPitchHeightDeadZone", g_CameraTuning.LockOnPitchHeightDeadZone);
		WriteFloat(file, "Camera.LockOnPitchHeightInfluence", g_CameraTuning.LockOnPitchHeightInfluence);
		WriteFloat(file, "Camera.LockOnCloseDistance", g_CameraTuning.LockOnCloseDistance);
		WriteFloat(file, "Camera.LockOnCloseYawSpeedScale", g_CameraTuning.LockOnCloseYawSpeedScale);
		WriteFloat(file, "Camera.LockOnManualReturnDelaySec", g_CameraTuning.LockOnManualReturnDelaySec);
		WriteFloat(file, "Camera.LockOnFocusSpeed", g_CameraTuning.LockOnFocusSpeed);
		WriteFloat(file, "Camera.LockOnTargetHeight", g_CameraTuning.LockOnTargetHeight);
		WriteFloat(file, "Camera.LockOnTargetScreenYOffset", g_CameraTuning.LockOnTargetScreenYOffset);
		WriteFloat(file, "Camera.LockOnViewHorizontalSmoothTimeSec", g_CameraTuning.LockOnViewHorizontalSmoothTimeSec);
		WriteFloat(file, "Camera.LockOnViewVerticalSmoothTimeSec", g_CameraTuning.LockOnViewVerticalSmoothTimeSec);
		WriteFloat(file, "Camera.LockOnEnemyScreenRightDeg", g_CameraTuning.LockOnEnemyScreenRightDeg);
		WriteFloat(file, "Camera.LockOnFocusWeight", g_CameraTuning.LockOnFocusWeight);
		WriteFloat(file, "Controller.LeftStickDeadZone", g_ControllerTuning.LeftStickDeadZone);
		WriteFloat(file, "Controller.RightStickDeadZone", g_ControllerTuning.RightStickDeadZone);
		WriteFloat(file, "Controller.RunEnterThreshold", g_ControllerTuning.RunEnterThreshold);
		WriteFloat(file, "Controller.RunExitThreshold", g_ControllerTuning.RunExitThreshold);
		WriteFloat(file, "Controller.InvertCameraY", g_ControllerTuning.InvertCameraY);
		WriteFloat(file, "Controller.RumblePower", g_ControllerTuning.RumblePower);
		WriteFloat(file, "Controller.RumbleFrames", g_ControllerTuning.RumbleFrames);
		WriteFloat(file, "Animation.IdleSpeed", g_AnimationTuning.IdleSpeed);
        WriteFloat(file,LocomotionBlendSpaceKey,g_AnimationTuning.UseLocomotionBlendSpace);
		WriteFloat(file, "Animation.WalkSpeedMin", g_AnimationTuning.WalkSpeedMin);
		WriteFloat(file, "Animation.WalkSpeedNormal", g_AnimationTuning.WalkSpeedNormal);
		WriteFloat(file, "Animation.WalkSpeedMax", g_AnimationTuning.WalkSpeedMax);
		WriteFloat(file, "Animation.RunSpeedMin", g_AnimationTuning.RunSpeedMin);
		WriteFloat(file, "Animation.RunSpeedNormal", g_AnimationTuning.RunSpeedNormal);
		WriteFloat(file, "Animation.RunSpeedMax", g_AnimationTuning.RunSpeedMax);
		WriteFloat(file, "Animation.JumpSpeed", g_AnimationTuning.JumpSpeed);
		WriteFloat(file, "Animation.JumpPrepareSec", g_AnimationTuning.JumpPrepareSec);
		WriteFloat(file, "Animation.JumpTakeOffNormalizedTime", g_AnimationTuning.JumpPhase.AEnd);
		WriteFloat(file, "Animation.JumpLandingNormalizedTime", g_AnimationTuning.JumpPhase.BEnd);
		WriteFloat(file, "Animation.JumpLandingSec", g_AnimationTuning.JumpLandingSec);
		WriteFloat(file, "Animation.JumpBlendSec", g_AnimationTuning.JumpBlendSec);
		WriteFloat(file, "Animation.Attack1Speed", g_AnimationTuning.Attack1Speed);
		WriteFloat(file, "Animation.Attack1NoChargeSpeed", g_AnimationTuning.Attack1NoChargeSpeed);
		WriteFloat(file, "Animation.Attack1HoldStartNormalizedTime", g_AnimationTuning.Attack1HoldStartNormalizedTime);
		WriteFloat(file, "Animation.Attack1HoldEndNormalizedTime", g_AnimationTuning.Attack1HoldEndNormalizedTime);
		WriteFloat(file, "Animation.Attack1HoldPlaybackSpeed", g_AnimationTuning.Attack1HoldPlaybackSpeed);
		WriteFloat(file, "Animation.Attack1ActivePlaybackSpeed", g_AnimationTuning.Attack1ActivePlaybackSpeed);
		WriteFloat(file, "Animation.Attack1RaiseEndNormalizedTime", g_AnimationTuning.Attack1RaiseEndNormalizedTime);
		WriteFloat(file, "Animation.Attack1RaisePlaybackSpeed", g_AnimationTuning.Attack1RaisePlaybackSpeed);
		WriteFloat(file, "Animation.Attack1RaiseDecelStart", g_AnimationTuning.Attack1RaiseDecelStart);
		WriteFloat(file, "Animation.Attack1RaiseDecelStrength", g_AnimationTuning.Attack1RaiseDecelStrength);
		WriteFloat(file, "Animation.Attack1ChargePlaybackSpeed", g_AnimationTuning.Attack1ChargePlaybackSpeed);
		WriteFloat(file, "Animation.Attack1FullBodyEnabled", g_AnimationTuning.Attack1FullBodyEnabled);
		WriteFloat(file, "Animation.Attack1ChargeTwistDeg", g_AnimationTuning.Attack1ChargeTwistDeg);
		WriteFloat(file, "Animation.Attack1ReleaseTwistDeg", g_AnimationTuning.Attack1ReleaseTwistDeg);
		WriteFloat(file, "Animation.Attack1TwistReleaseRate", g_AnimationTuning.Attack1TwistReleaseRate);
		WriteFloat(file, "Animation.Attack1StepStartRate", g_AnimationTuning.Attack1StepStartRate);
		WriteFloat(file, "Animation.Attack1StepPlantRate", g_AnimationTuning.Attack1StepPlantRate);
		WriteFloat(file, "Animation.Attack1StepLead", g_AnimationTuning.Attack1StepLead);
		WriteFloat(file, "Animation.Attack1StepLift", g_AnimationTuning.Attack1StepLift);
		WriteFloat(file, "Animation.Attack1HipShift", g_AnimationTuning.Attack1HipShift);
		WriteFloat(file, "Animation.Attack1PelvisHeight", g_AnimationTuning.Attack1PelvisHeight);
		WriteFloat(file, "Animation.Attack1LeftSupportEnd", g_AnimationTuning.Attack1LeftSupportEnd);
		WriteFloat(file, "Animation.Attack1LowerBodyRevision", g_AnimationTuning.Attack1LowerBodyRevision);
		WriteFloat(file, "Animation.ChargeDrawbackEnabled", g_AnimationTuning.ChargeDrawbackEnabled);
		WriteFloat(file, "Animation.ChargeDrawbackStrength", g_AnimationTuning.ChargeDrawbackStrength);
		WriteFloat(file, "Animation.ChargeDrawbackCurve", g_AnimationTuning.ChargeDrawbackCurve);
		WriteFloat(file, "Animation.ChargeDrawbackReleaseSec", g_AnimationTuning.ChargeDrawbackReleaseSec);
		WriteFloat(file, "Animation.Attack2Speed", g_AnimationTuning.Attack2Speed);
		WriteFloat(file, "Animation.Attack3Speed", g_AnimationTuning.Attack3Speed);
		WriteFloat(file, "Animation.DodgeSpeed", g_AnimationTuning.DodgeSpeed);
		WriteFloat(file, "Animation.BlendSec", g_AnimationTuning.BlendSec);
		WriteFloat(file, "Animation.CrossFadeMethod", g_AnimationTuning.CrossFadeMethod);
        WriteFloat(file,"Animation.Timeline.MinimumRecoverySec",g_AnimationTuning.TimelineMinimumRecoverySec);
        const auto& defense=PlayerDefense::Settings();const auto& contact=WeaponContact::Settings();
        const auto& feet=PlayerGrounding::Settings();
        WriteFloat(file,"Grounding.Enabled",feet.Enabled?1.f:0.f);WriteFloat(file,"Grounding.Strength",feet.Strength);
        WriteFloat(file,"Grounding.MaxCorrection",feet.MaxCorrection);WriteFloat(file,"Grounding.ActivationHeight",feet.ActivationHeight);
        WriteFloat(file,"Grounding.RecoveryPlant",feet.RecoveryPlant?1.f:0.f);
        WriteFloat(file,"Grounding.PlantStrength",feet.PlantStrength);WriteFloat(file,"Grounding.PlantMaxDistance",feet.PlantMaxDistance);
        WriteFloat(file,"Defense.Enabled",defense.Enabled?1.f:0.f);
        WriteFloat(file,"Defense.JustWindowSec",defense.JustWindow);WriteFloat(file,"Defense.RearmSec",defense.RearmSec);
        WriteFloat(file,"Defense.BlockCost",defense.BlockCost);WriteFloat(file,"Defense.JustCost",defense.JustCost);
        WriteFloat(file,"Defense.ChipRatio",defense.ChipRatio);WriteFloat(file,"Defense.FrontDot",defense.FrontDot);
        WriteFloat(file,"Defense.CounterCost",defense.CounterCost);WriteFloat(file,"Defense.EnemyStunSec",defense.EnemyStunSec);
        WriteFloat(file,"Defense.CounterWindowSec",defense.CounterWindowSec);
        WriteFloat(file,"Defense.ParryCueSec",PlayerDefense::ParryCueSec());
        WriteFloat(file,"Defense.ParryBlendSec",PlayerDefense::ParryBlendSec());
        WriteFloat(file,"Defense.ParryRiseDelaySec",PlayerDefense::ParryRiseDelaySec());
        WriteFloat(file,"WeaponContact.WallsEnabled",contact.WallsEnabled?1.f:0.f);
        WriteFloat(file,"WeaponContact.SparksEnabled",contact.SparksEnabled?1.f:0.f);
        WriteFloat(file,"WeaponContact.ArmIKEnabled",contact.ArmIKEnabled?1.f:0.f);
        WriteFloat(file,"WeaponContact.Radius",contact.Radius);WriteFloat(file,"WeaponContact.RecoilSec",contact.RecoilSec);
        WriteFloat(file,"WeaponContact.ReverseEnabled",contact.ReverseEnabled?1.f:0.f);
        WriteFloat(file,"WeaponContact.ReverseSec",contact.ReverseSec);WriteFloat(file,"WeaponContact.ReverseLookbackSec",contact.ReverseLookbackSec);
        WriteFloat(file,"WeaponContact.SparkScale",contact.SparkScale);WriteFloat(file,"WeaponContact.SparkAmount",contact.SparkAmount);WriteFloat(file,"WeaponContact.ArmPush",contact.ArmPush);
        WriteFloat(file,"WeaponContact.WallSparkDelaySec",contact.WallSparkDelaySec);
        WriteFloat(file,"WeaponContact.GuardSparkDelaySec",contact.GuardSparkDelaySec);
        WriteFloat(file,"WeaponContact.ParrySparkDelaySec",contact.ParrySparkDelaySec);
        WriteFloat(file,"WeaponContact.FollowUpSparkDelaySec",contact.FollowUpSparkDelaySec);
        WriteFloat(file,"WeaponContact.SparkLifeScale",contact.SparkLifeScale);
        WriteFloat(file,"WeaponContact.EnemyChargedBladeTrailSec",contact.EnemyChargedBladeTrailSec);
        WriteFloat(file,"WeaponContact.EnemyChargeHaloStartRate",contact.EnemyChargeHaloStartRate);
        WriteFloat(file,"WeaponContact.EnemyChargeHaloFullRate",contact.EnemyChargeHaloFullRate);
        for(int step=0;step<3;++step)
            WriteFloat(file,("Animation.Timeline.Attack"+std::to_string(step+1)+".SpliceBlendSec").c_str(),g_AnimationTuning.TimelineSpliceBlendSec[step]);
        for(int transition=0;transition<7;++transition)
            WriteFloat(file,(std::string("Animation.Transition.")+AnimationTransition::Keys[transition]+".Method").c_str(),g_AnimationTuning.TransitionBlendMethod[transition]);
		WriteFloat(file, "Animation.LocomotionBlendSec", g_AnimationTuning.LocomotionBlendSec);
		WriteFloat(file, "Animation.ActionEnterBlendSec", g_AnimationTuning.ActionEnterBlendSec);
		WriteFloat(file, "Animation.ActionExitBlendSec", g_AnimationTuning.ActionExitBlendSec);
		WriteFloat(file, "Animation.DodgeEnterBlendSec", g_AnimationTuning.DodgeEnterBlendSec);
		WriteFloat(file, "Animation.DodgeExitBlendSec", g_AnimationTuning.DodgeExitBlendSec);
		WriteFloat(file, "Animation.JumpExitBlendSec", g_AnimationTuning.JumpExitBlendSec);
		WriteFloat(file, "Animation.Attack1To2BlendSec", g_AnimationTuning.Attack1To2BlendSec);
		WriteFloat(file, "Animation.Attack2To3BlendSec", g_AnimationTuning.Attack2To3BlendSec);
        if(g_AnimationTuning.Attack3To2VisualBlendSec>=0.f)
            WriteFloat(file,"Animation.Attack3To2VisualBlendSec",g_AnimationTuning.Attack3To2VisualBlendSec);
        for(const auto& entry:g_TransitionTrims)
        {
            const std::string prefix=std::string(TransitionTrimPrefix)+entry.From+'.'+entry.To+'.';
            WriteFloat(file,(prefix+"SourceEnd").c_str(),entry.Value.SourceEnd);
            WriteFloat(file,(prefix+"TargetStart").c_str(),entry.Value.TargetStart);
        }
		WriteFloat(file, "Animation.Attack2StartNormalizedTime", g_AnimationTuning.Attack2StartNormalizedTime);
		WriteFloat(file, "Animation.Attack3StartNormalizedTime", g_AnimationTuning.Attack3StartNormalizedTime);
		WriteAnimationPhase(file, "Idle", g_AnimationTuning.IdlePhase);
		WriteAnimationPhase(file, "Walk", g_AnimationTuning.WalkPhase);
		WriteAnimationPhase(file, "Run", g_AnimationTuning.RunPhase);
		WriteAnimationPhase(file, "Jump", g_AnimationTuning.JumpPhase);
		WriteAnimationPhase(file, "Attack1", g_AnimationTuning.Attack1Phase);
		WriteAnimationPhase(file, "Attack2", g_AnimationTuning.Attack2Phase);
		WriteAnimationPhase(file, "Attack3", g_AnimationTuning.Attack3Phase);
		WriteAnimationPhase(file, "EnemyAttack", g_AnimationTuning.EnemyAttackPhase);
		WriteAnimationPhase(file, "EnemyHit", g_AnimationTuning.EnemyHitPhase);
		WriteAnimationPhase(file, "EnemyDeath", g_AnimationTuning.EnemyDeathPhase);
		WriteAnimationPhase(file, "Step", g_AnimationTuning.StepPhase);
		WriteAnimationPhase(file, "Dodge", g_AnimationTuning.DodgePhase);
		WriteAnimationPhase(file, "Hit", g_AnimationTuning.HitPhase);
		WriteAnimationPhase(file, "Death", g_AnimationTuning.DeathPhase);

        file.close();
        std::vector<std::pair<std::string,float>> verified;
        if(!file || !ReadTuningValues(temporary,verified)){
            g_LastFileMessage="Save failed: incomplete or non-finite settings; original preserved.";return false;
        }
        if(!MoveFileExW(temporary.c_str(),tuningFilePath.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){
            g_LastFileMessage="Save failed: atomic replacement; original preserved.";return false;
        }
		g_LastFileMessage = "Save succeeded: " + PathToUtf8(tuningFilePath);
		return true;
	}
	catch (...)
	{
		g_LastFileMessage = "Save failed: unexpected error: " + GetResolvedTuningFilePathText();
		return false;
	}
}

bool GameTuning::LoadFromFile()
{return LoadFromFile(ResolveTuningFilePath());}

bool GameTuning::LoadFromFile(const std::filesystem::path& tuningFilePath)
{
    std::vector<std::pair<std::string,float>> values;
	if (!ReadTuningValues(tuningFilePath,values))
	{
		g_LastFileMessage = "Load failed: missing or invalid tuning file; current values preserved: " + PathToUtf8(tuningFilePath);
		LogTuningFailure("file missing, malformed or non-finite; current values preserved",PathToUtf8(tuningFilePath));
		return false;
	}

    const int loadedCount=static_cast<int>(values.size());
    g_DungeonTorchTuning = DungeonTorchTuning{};
    // These groups did not exist in legacy files. A missing key must restore
    // its default rather than accidentally carrying an earlier session value.
    PlayerDefense::Settings()=PlayerDefense::Tuning{};WeaponContact::Settings()=WeaponContact::Tuning{};
    PlayerDefense::ParryCueSec()=PlayerDefense::DefaultParryCueSec;
    PlayerDefense::ParryBlendSec()=PlayerDefense::DefaultParryBlendSec;
    PlayerDefense::ParryRiseDelaySec()=PlayerDefense::DefaultParryRiseDelaySec;
    PlayerGrounding::Settings()=PlayerGrounding::Tuning{};
    SwordImpactShake::Settings() = SwordImpactShake::Tuning{};
    // Old files do not contain the new fields. Reloading them must not retain
    // a later runtime override by accident; migrate only these new settings.
    g_PlayerActionTuning.ImpactShakeMaxSec=PlayerActionTuning{}.ImpactShakeMaxSec;
    const PlayerActionTuning actionDefaults;
    g_PlayerActionTuning.ParryHitStopSec = actionDefaults.ParryHitStopSec;
    g_PlayerActionTuning.ParryCameraShakePower = actionDefaults.ParryCameraShakePower;
    g_PlayerActionTuning.ParryCameraShakeSec = actionDefaults.ParryCameraShakeSec;
    g_PlayerActionTuning.AttackMotionBlurEnabled = actionDefaults.AttackMotionBlurEnabled;
    g_PlayerActionTuning.AttackPostEnabled = actionDefaults.AttackPostEnabled;
    g_PlayerActionTuning.AttackPostStrength = actionDefaults.AttackPostStrength;
    g_PlayerActionTuning.AttackPostDurationSec = actionDefaults.AttackPostDurationSec;
    g_PlayerActionTuning.HitPostEnabled = actionDefaults.HitPostEnabled;
    g_PlayerActionTuning.HitPostStrength = actionDefaults.HitPostStrength;
    g_PlayerActionTuning.HitPostDurationSec = actionDefaults.HitPostDurationSec;
    g_PlayerActionTuning.RipostePostEnabled = actionDefaults.RipostePostEnabled;
    g_PlayerActionTuning.RipostePostStrength = actionDefaults.RipostePostStrength;
    g_PlayerActionTuning.RipostePostDurationSec = actionDefaults.RipostePostDurationSec;
    g_PlayerActionTuning.ParryPostEnabled = actionDefaults.ParryPostEnabled;
    g_PlayerActionTuning.ParryPostStrength = actionDefaults.ParryPostStrength;
    g_PlayerActionTuning.ParryPostDurationSec = actionDefaults.ParryPostDurationSec;
    g_PlayerActionTuning.AttackMotionBlurSwordStrength = actionDefaults.AttackMotionBlurSwordStrength;
    g_PlayerActionTuning.AttackMotionBlurBodyStrength = actionDefaults.AttackMotionBlurBodyStrength;
    g_PlayerActionTuning.AttackMotionBlurDurationSec = actionDefaults.AttackMotionBlurDurationSec;
    const char* responseNames[]={"Attack1","Attack2","Attack3","Charge"};
    for(int response=0;response<4;++response){
        const std::string key=std::string("AttackResponse.")+responseNames[response]+".ComboBufferSec";
        if(std::none_of(values.begin(),values.end(),[&](const auto& entry){return entry.first==key;}))
            g_PlayerActionTuning.Response[response].ComboBufferSec=.25f;
    }
    if(std::none_of(values.begin(),values.end(),[](const auto& item){return item.first=="Animation.Timeline.MinimumRecoverySec";}))g_AnimationTuning.TimelineMinimumRecoverySec=.08f;
    for(int step=0;step<3;++step){
        const std::string key="Animation.Timeline.Attack"+std::to_string(step+1)+".SpliceBlendSec";
        if(std::none_of(values.begin(),values.end(),[&](const auto& item){return item.first==key;}))g_AnimationTuning.TimelineSpliceBlendSec[step]=.06f;
    }
    for(int transition=0;transition<7;++transition){
        const std::string key=std::string("Animation.Transition.")+AnimationTransition::Keys[transition]+".Method";
        if(std::none_of(values.begin(),values.end(),[&](const auto& entry){return entry.first==key;}))
            g_AnimationTuning.TransitionBlendMethod[transition]=AnimationTuning{}.TransitionBlendMethod[transition];
    }
    g_AnimationTuning.Attack3To2VisualBlendSec=-1.f;
    g_AnimationTuning.UseLocomotionBlendSpace=0.f;
    for(const auto& [key,value]:values)AssignFloat(key,value);
    // Existing files stored only the run speed. Give the new walk setting the
    // same value until the planner explicitly saves a separate walk speed.
    if(std::none_of(values.begin(),values.end(),[](const auto& item){return item.first=="Action.EnemyWalkSpeed";}))
        g_PlayerActionTuning.EnemyWalkSpeed=g_PlayerActionTuning.EnemyMoveSpeed;
    // Old files preserve the previous boss HP/damage multipliers at migration;
    // explicit Boss keys are independent thereafter.
    g_BossActionTuning = EnemyProfileFields::LegacyBoss(g_PlayerActionTuning);
    for(const auto& [key,value]:values)
    {
        if (AssignEnemyAttackProfileFloat(key,value,g_BossActionTuning,"Boss.AttackProfile.")) continue;
        if (!std::string_view(key).starts_with("Boss.")) continue;
        const auto suffix=std::string_view(key).substr(5);
        for(const auto& field:EnemyProfileFields::Scalars)
            if(suffix==field.Key){g_BossActionTuning.*field.Member=value;break;}
    }
    if(std::none_of(values.begin(),values.end(),[](const auto& item){return item.first=="Boss.WalkSpeed";}))
        g_BossActionTuning.EnemyWalkSpeed=g_BossActionTuning.EnemyMoveSpeed;
    g_ModelPbr = ResolveModelPbrValues(values);
    LoadTransitionTrims(values);

	g_LightTuning.Direction.Normalize();
	g_LastFileMessage = "Load succeeded: " + std::to_string(loadedCount) +
		" values: " + PathToUtf8(tuningFilePath);
	LogLoadedTuning(loadedCount,PathToUtf8(tuningFilePath));
	return true;
}

bool GameTuning::SaveLocomotionBlendSpaceChoice()
{return SaveLocomotionBlendSpaceChoice(ResolveTuningFilePath());}

bool GameTuning::SaveLocomotionBlendSpaceChoice(const std::filesystem::path& path)
{
    try
    {
        std::string original;
        if(std::filesystem::exists(path))
        {
            std::vector<std::pair<std::string,float>> verified;
            if(!ReadTuningValues(path,verified))return false;
            std::ifstream input(path,std::ios::binary);
            if(!input)return false;
            original.assign(std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>());
            if(input.bad())return false;
        }
        std::string changed=original;
        const char* enabled=g_AnimationTuning.UseLocomotionBlendSpace>=.5f?"1":"0";
        std::size_t valueStart=std::string::npos,valueLength=0;
        for(std::size_t first=0;first<original.size();)
        {
            const auto newline=original.find('\n',first);
            const auto next=newline==std::string::npos?original.size():newline+1;
            std::string_view line(original.data()+first,next-first);
            const std::size_t bom=line.starts_with("\xEF\xBB\xBF")?3:0;
            line.remove_prefix(bom);
            const auto equal=line.find('=');
            const auto nameStart=line.find_first_not_of(" \t");
            if(nameStart!=std::string_view::npos && equal>nameStart && equal!=std::string_view::npos)
            {
                const auto nameEnd=line.find_last_not_of(" \t",equal-1);
                if(line.substr(nameStart,nameEnd-nameStart+1)==LocomotionBlendSpaceKey)
                {
                    const auto start=line.find_first_not_of(" \t",equal+1);
                    if(start!=std::string_view::npos)
                    {
                        const auto end=line.find_first_of(" \t\r\n#;",start);
                        valueStart=first+bom+start;
                        valueLength=(end==std::string_view::npos?line.size():end)-start;
                    }
                }
            }
            first=next;
        }
        if(valueStart!=std::string::npos)
            changed.replace(valueStart,valueLength,enabled);
        else
        {
            const char* newline=original.find("\r\n")!=std::string::npos?"\r\n":"\n";
            if(!changed.empty() && changed.back()!='\n')changed+=newline;
            changed+=std::string(LocomotionBlendSpaceKey)+'='+enabled+newline;
        }
        if(changed==original)return true;

        if(!path.parent_path().empty())std::filesystem::create_directories(path.parent_path());
        auto temporary=path;temporary+=L".blendspace.tmp."+std::to_wstring(GetCurrentProcessId());
        std::ofstream out(temporary,std::ios::binary|std::ios::trunc);
        out.write(changed.data(),static_cast<std::streamsize>(changed.size()));
        out.close();
        if(out && MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            return true;
        std::error_code ignored;
        std::filesystem::remove(temporary,ignored);
        return false;
    }
    catch (...)
    {
        return false;
    }
}

bool GameTuning::ReloadLocomotionBlendSpaceChoice()
{
    std::vector<std::pair<std::string,float>> values;
    if(!ReadTuningValues(ResolveTuningFilePath(),values))return false;
    g_AnimationTuning.UseLocomotionBlendSpace=0.f;
    for(const auto& [key,value]:values)
        if(key==LocomotionBlendSpaceKey)AssignFloat(key,value);
    return true;
}

bool GameTuning::SaveModelPbr()
{
	return SaveModelPbr(ResolveTuningFilePath());
}

bool GameTuning::SaveModelPbr(const std::filesystem::path& path)
{
	std::filesystem::path temporary;
	try
	{
		std::string original;
		if (std::filesystem::exists(path))
		{
			std::ifstream input(path, std::ios::binary);
			if (!input)
			{
				g_LastModelPbrFileMessage = "保存先の調整ファイルを開けませんでした。";
				return false;
			}
			original.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
			std::istringstream originalStream(original);
			TuningValues originalValues;
			if (input.bad() || !ReadTuningValues(originalStream, originalValues, true))
			{
				g_LastModelPbrFileMessage = "調整ファイルの形式を確認できず、PBRを保存できませんでした。";
				return false;
			}
		}

		std::ostringstream formatted;
		formatted.imbue(std::locale::classic());
		formatted << std::setprecision(std::numeric_limits<float>::max_digits10);
		WriteModelPbrValues(formatted);
		const std::string merged = MergeModelPbrText(original, formatted.str());
		std::istringstream mergedStream(merged);
		TuningValues verified;
		if (!ReadTuningValues(mergedStream, verified))
		{
			g_LastModelPbrFileMessage = "PBRの数値が無効なため保存できませんでした。";
			return false;
		}

		if (merged != original)
		{
			if (!path.parent_path().empty()) std::filesystem::create_directories(path.parent_path());
			temporary = path;
			temporary += L".pbr.tmp." + std::to_wstring(GetCurrentProcessId());
			std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
			output.write(merged.data(), static_cast<std::streamsize>(merged.size()));
			output.close();
			bool replaced = false;
			DWORD replaceError = ERROR_SUCCESS;
			if (output)
			{
				for (int attempt = 0; attempt < 6; ++attempt)
				{
					if (MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
					{
						replaced = true;
						break;
					}
					replaceError = GetLastError();
					if (replaceError != ERROR_SHARING_VIOLATION && replaceError != ERROR_LOCK_VIOLATION &&
						replaceError != ERROR_ACCESS_DENIED) break;
					Sleep(20);
				}
			}
			if (!replaced)
			{
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				g_LastModelPbrFileMessage = "PBRを保存できませんでした。保存済みの設定は保持しています。" +
					std::string(" Windows error ") + std::to_string(output ? replaceError : ERROR_WRITE_FAULT);
				return false;
			}
		}

		g_LastModelPbrFileMessage = "3対象のPBRを保存しました。";
		return true;
	}
	catch (...)
	{
		std::error_code ignored;
		if (!temporary.empty()) std::filesystem::remove(temporary, ignored);
		g_LastModelPbrFileMessage = "PBRの保存中にエラーが発生しました。";
		return false;
	}
}

bool GameTuning::LoadModelPbr()
{
	return LoadModelPbr(ResolveTuningFilePath());
}

bool GameTuning::LoadModelPbr(const std::filesystem::path& path)
{
	TuningValues values;
	if (!ReadTuningValues(path, values))
	{
		g_LastModelPbrFileMessage = "PBRを読み込めませんでした。現在の値は保持しています。";
		return false;
	}
	g_ModelPbr = ResolveModelPbrValues(values);
	g_LastModelPbrFileMessage = "3対象のPBRを読み込みました。";
	return true;
}

const char* GameTuning::GetLastModelPbrFileMessage()
{
	return g_LastModelPbrFileMessage.c_str();
}

bool GameTuning::SavePbrTuning()
{
	return PbrTuning::Save(ResolveTuningFilePath().parent_path() / "PbrTuning.txt");
}

bool GameTuning::LoadPbrTuning()
{
	return PbrTuning::Load(ResolveTuningFilePath().parent_path() / "PbrTuning.txt");
}

const char* GameTuning::GetPbrTuningFilePath()
{
	static const auto text = PathToUtf8(ResolveTuningFilePath().parent_path() / "PbrTuning.txt");
	return text.c_str();
}

const char* GameTuning::GetLastFileMessage()
{
	return g_LastFileMessage.c_str();
}

const char* GameTuning::GetTuningFilePath()
{
	return GetResolvedTuningFilePathText().c_str();
}

void GameTuning::ShowOverlay()
{
#if defined(_DEBUG)
    g_ShowOverlay=true;
#endif
}

bool GameTuning::IsOverlayVisible()
{
#if defined(_DEBUG)
	return g_ShowOverlay;
#else
	// Release cannot expose developer tools, regardless of stored/runtime state.
	return false;
#endif
}

void GameTuning::AddFloat(float& value, float add, float minValue, float maxValue)
{
	// 調整中に極端な値へ飛んでゲームが壊れないよう、必ず範囲内に収める。
	value = std::clamp(value + add, minValue, maxValue);
}


const std::vector<GameTuning::TransitionTrimEntry>& GameTuning::GetTransitionTrims(){return g_TransitionTrims;}
void GameTuning::RestoreTransitionTrims(const std::vector<TransitionTrimEntry>& values){g_TransitionTrims=values;}
