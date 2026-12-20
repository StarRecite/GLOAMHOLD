#pragma once

#include "Scene.h"

#include <memory>
#include <future>
#include <atomic>
#include <vector>
#include <string>

class Stage1Scene;
class Texture2D;

class LoadingScene final : public Scene
{
private:
	std::unique_ptr<Texture2D> m_Background;
	std::future<void> m_Worker;
	std::atomic<size_t> m_CpuCompleted{0};
	std::atomic<bool> m_Cancel{false};
	std::vector<std::string> m_Jobs;
	bool m_CpuReady = false;
    bool m_BackgroundReady = false;
	std::unique_ptr<Stage1Scene> m_LoadedStage;
	float m_ActualProgress = 0.0f;
	float m_DisplayedProgress = 0.0f;
	float m_DisplayProgressVelocity = 0.0f;
	int m_VisibleFrameCount = 0;
	int m_FullProgressFrames = 0;
	bool m_LoadFailed = false;
	std::string m_CurrentTask = "Preparing stage";

	void InitSprite(std::unique_ptr<Texture2D>& sprite, const char* path);

public:
	LoadingScene();
	~LoadingScene() override;
	void Update() override;
	void Draw(Camera* camera) override;
	bool DrawsWorldObjects() const override { return false; }
	float GetActualProgress() const { return m_ActualProgress; }
	float GetDisplayedProgress() const { return m_DisplayedProgress; }
	const std::string& GetCurrentTask() const { return m_CurrentTask; }
	bool HasFailed() const { return m_LoadFailed; }
	bool IsReadyToDraw() const { return m_BackgroundReady || m_LoadFailed; }
};
