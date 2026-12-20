#include "LoadingScene.h"

#include "Application.h"
#include "Game.h"
#include "FieldGround.h"
#include "Stage1Scene.h"
#include "Texture2D.h"
#include "StageResourceCache.h"
#include "CpuSkinnedMesh.h"
#include "StaticMesh.h"
#include "Input.h"
#include "GameTuning.h"
#include "PlayerModelAssets.h"
#include <chrono>

#include <algorithm>
#include <exception>
#include <iostream>

namespace
{
	// The worker reports completed jobs in discrete steps.  Smooth only the visual
	// value so the bar stays honest while no longer jumping between those steps.
	constexpr float kProgressSmoothTimeSeconds = 0.18f;
	constexpr float kProgressSnapDistance = 0.0025f;
	constexpr float kMaxProgressDeltaSeconds = 1.0f / 20.0f;

	float SmoothProgress(float current, float target, float& velocity, float deltaTime)
	{
		const float smoothTime = (std::max)(kProgressSmoothTimeSeconds, 0.0001f);
		const float omega = 2.0f / smoothTime;
		const float x = omega * deltaTime;
		const float decay = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
		const float change = current - target;
		const float temporary = (velocity + omega * change) * deltaTime;
		velocity = (velocity - omega * temporary) * decay;
		const float result = target + (change + temporary) * decay;

		// Loading progress must never move backwards or claim work that is not done.
		return std::clamp(result, current, target);
	}
}

LoadingScene::LoadingScene()
{
	Game::GetInstance()->SetWorldPaused(true);
	m_LoadedStage = std::make_unique<Stage1Scene>(true, Game::GetInstance()->GetRandomDungeonRun());
    try {
        const auto profile = PlayerModelAssets::ResolveCoreProfile(0);
        const bool stageTexturesAlreadyUploaded = m_LoadedStage->GetRandomDungeonSeed().has_value() &&
            FieldGround::GetSharedDungeonWallMeshCount() != 0;
        m_Jobs = StageResourceCache::Manifest(profile.MainSet, !stageTexturesAlreadyUploaded);
        m_Jobs.insert(m_Jobs.begin(),"assets/Generated/UI/Loading/Loading_Background.png");
        for(const char* task : {"cpu-player","cpu-enemy-a","cpu-enemy-b","cpu-static-a","cpu-static-b","cpu-static-c"}) m_Jobs.emplace_back(task);
        m_Worker = std::async(std::launch::async, [this,profile] {
            for (const auto& job : m_Jobs) {
                if (m_Cancel.load()) return;
                if(job.rfind("cpu-static",0)==0) StaticMesh::PrepareStageMesh();
                else if(job.rfind("cpu-",0)==0) CpuSkinnedMesh::PrepareStageMesh(job!="cpu-player",profile);
                else if (std::filesystem::path(job).extension() == ".fbx")
                    StageResourceCache::Model(job);
                else if (std::filesystem::path(job).extension() == ".hlsl") StageResourceCache::Compile(job);
                else StageResourceCache::Decode(job);
                ++m_CpuCompleted;
            }
        });
    } catch (const std::exception& e) { m_LoadFailed = true; m_CurrentTask = e.what(); }
}

LoadingScene::~LoadingScene()
{
	m_Cancel = true;
	if (m_Worker.valid()) m_Worker.wait();
	CpuSkinnedMesh::ClearPreparedMeshes();
    StaticMesh::ClearPreparedMeshes();
    StageResourceCache::Clear();
	if (m_Background) m_Background->Uninit();
}

void LoadingScene::InitSprite(std::unique_ptr<Texture2D>& sprite, const char* path)
{
	sprite = std::make_unique<Texture2D>();
	sprite->Init();
	sprite->SetTexture(path);
}

void LoadingScene::Update()
{
	// Ownership was handed to Game once; keep the completed loading screen alive.
    if (!m_LoadedStage) return;
    ++m_VisibleFrameCount;
    if(!m_BackgroundReady && !m_LoadFailed && m_CpuCompleted.load()>0) {
        try {
            InitSprite(m_Background,"assets/Generated/UI/Loading/Loading_Background.png");
            m_Background->SetScreenSizeEnabled(true);
            m_Background->SetPosition(0.0f,0.0f,1.0f);
            m_Background->SetScale(static_cast<float>(Application::GetWidth()),static_cast<float>(Application::GetHeight()),1.0f);
            m_BackgroundReady=true;
        } catch(const std::exception& e) { m_LoadFailed=true; m_CurrentTask=std::string("Loading failed (Esc: title): ")+e.what(); }
    }
    if (Input::GetKeyTrigger(VK_ESCAPE) || Input::GetButtonTrigger(XINPUT_B))
    {
        Game::GetInstance()->ChangeScene(TITLE);
        return;
    }
    if (!m_CpuReady && !m_LoadFailed && m_Worker.valid()) {
        const auto done = m_CpuCompleted.load();
        m_CurrentTask = done < m_Jobs.size() ? m_Jobs[done] : "Finalizing CPU data";
        if (m_Worker.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try { m_Worker.get(); m_CpuReady = true; }
            catch (const std::exception& e) { m_LoadFailed = true; m_CurrentTask = std::string("Loading failed (Esc: title): ") + e.what(); }
        }
    }
	if (m_CpuReady && !m_LoadFailed && m_VisibleFrameCount > 1 && !m_LoadedStage->IsLoadingComplete())
	{
		static const char* taskNames[] = {
			"Stage and collision", "Player resources", "Interactive torches",
			"Enemy A resources", "Enemy B resources"
		};
		try
		{
			const std::size_t taskIndex = m_LoadedStage->GetCompletedLoadingTaskCount();
			m_CurrentTask = m_LoadedStage->GetRandomDungeonSeed()
				? (taskIndex == 0 ? "Generating rooms and corridors" :
					taskIndex == 1 ? "Player resources" : "Enemy resources")
				: taskNames[taskIndex];
			const auto taskStart = std::chrono::steady_clock::now();
            m_LoadedStage->LoadNextResourceTask();
            std::cout << "[Loading] GPU/actor task " << taskIndex << " ms=" <<
                std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-taskStart).count() << std::endl;
			// Progress is calculated once below from CPU and main-thread task counts.
		}
		catch (const std::exception& error)
		{
			m_LoadFailed = true;
			m_CurrentTask = std::string("Loading failed: ") + error.what();
			std::cerr << m_CurrentTask << std::endl;
		}
	}

	const float calculatedProgress = static_cast<float>(m_CpuCompleted.load() + (m_BackgroundReady ? 1 : 0) + m_LoadedStage->GetCompletedLoadingTaskCount()) /
		static_cast<float>(m_Jobs.size() + 1 + m_LoadedStage->GetLoadingTaskCount());
	m_ActualProgress = (std::max)(m_ActualProgress, std::clamp(calculatedProgress, 0.0f, 1.0f));

	const float progressDeltaTime = std::clamp(
		Application::GetRawFrameTime(),
		1.0f / 240.0f,
		kMaxProgressDeltaSeconds);
	m_DisplayedProgress = SmoothProgress(
		m_DisplayedProgress,
		m_ActualProgress,
		m_DisplayProgressVelocity,
		progressDeltaTime);
	if (m_ActualProgress - m_DisplayedProgress <= kProgressSnapDistance)
	{
		m_DisplayedProgress = m_ActualProgress;
		m_DisplayProgressVelocity = 0.0f;
	}

	if (!m_LoadFailed && m_LoadedStage->IsLoadingComplete() && m_DisplayedProgress < 1.0f)
		m_CurrentTask = "Finalizing stage";

	if (!m_LoadFailed && m_LoadedStage->IsLoadingComplete() && m_DisplayedProgress >= 0.999f)
	{
		m_DisplayedProgress = 1.0f;
		if (++m_FullProgressFrames >= 4)
		{
			Game::GetInstance()->AdoptLoadedStage(m_LoadedStage.release());
		}
	}
}

void LoadingScene::Draw(Camera* camera)
{
	if(m_BackgroundReady) m_Background->Draw(camera);
}
