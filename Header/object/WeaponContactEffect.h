#pragma once
#include "Object.h"
#include "WeaponContact.h"
#include "VertexBuffer.h"
#include "Material.h"
#include <array>
class WeaponContactEffect final : public Object
{
public:
    enum class Cue { Wall, Guard, Parry, FollowUp };
private:
    struct Particle {DirectX::SimpleMath::Vector3 Position{},Velocity{};float Age=0,Life=0;};
    struct Pending {DirectX::SimpleMath::Vector3 Position{},Normal{};float Remaining=0;Cue Kind=Cue::Wall;bool Active=false;};
    std::array<Particle,96> m_Particles{};
    std::array<Pending,16> m_Pending{};
    unsigned m_Seed=71527,m_Bursts=0;
    std::vector<VERTEX_3D> m_Vertices;
    VertexBuffer<VERTEX_3D> m_Buffer;
    Material m_Material;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_Raster;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_Depth;
    float Random();
    void Spawn(const DirectX::SimpleMath::Vector3& point,const DirectX::SimpleMath::Vector3& normal,bool strong);
public:
    void Init() override;
    void Update() override;
    void Draw(Camera*) override;
    void Uninit() override {Clear();m_Vertices.clear();}
    void Emit(const DirectX::SimpleMath::Vector3& point,const DirectX::SimpleMath::Vector3& normal,Cue kind);
    void Clear(){for(auto& p:m_Particles)p={};for(auto& pending:m_Pending)pending={};}
    unsigned GetBursts()const{return m_Bursts;}
    int GetLiveCount()const {int n=0;for(const auto& p:m_Particles)n+=p.Life>0;return n;}
};
