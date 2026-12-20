#pragma once

// 暗い雰囲気のアクションRPG向けライト設定をRendererへ渡す窓口。
// シーンやキャラクターがRendererのライト構造体を直接触らないようにし、
// ライト調整の依存先をGameTuningとこのクラスにまとめる。
#include <SimpleMath.h>

namespace PointLighting { struct Constants; }

class SceneLighting
{
public:
	// GameTuningの値を読み、Rendererへ平行光源とクリア色を反映する。
	static void Apply(bool worldLightingEnabled);
	static const PointLighting::Constants& GetPointLights();
	static DirectX::SimpleMath::Vector3 DirectionalDirection();
	// Rendering budget for generated torch lights and their shadow maps.
	static constexpr int MaxDungeonTorchLights = 16;
	static constexpr int MaxDungeonTorchShadowMaps = 2;
	static void ResetDungeonTorchLights();
	// Applies to the actor draw only. Pass zero to restore the world lighting.
	static void SetEnemyAttackAccent(float strength, const DirectX::SimpleMath::Vector3& ambientGain);
	// Called after movement, immediately before drawing. No cached Player pointer.
	static void UpdatePlayerFill(bool active, const DirectX::SimpleMath::Vector3& feet, float dt);
};
