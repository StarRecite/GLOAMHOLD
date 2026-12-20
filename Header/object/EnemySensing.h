#pragma once

#include <SimpleMath.h>

// Common event that can later be emitted by footsteps, landing, dodge, and attack.
// This step adds only the Enemy receiver and occlusion query; Player emits nothing yet.
enum class EnemyNoiseType
{
	Footstep,
	Landing,
	Dodge,
	Attack,
	Custom
};

struct EnemyNoiseEvent
{
	DirectX::SimpleMath::Vector3 Position = DirectX::SimpleMath::Vector3::Zero;
	float Radius = 0.0f;
	float Loudness = 1.0f;
	EnemyNoiseType Type = EnemyNoiseType::Custom;
	const void* Source = nullptr;
};
