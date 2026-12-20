#pragma once

#include "Object.h"
#include "Scene.h"

#include <vector>

struct ClearResultStats
{
	unsigned int SuccessfulParries = 0;
	unsigned int DamageTakenCount = 0;
	float ClearTimeSec = 0.0f;
};

class ResultScene final : public Scene
{
private:
	std::vector<Object*> m_MySceneObjects;
	ClearResultStats m_Stats;
	float m_ElapsedSec = 0.0f;
	void Init();
	void Uninit();

public:
	ResultScene();
	~ResultScene() override;
	void Update() override;
	void SetScore(int score);
	void SetStats(const ClearResultStats& stats) { m_Stats = stats; }
	const ClearResultStats& GetStats() const { return m_Stats; }
	float GetElapsedSec() const { return m_ElapsedSec; }
};
