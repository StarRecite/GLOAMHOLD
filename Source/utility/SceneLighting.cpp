#include "SceneLighting.h"
#include "GameTuning.h"
#include "Renderer.h"
#include "Application.h"
#include "FlameTorch.h"
#include "DungeonTorchSet.h"
#include "Camera.h"
#include "HunterPlayer.h"
#include "FieldGround.h"
#include "Game.h"
#include "development/StageObjectEditor.h"
#include "CameraVisibility.h"
#include "PbrTuning.h"
#include <algorithm>
#include <cmath>

namespace
{
	LIGHT g_WorldLight{};
	PointLighting::Constants g_PointLights{};
    using DirectX::SimpleMath::Vector3;
    static_assert(SceneLighting::MaxDungeonTorchLights <= PointLighting::MaxLights);
    static_assert(DungeonTorchSet::MaxActiveFlames <= SceneLighting::MaxDungeonTorchLights);

    void ApplyDungeonTorchLights(const DungeonTorchSet& torches, float brightness, double time,
        PointLighting::Constants& points)
    {
        const auto& tune = GameTuning::DungeonTorch();
        const auto& flame = GameTuning::Torch();
        const float range = CameraVisibility::Safe(tune.LightRange, 18.0f, 4.0f, 24.0f);
        const float intensity = CameraVisibility::Safe(tune.LightIntensity, 4.0f, 0.0f, 6.0f);
        if (intensity <= 0.0f) return;
        const Vector3 color(CameraVisibility::Safe(tune.LightColor.x, 1.0f, 0.0f, 1.0f),
            CameraVisibility::Safe(tune.LightColor.y, 0.58f, 0.0f, 1.0f),
            CameraVisibility::Safe(tune.LightColor.z, 0.24f, 0.0f, 1.0f));
        const auto emitters = torches.GetEmitterPositions();
        const float flickerTime = static_cast<float>(std::fmod(time, 3600.0)) *
            CameraVisibility::Safe(flame.FlickerSpeed, 1.0f, 0.05f, 4.0f);
        const float flickerStrength = CameraVisibility::Safe(flame.FlickerStrength, 0.025f, 0.0f, 0.15f);
        for (const auto& slot : torches.GetActiveTorches())
        {
            if (slot.Mount < 0 || slot.Opacity <= 0.0f) continue;
            const auto& position = emitters[slot.Mount];
            const float phase = flickerTime + slot.Mount * 1.73f;
            const float flicker = 1.0f + flickerStrength *
                (0.65f * std::sin(phase * 3.1f) + 0.35f * std::sin(phase * 7.7f + 0.8f));
            auto& light = points.Lights[points.Count++];
            light.PositionRange = { position.x, position.y, position.z, range };
            light.ColorIntensity = { color.x, color.y, color.z, intensity * flicker * slot.Opacity * brightness };
        }
    }
}

void SceneLighting::Apply(bool worldLightingEnabled)
{
	// デバッグツールで変更された最新値を読む。
	auto& tuning = GameTuning::Light();
	const float brightness=CameraVisibility::Safe(tuning.OverallBrightness,.9f,.35f,1.5f);
	const auto& torch = GameTuning::Torch();

	// ライト方向は長さによって明るさが変わらないよう、毎回正規化する。
	tuning.Direction.Normalize();

	// Rendererが受け取れるLIGHT構造体へ変換する。
	LIGHT light{};
	light.Enable = TRUE;
	light.Direction = tuning.Direction;
	light.Diffuse = tuning.Diffuse;
	light.Ambient = tuning.Ambient;
	light.Diffuse.x*=brightness; light.Diffuse.y*=brightness; light.Diffuse.z*=brightness;
	light.Ambient.x*=brightness; light.Ambient.y*=brightness; light.Ambient.z*=brightness;
	const auto& pbr = PbrTuning::Scene();
	const bool pbrLighting = worldLightingEnabled && pbr.Options.x >= .5f && pbr.Lighting.x >= .5f;
	float pointBrightness = brightness;
	if (pbrLighting)
	{
		using DirectX::SimpleMath::Color;
		Vector3 direction(pbr.Direction.x, pbr.Direction.y, pbr.Direction.z);
		if (direction.LengthSquared() < 1e-4f) direction = Vector3(-.45f, -1.0f, .55f);
		direction.Normalize();
		light.Direction = {direction.x, direction.y, direction.z, 0};
		light.Diffuse = Color(pbr.DirectionalColor.x * pbr.DirectionalColor.w,
			pbr.DirectionalColor.y * pbr.DirectionalColor.w, pbr.DirectionalColor.z * pbr.DirectionalColor.w, 1);
		light.Ambient = Color(pbr.Ambient.x * pbr.Ambient.w, pbr.Ambient.y * pbr.Ambient.w, pbr.Ambient.z * pbr.Ambient.w, 1);
		pointBrightness *= pbr.Lighting.y;
	}

	// Rendererの既存シェーダー契約に合わせて値を渡す。
	// 将来SpotLight用シェーダーを追加しても、呼び出し側はこの関数のままで済む。
	g_WorldLight = light;
	Renderer::SetLight(g_WorldLight);

	// 背景色もライト調整と同じ雰囲気作りの値なので、ここで一緒に反映する。
	auto background=tuning.ClearColor;
	background.x*=brightness; background.y*=brightness; background.z*=brightness;
	Renderer::SetClearColor(background);
    static double time = 0.0;
    time += Application::GetDeltaTime();
    auto& points = g_PointLights;
    points = {};
    auto* game = Game::GetInstance();
    const auto* ground = worldLightingEnabled && game ? game->GetFirstObject<FieldGround>() : nullptr;
    if (ground && ground->HasRandomDungeon())
    {
        if (auto* dungeonTorches = game->GetFirstObject<DungeonTorchSet>())
        {
            dungeonTorches->UpdateActiveTorches(*game->GetCamera());
            ApplyDungeonTorchLights(*dungeonTorches, pointBrightness, time, points);
        }
        Renderer::SetPointLights(points);
        return;
    }
    points.Count = worldLightingEnabled ? std::clamp(PointLighting::Count, 0, PointLighting::MaxLights) : 0;
    for (int i = 0; i < points.Count; ++i) {
        if (!StageObjectEditor::TorchEnabled(i)) continue;
        const auto& individual=StageObjectEditor::TorchEntry(i);
        const float intensity=individual.LightIntensity<0 ? torch.LightIntensity : individual.LightIntensity;
        const float radius=individual.LightRange<0 ? torch.LightRadius : individual.LightRange;
        const float flickerStrength=individual.LightFlicker<0 ? torch.FlickerStrength : individual.LightFlicker;
        const auto p = StageObjectEditor::GetTorchPosition(i,
			PointLighting::Positions[i] + DirectX::SimpleMath::Vector3(0,torch.TorchHeightOffset,0));
        const float phase = static_cast<float>(std::fmod(time * (std::max)(torch.FlickerSpeed, 0.05f), 3600.0)) + i * 1.73f;
		const auto tipOffset = FlameTorch::GetTipOffset(i);
		const float motion = std::clamp(tipOffset.Length() / (std::max)(torch.FlameHeight, 0.1f), 0.0f, 1.0f);
        const float flicker = 1.0f + std::clamp(flickerStrength, 0.0f, 0.15f) *
            (0.65f * std::sin(phase * 3.1f) + 0.35f * std::sin(phase * 7.7f + 0.8f)) + motion * 0.012f;
		const auto lightPosition = p + tipOffset * 0.06f + DirectX::SimpleMath::Vector3(0, 0.28f, 0);
        points.Lights[i].PositionRange = {lightPosition.x,lightPosition.y,lightPosition.z,(std::max)(radius,0.1f)};
        points.Lights[i].ColorIntensity = {1.0f,0.58f,0.24f,(std::max)(intensity,0.0f)*flicker*pointBrightness};
    }
    Renderer::SetPointLights(points);
}

void SceneLighting::ResetDungeonTorchLights()
{
    g_PointLights = {};
}

const PointLighting::Constants& SceneLighting::GetPointLights()
{
	return g_PointLights;
}

Vector3 SceneLighting::DirectionalDirection()
{
	return {g_WorldLight.Direction.x, g_WorldLight.Direction.y, g_WorldLight.Direction.z};
}

void SceneLighting::SetEnemyAttackAccent(float strength, const DirectX::SimpleMath::Vector3& ambientGain)
{
	const float amount = std::clamp(strength, 0.0f, 1.0f);
	LIGHT light = g_WorldLight;
	// Limit the ambient contribution. The warm fill is confined to the enemy
	// and its sword by the draw scope, with no new world light or shadow.
	auto lift = [amount](float ambient, float gain)
	{
		return ambient + (std::min)(gain, (std::max)(0.0f, 0.78f - ambient)) * amount;
	};
	light.Ambient.x = lift(light.Ambient.x, ambientGain.x);
	light.Ambient.y = lift(light.Ambient.y, ambientGain.y);
	light.Ambient.z = lift(light.Ambient.z, ambientGain.z);
	Renderer::SetLight(light);
}

void SceneLighting::UpdatePlayerFill(bool active, const DirectX::SimpleMath::Vector3& feet, float dt)
{
    static PlayerFillLight::Follower follower;
    PlayerFillLight::Constants light{};
    const auto& tuning = GameTuning::Light();
    if (active && tuning.PlayerFillEnabled >= 0.5f)
    {
        using PlayerFillLight::SafeValue;
        const float height = SafeValue(tuning.PlayerFillHeight, 2.8f, 0.3f, 6.0f);
        const auto position = follower.Update(feet + DirectX::SimpleMath::Vector3(0, height, 0), dt);
        light.PositionRange = {position.x, position.y, position.z,
            SafeValue(tuning.PlayerFillRange, 6.0f, 1.0f, 10.0f)};
        light.ColorIntensity = {SafeValue(tuning.PlayerFillColor.x, 1.0f, 0.0f, 1.0f),
            SafeValue(tuning.PlayerFillColor.y, 1.0f, 0.0f, 1.0f),
            SafeValue(tuning.PlayerFillColor.z, 1.0f, 0.0f, 1.0f),
            SafeValue(tuning.PlayerFillIntensity, 0.28f, 0.0f, 0.8f)*
            CameraVisibility::Safe(tuning.OverallBrightness,.9f,.35f,1.5f)};
        const auto& torch = GameTuning::Torch();
        // Do not push new pixels across the existing bloom threshold or into white clipping.
        const float ceiling = torch.BloomEnabled >= 0.5f ?
            (std::min)(SafeValue(tuning.PlayerFillCeiling, 0.85f, 0.3f, 0.95f),
                (std::max)(0.0f, SafeValue(torch.BloomThreshold, 0.8f, 0.0f, 8.0f) - 0.03f)) :
            SafeValue(tuning.PlayerFillCeiling, 0.85f, 0.3f, 0.95f);
        light.Parameters = {ceiling, SafeValue(tuning.PlayerFillWrap, 0.15f, 0.0f, 1.0f), 0, 0};
    }
    else follower.Reset();
    Renderer::SetPlayerFillLight(light);
}
