#pragma once

#include "Object.h"
#include "Scene.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class Player;
class FieldGround;
class Enemy;
class CpuSkinnedMesh;
class CharacterTorchShadow;
namespace RandomDungeon { struct Layout; class Exploration; }

struct RandomDungeonSettings
{
	bool UseFixedSeed = false;
	bool BossEncounter = false;
	std::uint32_t Seed = 1;
	float MinCorridorLength = 22.0f;
	float TurnWaitSec = 4.0f;
};

enum class StageGameState
{
	Playing,
	Clear,
	GameOver
};

// Player、Enemy、地下遺跡ステージ、Clear／GameOver進行を管理するゲームシーン。
class Stage1Scene : public Scene
{
public:
	enum class EncounterGuide { Hidden, Approach, Combat };

private:
	/** Non-owning pointers to objects owned by Game; removed during Uninit. */
	std::vector<Object*> m_MySceneObjects;
	std::uint64_t m_SwordHitSubscription = 0;
	unsigned int m_ObservedSwordHits = 0;

	// 操作対象のPlayer。カメラ追従、戦闘、ゲーム進行から参照する。
	Player* m_Player = nullptr;

	// 地下遺跡の描画、接地、視界遮蔽を担当するステージオブジェクト。
	FieldGround* m_Ground = nullptr;

	// 最奥Enemyは既存GetEnemy互換用、全EnemyはClear条件と配置管理に使う。
	Enemy* m_Enemy = nullptr;
	Enemy* m_DungeonBoss = nullptr;
    // Prepared while the loading screen is visible; moved into the one boss at unlock.
    std::unique_ptr<CpuSkinnedMesh> m_PreparedDungeonBoss;
    double m_BossSpawnMs=0, m_BossDoorMs=0, m_BossUnlockMs=0;
	std::vector<Enemy*> m_Enemies;
	CharacterTorchShadow* m_CharacterTorchShadow = nullptr;
	StageGameState m_GameState = StageGameState::Playing;
	float m_EndConditionElapsedSec = 0.0f;
	std::size_t m_LoadingTaskIndex = 0;
	float m_ApproachGuideRemainingSec = 18.0f;
	float m_CombatGuideRemainingSec = 8.0f;
	bool m_FirstEncounterStarted = false;
	bool m_BossRoomEntered = false;
	bool m_ResultTrial = false, m_ResultStickNavHeld = false;
	int m_ResultSelected = 0;
	float m_RunElapsedSec = 0.0f;
	std::optional<RandomDungeonSettings> m_RandomDungeon;
	std::shared_ptr<const RandomDungeon::Layout> m_DungeonLayout;
	std::unique_ptr<RandomDungeon::Exploration> m_DungeonExploration;

	// シーン開始時に必要なオブジェクトを生成する。
	void Init();
	void SpawnDungeonEnemy(std::size_t index);
	void FinishLoadingObjects();
	void UnlockDungeonBossRoom();

	// シーン終了時に生成したオブジェクトを破棄する。
	void Uninit();

public:
	Stage1Scene();
	explicit Stage1Scene(bool deferredInitialization,
		std::optional<RandomDungeonSettings> randomDungeon = std::nullopt);
	~Stage1Scene();
	bool LoadNextResourceTask();
	std::size_t GetCompletedLoadingTaskCount() const;
	std::size_t GetLoadingTaskCount() const;
	std::optional<std::uint32_t> GetRandomDungeonSeed() const;
	const RandomDungeon::Exploration* GetDungeonExploration() const { return m_DungeonExploration.get(); }
	void RecordDungeonVisit();
	const RandomDungeon::Layout* GetDungeonLayout() const { return m_DungeonLayout.get(); }
	bool IsDungeonBossRoomOpen() const { return m_DungeonBoss != nullptr; }
    double GetBossSpawnMs()const{return m_BossSpawnMs;}
    double GetBossDoorMs()const{return m_BossDoorMs;}
    double GetBossUnlockMs()const{return m_BossUnlockMs;}
	std::size_t GetDungeonDefeatedEnemyCount() const;
	const char* GetDungeonObjectiveText() const;
	bool IsLoadingComplete() const;

	// ステージ固有の入力とClear／GameOver進行を更新する。
	void Update();

	// 旧ResultSceneとの互換用。ゴルフスコアは使わないので常に0を返す。
	int GetScore() const;

	// Playerを外から参照したい時の取得口。
	Player* GetPlayer() const;
	Enemy* GetEnemy() const;
	StageGameState GetGameState() const;
	const char* GetGameStateName() const;
	float GetEndConditionElapsedSec() const;
	bool IsResultTrial() const { return m_ResultTrial; }
	float GetRunElapsedSec() const { return m_RunElapsedSec; }
	int GetResultSelected() const { return m_ResultSelected; }
	std::size_t GetEnemyCount() const;
	std::size_t GetAliveEnemyCount() const;
	unsigned int GetObservedSwordHits() const { return m_ObservedSwordHits; }
	EncounterGuide GetEncounterGuide() const;
};
