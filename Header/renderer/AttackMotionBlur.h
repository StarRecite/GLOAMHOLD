#pragma once

#include "Material.h"
#include "Shader.h"
#include <array>
#include <vector>

class CpuSkinnedMesh;

// Draw-only history of the final displayed weapon and body pose.
class AttackMotionBlur
{
public:
    struct Blade
    {
        DirectX::SimpleMath::Vector3 Grip, Tip;
    };

    void Initialize();
    void Reset();
    void BreakContinuity() { m_ConnectBlade = false; m_LastBodyAttack = 0; }
    void Draw(CpuSkinnedMesh& mesh, const DirectX::SimpleMath::Matrix& world,
        const Blade* blade, int attack, bool frozen, float dt);
    bool HasHistory() const { return m_BladeCount > 0 || m_LastBodyTime >= 0.0; }
    int SwordSegments() const { return m_SwordSegments; }
    bool BodyVisible() const { return m_BodyVisible; }

private:
    static constexpr int BladeCapacity = 64;
    static constexpr int BodyCapacity = 6;
    static constexpr int LandmarkCount = 5;

    struct BladeSample
    {
        Blade Pose;
        double Time = 0.0;
        float Weight = 0.0f;
        int Attack = 0;
        bool ConnectPrevious = false;
    };

    struct BodySample
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> Vertices;
        DirectX::SimpleMath::Matrix World;
        double Time = -1.0;
        float Weight = 0.0f;
    };

    void RecordBlade(const Blade& blade, int attack, float dt);
    void RecordBody(const CpuSkinnedMesh& mesh, const DirectX::SimpleMath::Matrix& world,
        int attack, float dt);
    bool PrepareResources();

    std::array<BladeSample, BladeCapacity> m_BladeSamples{};
    std::array<BodySample, BodyCapacity> m_BodySamples{};
    std::array<DirectX::SimpleMath::Vector3, LandmarkCount> m_LastLandmarks{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_RibbonBuffer;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_RibbonRaster;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_ReadOnlyDepth;
    std::vector<VERTEX_3D> m_RibbonVertices;
    Shader m_Shader;
    Material m_Material;
    double m_Clock = 0.0;
    double m_LastBodyTime = -1.0;
    int m_BladeHead = 0;
    int m_BladeCount = 0;
    int m_NextBody = 0;
    int m_LastBodyAttack = 0;
    size_t m_BodyVertexCount = 0;
    int m_SwordSegments = 0;
    bool m_BodyVisible = false;
    bool m_ConnectBlade = false;
    bool m_Ready = false;
    bool m_Failed = false;
};
