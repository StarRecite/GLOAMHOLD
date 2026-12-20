#include "BloodEffect.h"
#include "Stage1Scene.h"
#include "WeaponContactEffect.h"
#include "Application.h"
#include "Camera.h"
#include "CharacterTorchShadow.h"
#include "Enemy.h"
#include "DungeonBossAssets.h"
#include "FieldGround.h"
#include "FlameTorch.h"
#include "DungeonTorchSet.h"
#include "SceneLighting.h"
#include "Game.h"
#include "GameTuning.h"
#include "HunterPlayer.h"
#include "Input.h"
#include "PointLighting.h"
#include "RandomDungeon.h"
#include "PresentationTrial.h"
#include "DebugTuningOverlay.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <stdexcept>
#if defined(_DEBUG)
#include <iostream>
#endif

namespace
{
	// Give the clear banner and the last enemy's defeat time on screen before fading.
	constexpr float ClearPresentationSec = 2.00f;
	constexpr float PlayerGameOverDelaySec = 3.00f;
	DirectX::SimpleMath::Vector3 AtGround(RandomDungeon::Point point)
	{
		return {point.x, 0.0f, point.z};
	}
}

Stage1Scene::Stage1Scene()
{
	Init();
}

Stage1Scene::Stage1Scene(bool deferredInitialization, std::optional<RandomDungeonSettings> randomDungeon)
	: m_RandomDungeon(randomDungeon)
{
	m_GameState = StageGameState::Playing;
	m_EndConditionElapsedSec = 0.0f;
	m_ResultTrial = PresentationTrial::Current().Result;
	m_RunElapsedSec = 0.0f;
	if (!deferredInitialization) Init();
}

Stage1Scene::~Stage1Scene()
{
	Uninit();
}

void Stage1Scene::Init()
{
	m_GameState = StageGameState::Playing;
	m_EndConditionElapsedSec = 0.0f;
	m_ResultTrial = PresentationTrial::Current().Result;
	m_RunElapsedSec = 0.0f;
	m_LoadingTaskIndex = 0;
	Game::GetInstance()->SetWorldPaused(false);
	while (LoadNextResourceTask()) {}
}

bool Stage1Scene::LoadNextResourceTask()
{
	if (IsLoadingComplete()) return false;

	if (m_RandomDungeon && m_LoadingTaskIndex >= 2)
	{
		SpawnDungeonEnemy(m_LoadingTaskIndex - 2);
	}
	else switch (m_LoadingTaskIndex)
	{
	case 0:
		if (m_RandomDungeon)
		{
			const auto& body = GameTuning::BodyContact();
			const float enemyRadius = (std::max)(GameTuning::Action().EnemyCollisionRadius,
				std::clamp(body.EnemyRadius, 0.25f, 2.0f) + 0.55f);
			const float playerRadius = std::clamp(body.PlayerRadius, 0.25f, 2.0f) + 0.4f;
			RandomDungeon::Options options{m_RandomDungeon->Seed, m_RandomDungeon->MinCorridorLength,
				enemyRadius, playerRadius};
			auto layout = std::make_shared<RandomDungeon::Layout>();
			std::string error;
			if (!RandomDungeon::Generate(options, *layout, error))
				throw std::runtime_error("Seed " + std::to_string(options.seed) + ": " + error);
			m_DungeonLayout = std::move(layout);
			m_DungeonExploration = std::make_unique<RandomDungeon::Exploration>();
		}
		m_Ground = Game::GetInstance()->AddObject<FieldGround>(m_DungeonLayout);
		m_MySceneObjects.emplace_back(m_Ground);
		break;
	case 1:
		m_Player = Game::GetInstance()->AddObject<Player>();
		m_MySceneObjects.emplace_back(m_Player);
		if (m_DungeonLayout)
		{
			if (m_RandomDungeon->BossEncounter)
			{
				const auto boss = AtGround(m_DungeonLayout->bossStart);
				const auto door = AtGround({(m_DungeonLayout->bossDoorMin.x + m_DungeonLayout->bossDoorMax.x) * .5f,
					(m_DungeonLayout->bossDoorMin.z + m_DungeonLayout->bossDoorMax.z) * .5f});
				auto towardDoor = door - boss;
				towardDoor.Normalize();
				const auto start = boss + towardDoor * 12.0f;
				m_Player->SetSpawnTransform(start, std::atan2(-towardDoor.x, -towardDoor.z));
				m_BossRoomEntered = true;
			}
			else m_Player->SetSpawnTransform(AtGround(m_DungeonLayout->playerStart), m_DungeonLayout->playerYaw);
			RecordDungeonVisit();
		}
		break;
	case 2:
		// 既存PointLightの位置と共有し、Player参照は生成時に一度だけ渡す。
		for (int i = 0; i < PointLighting::MaxLights; ++i)
		{
			FlameTorch* torch = Game::GetInstance()->AddObject<FlameTorch>(i, m_Player);
			m_MySceneObjects.emplace_back(torch);
		}
		break;
	case 3:
	{
		Enemy* firstEnemy = Game::GetInstance()->AddObject<Enemy>();
		firstEnemy->SetMaterialInstance("Stage1/FirstEnemy");
		// 最初の遭遇時に以前と正反対を向く。Positionと2体目のYawは変更しない。
		firstEnemy->SetSpawnTransform(DirectX::SimpleMath::Vector3(31.0f, 0.0f, -44.0f), DirectX::XM_PIDIV2);
		m_Enemies.emplace_back(firstEnemy);
		m_MySceneObjects.emplace_back(firstEnemy);
		break;
	}
	case 4:
		m_Enemy = Game::GetInstance()->AddObject<Enemy>(Enemy::Role::Gatekeeper);
		m_Enemy->SetMaterialInstance("Stage1/Gatekeeper");
		m_Enemy->SetSpawnTransform(DirectX::SimpleMath::Vector3(-16.0f, 0.0f, -137.0f), DirectX::XM_PIDIV2);
		m_Enemies.emplace_back(m_Enemy);
		m_MySceneObjects.emplace_back(m_Enemy);
		break;
	default:
		return false;
	}
	if (m_LoadingTaskIndex + 1 == GetLoadingTaskCount()) FinishLoadingObjects();
	++m_LoadingTaskIndex;

#if defined(_DEBUG)
	std::cout << "[Loading] Stage task " << m_LoadingTaskIndex << "/" << GetLoadingTaskCount() << std::endl;
#endif
	return true;
}

void Stage1Scene::SpawnDungeonEnemy(std::size_t index)
{
	const auto& placement = m_DungeonLayout->enemies[index];
	auto* enemy = Game::GetInstance()->AddObject<Enemy>();
	enemy->SetMaterialInstance("Dungeon/" + std::to_string(m_DungeonLayout->seed) + "/Enemy/" + std::to_string(index + 1));
	m_MySceneObjects.push_back(enemy);
	m_Enemies.push_back(enemy);
	if (!m_Enemy) m_Enemy = enemy;
	enemy->SetSpawnTransform(AtGround(placement.position), placement.yaw);
	std::vector<DirectX::SimpleMath::Vector3> route;
	route.reserve(placement.route.size());
	for (const auto point : placement.route) route.push_back(AtGround(point));
	const float turnWait = m_RandomDungeon->TurnWaitSec;
	enemy->SetPatrolRoute(std::move(route), placement.area == RandomDungeon::SpawnArea::Room,
		placement.nextWaypoint, std::isfinite(turnWait) && turnWait >= 0.0f ? turnWait : 4.0f);
}

void Stage1Scene::UnlockDungeonBossRoom()
{
	if (!m_DungeonLayout || m_DungeonBoss ||
		(!m_RandomDungeon->BossEncounter && GetDungeonDefeatedEnemyCount() < RandomDungeon::EnemyCount)) return;
    const auto begin=std::chrono::steady_clock::now();
    const auto elapsed=[](auto start){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();};
	// Scene::Update runs before Game visits objects; register the boss here,
	// never while iterating the Game-owned object list.
    if (!m_PreparedDungeonBoss) throw std::logic_error("Boss was not prepared during stage loading");
	auto* boss = Game::GetInstance()->AddObject<Enemy>(Enemy::Role::DungeonBoss, std::move(m_PreparedDungeonBoss));
	m_MySceneObjects.push_back(boss);
	m_Enemies.push_back(boss);
	boss->SetMaterialInstance("Dungeon/" + std::to_string(m_DungeonLayout->seed) + "/Boss");
	boss->SetSpawnTransform(AtGround(m_DungeonLayout->bossStart), m_DungeonLayout->bossYaw);
    m_BossSpawnMs=elapsed(begin);
    const auto doorBegin=std::chrono::steady_clock::now();
	m_Ground->OpenDungeonBossDoor();
	if (m_BossRoomEntered) m_Ground->SealDungeonBossDoor();
    m_BossDoorMs=elapsed(doorBegin);
	m_DungeonBoss = boss;
	m_Enemy = boss;
	m_ApproachGuideRemainingSec = 8.0f;
	m_FirstEncounterStarted = false;
	m_CombatGuideRemainingSec = 8.0f;
    m_BossUnlockMs=elapsed(begin);
#if defined(_DEBUG)
	std::cout << "[DungeonFlow] Boss room opened after " << GetDungeonDefeatedEnemyCount()
		<< " regular defeats; boss HP=" << boss->GetHp() << " spawnMs="<<m_BossSpawnMs
        <<" doorMs="<<m_BossDoorMs<<" totalMs="<<m_BossUnlockMs<< std::endl;
#endif
}

std::size_t Stage1Scene::GetDungeonDefeatedEnemyCount() const
{
	return static_cast<std::size_t>(std::count_if(m_Enemies.begin(), m_Enemies.end(), [this](const Enemy* enemy) {
		return enemy && enemy != m_DungeonBoss && !enemy->IsAlive();
	}));
}

const char* Stage1Scene::GetDungeonObjectiveText() const
{
	return IsDungeonBossRoomOpen() ? "ボスを倒そう" : "敵を5体倒してボス部屋を開けよう";
}

void Stage1Scene::FinishLoadingObjects()
{
	auto* game = Game::GetInstance();
	if (m_DungeonLayout)
	{
		m_PreparedDungeonBoss = DungeonBossAssets::Prepare();
		if (m_RandomDungeon->BossEncounter) UnlockDungeonBossRoom();
		m_MySceneObjects.push_back(game->AddObject<DungeonTorchSet>(m_Ground->GetDungeonTorchWalls(), m_Player, m_Ground));
		SceneLighting::ResetDungeonTorchLights();
	}
	else
	{
		m_CharacterTorchShadow = game->AddObject<CharacterTorchShadow>(m_Player, m_Enemies);
		m_MySceneObjects.push_back(m_CharacterTorchShadow);
	}
	m_MySceneObjects.push_back(game->AddObject<BloodEffect>(m_Ground));
	m_MySceneObjects.push_back(game->AddObject<WeaponContactEffect>());
	m_SwordHitSubscription = game->SubscribeSwordHit(this, [this](const CombatHitNotice& hit)
	{
		++m_ObservedSwordHits;
#if defined(_DEBUG)
		std::cout << "[CombatHitNotice] count=" << m_ObservedSwordHits
			<< " damage=" << hit.Damage << " contact="
			<< hit.X << "," << hit.Y << "," << hit.Z << std::endl;
#endif
	});
}

std::size_t Stage1Scene::GetLoadingTaskCount() const
{
	return m_RandomDungeon ? (m_RandomDungeon->BossEncounter ? 2 : 2 + RandomDungeon::EnemyCount) : 5;
}

std::optional<std::uint32_t> Stage1Scene::GetRandomDungeonSeed() const
{
	return m_RandomDungeon ? std::optional<std::uint32_t>(m_RandomDungeon->Seed) : std::nullopt;
}

void Stage1Scene::RecordDungeonVisit()
{
	if (!m_DungeonExploration || m_GameState != StageGameState::Playing || !m_Player || !m_Player->IsAlive()) return;
	const auto position = m_Player->GetPosition();
	m_DungeonExploration->Visit(*m_DungeonLayout, {position.x, position.z});
}

std::size_t Stage1Scene::GetCompletedLoadingTaskCount() const
{
	return m_LoadingTaskIndex;
}

bool Stage1Scene::IsLoadingComplete() const
{
	return m_LoadingTaskIndex >= GetLoadingTaskCount();
}

void Stage1Scene::Update()
{
	// プレイ中のEsc / OptionsはGameのポーズ画面が処理する。
	if (m_GameState != StageGameState::Playing && (Input::GetKeyTrigger(VK_ESCAPE) || Input::IsPausePressed()))
	{
		Game::GetInstance()->ChangeScene(TITLE);
		return;
	}

	const auto blockClearInput = [this]()
	{
		// Keep actors and effects updating, without taking new gameplay input.
		Input::BlockForSceneTransition();
		if (m_Player) m_Player->ClearBufferedControlInput();
	};
	if (m_GameState == StageGameState::Clear)
	{
		blockClearInput();
		m_EndConditionElapsedSec += Application::GetDeltaTime();
		if (m_EndConditionElapsedSec >= ClearPresentationSec)
			Game::GetInstance()->ChangeScene(RESULT);
		return;
	}

	if (m_GameState == StageGameState::Playing)
	{
		if (!Game::GetInstance()->IsWorldPaused() && !Game::GetInstance()->GetTransition().Active())
			m_RunElapsedSec += Application::GetDeltaTime();
#if defined(_DEBUG)
		// F6/F7 verify the real Damage -> Death -> Clear/GameOver path without bypassing actor logic.
		// They are compiled out of Release and intentionally reuse ApplyDamage instead of writing State directly.
		if (Input::GetKeyTrigger(VK_F6))
		{
			for (Enemy* enemy : m_Enemies)
			{
				if (!enemy || !enemy->IsAlive()) continue;
				enemy->ApplyDamage(
				enemy->GetMaxHp(),
				DirectX::SimpleMath::Vector3::UnitZ,
					enemy->GetPosition() + DirectX::SimpleMath::Vector3(0.0f, 2.5f, 0.0f));
			}
			std::cout << "[StageFlow] F6 damage test: alive enemies=" << GetAliveEnemyCount() << std::endl;
		}
		if (m_Player && m_Player->IsAlive() && Input::GetKeyTrigger(VK_F7))
		{
			const auto attackerPosition = m_Player->GetPosition() - DirectX::SimpleMath::Vector3::UnitZ;
			m_Player->ApplyDamage(m_Player->GetHp(), attackerPosition);
			std::cout << "[StageFlow] F7 damage test: player HP=" << m_Player->GetHp() << std::endl;
		}

		// F8 is a stage-authoring checkpoint in the final arena.
		if (!m_RandomDungeon && m_Player && Input::GetKeyTrigger(VK_F8))
		{
			m_Player->SetDebugPosition(DirectX::SimpleMath::Vector3(-2.0f, 0.0f, -137.0f));
		}
		// F9 starts directly in front of the final enemy, clear of the nearby pillar, for combat validation.
		if (m_Player && (!m_RandomDungeon || m_DungeonBoss) && Input::GetKeyTrigger(VK_F9))
		{
			m_Player->SetDebugPosition(m_DungeonBoss ? m_DungeonBoss->GetPosition() + DirectX::SimpleMath::Vector3(0, 0, 7) :
				DirectX::SimpleMath::Vector3(-16.0f, 0.0f, -130.0f));
			// The gatekeeper's normal east-facing spawn is side-on to this north-side
			// practice position. Face it toward the player only for this debug jump.
			if (m_Enemy && m_Enemy->IsAlive())
				m_Enemy->SetSpawnTransform(m_Enemy->GetPosition(), 0.0f);
			if (Camera* camera = Game::GetInstance()->GetCamera())
			{
				camera->SetDebugAngles(DirectX::XM_PI, DirectX::XMConvertToRadians(-12.0f));
			}
		}
		// F12 moves the locked Player behind the final-arena wall without replacing the Target.
		// F10はWindows Menu、F11は既存Fullscreenと競合するため検証キーに使わない。
		// This validates that only the internal reference survives the one-second occlusion grace.
		if (!m_RandomDungeon && m_Player && Input::GetKeyTrigger(VK_F12))
		{
			m_Player->SetDebugPositionPreserveTargetLock(
				DirectX::SimpleMath::Vector3(13.0f, 0.0f, -120.0f));
		}
#endif
		const bool playerDefeated = m_Player && !m_Player->IsAlive();
		if (m_Player && !playerDefeated && !Game::GetInstance()->IsWorldPaused() &&
			!Game::GetInstance()->GetTransition().Active())
		{
			if (!m_FirstEncounterStarted)
			{
				const auto position = m_Player->GetPosition();
				const float range = GameTuning::Player().TargetAcquireDistance;
				m_FirstEncounterStarted = m_Player->IsLockOnTargetVisible() ||
					std::any_of(m_Enemies.begin(), m_Enemies.end(), [&](const Enemy* enemy)
					{
						return enemy && enemy->IsAlive() && enemy->HasDetectedPlayer() &&
							(enemy->GetPosition() - position).LengthSquared() <= range * range;
					});
			}
			float& remaining = m_FirstEncounterStarted ? m_CombatGuideRemainingSec : m_ApproachGuideRemainingSec;
			remaining = (std::max)(0.0f, remaining - Application::GetDeltaTime());
		}
		if (m_DungeonLayout && !playerDefeated) UnlockDungeonBossRoom();
		if (m_DungeonBoss && !m_BossRoomEntered && m_Player && m_Player->IsAlive())
		{
			const auto player = m_Player->GetPosition();
			const auto boss = AtGround(m_DungeonLayout->bossStart);
			const auto& arena = m_DungeonLayout->rooms[m_DungeonLayout->bossRoom];
			const bool insideArena = player.x > RandomDungeon::CellBoundary(arena.minX) + 1.0f &&
				player.x < RandomDungeon::CellBoundary(arena.maxX + 1) - 1.0f &&
				player.z > RandomDungeon::CellBoundary(arena.minZ) + 1.0f &&
				player.z < RandomDungeon::CellBoundary(arena.maxZ + 1) - 1.0f;
			const auto door = AtGround({(m_DungeonLayout->bossDoorMin.x + m_DungeonLayout->bossDoorMax.x) * .5f,
				(m_DungeonLayout->bossDoorMin.z + m_DungeonLayout->bossDoorMax.z) * .5f});
			auto inward = boss - door;
			inward.Normalize();
			if (insideArena && (player - door).Dot(inward) > 2.0f)
			{
				m_BossRoomEntered = true;
				m_Ground->SealDungeonBossDoor();
			}
		}
		const bool enemyDefeated = m_DungeonLayout ?
			(m_DungeonBoss && !m_DungeonBoss->IsAlive()) : !m_Enemies.empty() && std::all_of(
			m_Enemies.begin(), m_Enemies.end(), [](const Enemy* enemy)
			{
				return enemy && !enemy->IsAlive();
			});
		if (playerDefeated)
		{
			m_EndConditionElapsedSec += Application::GetDeltaTime();
			if (m_EndConditionElapsedSec >= PlayerGameOverDelaySec)
			{
				m_GameState = StageGameState::GameOver;
#if defined(_DEBUG)
				std::cout << "[StageFlow] Result=" << GetGameStateName()
					<< ", player HP=" << (m_Player ? m_Player->GetHp() : 0.0f)
					<< ", alive enemies=" << GetAliveEnemyCount() << std::endl;
#endif
			}
		}
		else if (enemyDefeated)
		{
			// Draw the banner on this frame; time it from the next update.
			m_GameState = StageGameState::Clear;
			m_EndConditionElapsedSec = 0.0f;
			blockClearInput();
		}
		else
		{
			m_EndConditionElapsedSec = 0.0f;
		}
		return;
	}

	if (Input::IsConfirmPressed() || Input::GetKeyTrigger(VK_R))
	{
#if defined(_DEBUG)
		std::cout << "[StageFlow] Retry requested from " << GetGameStateName() << std::endl;
#endif
		Game::GetInstance()->ChangeScene(STAGE1);
	}
	else if (Input::GetButtonTrigger(XINPUT_B))
	{
		Game::GetInstance()->ChangeScene(TITLE);
	}
}

int Stage1Scene::GetScore() const
{
	// ResultSceneへ渡す古い接口を残しているだけ。アクションゲーム化後はスコアを使わない。
	return 0;
}

Player* Stage1Scene::GetPlayer() const
{
	return m_Player;
}

Stage1Scene::EncounterGuide Stage1Scene::GetEncounterGuide() const
{
	if (m_GameState != StageGameState::Playing || !m_Player || !m_Player->IsAlive())
		return EncounterGuide::Hidden;
	// Keep the post-unlock objective visible until the boss is defeated.
	if (m_DungeonLayout && IsDungeonBossRoomOpen()) return EncounterGuide::Approach;
	if (m_FirstEncounterStarted)
		return m_CombatGuideRemainingSec > 0.0f ? EncounterGuide::Combat : EncounterGuide::Hidden;
	return m_ApproachGuideRemainingSec > 0.0f ? EncounterGuide::Approach : EncounterGuide::Hidden;
}

Enemy* Stage1Scene::GetEnemy() const
{
	return m_Enemy;
}

StageGameState Stage1Scene::GetGameState() const
{
	return m_GameState;
}

const char* Stage1Scene::GetGameStateName() const
{
	switch (m_GameState)
	{
	case StageGameState::Clear: return "Clear";
	case StageGameState::GameOver: return "Game Over";
	case StageGameState::Playing:
	default: return "Playing";
	}
}

float Stage1Scene::GetEndConditionElapsedSec() const
{
	return m_EndConditionElapsedSec;
}

std::size_t Stage1Scene::GetEnemyCount() const
{
	return m_Enemies.size();
}

std::size_t Stage1Scene::GetAliveEnemyCount() const
{
	return static_cast<std::size_t>(std::count_if(
		m_Enemies.begin(), m_Enemies.end(), [](const Enemy* enemy)
		{
			return enemy && enemy->IsAlive();
		}));
}

void Stage1Scene::Uninit()
{
	if (m_SwordHitSubscription != 0)
	{
		Game::GetInstance()->UnsubscribeSwordHit(m_SwordHitSubscription);
		m_SwordHitSubscription = 0;
	}
	// このシーンがAddObjectしたものだけをGameから削除する。
	// 他シーンや共通システムのオブジェクトを巻き込まないため、一覧で管理している。
	for (Object* object : m_MySceneObjects)
	{
		Game::GetInstance()->DeleteObject(object);
	}

	// ダングリングポインタを避けるため、削除後は必ずnullptrへ戻す。
	m_MySceneObjects.clear();
	if (m_DungeonLayout) SceneLighting::ResetDungeonTorchLights();
	m_Ground = nullptr;
	m_Player = nullptr;
	m_Enemy = nullptr;
	m_DungeonBoss = nullptr;
    m_PreparedDungeonBoss.reset();
	m_CharacterTorchShadow = nullptr;
	m_Enemies.clear();
	m_DungeonExploration.reset();
}
