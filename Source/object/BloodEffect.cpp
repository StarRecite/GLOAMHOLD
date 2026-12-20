#include "BloodEffect.h"
#include "StageSurface.h"
#include "FieldGround.h"
#include "GameTuning.h"
#include "Game.h"
#include "HunterPlayer.h"
#include "Enemy.h"
#include "Application.h"
#include "imgui/imgui.h"
#include <chrono>

using namespace DirectX::SimpleMath;
namespace {
using Clock=std::chrono::steady_clock;
float Ms(Clock::time_point t){return std::chrono::duration<float,std::milli>(Clock::now()-t).count();}
CpuSkinnedMesh* ReceiverMesh(Object* actor,Matrix& world) {
    if(auto*p=dynamic_cast<Player*>(actor)){world=p->GetRenderWorld();return p->GetBloodMesh();}
    if(auto*e=dynamic_cast<Enemy*>(actor)){world=e->GetRenderWorld();return e->GetBloodMesh();}
    return nullptr;
}
}
void BloodEffect::Init() {
    m_SurfaceRevision=m_Ground->GetSurfaceRevision();
    m_Vertices.resize((std::max)(Blood::StainCapacity*30+Blood::DropCapacity*6,BodyBlood::MarkCapacity*BodyBlood::VerticesPerMark));
    m_Buffer.Create(m_Vertices);m_Vertices.clear();
    m_Shader.Create("Shader/bloodVS.hlsl","Shader/bloodPS.hlsl");
    if(!Renderer::CreateConstantBuffer(32,m_SurfaceBuffer.GetAddressOf()))throw std::runtime_error("Blood surface buffer creation failed");
    m_DebugShader.Create("Shader/unlitTextureVS.hlsl","Shader/unlitTexturePS.hlsl");
    MATERIAL material{};material.Diffuse=Color(1,1,1,1);material.Ambient=Color(1,1,1,1);material.TextureEnable=FALSE;
    m_Material.Create(material);
    D3D11_RASTERIZER_DESC desc{};desc.FillMode=D3D11_FILL_SOLID;desc.CullMode=D3D11_CULL_NONE;desc.DepthClipEnable=TRUE;
    if(FAILED(Renderer::GetDevice()->CreateRasterizerState(&desc,m_Raster.GetAddressOf())))throw std::runtime_error("Blood rasterizer creation failed");
}
void BloodEffect::Emit(const Vector3&position,const Vector3&motion,const Vector3&normal,float charge,bool debug,uint64_t source) {
    if(GameTuning::BloodImpact().Enabled<.5f)return;
    // Blood only enters here after accepted damage, or the explicit no-damage preview.
    m_Simulation.Emit(position,motion,normal,charge,GameTuning::BloodImpact(),source);
    if(debug)++m_DebugEmissions;else ++m_GameEmissions;
}
void BloodEffect::GatherReceivers() {
    // Refresh borrowed pointers on every use, so deletion/model replacement is safe.
    m_ReceiverCount=0;
    Game::GetInstance()->VisitObjects([&](Object* actor){
        Matrix world;auto*mesh=ReceiverMesh(actor,world);
        if(mesh&&mesh->IsLoaded()&&m_ReceiverCount<BodyBlood::ReceiverCapacity)
            m_Receivers[m_ReceiverCount++]={mesh,world,actor};
    });
}
void BloodEffect::EmitHit(Object* target,const Vector3& hint,const Vector3& motion,const Vector3& outward,float charge) {
    const auto&t=GameTuning::BloodImpact();if(t.Enabled<.5f)return;
    Matrix world;auto*mesh=ReceiverMesh(target,world);
    const Vector3 direction=BodyBlood::Unit(outward);
    if(mesh&&mesh->IsLoaded()) {
        auto&surface=mesh->BloodSurface();BodyBlood::Hit hit;unsigned tests=0;
        // The combat collider is approximate. Reproject only this target, along
        // the incoming side and within 2.4 world units; never search its back.
        if(surface.Sweep(hint+direction*.35f,hint-direction*2.05f,0,world,mesh->GetDrawVertices(),hit,tests)) {
            if(t.BodyEnabled>=.5f&&surface.Stamp(hit,world,mesh->GetDrawVertices(),t.BodySize,t.BodyOpacity,t.BodyLife))++m_DirectMarks;
            const float radius=std::clamp(t.Radius,0.f,.1f);
            EmitCombatHit(ConstrainSpawn(hit.Position,hit.Position+hit.Normal*(radius+.01f)),motion,hit.Normal,charge,surface.Instance());
            return;
        }
        ++m_ProjectionMisses;
        // A collider hit need not intersect visible geometry. Retain the
        // accepted hit's airborne feedback, without inventing a body decal.
        EmitCombatHit(ConstrainSpawn(target->GetPosition()+Vector3(0,2.5f,0),hint),motion,direction,charge,surface.Instance());
        return;
    }
    ++m_ProjectionMisses;EmitCombatHit(hint,motion,direction,charge,0);
}
void BloodEffect::EmitCombatHit(const Vector3& position,const Vector3& motion,const Vector3& normal,float charge,uint64_t source) {
    const float delay=std::clamp(GameTuning::BloodImpact().HitDelaySec,0.f,.5f);
    if(delay<=0.f){Emit(position,motion,normal,charge,false,source);return;}
    for(auto& pending:m_Pending)if(!pending.Active){
        pending={position,motion,normal,delay,charge,source,true,false};return;
    }
    Emit(position,motion,normal,charge,false,source);
}
void BloodEffect::EmitDeathBurst(Enemy& target) {
    const auto& t=GameTuning::BloodImpact();
    if(t.Enabled<.5f)return;
    auto* mesh=target.GetBloodMesh();
    const auto source=mesh?mesh->BloodSurface().Instance():0;
    const auto center=target.GetPosition()+Vector3::UnitY*std::clamp(GameTuning::Action().EnemyHitSphereHeight,1.2f,3.6f);
    const float delay=std::clamp(t.DeathDelaySec,0.f,.5f);
    if(delay>0.f){
        for(auto& pending:m_Pending)if(!pending.Active){pending={center,{}, {},delay,0.f,source,true,true};return;}
        // If all slots are occupied, emit at the confirmed death event.
    }
    if(m_Simulation.EmitDeathBurst(center,t,source)>0)++m_DeathEmissions;
}
bool BloodEffect::SweepBody(const Blood::Drop&drop,const Vector3&end,float radius,BodyBlood::Hit&hit) {
    if(GameTuning::BloodImpact().BodyEnabled<.5f||(drop.Death&&drop.Burst))return false;
    bool found=false;
    for(int i=0;i<m_ReceiverCount;++i) {
        auto&r=m_Receivers[i];auto&surface=r.Mesh->BloodSurface();
        if(drop.Source==surface.Instance()&&(drop.Death||drop.Age<.12f))continue;
        ++m_BodyQueries;
        found=surface.Sweep(drop.Position,end,radius,r.World,r.Mesh->GetDrawVertices(),hit,m_BodyTests)||found;
    }
    return found;
}
void BloodEffect::ContactBody(const Blood::Drop&drop,const BodyBlood::Hit&hit,const Blood::Tuning&t) {
    ++m_BodyContacts;
    if(drop.Burst||t.BodyDropAmount<=0)return;
    // Stable thinning independent of frame rate; contact always stops flight.
    const float sample=std::clamp((drop.Shade-.7f)/.3f,0.f,1.f);
    if(sample>std::clamp(t.BodyDropAmount,0.f,1.f))return;
    for(int i=0;i<m_ReceiverCount;++i) {
        auto&r=m_Receivers[i];auto&surface=r.Mesh->BloodSurface();
        if(surface.Instance()!=hit.Receiver)continue;
        const float size=t.BodySize*.65f*std::clamp(drop.Size/(std::max)(t.DropSize,.01f),.6f,1.5f);
        if(surface.Stamp(hit,r.World,r.Mesh->GetDrawVertices(),size,t.BodyOpacity*.8f,t.BodyLife))++m_DropMarks;
        break;
    }
}
void BloodEffect::Clear() {
    for(auto& pending:m_Pending)pending={};
    m_Simulation.Clear();GatherReceivers();
    for(int i=0;i<m_ReceiverCount;++i)m_Receivers[i].Mesh->ResetBlood();
}
Vector3 BloodEffect::ConstrainSpawn(const Vector3& source,const Vector3& requested) const {
    // A broad enemy hit sphere can overlap a nearby wall even while the body
    // remains outside it. Keep the emitter on the source side of that wall.
    SurfaceCollision::Hit hit;unsigned tests=0;
    const float radius=std::clamp(GameTuning::BloodImpact().Radius,0.f,.1f);
    if(m_Ground->GetEffectSurfaces().Sweep(source,requested,radius,hit,tests))
        return hit.Position+hit.Normal*(radius+.006f);
    return requested;
}
void BloodEffect::Update() {
    const auto begin=Clock::now();
    GatherReceivers();m_BodyQueries=m_BodyTests=0;
    const auto bodyBegin=Clock::now();
    for(int i=0;i<m_ReceiverCount;++i) {
        auto*mesh=m_Receivers[i].Mesh;
        if(GameTuning::BloodImpact().Enabled<.5f||GameTuning::BloodImpact().BodyEnabled<.5f)mesh->ResetBlood();
        else mesh->UpdateBodyBlood((std::min)(Application::GetDeltaTime(),16.f/120.f));
        if(m_Simulation.DropCount()>0&&GameTuning::BloodImpact().BodyEnabled>=.5f)mesh->BloodSurface();
    }
    m_BodyUpdateMs=Ms(bodyBegin);
    if(m_SurfaceRevision!=m_Ground->GetSurfaceRevision()) {
        // Static editor geometry can be replaced/deleted. Never retain old face IDs.
        m_Simulation.Clear();for(auto& pending:m_Pending)pending={};m_SurfaceRevision=m_Ground->GetSurfaceRevision();
    }
    if(GameTuning::BloodImpact().Enabled<.5f){m_Simulation.Clear();for(auto& pending:m_Pending)pending={};}
    else {
        const float dt=(std::max)(Application::GetDeltaTime(),0.f);
        for(auto& pending:m_Pending)if(pending.Active){
            pending.Remaining-=dt;
            if(pending.Remaining<=0.f){
                if(pending.Death){if(m_Simulation.EmitDeathBurst(pending.Position,GameTuning::BloodImpact(),pending.Source)>0)++m_DeathEmissions;}
                else Emit(pending.Position,pending.Motion,pending.Normal,pending.Charge,false,pending.Source);
                pending.Active=false;
            }
        }
        m_Simulation.Update(Application::GetDeltaTime(),m_Ground->GetEffectSurfaces(),GameTuning::BloodImpact(),this);
    }
    m_UpdateMs=Ms(begin);
}
void BloodEffect::Vertex(const Vector3&p,const Vector3&n,const Vector2&uv,float opacity,float shade,int kind,const Vector2& surfaceUV,float wetness) {
    // COLOR carries receiver UV, uniform material class + wetness, and opacity.
    // The blood-only VS forwards it without treating it as an albedo color.
    VERTEX_3D v{};v.position=p;v.normal=n;v.uv=uv;v.color=Color(surfaceUV.x,surfaceUV.y,kind+std::clamp(wetness,0.f,1.f)*.49f,opacity);m_Vertices.push_back(v);
}
void BloodEffect::Draw(Camera*camera) {
    m_DrawCalls=0;
    if(!camera||Renderer::IsShadowPass())return;
    const auto begin=Clock::now();auto*c=Renderer::GetDeviceContext();
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster;c->RSGetState(raster.GetAddressOf());c->RSSetState(m_Raster.Get());
    camera->SetCamera();Matrix world=Matrix::Identity;Renderer::SetWorldMatrix(&world);
    Renderer::SetModelPbrTarget(ModelPbrTarget::Count);
    m_Material.SetGPU();m_Shader.SetGPU();Renderer::SetDepthEnable(false);Renderer::SetBlendState(BS_ALPHABLEND);
    const auto& blood=GameTuning::BloodImpact();
    struct alignas(16) SurfaceParameters{Vector4 Response,Normals;} parameters{
        {std::clamp(blood.WetRoughness,.06f,1.f),std::clamp(blood.DryRoughness,.06f,1.f),std::clamp(blood.NormalFollow,0.f,1.f),std::clamp(blood.SurfaceBulge,0.f,.3f)},
        {StageSurface::NormalStrength(PbrTuning::Surface::Wall),StageSurface::NormalStrength(PbrTuning::Surface::Floor),StageSurface::NormalStrength(PbrTuning::Surface::Ceiling),0}};
    Microsoft::WRL::ComPtr<ID3D11Buffer> previousSurfaceBuffer;c->PSGetConstantBuffers(10,1,previousSurfaceBuffer.GetAddressOf());
    c->UpdateSubresource(m_SurfaceBuffer.Get(),0,nullptr,&parameters,0,0);c->PSSetConstantBuffers(10,1,m_SurfaceBuffer.GetAddressOf());StageSurface::BindBlood();
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto flush=[&](){if(m_Vertices.empty())return;m_Buffer.Modify(m_Vertices);m_Buffer.SetGPU();c->Draw(static_cast<UINT>(m_Vertices.size()),0);Renderer::NotifyDrawCall();++m_DrawCalls;m_Vertices.clear();};
    for(const auto&s:m_Simulation.Stains)if(s.Life>0) {
        if(s.Face<0 || static_cast<size_t>(s.Face)>=m_Ground->GetEffectSurfaces().Size() || !m_Ground->GetEffectSurfaces().GetFace(s.Face).Active)continue;
        const float fade=1-std::clamp((s.Age/s.Life-.75f)/.25f,0.f,1.f);
        const auto& receiver=m_Ground->GetEffectSurfaces().GetFace(s.Face);
        const float wet=1-std::clamp(s.Age/(std::max)(blood.DrySeconds,.1f),0.f,1.f);
        for(int i=1;i<s.Shape.Count-1;++i)for(int j:{0,i,i+1}) {
            const auto&v=s.Shape.Vertices[j];Vertex(v.Position+s.Normal*.006f,s.Normal,v.UV+Vector2(static_cast<float>(s.Variant),0),s.Opacity*fade,s.Shade,
                receiver.MaterialKind<0?3:receiver.MaterialKind,receiver.SurfaceUV(v.Position),wet);
        }
    }
    flush();
    if(GameTuning::BloodImpact().BodyEnabled>=.5f&&GameTuning::BloodImpact().Enabled>=.5f) {
        GatherReceivers();
        for(int i=0;i<m_ReceiverCount;++i) {
            auto&r=m_Receivers[i];
            r.Mesh->GetBodyBlood().DrawVertices(r.World,r.Mesh->GetDrawVertices(),
                [&](const Vector3&p,const Vector3&n,const Vector2&uv,float alpha,float shade){Vertex(p,n,uv,alpha,shade);});
            flush();
        }
    }
    std::array<const Blood::Drop*,Blood::DropCapacity> sorted{};int count=0;
    for(const auto&d:m_Simulation.Drops)if(d.Life>0)sorted[count++]=&d;
    const Vector3 eye=camera->GetPosition();
    std::sort(sorted.begin(),sorted.begin()+count,[&](auto*a,auto*b){return(a->Position-eye).LengthSquared()>(b->Position-eye).LengthSquared();});
    const Matrix invView=camera->GetViewMatrix().Invert();
    const Vector3 cameraUp=Vector3::TransformNormal(Vector3::UnitY,invView);
    for(int i=0;i<count;++i) {
        const auto&d=*sorted[i];Vector3 n=eye-d.Position;if(n.LengthSquared()<1e-6f)continue;n.Normalize();
        Vector3 along=d.Velocity-n*d.Velocity.Dot(n);if(along.LengthSquared()<1e-5f)along=cameraUp;else along.Normalize();
        const Vector3 side=along.Cross(n);
        const bool mist=d.Death&&d.Burst;
        const float progress=std::clamp(d.Age/d.Life,0.f,1.f);
        const float size=d.Size*(mist?1.f+1.35f*progress:1.f);
        const float stretch=mist?1.05f:1+std::clamp(d.Velocity.Length()*(d.Death?.085f:.035f),0.f,d.Death?1.1f:.55f);
        const Vector3 u=along*size*stretch,v=side*size*(mist?1.f:d.Death?.48f:.58f);
        const Vector3 points[]{d.Position-u-v,d.Position+u-v,d.Position+u+v,d.Position-u+v};
        const Vector2 uv[]{Vector2(.001f,.001f),Vector2(.999f,.001f),Vector2(.999f,.999f),Vector2(.001f,.999f)};
        const float fade=1-std::clamp((progress-.6f)/.4f,0.f,1.f);
        const float alpha=mist?.25f*(1.f-progress)*(1.f-progress):fade*(d.Burst?.7f:.92f);
        for(int j:{0,1,2,0,2,3})Vertex(points[j],n,uv[j]+Vector2((mist?8.f:4.f)+d.Variant,0),alpha,d.Shade,mist?5:4);
    }
    flush();
    if(GameTuning::IsOverlayVisible()&&GameTuning::BloodImpact().DebugDraw>=.5f) {
        for(int i=0;i<m_Simulation.TraceCount;++i) {
            const auto&t=m_Simulation.Traces[i];
            Vertex(t.Start,Vector3::UnitY,{},1,1);Vertex(t.End,Vector3::UnitY,{},1,1);
            if(t.Hit){Vertex(t.End,Vector3::UnitY,{},1,1);Vertex(t.End+t.Normal*.5f,Vector3::UnitY,{},1,1);}
        }
        // Persist contact normals after the flight has ended.
        for(const auto&s:m_Simulation.Stains)if(s.Life>0){Vertex(s.Position,Vector3::UnitY,{},1,1);Vertex(s.Position+s.Normal*.4f,Vector3::UnitY,{},1,1);}
        for(auto& vertex:m_Vertices)vertex.color=Color(1,.2f,.1f,1);
        m_DebugShader.SetGPU();c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);flush();
    }
    c->RSSetState(raster.Get());Renderer::SetDepthEnable(true);Renderer::SetBlendState(BS_NONE);
    ID3D11ShaderResourceView* cleared[3]{};c->PSSetShaderResources(18,3,cleared);
    c->PSSetConstantBuffers(10,1,previousSurfaceBuffer.GetAddressOf());
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);m_DrawMs=Ms(begin);
}
void BloodEffect::Uninit(){m_Simulation.Clear();m_Ground=nullptr;m_Vertices.clear();}
void BloodEffect::DrawControls(Camera*camera) {
    auto&t=GameTuning::BloodImpact();bool enabled=t.Enabled>=.5f;
    if(ImGui::TreeNode("血の濡れと反射（PBR）")) {
        ImGui::SliderFloat("濡れた血の粗さ",&t.WetRoughness,.06f,1.f,"%.2f");
        ImGui::SliderFloat("乾いた血の粗さ",&t.DryRoughness,.06f,1.f,"%.2f");
        ImGui::TextWrapped("粗さを小さくすると光が鋭く映ります。金属ではなく、濡れた液体として反射します。");
        ImGui::SliderFloat("地形の凹凸を受ける強さ",&t.NormalFollow,0,1,"%.2f 倍");
        ImGui::SliderFloat("血の盛り上がりの反射",&t.SurfaceBulge,0,.3f,"%.2f");
        ImGui::SliderFloat("地形の血が乾くまで",&t.DrySeconds,.1f,90.f,"%.1f 秒");
        ImGui::TextWrapped("壁・床・天井と同じ法線マップを参照します。保存と再読込は既存の共通ボタンです。");
        if(ImGui::Button("反射を初期値へ戻す")){const Blood::Tuning d;t.WetRoughness=d.WetRoughness;t.DryRoughness=d.DryRoughness;t.NormalFollow=d.NormalFollow;t.SurfaceBulge=d.SurfaceBulge;t.DrySeconds=d.DrySeconds;}
        ImGui::TreePop();
    }
    if(ImGui::Checkbox("血しぶき有効",&enabled))t.Enabled=enabled?1.f:0.f;
    ImGui::SliderFloat("命中から血しぶきまで [秒]",&t.HitDelaySec,0,.5f,"%.3f");
    ImGui::SliderFloat("敵撃破から血しぶきまで [秒]",&t.DeathDelaySec,0,.5f,"%.3f");
    ImGui::SliderFloat("血滴の表示時間倍率",&t.DropLifeScale,.1f,3.f,"%.2f");
    ImGui::TextDisabled("身体の血痕は命中時に付き、飛散する血滴だけを遅らせます。");
    ImGui::SliderFloat("通常攻撃の血滴数",&t.Amount,4,64,"%.0f");
    ImGui::SliderFloat("飛散速度",&t.Speed,2,18,"%.1f");
    ImGui::SliderFloat("広がり",&t.Spread,.1f,1.1f,"%.2f");
    ImGui::SliderFloat("血滴の大きさ",&t.DropSize,.03f,.22f,"%.2f");
    ImGui::SliderFloat("血痕の大きさ",&t.StainSize,.08f,.65f,"%.2f");
    ImGui::SliderFloat("血痕の濃さ",&t.StainOpacity,.15f,.9f,"%.2f");
    ImGui::SliderFloat("血痕が残る時間",&t.StainLife,2,60,"%.1f 秒");
    if(ImGui::TreeNode("敵撃破時の血しぶき")) {
        ImGui::SliderFloat("撃破時の血滴数",&t.DeathAmount,0,192,"%.0f");
        ImGui::SliderFloat("撃破時の飛散速度",&t.DeathSpeed,2,22,"%.1f");
        if(ImGui::Button("撃破演出を試す（ダメージなし）")) {
            if(auto* p=Game::GetInstance()->GetFirstObject<Player>();p&&camera) {
                const auto center=p->GetPosition()+Vector3::UnitY*2.6f;
                if(m_Simulation.EmitDeathBurst(ConstrainSpawn(center,center+camera->GetForwardXZ()*3.f),t)>0)++m_DebugEmissions;
            }
        }
        ImGui::Text("撃破生成 %u 回",m_DeathEmissions);
        ImGui::TreePop();
    }
    if(ImGui::TreeNode("敵・プレイヤーへの付着")) {
        bool body=t.BodyEnabled>=.5f;if(ImGui::Checkbox("身体への血痕",&body))t.BodyEnabled=body?1.f:0.f;
        ImGui::SliderFloat("被弾時の血痕の大きさ",&t.BodySize,.1f,.8f,"%.2f");
        ImGui::SliderFloat("身体の血痕の濃さ",&t.BodyOpacity,.1f,.9f,"%.2f");
        ImGui::SliderFloat("飛んできた血滴の付着量",&t.BodyDropAmount,0,1,"%.2f");
        ImGui::SliderFloat("身体の血痕が残る時間",&t.BodyLife,2,60,"%.1f 秒");
        GatherReceivers();static int selected=0;selected=std::clamp(selected,0,(std::max)(0,m_ReceiverCount-1));
        char selectedName[64]="対象なし";
        if(m_ReceiverCount>0)snprintf(selectedName,sizeof(selectedName),"%s %d",dynamic_cast<Player*>(m_Receivers[selected].Actor)?"Player":"Enemy",selected);
        if(ImGui::BeginCombo("対象キャラクター",selectedName)) {
            for(int i=0;i<m_ReceiverCount;++i){char label[64];snprintf(label,sizeof(label),"%s %d",dynamic_cast<Player*>(m_Receivers[i].Actor)?"Player":"Enemy",i);
                if(ImGui::Selectable(label,selected==i))selected=i;}
            ImGui::EndCombo();
        }
        if(m_ReceiverCount>0) {
            auto*mesh=m_Receivers[selected].Mesh;
            if(ImGui::Button("選択中キャラクターの血痕を消去"))mesh->ResetBlood();
            ImGui::Text("血痕 %d / %d  CPUデータ %.1f KiB",mesh->GetBodyBloodCount(),BodyBlood::MarkCapacity,mesh->GetBodyBlood().MemoryBytes()/1024.);
            const auto position=m_Receivers[selected].Actor->GetPosition();ImGui::Text("位置 %.1f, %.1f, %.1f",position.x,position.y,position.z);
        }
        ImGui::Text("身体問合せ %u / 三角形 %u / 姿勢範囲更新 %.3f ms",m_BodyQueries,m_BodyTests,m_BodyUpdateMs);
        ImGui::Text("被弾の付着 %u / 血滴の付着 %u / 表面再投影なし %u",m_DirectMarks,m_DropMarks,m_ProjectionMisses);
        ImGui::TextWrapped("描画中の三角形へ追従。最大24跡/体。UVは書き換えません。静止モデルへの切替中は身体への付着対象外です。");
        ImGui::TreePop();
    }
    if(ImGui::TreeNode("溜め攻撃のプリセット")) {
        ImGui::SliderFloat("最大溜めの血量倍率",&t.ChargedAmount,1,2,"%.2f");
        ImGui::SliderFloat("最大溜めの速度倍率",&t.ChargedSpeed,1,1.6f,"%.2f");
        ImGui::SliderFloat("最大溜めの広がり倍率",&t.ChargedSpread,1,1.5f,"%.2f");
        ImGui::TextUnformatted("途中溜めは通常値から補間します。");ImGui::TreePop();
    }
    if(ImGui::TreeNode("血しぶきの詳細設定")) {
        ImGui::SliderFloat("重力",&t.Gravity,0,30);ImGui::SliderFloat("空気抵抗",&t.Drag,0,4);
        ImGui::SliderFloat("判定の厚み",&t.Radius,0,.08f,"%.3f");
        ImGui::SliderFloat("同時血滴数の上限",&t.MaxDrops,32,Blood::DropCapacity,"%.0f");
        ImGui::SliderFloat("同時血痕数の上限",&t.MaxStains,16,Blood::StainCapacity,"%.0f");ImGui::TreePop();
    }
    bool debug=t.DebugDraw>=.5f;if(ImGui::Checkbox("移動線・接触点の法線",&debug))t.DebugDraw=debug?1.f:0.f;
    static bool fixed=true;static int seed=629;static bool charged=false;
    ImGui::Checkbox("比較用の乱数を固定",&fixed);ImGui::SameLine();ImGui::Checkbox("最大溜めで試す",&charged);
    if(fixed)ImGui::InputInt("乱数シード",&seed);
    if(ImGui::Button("視線方向へテスト生成（ダメージなし）")) {
        if(auto*p=Game::GetInstance()->GetFirstObject<Player>();p&&camera) {
            if(fixed)m_Simulation.Seed(static_cast<uint32_t>(seed));
            const Vector3 direction=camera->GetForwardXZ(),source=p->GetPosition()+Vector3(0,2.6f,0);
            Emit(ConstrainSpawn(source,source+direction*2.f),direction,direction,charged?1.f:0.f,true);
        }
    }
    if(ImGui::Button("血しぶき・血痕を消す"))Clear();ImGui::SameLine();
    if(ImGui::Button("血しぶき設定を元に戻す"))t=Blood::Tuning{};
    ImGui::Text("血滴 %d / 血痕 %d / 描画 %d 回",m_Simulation.DropCount(),m_Simulation.StainCount(),m_DrawCalls);
    ImGui::Text("衝突問合せ %u / 面の検査 %u / 更新 %.3f ms / 描画CPU %.3f ms",m_Simulation.Queries,m_Simulation.FaceTests,m_UpdateMs,m_DrawMs);
    ImGui::Text("命中生成 %u / テスト生成 %u",m_GameEmissions,m_DebugEmissions);
    ImGui::TextWrapped("保存・読込は画面上部の共通ボタン。ヒットストップ・ポーズ中は停止します。配置編集時は古い血痕を消します。");
}
