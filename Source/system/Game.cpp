#include "BloodEffect.h"
#include "development/AttackResponseMetrics.h"
#include "Game.h"
#include "AnimationEditorScene.h"
#include "Application.h"
#include "Renderer.h"
#include "Input.h"
#include "SceneLighting.h"
#include "DebugTuningOverlay.h"
#include "GameTuning.h"
#include "PresentationTrial.h"
#include "HunterPlayer.h"
#include "Enemy.h"
#include "EnemyAnimationAssets.h"
#include "DungeonBossAssets.h"
#include "EnemyTransition.h"
#include "StageResourceCache.h"
#include "MainPlayerMotionPaths.h"
#include "CameraVisibility.h"
#include "FieldGround.h"
#include "RandomDungeon.h"
#include "ActorBodyCollision.h"
#include "FlameTorch.h"
#include "DungeonTorchSet.h"
#include "CharacterTorchShadow.h"
#include "PointLighting.h"
#include "RuntimeDebugTool.h"
#include "LoadingScene.h"
#include "sound.h"
#include "SpatialSound.h"
#include "WeaponImpactAudio.h"
#include "SwordImpactShake.h"
#include "development/DebugBridge.h"
#include "development/FeedbackValidation.h"
#include "development/PerformanceProfiler.h"
#include "development/StageObjectEditor.h"

#include <mmsystem.h>
#include <filesystem>
#include <fstream>
#include <cstring>
#include "imgui/imgui.h"

#include <algorithm>
#include <array>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <random>
#include <string_view>
#include <vector>

#if defined(_DEBUG)
#include "../../Tools/Validation/AttackPolishReview.inl"
#include "../../Tools/Validation/TorchBillboardReview.inl"
#include "../../Tools/Validation/TorchShadowReview.inl"
#include "../../Tools/Validation/GameplayContactReview.inl"
#include "../../Tools/Validation/BloodImpactReview.inl"
#include "../../Tools/Validation/BodyBloodReview.inl"
#include "../../Tools/Validation/PlayerFillReview.inl"
#include "PlayerModelAssets.h"
#include "../../Tools/Validation/GripClearReview.inl"
#include "../../Tools/Validation/WeaponSlowReview.inl"
#include "../../Tools/Validation/WindowModeReview.inl"
#include "../../Tools/Validation/SwordVisibilityReview.inl"
#include "../../Tools/Validation/MovementTurningReview.inl"
#include "../../Tools/Validation/ControllerR2Review.inl"
#include "../../Tools/Validation/StickyUIStaminaReview.inl"
#include "../../Tools/Validation/FeedbackSprintReview.inl"
#include "../../Tools/Validation/ParryRegressionReview.inl"
#include "../../Tools/Validation/PatrolBossReview.inl"
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
// Separate opt-in Release QA build; absent from the shipped Release binary.
#include "../../Tools/Validation/ReleaseCombatReview.inl"
#endif

#if defined(_DEBUG) || defined(CODEX_RELEASE_COMBAT_QA)
#include "../../Tools/Validation/CameraMotionReview20261031.inl"
#endif
#if defined(_DEBUG)
#include "../../Tools/Validation/CameraDirectionalImpactReview.inl"
#include "../../Tools/Validation/CameraVisibilityReview20261101.inl"
#include "../../Tools/Validation/AnimationSourceReview20261101.inl"
#include "../../Tools/Validation/Attack12Review20261101.inl"
#include "../../Tools/Validation/ClearBloodReview20261103.inl"
#include "../../Tools/Validation/WallReverseReview20261105.inl"
#include "../../Tools/Validation/MotionPauseReview20261105.inl"
#endif

#pragma comment(lib, "winmm.lib")

namespace
{
	struct PlayerShadowLighting
	{
		DirectX::SimpleMath::Vector3 Direction = DirectX::SimpleMath::Vector3(-0.45f, -1.0f, 0.55f);
		DirectX::SimpleMath::Vector3 FootPosition = DirectX::SimpleMath::Vector3::Zero;
		int DominantPointLightIndex = -1;
		float PointLightShadowAmount = 0.0f;
	};

	PlayerShadowLighting ResolvePlayerShadowLighting(Player& player, const ShadowTuning& shadow)
	{
		using namespace DirectX::SimpleMath;
		PlayerShadowLighting result{};
		result.FootPosition = player.GetPosition() + Vector3(0.0f, 0.03f, 0.0f);
		Vector3 directional = SceneLighting::DirectionalDirection();
		if (directional.LengthSquared() < 0.0001f) directional = Vector3(-0.45f, -1.0f, 0.55f);
		directional.Normalize();
		// The shared shadow map represents the directional light only. Torch shadows
		// are rendered independently by CharacterTorchShadow, so approaching a torch
		// can never rotate this map or use its visibility to remove point-light energy.
		result.Direction = directional;
		result.DominantPointLightIndex = -1;
		result.PointLightShadowAmount = 0.0f;
		return result;
	}

	template<class Sample>
	std::vector<unsigned char> BuildMonoWave(float durationSec, Sample sampleAt)
	{
		constexpr std::uint32_t sampleRate = 44100;
		constexpr std::uint16_t channels = 1;
		constexpr std::uint16_t bitsPerSample = 16;
		const std::uint32_t sampleCount = static_cast<std::uint32_t>(sampleRate * durationSec);
		const std::uint32_t dataSize = sampleCount * sizeof(std::int16_t);
		std::vector<unsigned char> wave(44u + dataSize, 0u);

		auto write16 = [&wave](std::size_t offset, std::uint16_t value)
		{
			wave[offset] = static_cast<unsigned char>(value & 0xffu);
			wave[offset + 1] = static_cast<unsigned char>((value >> 8) & 0xffu);
		};
		auto write32 = [&wave](std::size_t offset, std::uint32_t value)
		{
			for (int i = 0; i < 4; ++i)
				wave[offset + i] = static_cast<unsigned char>((value >> (i * 8)) & 0xffu);
		};
		wave[0] = 'R'; wave[1] = 'I'; wave[2] = 'F'; wave[3] = 'F';
		write32(4, 36u + dataSize);
		wave[8] = 'W'; wave[9] = 'A'; wave[10] = 'V'; wave[11] = 'E';
		wave[12] = 'f'; wave[13] = 'm'; wave[14] = 't'; wave[15] = ' ';
		write32(16, 16u);
		write16(20, 1u);
		write16(22, channels);
		write32(24, sampleRate);
		write32(28, sampleRate * channels * bitsPerSample / 8u);
		write16(32, channels * bitsPerSample / 8u);
		write16(34, bitsPerSample);
		wave[36] = 'd'; wave[37] = 'a'; wave[38] = 't'; wave[39] = 'a';
		write32(40, dataSize);

		for (std::uint32_t i = 0; i < sampleCount; ++i)
		{
			const float time = static_cast<float>(i) / sampleRate;
			write16(44u + i * 2u, static_cast<std::uint16_t>(sampleAt(time)));
		}
		return wave;
	}

	std::vector<unsigned char> BuildHitWave(float weight)
	{
		constexpr float pi = 3.14159265358979323846f;
		const float durationSec = 0.13f + weight * 0.07f;
		return BuildMonoWave(durationSec, [=, noiseState = std::uint32_t{0x51A7C3D9u}](float time) mutable {
			const float normalized = time / durationSec;
			const float envelope = std::exp(-(24.0f - weight * 12.0f) * normalized);
			noiseState ^= noiseState << 13;
			noiseState ^= noiseState >> 17;
			noiseState ^= noiseState << 5;
			const float noise = static_cast<float>(noiseState & 0xffffu) / 32767.5f - 1.0f;
			const float metal = std::sin(2.0f * pi * 920.0f * time) * 0.55f +
				std::sin(2.0f * pi * 1370.0f * time) * 0.28f;
			return static_cast<std::int16_t>(
				std::clamp((metal * 0.7f + noise * 0.38f + weight * 0.5f * std::sin(2.0f * pi * 115.0f * time)) * envelope, -1.0f, 1.0f) * 24500.0f);
		});
	}

	std::vector<unsigned char> BuildMenuWave(float durationSec, float startHz, float endHz)
	{
		constexpr float twoPi = 6.28318530717958647692f;
		return BuildMonoWave(durationSec, [=](float time) {
			const float progress = time / durationSec;
			const float phase = twoPi * time * (startHz + 0.5f * (endHz - startHz) * progress);
			const float attack = (std::min)(1.0f, time / 0.003f);
			const float tail = 1.0f - progress;
			const float tone = 0.62f * std::sin(phase) + 0.13f * std::sin(phase * 2.07f);
			return static_cast<std::int16_t>(tone * attack * tail * tail * 24500.0f);
		});
	}

	std::vector<unsigned char> BuildEnemyAwarenessWave(bool spottedPlayer)
	{
		return BuildMonoWave(spottedPlayer ? 0.29f : 0.19f, [spottedPlayer](float time) {
			const auto strike = [](float elapsed, float duration, float startHz, float endHz) {
				if (elapsed < 0.0f || elapsed >= duration) return 0.0f;
				constexpr float twoPi = 6.28318530717958647692f;
				const float progress = elapsed / duration;
				const float phase = twoPi * elapsed * (startHz + 0.5f * (endHz - startHz) * progress);
				const float attack = (std::min)(1.0f, elapsed / 0.007f);
				const float tail = 1.0f - progress;
				const float tone = 0.58f * std::sin(phase) + 0.24f * std::sin(phase * 2.11f) +
					0.10f * std::sin(phase * 3.81f);
				return tone * attack * tail * tail;
			};
			const float sample = spottedPlayer ?
				0.78f * strike(time, 0.10f, 330.0f, 430.0f) +
				strike(time - 0.105f, 0.185f, 500.0f, 450.0f) :
				strike(time, 0.19f, 255.0f, 170.0f);
			return static_cast<std::int16_t>(sample * 28000.0f);
		});
	}

	void PlayMenuCue(Sound* sound, SOUND_LABEL label)
	{
		if (!sound || !sound->HasSound(label)) return;
		sound->Play(label, 0.40f, 1.0f);
#if defined(_DEBUG)
		constexpr const char* names[] = {"MenuOpen", "MenuMove", "MenuConfirm", "MenuBack"};
		std::cout << "[AudioEvent] " << names[label - SOUND_LABEL_MENU_OPEN] << std::endl;
#endif
	}
}

Game* Game::m_Instance = nullptr;

Game::Game() = default;

Game::~Game()
{
	delete m_PendingPreparedScene;
	delete m_Scene;
	DeleteAllObject();
}

HRESULT Game::Init()
{
	// Game本体を先に作り、以降のシステムからGetInstanceで参照できるようにする。
	m_Instance = new Game;

	// DirectX描画と入力を初期化する。
	const HRESULT rendererResult = Renderer::Init();
	if (FAILED(rendererResult)) return rendererResult;
	Input::Create();

	// ゲーム用に軽量化したPCM WAVを既存XAudio2経路へ読み込む。
	// 音声デバイスが使えない環境でもゲーム本体は継続できるよう失敗時は無音にする。
	m_Instance->m_Sound = std::make_unique<Sound>();
	if (FAILED(m_Instance->m_Sound->Init()))
	{
		m_Instance->m_Sound.reset();
	}

	if (m_Instance->m_Sound) {
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_ATTACK_HIT_LIGHT, BuildHitWave(0.0f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_ATTACK_HIT_HEAVY, BuildHitWave(0.55f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_CHARGE_ATTACK_HIT, BuildHitWave(1.0f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_PARRY_RIPOSTE, BuildHitWave(.85f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_GUARD_BLOCK, WeaponImpactAudio::Wave(WeaponImpactAudio::Kind::Block));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_JUST_GUARD, WeaponImpactAudio::Wave(WeaponImpactAudio::Kind::Just));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_WEAPON_WALL, WeaponImpactAudio::Wave(WeaponImpactAudio::Kind::Wall));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_MENU_OPEN, BuildMenuWave(.15f, 250.0f, 410.0f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_MENU_MOVE, BuildMenuWave(.055f, 700.0f, 510.0f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_MENU_CONFIRM, BuildMenuWave(.135f, 465.0f, 660.0f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_MENU_BACK, BuildMenuWave(.11f, 410.0f, 247.0f));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_ENEMY_HEARD_FOOTSTEPS, BuildEnemyAwarenessWave(false));
        m_Instance->m_Sound->RegisterHitWave(SOUND_LABEL_ENEMY_SPOTTED_PLAYER, BuildEnemyAwarenessWave(true));
    }
    // 実行中に触る調整値、シーンライト、ImGuiデバッグツールを準備する。
	GameTuning::InitDefaults();
	GameTuning::LoadFromFile();
	PresentationTrial::Load();
	GameTuning::LoadPbrTuning();
	// Debug-only localhost bridge starts after tuning has loaded, so its first
	// published snapshot reflects the values actually used by this run.
	CombatTuning::DebugBridge::Instance().Start();
	if (m_Instance->m_Sound)
	{
		m_Instance->m_Sound->SetBgmVolume(GameTuning::Audio().BgmVolume);
	}
	SceneLighting::Apply(false);
	if (!DebugTuningOverlay::Init(Renderer::GetDevice(), Renderer::GetDeviceContext())) return E_FAIL;

	// カメラを初期化し、最初はタイトルシーンから開始する。
	m_Instance->m_Camera.Init();
	m_Instance->m_Scene = new TitleScene;
	if (m_Instance->m_Sound) m_Instance->m_Sound->Play(SOUND_LABEL_BGM_TITLE);
#if defined(_DEBUG)
	#include "../../Tools/Validation/EnemyNoticeTurnReview.inl"
	#include "../../Tools/Validation/BossAnimationReview.inl"
    #include "../../Tools/Validation/EnemyProfileReview.inl"
    #include "../../Tools/Validation/RenderSettingsReview.inl"
    #include "../../Tools/Validation/PlannerTuningReview.inl"
    if(std::wstring_view(GetCommandLineW()).find(L"--validate-patrol-facing")!=std::wstring_view::npos)
        PostQuitMessage(PatrolBossReview::RunPatrol());
    if(std::wstring_view(GetCommandLineW()).find(L"--validate-parry-regression")!=std::wstring_view::npos)
        PostQuitMessage(ParryRegressionReview::Run());
    if(std::wstring_view(GetCommandLineW()).find(L"--validate-attack-turn")!=std::wstring_view::npos)
        PostQuitMessage(ParryRegressionReview::RunTurnChecks());
	if(std::wstring_view(GetCommandLineW()).find(L"--validate-camera-directional-impact")!=std::wstring_view::npos){
		const int result=CameraDirectionalImpactReview::Run();
		std::cout<<"[CameraDirectionalImpactReview] result="<<result<<'\n';
		PostQuitMessage(result);
	}
	if (std::wstring(GetCommandLineW()).find(L"--validate-pose-editor") != std::wstring::npos ||
		std::wstring(GetCommandLineW()).find(L"--validate-workshop-editing") != std::wstring::npos ||
        std::wstring(GetCommandLineW()).find(L"--validate-planner-workshop") != std::wstring::npos ||
        std::wstring(GetCommandLineW()).find(L"--validate-boss-workshop") != std::wstring::npos ||
        std::wstring(GetCommandLineW()).find(L"--validate-workshop-trajectory") != std::wstring::npos ||
        std::wstring(GetCommandLineW()).find(L"--check-sword-frame-input") != std::wstring::npos ||
        std::wstring(GetCommandLineW()).find(L"--review-workshop-trajectory") != std::wstring::npos ||
        std::wstring(GetCommandLineW()).find(L"--validate-motion-connection") != std::wstring::npos)
		m_Instance->ApplySceneChange(ANIMATION_EDITOR);
#endif
	return S_OK;
}

void Game::Update()
{
#if defined(_DEBUG)
    MotionPauseReview20261105::BeforeInput(*m_Instance);
#endif
	// 入力を最初に更新して、このフレームのキー/マウス状態を各処理で使えるようにする。
	{ PerformanceProfiler::Scope profile(PerformanceProfiler::Section::Input); Input::Update(); }
#if defined(_DEBUG)
    #include "../../Tools/Validation/SceneTransitionReview.inl"
#endif
	// Releaseでも同一条件を再現する性能検証。マーカーが無い通常起動では入力を変更しない。
	static const bool actionPerformanceValidation = std::filesystem::exists("action-performance-validation.enabled");
	static float actionPerformanceElapsed = -1.0f;
	static bool validationHitTriggered = false;
	static bool validationDeathTriggered = false;
	static bool validationLockSetup = false;
	static bool validationWarmupReset = false;
	if (actionPerformanceValidation)
	{
		if (m_Instance->m_CurrentSceneName == TITLE)
		{
			m_Instance->ApplySceneChange(LOADING);
		}
		else if (m_Instance->m_CurrentSceneName == STAGE1)
		{
			if (actionPerformanceElapsed < 0.0f) actionPerformanceElapsed = 0.0f;
			else actionPerformanceElapsed += Application::GetDeltaTime();
			const float t = actionPerformanceElapsed;
			if (!validationWarmupReset && t >= 1.0f)
			{
				Application::ResetActionPerformanceStats();
				validationWarmupReset = true;
			}
			const bool walk = t >= 3.0f && t < 7.0f;
			const bool run = t >= 7.0f && t < 14.5f;
			const bool reverse = t >= 12.2f && t < 14.5f;
			Player* validationPlayer = m_Instance->GetFirstObject<Player>();
			bool attackPulse = t >= 16.0f && t < 16.08f;
			if (t >= 16.0f && t < 20.0f && validationPlayer && validationPlayer->GetNextComboAttack() != 0 &&
				!validationPlayer->IsComboInputBuffered())
			{
				const float actionRate = validationPlayer->GetActionNormalizedTime();
				attackPulse = actionRate >= validationPlayer->GetCurrentComboAcceptStartRate() &&
					actionRate <= validationPlayer->GetCurrentComboAcceptEndRate();
			}
			const bool charge = t >= 22.0f && t < 25.0f;
			const bool dodgePulse = t >= 27.0f && t < 27.08f;
			const bool lockPulse = t >= 30.0f && t < 30.08f;
			Input::SetPerformanceValidationInput(walk || (run && !reverse), reverse, run, attackPulse || charge, dodgePulse, lockPulse);
			if (!validationLockSetup && t >= 29.5f)
			{
				Player* player = m_Instance->GetFirstObject<Player>();
				Enemy* enemy = m_Instance->GetFirstObject<Enemy>();
				if (player && enemy) player->SetDebugPosition(enemy->GetPosition() + DirectX::SimpleMath::Vector3(-4.0f, 2.0f, 0.0f));
				validationLockSetup = true;
			}
			if (!validationHitTriggered && t >= 34.0f)
			{
				if (Player* player = m_Instance->GetFirstObject<Player>()) player->TriggerDebugHitReaction();
				validationHitTriggered = true;
			}
			if (!validationDeathTriggered && t >= 36.0f)
			{
				if (Player* player = m_Instance->GetFirstObject<Player>())
					player->ApplyDamage(player->GetHp(), player->GetPosition() - DirectX::SimpleMath::Vector3::UnitZ);
				validationDeathTriggered = true;
			}
			if (t >= 38.2f) DestroyWindow(Application::GetWindow());
		}
	}
#if defined(_DEBUG)
    FeedbackValidation::Tick();
#endif

	#include "../../Tools/Validation/AttackResponseValidation.inl"
	#include "../../Tools/Validation/HunterMotionValidation.inl"
#if defined(_DEBUG)
    AttackPolishReview::Before(*m_Instance);
    TorchBillboardReview::Before(*m_Instance);
    TorchShadowReview::Before(*m_Instance);
    GameplayContactReview::Before(*m_Instance);
    BloodImpactReview::Before(*m_Instance);
    BodyBloodReview::Before(*m_Instance);
    PlayerFillReview::Before(*m_Instance);
    GripClearReview::Before(*m_Instance);
    WeaponSlowReview::Before(*m_Instance);
    WindowModeReview::Before(*m_Instance);
    SwordVisibilityReview::Before(*m_Instance);
    MovementTurningReview::Before(*m_Instance);
    ControllerR2Checks::Before(*m_Instance);
    StickyUIStaminaReview::Before(*m_Instance);
    FeedbackSprintReview::Before(*m_Instance);
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    FeedbackSprintReview::Before(*m_Instance);
#endif
#if defined(_DEBUG) || defined(CODEX_RELEASE_COMBAT_QA)
    CameraMotionReview20261031::Before(*m_Instance);
#endif
#if defined(_DEBUG)
    CameraVisibilityReview20261101::Before(*m_Instance);
    AnimationSourceReview20261101::Before(*m_Instance);
    Attack12Review20261101::Before(*m_Instance);
    ClearBloodReview20261103::Before(*m_Instance);
    WallReverseReview20261105::Before(*m_Instance);
    MotionPauseReview20261105::Before(*m_Instance);
#endif

	// デバッグ調整値と登録済みツールを更新する。
	{
	PerformanceProfiler::Scope debugToolsProfile(PerformanceProfiler::Section::DebugTools);
	if (m_Instance->m_StageMenu == StageMenu::Closed) GameTuning::UpdateFromKeyboard();
    static bool previouslyUiMouse = false;
    static bool previouslyActive = true;
    const bool uiMouse = DebugTuningOverlay::WantsMouseCapture();
    const bool active = Application::IsGameWindowActive()
#if defined(_DEBUG) || defined(CODEX_RELEASE_COMBAT_QA)
        || FeedbackSprintReview::IsSimulating() || CameraMotionReview20261031::IsSimulating()
#if defined(_DEBUG)
        || CameraVisibilityReview20261101::IsSimulating()
        || AnimationSourceReview20261101::IsSimulating()
        || Attack12Review20261101::IsSimulating()
        || StickyUIStaminaReview::Enabled()
        || ClearBloodReview20261103::IsSimulating()
        || WallReverseReview20261105::IsSimulating()
        || MotionPauseReview20261105::IsSimulating()
#endif
#endif
        ;
    if (uiMouse || previouslyUiMouse) Input::SuppressGameMouse();
    const bool menuOwnsInput = m_Instance->m_StageMenu != StageMenu::Closed;
    if (menuOwnsInput || uiMouse || previouslyUiMouse || !active || !previouslyActive || DebugTuningOverlay::WantsKeyboardCapture()) {
        if (!menuOwnsInput) {
            if (auto* player = m_Instance->GetFirstObject<Player>()) player->ClearBufferedControlInput();
        }
        AttackResponseMetrics::consumedInput = AttackResponseMetrics::lastInput;
        AttackResponseMetrics::consumedDodge = AttackResponseMetrics::lastDodge;
    } else {
        if (Input::IsAttackPressed()) AttackResponseMetrics::Input();
        if (Input::IsDodgePressed()) AttackResponseMetrics::DodgeInput();
    }
    previouslyUiMouse = uiMouse;
    previouslyActive = active;
	// Apply external commands at a deterministic main-thread boundary before
	// any Player/Enemy update reads the tuning values.
	CombatTuning::DebugBridge::Instance().UpdateOnGameThread();
	// ImGuiで変更したBGM音量を再生中のBGMへ即時反映する。SE音量は変更しない。
	if (m_Instance->m_Sound)
	{
		m_Instance->m_Sound->SetBgmVolume(GameTuning::Audio().BgmVolume);
	}
	RuntimeDebugToolRegistry::UpdateTools();


	// ここまでをDebugツール・調整値同期として計測する。
	}

	// Transition time is independent of gameplay pause and hit stop.
	if (m_Instance->UpdateTransition()) return;
	if (m_Instance->UpdateStageMenu()) return;
	// HitStop中も入力とDebug UIは更新するが、Scene/Objectの時間だけを止める。
	if (m_Instance->m_HitStopRemainingSec > 0.0f)
	{
		if (m_Instance->m_StageMenu == StageMenu::Closed && !GameTuning::IsOverlayVisible() &&
			!DebugTuningOverlay::WantsKeyboardCapture())
			if (auto* player = m_Instance->GetFirstObject<Player>()) player->BufferGuardPressDuringHitStop();
		m_Instance->m_Camera.UpdateShake(Application::GetDeltaTime());
		m_Instance->m_HitStopRemainingSec = (std::max)(
			0.0f,
			m_Instance->m_HitStopRemainingSec - Application::GetDeltaTime());
		return;
	}

#if defined(_DEBUG)
	if (Input::GetKeyTrigger(VK_F2) && m_Instance->m_CurrentSceneName != ANIMATION_EDITOR &&
		m_Instance->m_CurrentSceneName != LOADING)
		m_Instance->RequestSceneChange(ANIMATION_EDITOR);
#endif

	// シーン固有の処理を更新する。
	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::Scene);
		m_Instance->m_IsUpdatingScene = true;
		m_Instance->m_Scene->Update();
		m_Instance->m_IsUpdatingScene = false;
	}
	if (m_Instance->m_Transition.Active()) return;

	// Gameが所有している全Objectを更新する。
	if (!m_Instance->m_WorldPaused)
	{
		for (auto& object : m_Instance->m_Objects)
		{
			const PerformanceProfiler::Section section = dynamic_cast<Player*>(object.get()) ? PerformanceProfiler::Section::Player :
				dynamic_cast<Enemy*>(object.get()) ? PerformanceProfiler::Section::Enemy :
				dynamic_cast<FlameTorch*>(object.get()) ? PerformanceProfiler::Section::Torch : PerformanceProfiler::Section::OtherUpdate;
			PerformanceProfiler::Scope profile(section);
			object->Update();
            if (m_Instance->IsHitStopActive()) break;
		}
		if (auto* stage = dynamic_cast<Stage1Scene*>(m_Instance->m_Scene))
			stage->RecordDungeonVisit();
	}

#if defined(_DEBUG)
	// Combat analysis observes the fully-updated frame on the game thread. A
	// fixed stack array avoids the allocating GetObjects<T>() helper here.
	std::array<Enemy*, CombatTuning::CombatEnemyTrackingCapacity> analysisEnemies{};
	std::size_t analysisEnemyCount = 0;
	for (const auto& object : m_Instance->m_Objects)
	{
		if (Enemy* enemy = dynamic_cast<Enemy*>(object.get()))
		{
			if (analysisEnemyCount < analysisEnemies.size()) analysisEnemies[analysisEnemyCount++] = enemy;
		}
	}
	CombatTuning::DebugBridge::Instance().CaptureCombatAnalysisOnGameThread(
		m_Instance->GetFirstObject<Player>(), analysisEnemies.data(), analysisEnemyCount,
		Application::GetDeltaTime());
#endif

	// Playerを探し、カメラの追従先にする。
#if defined(_DEBUG)
    AttackPolishReview::After(*m_Instance);
#endif
	// 将来プレイヤーが複数になる場合は、ここで対象選択のルールを追加する。
	if (Player* player = m_Instance->GetFirstObject<Player>())
	{
		m_Instance->m_Camera.SetTarget(player->GetPosition());
		m_Instance->m_Camera.SetDodgeHeightLock(player->IsDodging());
		// Use the enemy's position after its update. A brief occlusion does not clear lock-on.
		const Enemy* target = player->GetLockOnTarget();
		const bool locked = target && target->IsAlive();
		m_Instance->m_Camera.SetLockOnTarget(locked, locked ? target->GetPosition() : DirectX::SimpleMath::Vector3::Zero);
	}
	else
	{
		m_Instance->m_Camera.SetDodgeHeightLock(false);
		m_Instance->m_Camera.SetLockOnTarget(false, DirectX::SimpleMath::Vector3::Zero);
	}

	// 追従先を設定した後でカメラ位置を更新する。
	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::Camera);
		float approach=0.0f;
		if(auto* stage=dynamic_cast<Stage1Scene*>(m_Instance->m_Scene);
			stage && stage->IsResultTrial() && stage->GetGameState()==StageGameState::Clear)
		{
			const auto& trial=PresentationTrial::Current();
			const float t=std::clamp(stage->GetEndConditionElapsedSec() /
				(std::max)(trial.CameraMoveSec,.05f),0.f,1.f);
			approach=trial.ResultCameraApproach*t*t*(3.f-2.f*t);
		}
		m_Instance->m_Camera.SetPresentationApproach(approach);
		m_Instance->m_Camera.Update();
		m_Instance->m_Camera.UpdateShake(Application::GetDeltaTime());
	}
	if (!m_Instance->m_WorldPaused && m_Instance->m_CurrentSceneName == STAGE1)
	{
		const auto view = m_Instance->m_Camera.GetVisibilityFrustum();
		m_Instance->VisitObjects([&](Object* object) {
			if (auto* enemy = dynamic_cast<Enemy*>(object)) enemy->UpdateVisibleAnimation(view);
		});
	}
#if defined(_DEBUG) || defined(CODEX_RELEASE_COMBAT_QA)
    CameraMotionReview20261031::AfterCamera(*m_Instance);
#endif
#if defined(_DEBUG)
	TorchBillboardReview::AfterCamera(*m_Instance);
	TorchShadowReview::AfterCamera(*m_Instance);
    GameplayContactReview::AfterCamera(*m_Instance);
    BloodImpactReview::AfterCamera(*m_Instance);
    BodyBloodReview::AfterCamera(*m_Instance);
    PlayerFillReview::AfterCamera(*m_Instance);
    GripClearReview::AfterCamera(*m_Instance);
    WeaponSlowReview::AfterCamera(*m_Instance);
    SwordVisibilityReview::AfterCamera(*m_Instance);
    MovementTurningReview::AfterCamera(*m_Instance);
    StickyUIStaminaReview::AfterCamera(*m_Instance);
    FeedbackSprintReview::AfterCamera(*m_Instance);
    WallReverseReview20261105::AfterCamera(*m_Instance);
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    FeedbackSprintReview::AfterCamera(*m_Instance);
#endif
	// Deliver observations after every object and camera visitor has finished.
	// Notifications created by a receiver wait for the next update.
	m_Instance->m_CombatHitSignal.DeliverPending();
}

void Game::Draw()
{
	// 画面用の色描画より先に、Player周辺を追従するDirectional Lightの深度を作る。
	// UI・Effect・Debugは対象外にし、Stage / Player / EnemyだけをCasterとして再描画する。
	const bool drawsWorld = m_Instance->m_Scene->DrawsWorldObjects();
    const auto* titlePreview=dynamic_cast<TitleScene*>(m_Instance->m_Scene);
    const bool rendersTitle=titlePreview && titlePreview->IsTrial();
    const PbrTuning::SceneScope renderSettings(rendersTitle);
    const bool rendersWorld=drawsWorld || rendersTitle;
	PbrTuning::PrepareWorld(rendersWorld);
	// The current camera and torch transforms are ready before lighting and shadows bind their slots.
	SceneLighting::Apply(drawsWorld);
	// 2D Sceneは従来のBackBufferへ直接描画し、ゲーム中だけHDR/Bloomを使う。
	Renderer::SetWorldPostProcessEnabled(rendersWorld);
	Renderer::SetCombatPostActive(drawsWorld);
	const ShadowTuning& shadow = GameTuning::Shadow();
	const float shadowMultiplier = PbrTuning::ShadowMultiplier();
	Player* shadowPlayer = m_Instance->GetFirstObject<Player>();
	if (m_Instance->m_StageMenu == StageMenu::Closed) SceneLighting::UpdatePlayerFill(drawsWorld && shadowPlayer,
		shadowPlayer ? shadowPlayer->GetPosition() : DirectX::SimpleMath::Vector3::Zero,
		Application::GetDeltaTime());
#if defined(_DEBUG)
    PlayerFillReview::AfterFill(*m_Instance);
#endif
	{
	PerformanceProfiler::Scope shadowProfile(PerformanceProfiler::Section::Shadow);
	if (drawsWorld && shadow.Enabled >= 0.5f && shadowPlayer && shadowMultiplier > 0.0f)
	{
		const bool stageCastsShadow = shadow.StageCasterEnabled >= 0.5f;
		int casterCount = 0;
		for (const auto& object : m_Instance->m_Objects)
		{
			// Player / Enemy floor shadows come exclusively from nearby torches.
			// The directional map retains only stage architecture as its caster.
			if (stageCastsShadow && dynamic_cast<FieldGround*>(object.get())) ++casterCount;
		}
		const PlayerShadowLighting playerShadow = ResolvePlayerShadowLighting(*shadowPlayer, shadow);
		if (Renderer::BeginShadowPass(
			shadowPlayer->GetPosition() + m_Instance->m_Camera.GetForwardXZ() * std::clamp(shadow.ForwardOffset, 0.0f, shadow.AreaSize * 0.25f),
			playerShadow.Direction,
			static_cast<int>(shadow.MapSize),
			shadow.AreaSize,
			shadow.NearPlane,
			shadow.FarPlane,
			static_cast<int>(shadow.DepthBias),
			shadow.SlopeScaledDepthBias,
			shadow.Strength * shadowMultiplier,
			shadow.PcfEnabled >= 0.5f,
			static_cast<int>(shadow.PcfRadius),
			casterCount,
			playerShadow.DominantPointLightIndex,
			playerShadow.PointLightShadowAmount,
			playerShadow.FootPosition,
			0.0f,
			shadow.ContactShadowRadius))
		{
			for (auto& object : m_Instance->m_Objects)
			{
				if (stageCastsShadow && dynamic_cast<FieldGround*>(object.get()))
				{
					object->Draw(&m_Instance->m_Camera);
				}
			}
			Renderer::EndShadowPass();
			#if defined(_DEBUG)
			static unsigned int shadowLogFrame = 0;
			if ((++shadowLogFrame % 300u) == 0u)
			{
				std::cout << "[Shadow] map=" << Renderer::GetShadowMapSize()
					<< " casters=" << Renderer::GetShadowCasterCount()
					<< " draws=" << Renderer::GetShadowDrawCalls()
					<< " cpuMs=" << Renderer::GetShadowPassMilliseconds()
					<< " frameMs=" << (Application::GetDeltaTime() * 1000.0f) << '\n' << std::flush;
			}
			#endif
		}
	}
	else
	{
		Renderer::DisableShadow();
		#if defined(_DEBUG)
		static unsigned int shadowDisabledLogFrame = 0;
		if (drawsWorld && (++shadowDisabledLogFrame % 300u) == 0u)
		{
			std::cout << "[Shadow] disabled frameMs="
				<< (Application::GetDeltaTime() * 1000.0f) << '\n' << std::flush;
		}
		#endif
	}
	}

	// Build at most three torch depth maps. Selection is shared by Player/Enemy,
	// and uses the strongest nearby character influence so no animation is evaluated again.
	Renderer::ResetTorchCharacterShadows();
	if (drawsWorld && shadow.TorchCharacterShadowEnabled >= 0.5f && shadowPlayer && shadowMultiplier > 0.0f)
	{
		using namespace DirectX::SimpleMath;
		struct TorchShadowRequest
		{
			int LightIndex = -1;
			float Score = -1.0f;
			float Range = 0.0f;
			float Opacity = 0.0f;
			Vector3 LightPosition = Vector3::Zero;
			Vector3 TargetPosition = Vector3::Zero;
		};
		std::array<Vector3, CharacterTorchShadow::MaxCharacters> characterPositions{};
		int characterCount = 0;
		for (const auto& object : m_Instance->m_Objects)
		{
			if (Player* player = dynamic_cast<Player*>(object.get()))
				characterPositions[characterCount++] = player->GetPosition();
			else if (Enemy* enemy = dynamic_cast<Enemy*>(object.get()))
			{
				if (characterCount < static_cast<int>(characterPositions.size()))
					characterPositions[characterCount++] = enemy->GetPosition();
			}
			if (characterCount >= static_cast<int>(characterPositions.size())) break;
		}

		std::array<TorchShadowRequest, 3> requests{};
		const TorchTuning& torch = GameTuning::Torch();
		const auto* ground = m_Instance->GetFirstObject<FieldGround>();
		const bool generated = ground && ground->HasRandomDungeon();
		const auto& points = SceneLighting::GetPointLights();
		const int lightCount = generated ? points.Count : std::clamp(PointLighting::Count, 0, PointLighting::MaxLights);
		for (int lightIndex = 0; lightIndex < lightCount; ++lightIndex)
		{
			float intensity, range;
			Vector3 lightPosition;
			if (generated)
			{
				const auto& light = points.Lights[lightIndex];
				intensity = light.ColorIntensity.w;
				range = light.PositionRange.w;
				lightPosition = {light.PositionRange.x, light.PositionRange.y, light.PositionRange.z};
			}
			else
			{
				if (!StageObjectEditor::TorchEnabled(lightIndex)) continue;
				const auto& individual = StageObjectEditor::TorchEntry(lightIndex);
				intensity = individual.LightIntensity < 0.0f ? torch.LightIntensity : individual.LightIntensity;
				range = (std::max)(individual.LightRange < 0.0f ? torch.LightRadius : individual.LightRange, 0.1f);
				lightPosition = StageObjectEditor::GetTorchPosition(
					lightIndex, PointLighting::Positions[lightIndex] + Vector3(0.0f, torch.TorchHeightOffset, 0.0f)) +
					FlameTorch::GetTipOffset(lightIndex) * 0.06f + Vector3(0.0f, 0.28f, 0.0f);
			}
			if (intensity <= 0.0f) continue;
			TorchShadowRequest candidate{};
			candidate.LightIndex = lightIndex;
			candidate.Range = range;
			candidate.LightPosition = lightPosition;
			for (int c = 0; c < characterCount; ++c)
			{
				const Vector3 target = characterPositions[c] + Vector3(0.0f, 1.0f, 0.0f);
				const float normalizedDistance = Vector3::Distance(lightPosition, target) / range;
				const float radial = std::clamp(1.0f - normalizedDistance, 0.0f, 1.0f);
				const float fadeStart = std::clamp(shadow.TorchCharacterShadowFadeStart, 0.0f, 0.95f);
				const float fadeT = std::clamp((normalizedDistance - fadeStart) / (1.0f - fadeStart), 0.0f, 1.0f);
				const float boundaryFade = 1.0f - fadeT * fadeT * (3.0f - 2.0f * fadeT);
				const float score = intensity * radial * radial * boundaryFade;
				if (score > candidate.Score)
				{
					candidate.Score = score;
					candidate.TargetPosition = target;
				}
			}
			if (candidate.Score <= 0.0005f) continue;
			for (TorchShadowRequest& slot : requests)
			{
				if (candidate.Score <= slot.Score) continue;
				std::swap(candidate, slot);
			}
		}

		const int shadowLimit = generated ? SceneLighting::MaxDungeonTorchShadowMaps : static_cast<int>(requests.size());
		const int requestedCount = std::clamp(static_cast<int>(std::round(shadow.TorchCharacterShadowMaxLights)), 1, shadowLimit);
		constexpr float minimumMapOpacity = 0.002f;
		const float opacityScale = shadow.TorchCharacterShadowOpacity * shadow.TorchCharacterShadowStrengthMultiplier * shadowMultiplier;
		const float shadowLightIntensity = (std::max)(generated ? GameTuning::DungeonTorch().LightIntensity : torch.LightIntensity, 0.1f);
		float opacitySum = 0.0f;
		for (int i = 0; i < requestedCount; ++i)
		{
			if (requests[i].LightIndex < 0) continue;
			const float influence = std::clamp(requests[i].Score / shadowLightIntensity, 0.0f, 1.0f);
			// Apply the old map cutoff before increasing contrast, so nearly invisible
			// cast shadows do not create extra depth passes at the edge of the range.
			const float previousOpacity = std::clamp(influence * opacityScale, 0.0f, shadow.TorchCharacterShadowMaxOpacity);
			if (previousOpacity <= minimumMapOpacity) continue;
			// The receiver shader already applies the torch's quadratic falloff.
			// Use a gentler caster fade to retain the visible shadow between torches.
			const float strongerOpacity = std::clamp(std::sqrt(influence) * opacityScale, 0.0f, shadow.TorchCharacterShadowMaxOpacity);
			const float boost = std::clamp((previousOpacity - minimumMapOpacity) / 0.025f, 0.0f, 1.0f);
			requests[i].Opacity = std::lerp(previousOpacity, strongerOpacity, boost);
			opacitySum += requests[i].Opacity;
		}
		const float combinedScale = opacitySum > 0.0f ? (std::min)(1.0f,
			shadow.TorchCharacterShadowMaxCombinedOpacity / opacitySum) : 1.0f;
		for (int slot = 0; slot < requestedCount; ++slot)
		{
			TorchShadowRequest& request = requests[slot];
			if (request.Opacity <= 0.0f) continue;
			int localCasterCount = 0;
			for (const auto& object : m_Instance->m_Objects)
			{
				Vector3 position;
				if (Player* player = dynamic_cast<Player*>(object.get())) position = player->GetPosition();
				else if (Enemy* enemy = dynamic_cast<Enemy*>(object.get())) position = enemy->GetPosition();
				else continue;
				if (Vector3::Distance(position + Vector3(0.0f, 1.0f, 0.0f), request.LightPosition) <= request.Range)
					++localCasterCount;
			}
			if (!Renderer::BeginTorchCharacterShadowPass(slot, request.LightIndex,
				request.LightPosition, request.TargetPosition, request.Range + 8.0f,
				request.Opacity * combinedScale, localCasterCount,
				static_cast<int>(std::round(shadow.TorchCharacterShadowDepthBias)),
				shadow.TorchCharacterShadowSlopeBias)) continue;
			for (auto& object : m_Instance->m_Objects)
			{
				Vector3 position;
				if (Player* player = dynamic_cast<Player*>(object.get())) position = player->GetPosition();
				else if (Enemy* enemy = dynamic_cast<Enemy*>(object.get())) position = enemy->GetPosition();
				else continue;
				if (Vector3::Distance(position + Vector3(0.0f, 1.0f, 0.0f), request.LightPosition) <= request.Range)
					object->Draw(&m_Instance->m_Camera);
			}
			Renderer::EndTorchCharacterShadowPass();
		}
	}
	if (auto* title = dynamic_cast<TitleScene*>(m_Instance->m_Scene); title && title->IsTrial())
		title->DrawCinematicShadows();
	Renderer::FinalizeTorchCharacterShadows(
		shadow.TorchCharacterShadowFadeStart,
		shadow.TorchCharacterShadowBorderFade);

	// バックバッファをクリアして3D描画を開始する。
	{
	PerformanceProfiler::Scope renderProfile(PerformanceProfiler::Section::Render);
	Renderer::DrawStart(m_Instance->GetCurrentSceneName() == STAGE1);

	// 3Dオブジェクトを順番に描画する。
	if (drawsWorld) for (auto& object : m_Instance->m_Objects)
	{
		if (!dynamic_cast<FlameTorch*>(object.get()) && !dynamic_cast<BloodEffect*>(object.get())) object->Draw(&m_Instance->m_Camera);
	}
	// Draw the workshop model in the HDR surface pass; its UI stays after composite.
	if (m_Instance->m_CurrentSceneName == ANIMATION_EDITOR)
		m_Instance->m_Scene->Draw(&m_Instance->m_Camera);
	if (auto* title=dynamic_cast<TitleScene*>(m_Instance->m_Scene); title && title->IsTrial())
		title->Draw(&m_Instance->m_Camera);
	Renderer::DrawPbrTransparency();
	if (auto* title=dynamic_cast<TitleScene*>(m_Instance->m_Scene); title && title->IsTrial())
		SceneLighting::Apply(false);
	if (drawsWorld && shadowPlayer)
		shadowPlayer->DrawAttackMotionBlur(&m_Instance->m_Camera,
			m_Instance->IsWorldPaused() || m_Instance->m_Transition.Active(), m_Instance->IsHitStopActive());
	// Characters must be present before alpha walls blend over their silhouettes.
	if (drawsWorld) for (auto* torches : m_Instance->GetObjects<DungeonTorchSet>())
		torches->DrawTransparent(&m_Instance->m_Camera);
	if(drawsWorld)for(auto* ground:m_Instance->GetObjects<FieldGround>())ground->DrawTransparent(&m_Instance->m_Camera);
	// Fog blends against the finished opaque actors and uses their depth for occlusion.
	if(drawsWorld)for(auto* ground:m_Instance->GetObjects<FieldGround>())ground->DrawBossFog(&m_Instance->m_Camera);
    // Stains/drops use completed opaque depth; render before additive flames.
    if(drawsWorld) for(auto& object:m_Instance->m_Objects)
        if(dynamic_cast<BloodEffect*>(object.get()))object->Draw(&m_Instance->m_Camera);
	// Test flames against completed world/character depth, then composite before HUD.
	if (drawsWorld) for (auto& object : m_Instance->m_Objects)
	{
		if (auto* dungeonTorches = dynamic_cast<DungeonTorchSet*>(object.get()))
			dungeonTorches->DrawFlames(&m_Instance->m_Camera);
		else if (dynamic_cast<FlameTorch*>(object.get())) object->Draw(&m_Instance->m_Camera);
	}
	Renderer::CompositeWorldBeforeUi();
	if (m_Instance->m_CurrentSceneName != ANIMATION_EDITOR &&
		!(m_Instance->m_CurrentSceneName == TITLE && PresentationTrial::Current().Title))
		m_Instance->m_Scene->Draw(&m_Instance->m_Camera);

	// 最後にデバッグツールを描く。3Dの上にUIを重ねるため。
	DebugTuningOverlay::Draw();
	}
#if defined(_DEBUG)
    GripClearReview::AfterDraw(*m_Instance);
    WeaponSlowReview::AfterDraw(*m_Instance);
    WindowModeReview::AfterDraw(*m_Instance);
    SwordVisibilityReview::AfterDraw(*m_Instance);
    MovementTurningReview::AfterDraw(*m_Instance);
    ControllerR2Checks::AfterDraw(*m_Instance);
    StickyUIStaminaReview::AfterDraw(*m_Instance);
    FeedbackSprintReview::AfterDraw(*m_Instance);
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    FeedbackSprintReview::AfterDraw(*m_Instance);
#endif
#if defined(_DEBUG) || defined(CODEX_RELEASE_COMBAT_QA)
    CameraMotionReview20261031::AfterDraw(*m_Instance);
#endif
#if defined(_DEBUG)
    CameraVisibilityReview20261101::AfterDraw(*m_Instance);
    AnimationSourceReview20261101::AfterDraw(*m_Instance);
    Attack12Review20261101::AfterDraw(*m_Instance);
    ClearBloodReview20261103::AfterDraw(*m_Instance);
    WallReverseReview20261105::AfterDraw(*m_Instance);
    MotionPauseReview20261105::AfterDraw(*m_Instance);
#endif
	const bool presented = Renderer::DrawEnd(m_Instance->m_Transition.DrawAlpha());
    auto* loading = dynamic_cast<LoadingScene*>(m_Instance->m_Scene);
    if (presented) m_Instance->m_Transition.OnPresented(!loading || loading->IsReadyToDraw());
#if defined(_DEBUG)
    ClearBloodReview20261103::AfterPresented(*m_Instance, presented);
    static const bool transitionReview = std::filesystem::exists("scene-transition-review.enabled");
    if (transitionReview) {
        static std::ofstream log("SceneTransitionFrames/trace.csv");
        static unsigned frame=0;
        log << frame++ << ',' << m_Instance->m_CurrentSceneName << ','
            << static_cast<int>(m_Instance->m_Transition.State) << ','
            << m_Instance->m_Transition.DrawAlpha() << ',' << presented << ','
            << (m_Instance->m_PendingPreparedScene != nullptr) << ','
            << Application::GetRawFrameTime() << std::endl;
    }
#endif
}

void Game::Uninit()
{
	AttackResponseMetrics::SetMenuPaused(false);
	// Pending loaders/scenes must release their GPU objects before Renderer shuts down.
	delete m_Instance->m_PendingPreparedScene;
	m_Instance->m_PendingPreparedScene = nullptr;
	delete m_Instance->m_Scene;
	m_Instance->m_Scene = nullptr;
	// カメラ、Object、ツール、入力、Rendererの順に終了する。
	CombatTuning::DebugBridge::Instance().Stop();
	m_Instance->m_Camera.Uninit();

	m_Instance->DeleteAllObject();

	DebugTuningOverlay::Uninit();
	RuntimeDebugToolRegistry::ClearTools();
	if (m_Instance->m_Sound)
	{
		m_Instance->m_Sound->Uninit();
		m_Instance->m_Sound.reset();
	}
	Input::Release();
	DungeonTorchSet::ReleaseSharedResources();
	FieldGround::ReleaseSharedDungeonResources();
	Renderer::Uninit();

	// 最後にGame本体を破棄して、次回起動時に古いポインタが残らないようにする。
	delete m_Instance;
	m_Instance = nullptr;
}

Game* Game::GetInstance()
{
	return m_Instance;
}

Camera* Game::GetCamera()
{
	return &m_Camera;
}

namespace
{
	void PlayCombatSound(Game& game, Sound& sound, SOUND_LABEL label, float volume, float pitch,
		const DirectX::SimpleMath::Vector3* source)
	{
		const auto* player = source ? game.GetFirstObject<Player>() : nullptr;
		if (!player)
		{
			sound.Play(label, volume, pitch);
			return;
		}

		const auto mix = SpatialSound::At(*source, player->GetPosition(), game.GetCamera()->GetRightXZ());
		if (mix.Gain > 0.0f) sound.Play(label, volume * mix.Gain, pitch, mix.Pan);
	}
}

void Game::PlayHitSound(int feedbackKind, const DirectX::SimpleMath::Vector3* source)
{
    if (!m_Sound) return;
    const auto label = feedbackKind == 3 ? SOUND_LABEL_CHARGE_ATTACK_HIT :
        (feedbackKind == 2 ? SOUND_LABEL_ATTACK_HIT_HEAVY : SOUND_LABEL_ATTACK_HIT_LIGHT);
    const float volume = std::clamp(GameTuning::Action().HitSEVolume,0.0f,1.0f);
    const float volumeScale = feedbackKind == 3 ? 1.0f : (feedbackKind == 2 ? 0.92f : 0.78f);
    // 溜め攻撃は素材ファイル側で低音化しているため、再生時の二重Pitch加工は行わない。
    PlayCombatSound(*this, *m_Sound, label, volume * volumeScale, 1.0f, source);
}

void Game::PresentSwordHit(const CombatHitResult& hit)
{
    if(!hit.Accepted || !hit.Target)return;
    const auto& action=GameTuning::Action();
    const int kind=std::clamp(hit.FeedbackKind,0,3);
    if (hit.Riposte ? action.RipostePostEnabled >= .5f : action.HitPostEnabled >= .5f)
        Renderer::TriggerHitPost(hit.Riposte ? action.RipostePostStrength : action.HitPostStrength,
            hit.Riposte ? action.RipostePostDurationSec : action.HitPostDurationSec, hit.Riposte);
    PlayHitSound(kind,&hit.Contact);
    RequestHitStop(action.HitStopSec*(std::max)(hit.HitStopMultiplier,0.0f)*
        std::clamp(action.Response[kind].HitStopScale,0.0f,3.0f));
    const auto& controller=GameTuning::Controller();
    Input::SetVibration(static_cast<int>((std::max)(controller.RumbleFrames,0.0f)),
        std::clamp(controller.RumblePower,0.0f,1.0f));
    if(hit.LockOnImpact)m_Camera.RequestComboImpact(hit.ComboStage,*hit.Target);
    if(hit.AllowCameraShake){
        const float normalWeight=hit.FullCharge?0.0f:1.0f-hit.ChargedPower;
        const auto shake=SwordImpactShake::Resolve(hit.ComboStage,
            hit.FullCharge?1.0f:hit.ChargedPower,SwordImpactShake::Contact::Enemy,
            action.ImpactShakeMaxSec,normalWeight);
        m_Camera.RequestDirectionalShake(shake.Strength,shake.Seconds,hit.BladeMotion);
    }
    if(auto* blood=GetFirstObject<BloodEffect>()){
        const float scale=hit.Target->GetModelSizeMultiplier();
        const float radius=(std::max)(action.EnemyHitSphereRadius,0.05f)*scale;
        const auto center=hit.Target->GetPosition()+DirectX::SimpleMath::Vector3(0,
            action.EnemyHitSphereHeight*scale,0);
        auto normal=hit.Contact-center;
        if(normal.LengthSquared()<1e-6f)normal=-hit.AttackDirection;
        else normal.Normalize();
        blood->EmitHit(hit.Target,center+normal*(radius+.015f),hit.BladeMotion,
            normal,hit.ChargedPower);
    }
    // Feedback is immediate; value-only observers run after object iteration this frame.
    m_CombatHitSignal.Queue({hit.Contact.x, hit.Contact.y, hit.Contact.z,
        hit.Damage, kind, hit.ComboStage});
}

void Game::PlayEnemyDeathSound(const DirectX::SimpleMath::Vector3& source)
{
	if (!m_Sound) return;
	const float volume = std::clamp(GameTuning::Action().HitSEVolume, 0.0f, 1.0f);
	PlayCombatSound(*this, *m_Sound, SOUND_LABEL_ENEMY_DEATH_FALL, volume * 0.90f, 1.0f, &source);
}

void Game::PlayEnemyAwarenessSound(bool spottedPlayer, const DirectX::SimpleMath::Vector3& source)
{
	if (!m_Sound) return;
	const SOUND_LABEL label = spottedPlayer ? SOUND_LABEL_ENEMY_SPOTTED_PLAYER : SOUND_LABEL_ENEMY_HEARD_FOOTSTEPS;
	PlayCombatSound(*this, *m_Sound, label, spottedPlayer ? 0.68f : 0.44f, 1.0f, &source);
}

void Game::PlayGuardSound(bool just, bool wall, const DirectX::SimpleMath::Vector3* source)
{
    if(!m_Sound)return;
    const auto label=wall?SOUND_LABEL_WEAPON_WALL:just?SOUND_LABEL_JUST_GUARD:SOUND_LABEL_GUARD_BLOCK;
    PlayCombatSound(*this, *m_Sound, m_Sound->HasSound(label)?label:SOUND_LABEL_ATTACK_HIT_LIGHT,
        std::clamp(GameTuning::Action().HitSEVolume,0.f,1.f)*(just?.55f:wall?.32f:.35f), 1.f, source);
#if defined(_DEBUG)
    std::cout<<"[AudioEvent] "<<(wall?"WeaponWall":just?"JustGuard":"GuardBlock")<<" dedicated="<<m_Sound->HasSound(label)<<std::endl;
#endif
}

void Game::PlayParryRiposteSound(const DirectX::SimpleMath::Vector3& source)
{
    if(m_Sound)PlayCombatSound(*this,*m_Sound,SOUND_LABEL_PARRY_RIPOSTE,
        std::clamp(GameTuning::Action().HitSEVolume,0.f,1.f)*.8f,.82f,&source);
}

void Game::PlayAttackSwingSound(float volume, float pitch, const DirectX::SimpleMath::Vector3* source)
{
	if (!m_Sound) return;
	PlayCombatSound(*this, *m_Sound, SOUND_LABEL_ATTACK_SWING, volume, pitch, source);
#if defined(_DEBUG)
	std::cout << "[AudioEvent] Swing volume=" << volume << " pitch=" << pitch << std::endl;
#endif
}

void Game::PlayDodgeSound(float volume, float pitch)
{
	if (!m_Sound) return;
	m_Sound->Play(SOUND_LABEL_DODGE_MOVE, volume, pitch);
#if defined(_DEBUG)
	std::cout << "[AudioEvent] Dodge volume=" << volume << " pitch=" << pitch << std::endl;
#endif
}

void Game::PlayFootstepSound(int variation, float volume, float pitch)
{
	if (!m_Sound) return;
	const int index = std::clamp(variation, 0, 3);
	m_Sound->Play(static_cast<SOUND_LABEL>(SOUND_LABEL_FOOTSTEP_STONE_01 + index), volume, pitch);
}

void Game::PlayPresentationCue()
{
	if (m_Sound && m_Sound->HasSound(SOUND_LABEL_MENU_CONFIRM))
		m_Sound->Play(SOUND_LABEL_MENU_CONFIRM,
			std::clamp(PresentationTrial::Current().CueVolume,0.f,1.f),1.f);
}

void Game::EmitEnemyNoise(const EnemyNoiseEvent& noise)
{
	m_LastNoiseEvent = noise;
	m_HasLastNoiseEvent = true;
	++m_NoiseEventCount;
	for (Enemy* enemy : GetObjects<Enemy>())
	{
		if (enemy && enemy->IsAlive()) enemy->ReceiveNoise(noise);
	}
}

bool Game::HasLastNoiseEvent() const { return m_HasLastNoiseEvent; }
const EnemyNoiseEvent& Game::GetLastNoiseEvent() const { return m_LastNoiseEvent; }
unsigned int Game::GetNoiseEventCount() const { return m_NoiseEventCount; }

DirectX::SimpleMath::Vector3 Game::ResolveCharacterMovement(const Object* mover,
    const DirectX::SimpleMath::Vector3& previous, const DirectX::SimpleMath::Vector3& desired) const
{
    const auto& tuning=GameTuning::BodyContact();
    const auto* player=dynamic_cast<const Player*>(mover);
    const auto* enemy=dynamic_cast<const Enemy*>(mover);
    const float rollClearance=player && player->IsDodging()?.4f:0.f;
    const float radius=std::clamp(player?tuning.PlayerRadius:tuning.EnemyRadius,.25f,2.0f)+rollClearance;
    const float height=std::clamp(tuning.Height,1.0f,6.0f);
    std::vector<ActorBodyCollision::Body> bodies;
    std::vector<const FieldGround*> grounds;
    for(const auto& object:m_Objects) {
        if(const auto* ground=dynamic_cast<const FieldGround*>(object.get())) grounds.push_back(ground);
        if(player && player->IsAlive()) {
            if(const auto* other=dynamic_cast<const Enemy*>(object.get());other && other->IsAlive())
                bodies.push_back({other->GetPosition(),std::clamp(tuning.EnemyRadius,.25f,2.0f),height});
        } else if(enemy && enemy->IsAlive()) {
            if(const auto* other=dynamic_cast<const Player*>(object.get());other && other->IsAlive())
                bodies.push_back({other->GetPosition(),std::clamp(tuning.PlayerRadius,.25f,2.0f)+(other->IsDodging()?.4f:0.f),height});
            // Multiple pursuers must not occupy the same body volume. Resolve
            // only this mover, through the same swept wall-safe path as players.
            if(const auto* other=dynamic_cast<const Enemy*>(object.get());other && other!=enemy && other->IsAlive())
                // Reserve room for a neighbour's shoulder/weapon-arm sweep.
                // This allowance applies only between enemies: keep the player
                // contact distance within even the shortest enemy attack range.
                bodies.push_back({other->GetPosition(),std::clamp(tuning.EnemyRadius,.25f,2.0f)+1.1f,height});
        }
    }
    // Body clearance does not enlarge the existing wall collision radius.
    const float wallRadius=player?.72f:(std::max)(GameTuning::Action().EnemyCollisionRadius,.05f);
    auto walls=[&](const auto& from,auto to) {
        for(const auto* ground:grounds) to=ground->ResolveActorMovement(from,to,wallRadius);
        return to;
    };
    return ActorBodyCollision::Resolve(previous,desired,radius,height,bodies,walls);
}

void Game::BeginTransition(SceneName name)
{
    m_PendingSceneName = name;
    const auto& tuning = GameTuning::Transition();
    m_Transition.Start(tuning.FadeOutSeconds, tuning.FadeInSeconds, tuning.Enabled >= 0.5f);
    Input::BlockForSceneTransition();
}

namespace
{
	RandomDungeonSettings MakeRandomDungeonRun(RandomDungeonSettings settings)
	{
		if (!settings.UseFixedSeed)
		{
			static std::mt19937 seeds(static_cast<std::uint32_t>(
				std::chrono::steady_clock::now().time_since_epoch().count()));
			settings.Seed = static_cast<std::uint32_t>(seeds());
		}
		return settings;
	}
}

void Game::ChangeScene(SceneName name)
{
    if (name == STAGE1) name = LOADING;
    // User repetitions never replace an in-flight destination.
    if (m_Transition.Active() || m_HasPendingSceneChange || name == m_CurrentSceneName) return;
#if !defined(_DEBUG)
	// Release never constructs an authored stage, including retries and direct loading requests.
	if (name == LOADING && !m_RandomDungeonRun)
		m_RandomDungeonRun = MakeRandomDungeonRun(m_RandomDungeonSettings);
#endif
    BeginTransition(name);
}

void Game::StartAuthoredStage()
{
	if (m_CurrentSceneName != TITLE || m_Transition.Active()) return;
#if defined(_DEBUG)
	m_RandomDungeonRun.reset();
	ChangeScene(LOADING);
#else
	StartRandomDungeon();
#endif
}

void Game::StartRandomDungeon()
{
	if (m_CurrentSceneName != TITLE || m_Transition.Active()) return;
	m_RandomDungeonRun = MakeRandomDungeonRun(m_RandomDungeonSettings);
	m_RandomDungeonRun->BossEncounter = false;
	ChangeScene(LOADING);
}

void Game::StartBossEncounter()
{
	if (m_CurrentSceneName != TITLE || m_Transition.Active()) return;
	m_RandomDungeonRun = MakeRandomDungeonRun(m_RandomDungeonSettings);
	m_RandomDungeonRun->BossEncounter = true;
	ChangeScene(LOADING);
}

void Game::AdoptLoadedStage(Stage1Scene* loadedStage)
{
    if (!loadedStage) return;
    // A completed loader owns this pointer until exactly one safe adoption.
    // Unlike user input, completion during fade-in is retained.
    if (m_PendingPreparedScene) { delete loadedStage; return; }
    m_PendingPreparedScene = loadedStage;
    m_HasPendingSceneChange = true;
}

bool Game::UpdateTransition()
{
    if (!m_Transition.Active() && m_HasPendingSceneChange) {
        m_HasPendingSceneChange = false;
        BeginTransition(STAGE1);
    }
    if (!m_Transition.Active()) return false;
    Input::BlockForSceneTransition();
    // At most one phase boundary per update. Switching requires a prior Present.
    if (m_Transition.CanSwitch()) {
        try {
            if (m_PendingSceneName == STAGE1 && m_PendingPreparedScene) {
                Scene* prepared = m_PendingPreparedScene;
                m_PendingPreparedScene = nullptr;
                ApplyPreparedStage(prepared);
            } else ApplySceneChange(m_PendingSceneName);
        } catch (const std::exception& error) {
            std::cerr << "[SceneTransition] " << error.what() << std::endl;
            // Loading job failures use LoadingScene's existing error screen.
            // Constructor failures return to the existing title instead of waiting forever.
            ApplySceneChange(TITLE);
        }
        Input::BlockForSceneTransition();
        if (auto* player = GetFirstObject<Player>()) m_Camera.SetTarget(player->GetPosition());
        m_Camera.SetCamera();

        m_Transition.Switched();
        return true;
    }
    m_Transition.Tick(Application::GetRawFrameTime());
    // Loading CPU polling/main-thread jobs continue; gameplay and camera remain frozen.
    if (m_CurrentSceneName == LOADING &&
        (m_Transition.State == SceneTransition::Phase::DestinationDraw ||
         m_Transition.State == SceneTransition::Phase::FadeIn ||
         m_Transition.State == SceneTransition::Phase::Idle)) {
        m_IsUpdatingScene = true;
        m_Scene->Update();
        m_IsUpdatingScene = false;
    }
    return true;
}

void Game::ApplyPreparedStage(Scene* preparedStage)
{
	m_CombatHitSignal.DiscardPending();
	if (!preparedStage) return;
	if (m_Sound)
	{
		m_Sound->Stop(SOUND_LABEL_BGM_TITLE);
		m_Sound->Stop(SOUND_LABEL_BGM_EXPLORATION);
	}
	delete m_Scene;
	m_Scene = preparedStage;
	m_CurrentSceneName = STAGE1;
	m_WorldPaused = false;
	SetStageMenu(StageMenu::Closed, false);
	m_HitStopRemainingSec = 0.0f;
    if (auto* p=GetFirstObject<Player>())
        m_Camera.ResetForTarget(p->GetPosition(),std::atan2(p->GetForwardXZ().x,p->GetForwardXZ().z));
	if (m_Sound) m_Sound->Play(SOUND_LABEL_BGM_EXPLORATION);
}

void Game::ApplySceneChange(SceneName sName)
{
	m_CombatHitSignal.DiscardPending();
	m_Camera.SetPresentationApproach(0.0f);
#if defined(_DEBUG)
	static const bool randomPerformanceReview = std::filesystem::exists("action-performance-validation.enabled") &&
		std::filesystem::exists("random-performance-review.enabled");
	if (randomPerformanceReview && (sName == LOADING || sName == STAGE1) && !m_RandomDungeonRun)
	{
		m_RandomDungeonRun = MakeRandomDungeonRun(m_RandomDungeonSettings);
		std::cout << "[RandomPerformanceReview] seed=" << m_RandomDungeonRun->Seed << std::endl;
	}
#endif
#if !defined(_DEBUG)
	if ((sName == LOADING || sName == STAGE1) && !m_RandomDungeonRun)
		m_RandomDungeonRun = MakeRandomDungeonRun(m_RandomDungeonSettings);
#endif
	const bool keepTitleBgmThroughLoading =
		m_CurrentSceneName == TITLE && sName == LOADING;
	if (m_Sound && !keepTitleBgmThroughLoading)
	{
		m_Sound->Stop(SOUND_LABEL_BGM_TITLE);
		m_Sound->Stop(SOUND_LABEL_BGM_EXPLORATION);
	}

	// Keep the finished run's record before destroying the stage and its player.
	int score = 0;
	ClearResultStats resultStats;
	if (m_Instance->m_Scene != nullptr)
	{
		if (Stage1Scene* stage = dynamic_cast<Stage1Scene*>(m_Instance->m_Scene))
		{
			score = stage->GetScore();
			if (sName == RESULT)
			{
				resultStats.ClearTimeSec = stage->GetRunElapsedSec();
				if (const Player* player = stage->GetPlayer())
				{
					resultStats.SuccessfulParries = player->GetSuccessfulParries();
					resultStats.DamageTakenCount = player->GetDamageTakenCount();
				}
			}
		}
		delete m_Instance->m_Scene;
		m_Instance->m_Scene = nullptr;
	}

	switch (sName)
	{
	case ANIMATION_EDITOR:
		m_Instance->m_Scene = new AnimationEditorScene;
		break;
	case TITLE:
		// タイトル画面へ切り替える。
		m_RandomDungeonRun.reset();
		m_Instance->m_Scene = new TitleScene;
		if (m_Sound) m_Sound->Play(SOUND_LABEL_BGM_TITLE);
		break;
	case LOADING:
		m_Instance->m_Scene = new LoadingScene;
		break;
	case STAGE1:
		// Playerを動かすプロトタイプステージへ切り替える。
#if defined(_DEBUG)
		m_Instance->m_Scene = randomPerformanceReview ? new Stage1Scene(false, m_RandomDungeonRun) : new Stage1Scene;
#else
		m_Instance->m_Scene = new Stage1Scene(false, m_RandomDungeonRun);
#endif
		if (m_Sound)
		{
			m_Sound->Play(SOUND_LABEL_BGM_EXPLORATION);
		}
		break;
	case RESULT:
		// 結果画面へ切り替え、ステージ終了時点の記録を表示する。
		m_Instance->m_Scene = new ResultScene;
		dynamic_cast<ResultScene*>(m_Instance->m_Scene)->SetScore(score);
		dynamic_cast<ResultScene*>(m_Instance->m_Scene)->SetStats(resultStats);
		if (m_Sound) m_Sound->Play(SOUND_LABEL_BGM_TITLE);
		break;
	}
	m_CurrentSceneName = sName;
	m_WorldPaused = sName == LOADING;
	SetStageMenu(StageMenu::Closed, false);
	m_HitStopRemainingSec = 0.0f;
	m_LastNoiseEvent = {};
	m_HasLastNoiseEvent = false;
	m_NoiseEventCount = 0;
    if (sName==STAGE1) if (auto* p=GetFirstObject<Player>())
        m_Camera.ResetForTarget(p->GetPosition(),std::atan2(p->GetForwardXZ().x,p->GetForwardXZ().z));
}

Scene* Game::GetCurrentScene() const
{
	return m_Scene;
}

SceneName Game::GetCurrentSceneName() const
{
	return m_CurrentSceneName;
}

void Game::SetWorldPaused(bool paused)
{
	m_WorldPaused = paused;
}

bool Game::IsWorldPaused() const
{
	return m_WorldPaused || m_StageMenu != StageMenu::Closed;
}

void Game::SetControlsHelpVisible(bool visible)
{
    const StageMenu previous = m_StageMenu;
    if (visible && m_StageMenu == StageMenu::Pause) SetStageMenu(StageMenu::PauseControls);
    else if (visible && m_StageMenu == StageMenu::Closed) SetStageMenu(StageMenu::DirectControls);
    else if (!visible && m_StageMenu == StageMenu::PauseControls) SetStageMenu(StageMenu::Pause);
    else if (!visible && m_StageMenu == StageMenu::DirectControls) SetStageMenu(StageMenu::Closed);
    if (m_StageMenu != previous)
    {
        const auto cue = !visible ? SOUND_LABEL_MENU_BACK :
            previous == StageMenu::Closed ? SOUND_LABEL_MENU_OPEN : SOUND_LABEL_MENU_CONFIRM;
        PlayMenuCue(m_Sound.get(), cue);
    }
}

void Game::SetStageMenu(StageMenu menu, bool resumeGameplay)
{
    if (menu == m_StageMenu) return;
    const bool fromPause = m_StageMenu == StageMenu::Pause || m_StageMenu == StageMenu::PauseControls;
    m_PendingPauseMenuClick = PauseItem::Count;
    m_StageMenu = menu;
    AttackResponseMetrics::SetMenuPaused(menu != StageMenu::Closed);

    if (auto* player = GetFirstObject<Player>())
    {
        if (menu == StageMenu::DirectControls) player->ClearBufferedControlInput();
        if (menu == StageMenu::Closed && resumeGameplay) player->ResumeFromControlsHelp(fromPause);
    }
    AttackResponseMetrics::consumedInput = AttackResponseMetrics::lastInput;
    AttackResponseMetrics::consumedDodge = AttackResponseMetrics::lastDodge;
    Input::ConsumeControlsHelpInput();
    if (menu == StageMenu::Closed && resumeGameplay && fromPause)
        Input::BlockForSceneTransition(); // Require release of held menu/gameplay controls.
}

void Game::QueuePauseMenuClick(int item)
{
    if (IsPauseMenuVisible() && !m_Transition.Active() && item >= 0 && item < static_cast<int>(PauseItem::Count))
        m_PendingPauseMenuClick = static_cast<PauseItem>(item);
}

bool Game::UpdateStageMenu()
{
    const auto* stage = dynamic_cast<const Stage1Scene*>(m_Scene);
    if (!stage || stage->GetGameState() != StageGameState::Playing) return m_StageMenu != StageMenu::Closed;

    const bool toggle = Input::IsPausePressed();
    const bool help = Input::IsControlsHelpPressed();
	if (m_StageMenu == StageMenu::Pause && Input::GetKeyTrigger(VK_F) &&
		!DebugTuningOverlay::WantsKeyboardCapture())
		m_ShowGameplayFps = !m_ShowGameplayFps;
    if (m_StageMenu == StageMenu::Closed)
    {
        if ((!toggle && !help) || GameTuning::IsOverlayVisible() || DebugTuningOverlay::WantsKeyboardCapture())
            return false;
        if (toggle)
        {
            m_PauseMenuSelection = PauseItem::Resume;
            const float stick = Input::GetLeftAnalogStick().y;
            m_PauseMenuStickDirection = stick > 0.35f ? -1 : stick < -0.35f ? 1 : 0;
            SetStageMenu(StageMenu::Pause);
            PlayMenuCue(m_Sound.get(), SOUND_LABEL_MENU_OPEN);
        }
        else SetControlsHelpVisible(true);
        return true;
    }

    const bool cancel = toggle || Input::IsCancelPressed();
    const bool confirm = Input::IsConfirmPressed();
    const auto clicked = std::exchange(m_PendingPauseMenuClick, PauseItem::Count);
    const bool mouseConfirm = clicked != PauseItem::Count && Application::IsGameWindowActive();
    const float stick = Input::GetLeftAnalogStick().y;
    int stickDirection = m_PauseMenuStickDirection;
    if (std::abs(stick) < 0.35f) stickDirection = 0;
    else if (stick > 0.55f) stickDirection = -1;
    else if (stick < -0.55f) stickDirection = 1;
    const int stickEdge = stickDirection == m_PauseMenuStickDirection ? 0 : stickDirection;
    m_PauseMenuStickDirection = stickDirection;

    if (IsControlsHelpVisible())
    {
        if (cancel || confirm || help) SetControlsHelpVisible(false);
    }
    else if (cancel)
    {
        SetStageMenu(StageMenu::Closed);
        PlayMenuCue(m_Sound.get(), SOUND_LABEL_MENU_BACK);
    }
    else if (confirm || mouseConfirm)
    {
        if (mouseConfirm) m_PauseMenuSelection = clicked;
        switch (m_PauseMenuSelection)
        {
        case PauseItem::Resume:
            SetStageMenu(StageMenu::Closed);
            PlayMenuCue(m_Sound.get(), SOUND_LABEL_MENU_CONFIRM);
            break;
        case PauseItem::Retry:
            SetStageMenu(StageMenu::Closed, false);
            PlayMenuCue(m_Sound.get(), SOUND_LABEL_MENU_CONFIRM);
            ChangeScene(STAGE1);
            break;
        case PauseItem::Controls:
            SetControlsHelpVisible(true);
            break;
        case PauseItem::Title:
            SetStageMenu(StageMenu::Closed, false);
            PlayMenuCue(m_Sound.get(), SOUND_LABEL_MENU_CONFIRM);
            ChangeScene(TITLE);
            break;
        default:
            break;
        }
    }
    else
    {
        const bool up = stickEdge < 0 || Input::GetButtonTrigger(XINPUT_UP) ||
            Input::GetKeyTrigger(VK_UP) || Input::GetKeyTrigger(VK_W);
        const bool down = stickEdge > 0 || Input::GetButtonTrigger(XINPUT_DOWN) ||
            Input::GetKeyTrigger(VK_DOWN) || Input::GetKeyTrigger(VK_S);
        if (up != down)
        {
            constexpr int count = static_cast<int>(PauseItem::Count);
            m_PauseMenuSelection = static_cast<PauseItem>((GetPauseMenuSelection() + down - up + count) % count);
            PlayMenuCue(m_Sound.get(), SOUND_LABEL_MENU_MOVE);
        }
    }

    // Consume the entire paused frame, including the one that closes the menu.
    Input::DiscardActionEdges();
    return true;
}

void Game::RequestHitStop(float durationSec)
{
	if (durationSec <= 0.0f) return;
	m_HitStopRemainingSec = (std::max)(m_HitStopRemainingSec, durationSec);
}

bool Game::IsHitStopActive() const
{
	return m_HitStopRemainingSec > 0.0f;
}

void Game::DeleteObject(Object* pt)
{
	if (pt == nullptr)
	{
		return;
	}

	// Reject pointers that are no longer owned before invoking their virtual cleanup.
	const auto found = std::find_if(m_Instance->m_Objects.begin(), m_Instance->m_Objects.end(),
		[pt](const std::unique_ptr<Object>& object) { return object.get() == pt; });
	if (found == m_Instance->m_Objects.end()) return;

	// Object側の終了処理を呼んでから、所有リストから取り除く。
	pt->Uninit();

	std::erase_if(m_Instance->m_Objects, [pt](const std::unique_ptr<Object>& element)
		{
			return element.get() == pt;
		});
}

void Game::DeleteAllObject()
{
	// Game終了時に全Objectを確実にUninitしてからリストを空にする。
	for (auto& object : m_Instance->m_Objects)
	{
		object->Uninit();
	}
	m_Instance->m_Objects.clear();
}


