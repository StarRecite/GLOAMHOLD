#pragma once

#include "Object.h"
#include "VertexBuffer.h"
#include "IndexBuffer.h"
#include "PointLighting.h"
#include <array>
#include <algorithm>
#include <wrl/client.h>

class Player;

// 炎専用の小さな質点・バネ系。布用の汎用コンテナは持ち込まず、5段x2点だけを扱う。
class FlameTorch final : public Object
{
#if defined(_DEBUG)
    friend struct TorchBillboardReview;
#endif
public:
    static constexpr int Rows = 5;
    static constexpr int ParticleCount = Rows * 2;
    static constexpr int MaxSparks = 12;
    static void AppendWallFixture(std::vector<VERTEX_3D>& vertices, std::vector<unsigned>& indices,
        const DirectX::SimpleMath::Vector3& anchor, const DirectX::SimpleMath::Vector3& bowl,
        const DirectX::SimpleMath::Vector3& inward);
    static MATERIAL WallFixtureMaterial();
    FlameTorch(int lightIndex, Player* player);
    void Init() override;
    void Update() override;
    void Draw(Camera* camera) override;
    void DrawTitlePreview(const DirectX::SimpleMath::Matrix& view,
        const DirectX::SimpleMath::Matrix& projection,
        const DirectX::SimpleMath::Vector3& eye);
    void Uninit() override;
    static float GetCurrentMaxWindStrength() { return s_CurrentMaxWindStrength; }
    static double GetAccumulatedUpdateMilliseconds() { return s_AccumulatedUpdateMs; }
    static double GetAccumulatedDrawMilliseconds() { return s_AccumulatedDrawMs; }
    static bool IsSharedFluidReady();
    static unsigned GetSharedFluidBytes();
    static int GetSharedFluidDispatches();
    static double GetSharedFluidSubmitMilliseconds();
    static DirectX::SimpleMath::Vector3 GetWind(int index) { return s_Winds[std::clamp(index, 0, PointLighting::MaxLights - 1)]; }
    static DirectX::SimpleMath::Vector3 GetTipOffset(int index) { return s_TipOffsets[std::clamp(index, 0, PointLighting::MaxLights - 1)]; }

private:
    void DrawInternal(Camera* camera, const DirectX::SimpleMath::Matrix* view,
        const DirectX::SimpleMath::Matrix* projection,
        const DirectX::SimpleMath::Vector3* eye);
    friend class DungeonTorchSet;
    struct Particle { DirectX::SimpleMath::Vector3 position, rest, velocity; bool fixed = false; };
    struct Spring { int a, b; float restLength; };
    struct FlameConstants { float time, emissive, noiseFrequency, fluidMix; float fluidAvailable, padding[3]; };
    struct Spark { DirectX::SimpleMath::Vector3 position, velocity; float age = 0.0f, life = 0.0f; };
    int m_LightIndex;
    std::string m_InstanceId;
    Player* m_Player; // Stage1Sceneが一度だけ渡す。毎フレームObject検索しない。
    float m_Time = 0.0f;
    float m_Phase = 0.0f;
    float m_CurrentWind = 0.0f;
    DirectX::SimpleMath::Vector3 m_LastWind{};
    DirectX::SimpleMath::Vector3 m_PreviousPlayerPosition{};
    bool m_HasPreviousPlayerPosition = false;
    std::array<Particle, ParticleCount> m_Particles{};
    std::array<Spark, MaxSparks> m_Sparks{};
    std::vector<Spring> m_Springs;
    std::vector<VERTEX_3D> m_Vertices;
    std::vector<unsigned int> m_Indices;
    VertexBuffer<VERTEX_3D> m_VertexBuffer;
    IndexBuffer m_IndexBuffer;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_ConstantBuffer;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_TwoSidedRasterizer;
    DirectX::SimpleMath::Vector3 GetEmitterPosition() const;
    void BuildSimulation();
    void ResetSimulation(const DirectX::SimpleMath::Vector3& position, float phase);
    void Simulate(float dt);
    static void BuildIndices(std::vector<unsigned int>& indices, unsigned vertexBase);
    static constexpr unsigned RenderVertexCount = ParticleCount + MaxSparks * 4;
    static constexpr unsigned RenderIndexCount = (Rows - 1 + MaxSparks) * 6;
    void BeginMount(const DirectX::SimpleMath::Vector3& position, int id);
    void MoveMount(const DirectX::SimpleMath::Vector3& position, float dt);
    void BuildRenderVertices(Camera* camera, const DirectX::SimpleMath::Vector3* eye = nullptr);
    void RespawnSpark(int index);
    inline static float s_CurrentMaxWindStrength = 0.0f;
    inline static double s_AccumulatedUpdateMs = 0.0;
    inline static double s_AccumulatedDrawMs = 0.0;
    inline static std::array<DirectX::SimpleMath::Vector3, PointLighting::MaxLights> s_Winds{};
    inline static std::array<DirectX::SimpleMath::Vector3, PointLighting::MaxLights> s_TipOffsets{};
#if defined(_DEBUG)
    std::vector<VERTEX_3D> m_DebugVertices;
    std::vector<unsigned int> m_DebugIndices;
    VertexBuffer<VERTEX_3D> m_DebugVertexBuffer;
    IndexBuffer m_DebugIndexBuffer;
#endif
};
