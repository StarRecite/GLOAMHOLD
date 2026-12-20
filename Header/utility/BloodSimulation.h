#pragma once
#include "SurfaceCollision.h"
#include "BodyBloodSurface.h"
#include <cstdint>

namespace Blood {
using DirectX::SimpleMath::Vector3;
using DirectX::SimpleMath::Vector2;
struct Tuning {
    float Enabled=1, Amount=28, Speed=9, Spread=.48f, DropSize=.10f;
    float ChargedAmount=1.5f,ChargedSpeed=1.2f,ChargedSpread=1.15f;
    float StainSize=.36f,StainOpacity=.72f,StainLife=18;
    float Gravity=14,Drag=.8f,Radius=.025f,MaxDrops=384,MaxStains=192,DebugDraw=0;
    float BodyEnabled=1,BodySize=.5f,BodyOpacity=.68f,BodyDropAmount=.45f,BodyLife=18;
    float DeathAmount=144,DeathSpeed=12;
    float HitDelaySec=0,DeathDelaySec=0;
    float DropLifeScale=1;
    float WetRoughness=.16f,DryRoughness=.48f,NormalFollow=.75f,SurfaceBulge=.10f,DrySeconds=12;
};
constexpr int DropCapacity=384,StainCapacity=192;
struct Drop {Vector3 Position{},Previous{},Velocity{};float Age=0,Life=0,Size=0,Shade=1;int Variant=0;bool Burst=false,Death=false;uint64_t Source=0;};
struct Stain {SurfaceCollision::Polygon Shape;Vector3 Position{},Normal{};float Age=0,Life=0,Opacity=0,Shade=1;int Face=-1,Variant=0;};
struct Trace {Vector3 Start,End,Normal;bool Hit=false;};
struct BodyContacts {
    virtual ~BodyContacts()=default;
    virtual bool SweepBody(const Drop&,const Vector3&,float,BodyBlood::Hit&)=0;
    virtual void ContactBody(const Drop&,const BodyBlood::Hit&,const Tuning&)=0;
};
class Simulation {
    uint32_t m_Random=0x629abc1u;
    float m_Accumulator=0;
    size_t m_StainCursor=0;
    float Random(){m_Random^=m_Random<<13;m_Random^=m_Random>>17;m_Random^=m_Random<<5;return (m_Random&0xffffff)/16777216.f;}
    static Vector3 SafeUnit(Vector3 v,Vector3 fallback){if(v.LengthSquared()<1e-8f)return fallback;v.Normalize();return v;}
    void Contact(const Drop&drop,const SurfaceCollision::Hit&hit,const SurfaceCollision::World&world,const Tuning&t) {
        if(drop.Burst)return;
        const float size=std::clamp(t.StainSize*(.65f+drop.Size/(std::max)(t.DropSize,.01f)*.3f)*(drop.Death?1.18f:1.f),.04f,.9f);
        for(auto&s:Stains)if(s.Life>0&&s.Face==hit.FaceIndex&&(s.Position-hit.Position).LengthSquared()<size*size*.4f)return;
        const int cap=std::clamp(static_cast<int>(t.MaxStains),1,StainCapacity);
        auto&s=Stains[m_StainCursor++%cap];s={};s.Position=hit.Position;s.Normal=hit.Normal;s.Face=hit.FaceIndex;
        s.Life=std::clamp(t.StainLife,.2f,90.f);s.Opacity=std::clamp(t.StainOpacity*(drop.Death?1.16f:1.f),0.f,.9f);s.Shade=.72f+Random()*.28f;s.Variant=static_cast<int>(Random()*4);
        Vector3 tangent=drop.Velocity-hit.Normal*drop.Velocity.Dot(hit.Normal);
        tangent=SafeUnit(tangent,SafeUnit(hit.Normal.Cross(std::fabs(hit.Normal.y)>.9f?Vector3::UnitX:Vector3::UnitY),Vector3::UnitX));
        const Vector3 side=hit.Normal.Cross(tangent);
        const float stretch=1+std::clamp(tangent.Dot(SafeUnit(drop.Velocity,tangent)),0.f,1.f)*.6f;
        const Vector3 u=tangent*(size*stretch),v=side*size;
        s.Shape.Count=4;
        s.Shape.Vertices[0]={hit.Position-u-v,Vector2(.001f,.001f)};
        s.Shape.Vertices[1]={hit.Position+u-v,Vector2(.999f,.001f)};
        s.Shape.Vertices[2]={hit.Position+u+v,Vector2(.999f,.999f)};
        s.Shape.Vertices[3]={hit.Position-u+v,Vector2(.001f,.999f)};
        s.Shape=SurfaceCollision::Clip(world.GetFace(hit.FaceIndex),s.Shape);
        if(s.Shape.Count<3)s.Life=0;
        ++Contacts;
    }
public:
    std::array<Drop,DropCapacity> Drops{};
    std::array<Stain,StainCapacity> Stains{};
    std::array<Trace,DropCapacity> Traces{};
    int TraceCount=0;
    unsigned Queries=0,FaceTests=0,Contacts=0,Emissions=0,RejectedDrops=0;
    void Clear(){Drops={};Stains={};m_Accumulator=0;m_StainCursor=0;TraceCount=0;Queries=FaceTests=Contacts=Emissions=RejectedDrops=0;}
    void Seed(uint32_t seed){m_Random=seed?seed:1;}
    void Emit(Vector3 origin,Vector3 motion,Vector3 normal,float charge,const Tuning&t,uint64_t source=0) {
        if(t.Enabled<.5f)return;
        normal=SafeUnit(normal,Vector3::UnitY);motion=SafeUnit(motion,normal);
        // Reflect only the inward component; retain the tangential weapon sweep.
        const float inward=motion.Dot(normal);if(inward<0)motion-=normal*inward;
        const Vector3 direction=SafeUnit(motion*.8f+normal*.6f+Vector3::UnitY*.16f,normal);
        const Vector3 right=SafeUnit(direction.Cross(std::fabs(direction.y)>.9f?Vector3::UnitX:Vector3::UnitY),Vector3::UnitX),up=right.Cross(direction);
        charge=std::clamp(charge,0.f,1.f);
        const int count=std::clamp(static_cast<int>(t.Amount*(1+(t.ChargedAmount-1)*charge)),0,100);
        if(count==0)return;
        const int cap=std::clamp(static_cast<int>(t.MaxDrops),1,DropCapacity);
        int spawned=0;++Emissions;
        for(auto&d:Drops) {
            if(&d-Drops.data()>=cap||spawned>=count+8)break;
            if(d.Life>0)continue;
            d={};d.Source=source;d.Burst=spawned<8;d.Position=d.Previous=origin;d.Size=std::clamp(t.DropSize,.02f,.3f)*(.6f+Random()*.9f)*(d.Burst?1.6f:1);
            const float spread=std::clamp(t.Spread*(1+(t.ChargedSpread-1)*charge),.05f,1.3f)*(d.Burst?1.5f:1);
            Vector3 velocity=SafeUnit(direction+right*((Random()*2-1)*spread)+up*((Random()*2-1)*spread),direction);
            if(velocity.Dot(normal)<.04f)velocity=SafeUnit(velocity+normal*(.04f-velocity.Dot(normal)),normal);
            d.Velocity=velocity*std::clamp(t.Speed*(1+(t.ChargedSpeed-1)*charge),.5f,25.f)*(.65f+Random()*.65f);
            d.Life=(d.Burst?.11f+Random()*.11f:1.25f+Random()*.8f)*std::clamp(t.DropLifeScale,.1f,3.f);
            d.Shade=.7f+Random()*.3f;d.Variant=static_cast<int>(Random()*4);++spawned;
        }
        RejectedDrops+=count+8-spawned;
    }
    int EmitDeathBurst(Vector3 origin,const Tuning& t,uint64_t source=0) {
        if(t.Enabled<.5f || !std::isfinite(t.DeathAmount) || !std::isfinite(t.DeathSpeed) ||
            !std::isfinite(origin.x) || !std::isfinite(origin.y) || !std::isfinite(origin.z))return 0;
        const int cap=std::clamp(static_cast<int>(t.MaxDrops),1,DropCapacity);
        const int requested=static_cast<int>(std::clamp(t.DeathAmount,0.f,192.f));
        const int count=(std::min)(requested,cap);
        if(count==0)return 0;
        // Prefer free slots and ordinary hit droplets over other death effects.
        std::array<int,DropCapacity> slots{};
        int found=0;
        for(int pass=0;pass<3 && found<count;++pass)for(int i=0;i<cap && found<count;++i){
            const auto& d=Drops[i];
            if(pass==(d.Life<=0?0:d.Death?2:1))slots[found++]=i;
        }
        const int mist=(std::min)(18,count/7);
        const float spin=Random()*DirectX::XM_2PI;
        const float speed=std::clamp(t.DeathSpeed,2.f,22.f);
        const float size=std::clamp(t.DropSize,.035f,.24f);
        for(int i=0;i<found;++i){
            auto& d=Drops[slots[i]];d={};d.Source=source;d.Death=true;d.Burst=i>=count-mist;
            const float a=spin+float(i)*2.39996323f+(Random()-.5f)*.25f;
            const Vector3 radial(std::cos(a),0,std::sin(a));
            d.Position=d.Previous=origin;
            if(d.Burst){
                d.Velocity=radial*(speed*(.30f+.38f*Random()))+Vector3::UnitY*(.3f+3.2f*Random());
                d.Size=.38f+.53f*Random();d.Life=(.28f+.19f*Random())*std::clamp(t.DropLifeScale,.1f,3.f);
            }else{
                const float lift=i%4==0 ? -4.0f+4.5f*Random() : .4f+6.8f*Random();
                d.Velocity=radial*(speed*(.33f+.92f*Random()))+Vector3::UnitY*lift;
                d.Size=size*(.82f+1.30f*Random());d.Life=(1.32f+.68f*Random())*std::clamp(t.DropLifeScale,.1f,3.f);
            }
            d.Shade=.76f+Random()*.24f;d.Variant=static_cast<int>(Random()*4);
        }
        RejectedDrops+=requested-found;
        return found;
    }
    void Update(float dt,const SurfaceCollision::World&world,const Tuning&t,BodyContacts* bodies=nullptr) {
        Queries=FaceTests=0;TraceCount=0;
        // Same 120 Hz integration at 30/60/120 Hz; bounded catch-up for stalls.
        m_Accumulator=(std::min)(m_Accumulator+(std::max)(dt,0.f),16.f/120.f);
        const int dc=std::clamp(static_cast<int>(t.MaxDrops),1,DropCapacity),sc=std::clamp(static_cast<int>(t.MaxStains),1,StainCapacity);
        for(int i=dc;i<DropCapacity;++i)Drops[i].Life=0;for(int i=sc;i<StainCapacity;++i)Stains[i].Life=0;
        constexpr float h=1.f/120.f;
        while(m_Accumulator>=h-1e-7f) {
            m_Accumulator=(std::max)(0.f,m_Accumulator-h);
            for(auto&s:Stains)if(s.Life>0){s.Age+=h;if(s.Age>=s.Life)s.Life=0;}
            for(auto&d:Drops)if(d.Life>0) {
                d.Age+=h;if(d.Age>=d.Life){d.Life=0;continue;}
                d.Previous=d.Position;
                const Vector3 gravity(0,-std::clamp(t.Gravity,0.f,40.f),0);
                const Vector3 end=d.Position+d.Velocity*h+gravity*(.5f*h*h);
                d.Velocity=(d.Velocity+gravity*h)*std::exp(-std::clamp(t.Drag,0.f,8.f)*h);
                SurfaceCollision::Hit hit;++Queries;
                const bool collided=world.Sweep(d.Position,end,std::clamp(t.Radius,0.f,.1f),hit,FaceTests);
                BodyBlood::Hit body;body.Fraction=hit.Fraction;
                const bool bodyHit=bodies&&bodies->SweepBody(d,end,std::clamp(t.Radius,0.f,.1f),body);
                const Vector3 position=bodyHit?body.Position:(collided?hit.Position:end);
                const Vector3 normal=bodyHit?body.Normal:(collided?hit.Normal:Vector3::Zero);
                if(TraceCount<DropCapacity)Traces[TraceCount++]={d.Position,position,normal,collided||bodyHit};
                d.Position=position;
                if(bodyHit){bodies->ContactBody(d,body,t);d.Life=0;}
                else if(collided){Contact(d,hit,world,t);d.Life=0;}
            }
        }
    }
    int DropCount()const {return static_cast<int>(std::count_if(Drops.begin(),Drops.end(),[](auto&d){return d.Life>0;}));}
    int StainCount()const {return static_cast<int>(std::count_if(Stains.begin(),Stains.end(),[](auto&s){return s.Life>0;}));}
};
}
