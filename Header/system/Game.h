#pragma once

#include <iostream>
#include <memory>
#include <vector>
#include <utility>

#include "Renderer.h"
#include "TitleScene.h"
#include "Stage1Scene.h"
#include "ResultScene.h"
#include "EnemySensing.h"
#include "SceneTransition.h"
#include "CombatHitResult.h"
#include "CombatHitNotice.h"

enum SceneName
{
	// タイトル画面。
	TITLE,
	LOADING,

	// Playerを動かすTPSプロトタイプ用ステージ。
	STAGE1,

	// 結果画面。現在は旧ひな型との互換として残している。
	RESULT,
	ANIMATION_EDITOR
};

class Sound;

// ゲーム全体の進行を管理する中心クラス。
// Renderer/Input/Scene/Object/Camera/DebugToolの呼び出し順をここでそろえる。
class Game
{
#if defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
#if defined(CODEX_RELEASE_COMBAT_QA) && !defined(_DEBUG)
    friend struct FeedbackSprintReview;
#endif
private:
	// シングルトンとして扱うためのインスタンス。
	static Game* m_Instance;

	// 現在動いているシーン。タイトル/ステージ/リザルトを切り替える。
	Scene* m_Scene = nullptr;

	// TPSカメラ。Playerの位置を追いかける。
	Camera m_Camera;

	// Scene::Update中に自分自身をdeleteしないよう、シーン切替要求をフレーム末へ遅延する。
	bool m_IsUpdatingScene = false;
	bool m_HasPendingSceneChange = false;
	SceneName m_PendingSceneName = TITLE;
	SceneName m_CurrentSceneName = TITLE;
	Scene* m_PendingPreparedScene = nullptr;
	SceneTransition m_Transition;
	RandomDungeonSettings m_RandomDungeonSettings;
	std::optional<RandomDungeonSettings> m_RandomDungeonRun;
	void BeginTransition(SceneName name);
	bool UpdateTransition();

	// 勝敗表示中の停止と、攻撃命中時の短いヒットストップを別々に管理する。
	bool m_WorldPaused = false;
	enum class StageMenu { Closed, Pause, PauseControls, DirectControls };
	enum class PauseItem { Resume, Retry, Controls, Title, Count };
	StageMenu m_StageMenu = StageMenu::Closed;
	bool m_ShowGameplayFps = false;
	PauseItem m_PauseMenuSelection = PauseItem::Resume;
	PauseItem m_PendingPauseMenuClick = PauseItem::Count;
	int m_PauseMenuStickDirection = 0;
	bool UpdateStageMenu();
	void SetStageMenu(StageMenu menu, bool resumeGameplay = true);
	float m_HitStopRemainingSec = 0.0f;

	/** Game owns objects. Scene keeps non-owning pointers and unregisters them before destruction. */
	std::vector<std::unique_ptr<Object>> m_Objects;
	CombatHitSignal m_CombatHitSignal;

	// 既存のXAudio2ラッパーで探索BGMを管理する。初期化失敗時は無音で継続する。
	std::unique_ptr<Sound> m_Sound;
	EnemyNoiseEvent m_LastNoiseEvent{};
	bool m_HasLastNoiseEvent = false;
	unsigned int m_NoiseEventCount = 0;

	void ApplySceneChange(SceneName sName);
	void ApplyPreparedStage(Scene* preparedStage);

public:
	Game();
	~Game();

	// ゲーム全体の初期化。Renderer、Input、調整値、カメラ、最初のシーンを準備する。
	static HRESULT Init();

	// 1フレーム分の更新。入力、ツール、ライト、シーン、オブジェクト、カメラの順で更新する。
	static void Update();

	// 1フレーム分の描画。3Dオブジェクト描画後にデバッグツールを重ねる。
	static void Draw();

	// 終了処理。生成したリソースを逆順に解放する。
	static void Uninit();

	static Game* GetInstance();

	// シーンを切り替える。旧ResultScene互換のためスコアだけ受け渡す。
	void ChangeScene(SceneName sName);
	void StartAuthoredStage();
	void StartRandomDungeon();
	void StartBossEncounter();
	RandomDungeonSettings& GetRandomDungeonSettings() { return m_RandomDungeonSettings; }
	const std::optional<RandomDungeonSettings>& GetRandomDungeonRun() const { return m_RandomDungeonRun; }
	DirectX::SimpleMath::Vector3 ResolveCharacterMovement(const Object* mover,
		const DirectX::SimpleMath::Vector3& previous, const DirectX::SimpleMath::Vector3& desired) const;
	void RequestSceneChange(SceneName name) { ChangeScene(name); }
	const SceneTransition& GetTransition() const { return m_Transition; }
	SceneName GetTransitionTarget() const { return m_PendingSceneName; }
	void AdoptLoadedStage(Stage1Scene* loadedStage);
	Scene* GetCurrentScene() const;
	SceneName GetCurrentSceneName() const;

	void SetWorldPaused(bool paused);
	bool IsWorldPaused() const;
	bool IsPauseMenuVisible() const { return m_StageMenu == StageMenu::Pause; }
	bool IsGameplayFpsVisible() const { return m_ShowGameplayFps; }
	int GetPauseMenuSelection() const { return static_cast<int>(m_PauseMenuSelection); }
	void QueuePauseMenuClick(int item);
	bool IsControlsHelpVisible() const { return m_StageMenu == StageMenu::PauseControls || m_StageMenu == StageMenu::DirectControls; }
	bool IsPauseControlsVisible() const { return m_StageMenu == StageMenu::PauseControls; }
	void SetControlsHelpVisible(bool visible);
	void RequestHitStop(float durationSec);
	bool IsHitStopActive() const;

	/** Releases an owned object after Uninit; an unowned pointer is ignored. Never call during object iteration. */
	void DeleteObject(Object* pt);

	// Gameが持つ全Objectを削除する。
	void DeleteAllObject();

	// Playerやデバッグ表示がカメラ状態を見るための取得口。
	Camera* GetCamera();

	// 外部SE素材が未導入でも攻撃命中が分かるよう、短いワンショットのヒット音を鳴らす。
	void PlayHitSound(int feedbackKind = 0, const DirectX::SimpleMath::Vector3* source = nullptr);
	/** Presents an accepted hit immediately, then schedules optional observers after object iteration.
	 * @param hit Resolved hit. Target must remain alive until this call returns.
	 */
	void PresentSwordHit(const CombatHitResult& hit);
	/** Optional same-frame observation after hit feedback. The scene owns its subscription. */
	CombatHitSignal::Subscription SubscribeSwordHit(const void* owner, CombatHitSignal::Handler handler)
	{
		return m_CombatHitSignal.Subscribe(owner, std::move(handler));
	}
	void UnsubscribeSwordHit(CombatHitSignal::Subscription id) { m_CombatHitSignal.Unsubscribe(id); }
	void PlayGuardSound(bool just, bool wall = false, const DirectX::SimpleMath::Vector3* source = nullptr);
	void PlayParryRiposteSound(const DirectX::SimpleMath::Vector3& source);
	void PlayEnemyDeathSound(const DirectX::SimpleMath::Vector3& source);
	void PlayEnemyAwarenessSound(bool spottedPlayer, const DirectX::SimpleMath::Vector3& source);
	void PlayAttackSwingSound(float volume, float pitch, const DirectX::SimpleMath::Vector3* source = nullptr);
	void PlayDodgeSound(float volume, float pitch);
	void PlayFootstepSound(int variation, float volume, float pitch);
	void PlayPresentationCue();
	void EmitEnemyNoise(const EnemyNoiseEvent& noise);
	bool HasLastNoiseEvent() const;
	const EnemyNoiseEvent& GetLastNoiseEvent() const;
	unsigned int GetNoiseEventCount() const;

	/** Registers ownership before Init, so Init can search the object.
	 * @return Non-owning pointer valid until DeleteObject, scene exit, or Game exit.
	 * @throws Propagates construction or registration failure; Init failure invokes
	 * DeleteObject before propagation.
	 */
	template<typename T, typename... Args> T* AddObject(Args&&... args)
	{
		// Init may search the already registered object. Call from scene loading,
		// outside the Game object update and draw iterations.
		auto object = std::make_unique<T>(std::forward<Args>(args)...);
		T* pt = object.get();
		m_Instance->m_Objects.emplace_back(std::move(object));
		try { pt->Init(); }
        catch (...) { m_Instance->DeleteObject(pt); throw; }
		return pt;
	}

	template<typename T> std::vector<T*> GetObjects()
	{
		// 指定型だけを集めて返す。カメラがPlayerを探す時などに使う。
		std::vector<T*> res;
		for (auto& o : m_Instance->m_Objects)
		{
			if (T* derivedObj = dynamic_cast<T*>(o.get()))
			{
				res.emplace_back(derivedObj);
			}
		}
		return res;
	}

    template<typename Visitor> void VisitObjects(Visitor visitor) {
        for(auto& object:m_Instance->m_Objects)visitor(object.get());
    }

	template<typename T> T* GetFirstObject()
	{
		// 先頭の1体だけ必要な毎フレーム処理では、一時vectorの確保を避ける。
		for (auto& object : m_Instance->m_Objects)
		{
			if (T* result = dynamic_cast<T*>(object.get())) return result;
		}
		return nullptr;
	}
};
