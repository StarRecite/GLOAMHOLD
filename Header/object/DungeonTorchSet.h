#pragma once

#include "Object.h"

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <vector>

class Player;
class FieldGround;

// Each matrix is one attachment frame on the parent wall. Local +Z points to walkable floor.
class DungeonTorchSet final : public Object
{
public:
    static constexpr std::size_t MaxActiveFlames = 16;
    struct ActiveTorch { int Mount = -1; float Opacity = 0.0f; };
    explicit DungeonTorchSet(const std::vector<DirectX::SimpleMath::Matrix>& walls, Player* player,
        const FieldGround* ground);
    ~DungeonTorchSet() override;

    void Init() override;
    void Update() override;
    void UpdateActiveTorches(const Camera& camera);
    void Draw(Camera* camera) override;
    void DrawTransparent(Camera* camera);
    void DrawFlames(Camera* camera);
    void Uninit() override;
    static void ReleaseSharedResources();
    static std::size_t GetSharedFixtureCount();
    static std::size_t GetSharedBufferCount();

    std::span<const DirectX::SimpleMath::Vector3> GetEmitterPositions() const;
    std::array<ActiveTorch, MaxActiveFlames> GetActiveTorches() const;
    bool SetParentWallTransform(std::size_t mount, const DirectX::SimpleMath::Matrix& wall);
    std::size_t GetActiveFlameCount() const;
    std::size_t GetActiveParticleCount() const;
    std::size_t GetActiveSparkCount() const;

private:
    struct State;
    struct Resources;
    static std::unique_ptr<Resources> s_Resources;
    std::unique_ptr<State> m_State;
    void UpdateMounts();
    float MountVisibility(std::size_t mount) const;
};
