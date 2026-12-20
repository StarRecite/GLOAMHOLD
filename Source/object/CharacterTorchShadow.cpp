#include "CharacterTorchShadow.h"

#include "Enemy.h"
#include "FlameTorch.h"
#include "GameTuning.h"
#include "HunterPlayer.h"
#include "PointLighting.h"
#include "Renderer.h"
#include "development/StageObjectEditor.h"

#include <algorithm>
#include <cmath>

using DirectX::SimpleMath::Color;
using DirectX::SimpleMath::Matrix;
using DirectX::SimpleMath::Vector2;
using DirectX::SimpleMath::Vector3;

namespace
{
	constexpr int VerticesPerShadow = 4;
	constexpr int IndicesPerShadow = 6;
	constexpr int DebugVerticesPerShadow = 2;
	int g_LastCharacterCount = 0;
	int g_LastShadowCount = 0;
	int g_LastEvaluatedLightCount = 0;
	std::array<CharacterTorchShadow::LightDebugInfo, PointLighting::MaxLights> g_PlayerLightDebug{};
	int g_PlayerLightDebugCount = 0;
	float g_PlayerTotalLightContribution = 0.0f;

	float SmoothStep(float a, float b, float value)
	{
		if (b <= a) return value >= b ? 1.0f : 0.0f;
		const float t = std::clamp((value - a) / (b - a), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}
}

CharacterTorchShadow::CharacterTorchShadow(Player* player, const std::vector<Enemy*>& enemies)
	: m_Player(player), m_Enemies(enemies)
{
}

void CharacterTorchShadow::Init()
{
	const int vertexCapacity = MaxShadows * (VerticesPerShadow + DebugVerticesPerShadow);
	m_Vertices.resize(vertexCapacity);
	m_Indices.resize(MaxShadows * IndicesPerShadow);
	for (int i = 0; i < MaxShadows; ++i)
	{
		const unsigned int base = static_cast<unsigned int>(i * VerticesPerShadow);
		const int index = i * IndicesPerShadow;
		m_Indices[index + 0] = base + 0; m_Indices[index + 1] = base + 1; m_Indices[index + 2] = base + 2;
		m_Indices[index + 3] = base + 2; m_Indices[index + 4] = base + 1; m_Indices[index + 5] = base + 3;
	}
	m_VertexBuffer.Create(m_Vertices);
	m_IndexBuffer.Create(m_Indices);
	m_Shader.Create("Shader/characterTorchShadowVS.hlsl", "Shader/characterTorchShadowPS.hlsl");
}

void CharacterTorchShadow::Update()
{
}

void CharacterTorchShadow::AppendCharacter(const Vector3& footPosition, int characterIndex)
{
	const ShadowTuning& tuning = GameTuning::Shadow();
	const TorchTuning& torch = GameTuning::Torch();
	std::array<Influence, MaxLightsPerCharacter> strongest{};
	for (Influence& item : strongest) item.Score = -1.0f;

	const int lightCount = std::clamp(PointLighting::Count, 0, PointLighting::MaxLights);
	if (characterIndex == 0)
	{
		g_PlayerLightDebugCount = 0;
		g_PlayerTotalLightContribution = 0.0f;
	}
	g_LastEvaluatedLightCount += lightCount;
	for (int i = 0; i < lightCount; ++i)
	{
		if (!StageObjectEditor::TorchEnabled(i)) continue;
		const auto& individual = StageObjectEditor::TorchEntry(i);
		const float intensity = individual.LightIntensity < 0.0f ? torch.LightIntensity : individual.LightIntensity;
		const float range = (std::max)(individual.LightRange < 0.0f ? torch.LightRadius : individual.LightRange, 0.1f);
		if (intensity <= 0.0f) continue;
		const Vector3 lightPosition = StageObjectEditor::GetTorchPosition(
			i, PointLighting::Positions[i] + Vector3(0.0f, torch.TorchHeightOffset, 0.0f)) +
			FlameTorch::GetTipOffset(i) * 0.06f + Vector3(0.0f, 0.28f, 0.0f);
		const Vector3 horizontal(lightPosition.x - footPosition.x, 0.0f, lightPosition.z - footPosition.z);
		const float distanceSq = horizontal.LengthSquared();
		const Vector3 lightingSample = footPosition + Vector3(0.0f, 1.0f, 0.0f);
		const float distance = Vector3::Distance(lightPosition, lightingSample);
		const float normalizedDistance = distance / range;
		const float radial = std::clamp(1.0f - normalizedDistance, 0.0f, 1.0f);
		const float attenuation = radial * radial;
		const float boundaryFade = 1.0f - SmoothStep(std::clamp(tuning.TorchCharacterShadowFadeStart, 0.0f, 0.95f), 1.0f, normalizedDistance);
		const float score = intensity * attenuation * boundaryFade;
		if (characterIndex == 0 && g_PlayerLightDebugCount < PointLighting::MaxLights)
		{
			LightDebugInfo& debug = g_PlayerLightDebug[g_PlayerLightDebugCount++];
			debug = { i, distance, range, intensity, attenuation, intensity * attenuation,
				attenuation * boundaryFade, 0.0f, 0.0f };
			g_PlayerTotalLightContribution += debug.FinalContribution;
		}
		if (distance >= range) continue;
		if (score <= 0.0005f) continue;

		Influence candidate{ i, score, distance, range, lightPosition };
		for (int slot = 0; slot < MaxLightsPerCharacter; ++slot)
		{
			if (candidate.Score <= strongest[slot].Score) continue;
			std::swap(candidate, strongest[slot]);
		}
	}
	if (characterIndex == 0)
	{
		std::sort(g_PlayerLightDebug.begin(), g_PlayerLightDebug.begin() + g_PlayerLightDebugCount,
			[](const LightDebugInfo& a, const LightDebugInfo& b)
			{
				return a.FinalContribution > b.FinalContribution;
			});
	}

	const int requested = std::clamp(static_cast<int>(std::round(tuning.TorchCharacterShadowMaxLights)), 1, MaxLightsPerCharacter);
	float rawOpacity[MaxLightsPerCharacter]{};
	float opacitySum = 0.0f;
	const float intensityReference = (std::max)(torch.LightIntensity, 0.1f);
	const float strengthMultiplier = std::clamp(tuning.TorchCharacterShadowStrengthMultiplier, 0.0f, 5.0f);
	const float maxOpacity = std::clamp(tuning.TorchCharacterShadowMaxOpacity, 0.0f, 0.95f);
	for (int i = 0; i < requested; ++i)
	{
		if (strongest[i].LightIndex < 0) continue;
		const float influence = std::clamp(strongest[i].Score / intensityReference, 0.0f, 1.0f);
		rawOpacity[i] = std::clamp(
			influence * std::clamp(tuning.TorchCharacterShadowOpacity, 0.0f, 0.8f) * strengthMultiplier,
			0.0f, maxOpacity);
		opacitySum += rawOpacity[i];
	}
	const float opacityScale = opacitySum > 0.0f
		? (std::min)(1.0f, std::clamp(tuning.TorchCharacterShadowMaxCombinedOpacity, 0.0f, 0.95f) / opacitySum)
		: 1.0f;
	for (int i = 0; i < requested && m_ActiveShadowCount < MaxShadows; ++i)
	{
		if (strongest[i].LightIndex >= 0 && rawOpacity[i] > 0.002f)
			AppendShadow(footPosition, strongest[i], rawOpacity[i] * opacityScale, characterIndex);
	}
}

void CharacterTorchShadow::AppendShadow(const Vector3& footPosition, const Influence& influence,
	float opacity, int characterIndex)
{
	const ShadowTuning& tuning = GameTuning::Shadow();
	Vector3 direction(footPosition.x - influence.LightPosition.x, 0.0f, footPosition.z - influence.LightPosition.z);
	if (direction.LengthSquared() < 0.0001f) direction = Vector3::UnitZ;
	else direction.Normalize();
	const Vector3 side(-direction.z, 0.0f, direction.x);
	const float normalizedStrength = std::clamp(influence.Score / (std::max)(GameTuning::Torch().LightIntensity, 0.1f), 0.0f, 1.0f);
	const float minLength = (std::max)(tuning.TorchCharacterShadowMinLength, 0.25f);
	const float maxLength = (std::max)(tuning.TorchCharacterShadowMaxLength, minLength);
	const float length = minLength + (maxLength - minLength) * normalizedStrength;
	for (int i = 0; i < g_PlayerLightDebugCount; ++i)
	{
		if (characterIndex == 0 && g_PlayerLightDebug[i].LightIndex == influence.LightIndex)
		{
			g_PlayerLightDebug[i].ShadowLength = length;
			g_PlayerLightDebug[i].ShadowOpacity = opacity;
			break;
		}
	}
	const float width = (std::max)(tuning.TorchCharacterShadowWidth, 0.1f);
	const Vector3 start = footPosition - direction * 0.12f + Vector3(0.0f, 0.035f + characterIndex * 0.0003f, 0.0f);
	const Vector3 end = start + direction * length;
	const int base = m_ActiveShadowCount * VerticesPerShadow;
	const Color color(0.008f, 0.006f, 0.012f, opacity);
	m_Vertices[base + 0] = { start - side * width, Vector3::UnitY, color, Vector2(0.0f, 0.0f) };
	m_Vertices[base + 1] = { start + side * width, Vector3::UnitY, color, Vector2(1.0f, 0.0f) };
	m_Vertices[base + 2] = { end - side * width * 0.52f, Vector3::UnitY, color, Vector2(0.0f, 1.0f) };
	m_Vertices[base + 3] = { end + side * width * 0.52f, Vector3::UnitY, color, Vector2(1.0f, 1.0f) };
	if (tuning.TorchCharacterShadowDebugDraw >= 0.5f && m_DebugVertexCount + 2 <= MaxShadows * DebugVerticesPerShadow)
	{
		const int debugBase = MaxShadows * VerticesPerShadow + m_DebugVertexCount;
		const Color debugColor(1.0f, 0.42f, 0.08f, 0.95f);
		m_Vertices[debugBase + 0] = { influence.LightPosition, Vector3::UnitY, debugColor, Vector2(0.5f, 0.5f) };
		m_Vertices[debugBase + 1] = { footPosition + Vector3(0.0f, 0.08f, 0.0f), Vector3::UnitY, debugColor, Vector2(0.5f, 0.5f) };
		m_DebugVertexCount += 2;
	}
	++m_ActiveShadowCount;
}

void CharacterTorchShadow::Draw(Camera*)
{
	if (Renderer::IsShadowPass() || GameTuning::Shadow().TorchCharacterShadowEnabled < 0.5f) return;
	m_ActiveShadowCount = 0;
	m_DebugVertexCount = 0;
	g_LastCharacterCount = 0;
	g_LastEvaluatedLightCount = 0;
	if (m_Player && g_LastCharacterCount < MaxCharacters)
	{
		AppendCharacter(m_Player->GetPosition(), g_LastCharacterCount++);
	}
	for (Enemy* enemy : m_Enemies)
	{
		if (!enemy || g_LastCharacterCount >= MaxCharacters) continue;
		AppendCharacter(enemy->GetPosition(), g_LastCharacterCount++);
	}
	g_LastShadowCount = m_ActiveShadowCount;
	// Selection/debug data remains available to ImGui, while the visible shadow is
	// now produced from the character's current skinned mesh in Renderer shadow maps.
	// Do not draw the former four-vertex strip projection.
	return;

	m_VertexBuffer.Modify(m_Vertices);
	auto* context = Renderer::GetDeviceContext();
	context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_Shader.SetGPU();
	m_VertexBuffer.SetGPU();
	m_IndexBuffer.SetGPU();
	Matrix identity = Matrix::Identity;
	Renderer::SetWorldMatrix(&identity);
	Renderer::SetDepthEnable(false); // 深度比較は維持し、半透明影から深度へは書き込まない。
	Renderer::SetBlendState(BS_ALPHABLEND);
	context->DrawIndexed(static_cast<UINT>(m_ActiveShadowCount * IndicesPerShadow), 0, 0);
	Renderer::NotifyDrawCall();
	if (m_DebugVertexCount > 0)
	{
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
		context->Draw(static_cast<UINT>(m_DebugVertexCount), MaxShadows * VerticesPerShadow);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	}
	Renderer::SetBlendState(BS_NONE);
	Renderer::SetDepthEnable(true);
}

void CharacterTorchShadow::Uninit()
{
	m_Player = nullptr;
	m_Enemies.clear();
}

int CharacterTorchShadow::GetLastCharacterCount() { return g_LastCharacterCount; }
int CharacterTorchShadow::GetLastShadowCount() { return g_LastShadowCount; }
int CharacterTorchShadow::GetLastEvaluatedLightCount() { return g_LastEvaluatedLightCount; }
int CharacterTorchShadow::GetPlayerLightDebugCount() { return g_PlayerLightDebugCount; }
bool CharacterTorchShadow::GetPlayerLightDebug(int index, LightDebugInfo& result)
{
	if (index < 0 || index >= g_PlayerLightDebugCount) return false;
	result = g_PlayerLightDebug[index];
	return true;
}
float CharacterTorchShadow::GetPlayerTotalLightContribution() { return g_PlayerTotalLightContribution; }
