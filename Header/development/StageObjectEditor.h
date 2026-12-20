#pragma once

#include <SimpleMath.h>
#include <cstdint>
#include <string>
#include <vector>

class Camera;

namespace StageObjectEditor
{
	struct Transform
	{
		DirectX::SimpleMath::Vector3 Position = DirectX::SimpleMath::Vector3::Zero;
		DirectX::SimpleMath::Vector3 Rotation = DirectX::SimpleMath::Vector3::Zero; // radians
		DirectX::SimpleMath::Vector3 Scale = DirectX::SimpleMath::Vector3::One;
	};

	struct Entry
	{
		std::string Id;
		std::string JapaneseName;
		std::string Category;
		std::string Resource;
		Transform Initial;
		Transform Current;
		DirectX::SimpleMath::Vector3 LocalHalfExtent = DirectX::SimpleMath::Vector3::One;
		bool Dirty = false;
		bool Enabled = true;
		bool InitiallyEnabled = true; // reserved torch slots are disabled on layout reset
		bool Added = false;
		std::string Prototype;
		std::string InstanceId;
		float LightIntensity = -1.0f; // -1 inherits the common setting
		float LightRange = -1.0f;
		float LightFlicker = -1.0f;
	};
	std::vector<Entry> Instances(const std::string& prototype);
	bool IsEnabled(const std::string& id);
	const Entry& TorchEntry(int index);
	bool TorchEnabled(int index);
	bool Add(const std::string& category, const DirectX::SimpleMath::Vector3& position);
	bool Remove(const std::string& instanceId);
	void ResetLayout();

	void Initialize();
	void Shutdown();
	const Transform& Ensure(const char* id, const char* japaneseName, const char* category,
		const char* resource, const Transform& initial,
		const DirectX::SimpleMath::Vector3& localHalfExtent, bool initiallyEnabled = true);
	const Transform* FindTransform(const std::string& id);
	const Transform& GetTorchTransform(int lightIndex,
		const DirectX::SimpleMath::Vector3& fallbackPosition);
	DirectX::SimpleMath::Vector3 GetTorchPosition(int lightIndex,
		const DirectX::SimpleMath::Vector3& fallbackPosition);
	std::uint64_t GetRevision();
	bool Save();
	bool Load();
	std::string GetSaveFilePath();
	const char* GetLastFileMessage();
	void DrawImGui(Camera* camera);
}
