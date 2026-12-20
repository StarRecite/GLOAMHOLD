#pragma once
#include "Object.h"
#include "BloodSimulation.h"
#include "VertexBuffer.h"
#include "Material.h"
#include <array>

class FieldGround;
class CpuSkinnedMesh;
class Enemy;
// One scene-owned, bounded pool; no per-hit Object allocations.
class BloodEffect : public Object, private Blood::BodyContacts {
    FieldGround* m_Ground=nullptr;
    Blood::Simulation m_Simulation;
    struct PendingEmission {
        DirectX::SimpleMath::Vector3 Position{},Motion{},Normal{};
        float Remaining=0,Charge=0;uint64_t Source=0;
        bool Active=false,Death=false;
    };
    std::array<PendingEmission,32> m_Pending{};
    std::uint64_t m_SurfaceRevision=0;
    std::vector<VERTEX_3D> m_Vertices;
    VertexBuffer<VERTEX_3D> m_Buffer;
    Material m_Material;
    Shader m_DebugShader;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_Raster;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_SurfaceBuffer;
    float m_UpdateMs=0,m_DrawMs=0;
    int m_DrawCalls=0;
    unsigned m_GameEmissions=0,m_DebugEmissions=0,m_DeathEmissions=0;
    struct Receiver {CpuSkinnedMesh* Mesh=nullptr;DirectX::SimpleMath::Matrix World;Object* Actor=nullptr;};
    std::array<Receiver,BodyBlood::ReceiverCapacity> m_Receivers{};
    int m_ReceiverCount=0;
    unsigned m_BodyQueries=0,m_BodyTests=0,m_DirectMarks=0,m_DropMarks=0,m_ProjectionMisses=0,m_BodyContacts=0;
    float m_BodyUpdateMs=0;
    void GatherReceivers();
    bool SweepBody(const Blood::Drop&,const DirectX::SimpleMath::Vector3&,float,BodyBlood::Hit&)override;
    void ContactBody(const Blood::Drop&,const BodyBlood::Hit&,const Blood::Tuning&)override;
    void Vertex(const DirectX::SimpleMath::Vector3&,const DirectX::SimpleMath::Vector3&,const DirectX::SimpleMath::Vector2&,float,float,
        int kind=3,const DirectX::SimpleMath::Vector2& surfaceUV={},float wetness=1);
    void EmitCombatHit(const DirectX::SimpleMath::Vector3&,const DirectX::SimpleMath::Vector3&,
                       const DirectX::SimpleMath::Vector3&,float,uint64_t);
public:
    explicit BloodEffect(FieldGround* ground):m_Ground(ground){}
    void Init()override;
    void Update()override;
    void Draw(Camera*)override;
    void Uninit()override;
    void Emit(const DirectX::SimpleMath::Vector3& position,const DirectX::SimpleMath::Vector3& motion,
              const DirectX::SimpleMath::Vector3& normal,float charge,bool debug=false,uint64_t source=0);
    // Called ONLY after gameplay accepts damage. Body contact never calls it.
    void EmitHit(Object* target,const DirectX::SimpleMath::Vector3& hint,const DirectX::SimpleMath::Vector3& motion,
                 const DirectX::SimpleMath::Vector3& outward,float charge);
    void EmitDeathBurst(Enemy& target);
    void DrawControls(Camera*);
    DirectX::SimpleMath::Vector3 ConstrainSpawn(const DirectX::SimpleMath::Vector3& source,
                                              const DirectX::SimpleMath::Vector3& requested) const;
    const Blood::Simulation& GetSimulation()const{return m_Simulation;}
    float GetUpdateMs()const{return m_UpdateMs;}
    float GetDrawMs()const{return m_DrawMs;}
    unsigned GetGameEmissions()const{return m_GameEmissions;}
    unsigned GetDeathEmissions()const{return m_DeathEmissions;}
    int GetDrawCalls()const{return m_DrawCalls;}
    void Clear();
    unsigned GetDirectBodyMarks()const{return m_DirectMarks;}
    unsigned GetDropBodyMarks()const{return m_DropMarks;}
    unsigned GetBodyTests()const{return m_BodyTests;}
    unsigned GetProjectionMisses()const{return m_ProjectionMisses;}
    float GetBodyUpdateMs()const{return m_BodyUpdateMs;}
    friend struct BodyBloodReview;
    friend struct DungeonSurfaceReview;
};
