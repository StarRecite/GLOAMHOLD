#pragma once
#include "SurfaceCollision.h"
#include <cmath>
namespace WeaponContact
{
    using DirectX::SimpleMath::Vector3;
    struct Blade {Vector3 Root{},Tip{};};
    struct Tuning {
        bool WallsEnabled=true,SparksEnabled=true,ArmIKEnabled=true;
        float Radius=.035f,RecoilSec=.32f,SparkScale=1.f,SparkAmount=1.f,ArmPush=.12f;
        bool ReverseEnabled=true;
        float ReverseSec=.10f,ReverseLookbackSec=.16f;
        // Delay from the confirmed contact to the visual burst. Gameplay stays immediate.
        float WallSparkDelaySec=0.f,GuardSparkDelaySec=0.f;
        float ParrySparkDelaySec=0.f,FollowUpSparkDelaySec=0.f;
        float SparkLifeScale=1.f;
        float EnemyChargedBladeTrailSec=.10f;
        float EnemyChargeHaloStartRate=.06f,EnemyChargeHaloFullRate=.78f;
    };
    inline Tuning& Settings(){static Tuning value;return value;}
    inline bool Finite(const Vector3& p)
    {return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
    inline bool Probe(const SurfaceCollision::World& world,const Blade& previous,const Blade& current,
                      bool hasPrevious,float radius,SurfaceCollision::Hit& contact,unsigned& tests)
    {
        if(!Finite(current.Root)||!Finite(current.Tip)||!std::isfinite(radius))return false;
        bool found=false;contact={};radius=std::clamp(radius,0.f,.12f);
        // Bounded sampled sweep, not exact continuous rotating-volume collision.
        if(hasPrevious && Finite(previous.Root) && Finite(previous.Tip)){
            for(int i=0;i<=8;++i){
                const float t=i/8.f;SurfaceCollision::Hit hit;
                if(world.Sweep(Vector3::Lerp(previous.Root,previous.Tip,t),Vector3::Lerp(current.Root,current.Tip,t),radius,hit,tests,true) && (!found || hit.Fraction<contact.Fraction)){
                    contact=hit;found=true;
                }
            }
        }
        // A shaft already crossing a wall when Active starts is also rejected.
        // Floors/ceilings are intentionally excluded from weapon recoil.
        if(!found)found=world.Sweep(current.Root,current.Tip,radius,contact,tests,true);
        return found;
    }
}
