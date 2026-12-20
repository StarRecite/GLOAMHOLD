#include "WeaponContactEffect.h"
#include "Application.h"
#include "Camera.h"
#include "Enemy.h"
#include "Game.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
using namespace DirectX::SimpleMath;

namespace
{
    constexpr std::size_t MaxChargedWeapons = 5;
    constexpr int HaloSides = 12;
    constexpr int RibbonRows = 3;
    constexpr std::size_t ChargeVerticesPerWeapon = (std::max)(HaloSides * 6,
        static_cast<int>(Enemy::ChargedBladeTrailSamples - 1) * RibbonRows * 6);

    void AddGlowVertex(std::vector<VERTEX_3D>& vertices, const Vector3& position, float opacity)
    {
        VERTEX_3D vertex{};
        vertex.position = position;
        vertex.color = Color(.90f, .95f, 1.0f, opacity);
        vertices.push_back(vertex);
    }

    void AddChargeHalo(std::vector<VERTEX_3D>& vertices, const WeaponContact::Blade& blade,
        float progress, const Vector3& eye)
    {
        const auto& timing=WeaponContact::Settings();
        const float begin=std::clamp(timing.EnemyChargeHaloStartRate,0.f,.95f);
        const float full=std::clamp(timing.EnemyChargeHaloFullRate,begin+.01f,1.f);
        const float t = std::clamp((progress - begin) / (full - begin), 0.0f, 1.0f);
        const float strength = t * t * (3.0f - 2.0f * t);
        if (strength < .001f) return;

        Vector3 center = Vector3::Lerp(blade.Root, blade.Tip, .88f);
        Vector3 toward = eye - center;
        if (toward.LengthSquared() < .0001f) return;
        toward.Normalize();
        Vector3 along = blade.Tip - blade.Root;
        along -= toward * along.Dot(toward);
        if (along.LengthSquared() < .0001f) along = Vector3::UnitY - toward * toward.y;
        if (along.LengthSquared() < .0001f) along = Vector3::UnitX - toward * toward.x;
        along.Normalize();
        Vector3 across = along.Cross(toward);
        center += toward * .025f;
        const float flicker = 1.0f + .10f * std::sin(progress * 37.0f);
        const float length = std::lerp(.26f, .64f, strength) * flicker;
        const float width = std::lerp(.09f, .23f, strength) / flicker;

        // A soft, breathing halo and a small white core, both in world space.
        const auto fan = [&](float size, float opacity) {
            for (int i = 0; i < HaloSides; ++i)
            {
                const auto rim = [&](int index) {
                    const float angle = DirectX::XM_2PI * static_cast<float>(index) / HaloSides;
                    const float curl = 1.0f + .19f * std::sin(angle * 3.0f - progress * 17.0f);
                    return center + (along * (std::cos(angle) * length) +
                        across * (std::sin(angle) * width)) * (size * curl);
                };
                AddGlowVertex(vertices, center, strength * opacity);
                AddGlowVertex(vertices, rim(i), 0.0f);
                AddGlowVertex(vertices, rim(i + 1), 0.0f);
            }
        };
        fan(1.0f, .42f);
        fan(.44f, .62f);
    }

    void AddChargeRibbon(std::vector<VERTEX_3D>& vertices, std::span<const Enemy::ChargedBladeSample> trail)
    {
        constexpr float bladeFractions[] = {.29f, .55f, .88f, 1.0f};
        constexpr float edgeFade[] = {0.0f, .38f, 1.0f, 0.0f};
        std::array<float, Enemy::ChargedBladeTrailSamples> opacity{};
        std::array<bool, Enemy::ChargedBladeTrailSamples> connected{};
        for (std::size_t i = 1; i < trail.size(); ++i)
        {
            const auto& a = trail[i - 1];
            const auto& b = trail[i];
            const float elapsed = a.Age - b.Age;
            const float length = Vector3::Distance(b.Pose.Root, b.Pose.Tip);
            if (elapsed <= .0001f || length <= .0001f ||
                Vector3::DistanceSquared(a.Pose.Root, b.Pose.Root) > length * length * .64f) continue;
            const float tipSpeed = Vector3::Distance(a.Pose.Tip, b.Pose.Tip) / (length * elapsed);
            const float intensity = .46f * std::clamp((tipSpeed - 1.25f) / 4.5f, 0.0f, 1.0f);
            if (intensity < .001f) continue;
            connected[i] = true;
            opacity[i - 1] = (std::max)(opacity[i - 1], intensity);
            opacity[i] = intensity;
        }

        const auto vertex = [&](std::size_t index, int row) {
            const auto& sample = trail[index];
            const float fade = std::clamp(1.0f - sample.Age /
                std::clamp(WeaponContact::Settings().EnemyChargedBladeTrailSec,.02f,.5f), 0.0f, 1.0f);
            AddGlowVertex(vertices, Vector3::Lerp(sample.Pose.Root, sample.Pose.Tip, bladeFractions[row]),
                opacity[index] * fade * fade * edgeFade[row]);
        };
        for (std::size_t i = 1; i < trail.size(); ++i)
        {
            if (!connected[i]) continue;
            for (int row = 0; row < RibbonRows; ++row)
            {
                vertex(i - 1, row); vertex(i - 1, row + 1); vertex(i, row + 1);
                vertex(i - 1, row); vertex(i, row + 1); vertex(i, row);
            }
        }
    }
}

float WeaponContactEffect::Random(){m_Seed^=m_Seed<<13;m_Seed^=m_Seed>>17;m_Seed^=m_Seed<<5;return (m_Seed&0xffffff)/16777215.f;}
void WeaponContactEffect::Init()
{
    m_Vertices.resize(m_Particles.size() * 6 + MaxChargedWeapons * ChargeVerticesPerWeapon);
    m_Buffer.Create(m_Vertices);
    m_Vertices.clear();
    m_Shader.Create("Shader/unlitTextureVS.hlsl","Shader/weaponSparkPS.hlsl");
    MATERIAL material{};material.Diffuse=Color(1,1,1,1);material.Ambient=Color(1,1,1,1);material.TextureEnable=FALSE;m_Material.Create(material);
    D3D11_RASTERIZER_DESC raster{};raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;raster.DepthClipEnable=TRUE;
    D3D11_DEPTH_STENCIL_DESC depth{};depth.DepthEnable=TRUE;depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;depth.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    if(FAILED(Renderer::GetDevice()->CreateRasterizerState(&raster,m_Raster.GetAddressOf())) || FAILED(Renderer::GetDevice()->CreateDepthStencilState(&depth,m_Depth.GetAddressOf())))throw std::runtime_error("Weapon contact render state creation failed");
}
void WeaponContactEffect::Emit(const Vector3& point,const Vector3& normal,Cue kind)
{
    const auto& cfg=WeaponContact::Settings();
    if(!cfg.SparksEnabled || !WeaponContact::Finite(point) || !WeaponContact::Finite(normal))return;
    const float delay=std::clamp(kind==Cue::Wall?cfg.WallSparkDelaySec:
        kind==Cue::Guard?cfg.GuardSparkDelaySec:
        kind==Cue::Parry?cfg.ParrySparkDelaySec:cfg.FollowUpSparkDelaySec,0.f,.5f);
    if(delay>0.f){
        for(auto& pending:m_Pending)if(!pending.Active){pending={point,normal,delay,kind,true};return;}
        // Preserve the effect when the bounded queue is full.
    }
    Spawn(point,normal,kind==Cue::Parry || kind==Cue::FollowUp);
}
void WeaponContactEffect::Spawn(const Vector3& point,const Vector3& normal,bool strong)
{
    const auto& cfg=WeaponContact::Settings();
    Vector3 n=normal;if(n.LengthSquared()<1e-6f)n=Vector3::UnitY;else n.Normalize();
    const int amount=static_cast<int>((strong?20:10)*std::clamp(cfg.SparkAmount,0.f,4.f));int emitted=0;
    const float scale=std::clamp(cfg.SparkScale,0.f,2.f);if(scale<=0)return;
    for(auto& p:m_Particles)if(p.Life<=0 && emitted<amount){
        Vector3 scatter(Random()*2-1,Random()*.7f,Random()*2-1);scatter-=n*scatter.Dot(n);
        p.Position=point+n*.014f;p.Velocity=(n*(1.8f+Random()*2.f)+scatter*(2.5f+Random()*2.f)+Vector3(0,1.5f,0))*scale;
        p.Age=0;p.Life=(.14f+Random()*(strong?.22f:.14f))*std::clamp(cfg.SparkLifeScale,.1f,3.f);++emitted;
    }
    if(emitted)++m_Bursts;
}
void WeaponContactEffect::Update()
{
    if(!WeaponContact::Settings().SparksEnabled){Clear();return;}
    const float dt=std::clamp(Application::GetDeltaTime(),0.f,.1f);
    for(auto& p:m_Particles)if(p.Life>0){p.Age+=dt;if(p.Age>=p.Life){p.Life=0;continue;}p.Velocity.y-=9.f*dt;p.Position+=p.Velocity*dt;}
    for(auto& pending:m_Pending)if(pending.Active){
        pending.Remaining-=dt;
        if(pending.Remaining<=0.f){
            Spawn(pending.Position,pending.Normal,pending.Kind==Cue::Parry || pending.Kind==Cue::FollowUp);
            pending.Active=false;
        }
    }
}
void WeaponContactEffect::Draw(Camera* camera)
{
    if (!camera || Renderer::IsShadowPass()) return;
    if (auto* game = Game::GetInstance())
    {
        std::size_t count = 0;
        game->VisitObjects([&](auto* object) {
            auto* enemy = dynamic_cast<Enemy*>(object);
            if (!enemy || count >= MaxChargedWeapons) return;
            WeaponContact::Blade blade;
            float progress = 0.0f;
            if (enemy->GetChargeWindupBlade(blade, progress))
            {
                AddChargeHalo(m_Vertices, blade, progress, camera->GetRenderPosition());
                ++count;
            }
            else if (const auto trail = enemy->GetChargedBladeTrail(); trail.size() > 1)
            {
                AddChargeRibbon(m_Vertices, trail);
                ++count;
            }
        });
    }
    for(const auto& p:m_Particles)if(p.Life>0){
        Vector3 toward=camera->GetPosition()-p.Position;if(toward.LengthSquared()<1e-6f)continue;toward.Normalize();
        Vector3 along=p.Velocity-toward*p.Velocity.Dot(toward);
        if(along.LengthSquared()<1e-6f)along=Vector3::UnitY-toward*toward.y;
        if(along.LengthSquared()<1e-6f)along=Vector3::UnitX-toward*toward.x;
        along.Normalize();
        Vector3 across=along.Cross(toward);across.Normalize();const float fade=1-p.Age/p.Life;
        const Vector3 u=along*(.045f+.045f*fade),v=across*.012f;
        const Vector3 points[]={p.Position-u-v,p.Position+u-v,p.Position+u+v,p.Position-u+v};
        for(int i:{0,1,2,0,2,3}){VERTEX_3D vertex{};vertex.position=points[i];vertex.normal=toward;vertex.color=Color(fade,.55f*fade,.12f*fade,fade);m_Vertices.push_back(vertex);}
    }
    if (m_Vertices.empty()) return;
    auto* context=Renderer::GetDeviceContext();
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> oldRaster;context->RSGetState(oldRaster.GetAddressOf());
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> oldDepth;UINT stencil=0;context->OMGetDepthStencilState(oldDepth.GetAddressOf(),&stencil);
    Microsoft::WRL::ComPtr<ID3D11BlendState> oldBlend;FLOAT factors[4];UINT mask;context->OMGetBlendState(oldBlend.GetAddressOf(),factors,&mask);
    camera->SetCamera();Matrix world=Matrix::Identity;Renderer::SetWorldMatrix(&world);
    context->RSSetState(m_Raster.Get());context->OMSetDepthStencilState(m_Depth.Get(),0);Renderer::SetBlendState(BS_ADDITIVE);
    m_Shader.SetGPU();m_Material.SetGPU();
    m_Buffer.Modify(m_Vertices);
    m_Buffer.SetGPU();
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->Draw(static_cast<UINT>(m_Vertices.size()),0);
    Renderer::NotifyDrawCall();
    m_Vertices.clear();
    context->RSSetState(oldRaster.Get());context->OMSetDepthStencilState(oldDepth.Get(),stencil);context->OMSetBlendState(oldBlend.Get(),factors,mask);
}
