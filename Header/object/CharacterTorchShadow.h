#pragma once

#include "Object.h"
#include "VertexBuffer.h"
#include "IndexBuffer.h"

#include <array>
#include <vector>

class Player;
class Enemy;

// Player / Enemyの足元へ、近い松明からの軽量な床投影影をまとめて描画する。
class CharacterTorchShadow final : public Object
{
public:
	static constexpr int MaxCharacters = 16;
	static constexpr int MaxLightsPerCharacter = 3;
	static constexpr int MaxShadows = MaxCharacters * MaxLightsPerCharacter;
	struct LightDebugInfo
	{
		int LightIndex = -1;
		float Distance = 0.0f;
		float Range = 0.0f;
		float BaseIntensity = 0.0f;
		float Attenuation = 0.0f;
		float FinalContribution = 0.0f;
		float ShadowInfluence = 0.0f;
		float ShadowLength = 0.0f;
		float ShadowOpacity = 0.0f;
	};

	CharacterTorchShadow(Player* player, const std::vector<Enemy*>& enemies);
	void Init() override;
	void Update() override;
	void Draw(Camera* camera) override;
	void Uninit() override;

	static int GetLastCharacterCount();
	static int GetLastShadowCount();
	static int GetLastEvaluatedLightCount();
	static int GetPlayerLightDebugCount();
	static bool GetPlayerLightDebug(int index, LightDebugInfo& result);
	static float GetPlayerTotalLightContribution();

private:
	struct Influence
	{
		int LightIndex = -1;
		float Score = 0.0f;
		float Distance = 0.0f;
		float Range = 0.0f;
		DirectX::SimpleMath::Vector3 LightPosition = DirectX::SimpleMath::Vector3::Zero;
	};

	void AppendCharacter(const DirectX::SimpleMath::Vector3& footPosition, int characterIndex);
	void AppendShadow(const DirectX::SimpleMath::Vector3& footPosition, const Influence& influence,
		float opacityScale, int characterIndex);

	Player* m_Player = nullptr;
	std::vector<Enemy*> m_Enemies;
	std::vector<VERTEX_3D> m_Vertices;
	std::vector<unsigned int> m_Indices;
	VertexBuffer<VERTEX_3D> m_VertexBuffer;
	IndexBuffer m_IndexBuffer;
	int m_ActiveShadowCount = 0;
	int m_DebugVertexCount = 0;
};
