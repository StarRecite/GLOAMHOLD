#pragma once
#include <SimpleMath.h>
#include <algorithm>
#include <cmath>
#include <vector>

// Movement-only upright cylinders. Damage/weapon geometry never uses these.
namespace ActorBodyCollision
{
    using Vec = DirectX::SimpleMath::Vector3;
    struct Body { Vec Position; float Radius; float Height; };
    inline bool HeightOverlaps(const Vec& p, float height, const Body& b)
    {
        return p.y + height > b.Position.y + .15f && b.Position.y + b.Height > p.y + .15f;
    }
    inline bool Clear(const Vec& p, float radius, float height, const std::vector<Body>& others)
    {
        for (const auto& b : others) {
            if (!HeightOverlaps(p,height,b)) continue;
            const float dx=p.x-b.Position.x, dz=p.z-b.Position.z, r=radius+b.Radius;
            if (dx*dx+dz*dz < r*r-0.0001f) return false;
        }
        return true;
    }

    template<class Walls>
    Vec Resolve(Vec start, Vec desired, float radius, float height,
        const std::vector<Body>& others, Walls walls)
    {
        if (!std::isfinite(desired.x) || !std::isfinite(desired.y) || !std::isfinite(desired.z)) return start;
        // Fix exceptional spawn/editor overlap on the mover only, with wall checks.
        // Search is deterministic and bounded; never normalize a coincident vector.
        if (!Clear(start,radius,height,others)) {
            Vec best=start; float bestDistance=1e30f;
            for (const auto& b : others) {
                if (!HeightOverlaps(start,height,b)) continue;
                const Vec offset(start.x-b.Position.x,0,start.z-b.Position.z);
                const float separation=radius+b.Radius+.002f;
                if (offset.LengthSquared() >= separation*separation) continue;
                for (int i=0;i<32;++i) {
                    const float angle=i*6.283185307f/32;
                    Vec candidate(b.Position.x+std::cos(angle)*separation, start.y,
                                  b.Position.z+std::sin(angle)*separation);
                    const float distance=(candidate-start).LengthSquared();
                    if (distance>=bestDistance || !Clear(candidate,radius,height,others)) continue;
                    // Recovery must not teleport to the far side of a thin wall.
                    const int recoverySteps=std::clamp(static_cast<int>(std::ceil(std::sqrt(distance)/.10f)),1,128);
                    Vec checked=start;
                    bool pathClear=true;
                    for(int step=1;step<=recoverySteps;++step) {
                        const Vec next=Vec::Lerp(start,candidate,static_cast<float>(step)/recoverySteps);
                        const Vec resolved=walls(checked,next);
                        if ((resolved-next).LengthSquared()>1e-6f) { pathClear=false; break; }
                        checked=resolved;
                    }
                    if (pathClear) {
                        best=candidate; bestDistance=distance;
                    }
                }
            }
            if (bestDistance<1e30f) { desired += best-start; start=best; }
        }
        Vec delta=desired-start;
        // Fixed spatial steps, not frame count: a fast dodge cannot cross a body
        // or a wall between endpoint tests. Pathological >12.8m/frame is truncated.
        const float length=delta.Length();
        const float stepLength=(std::min)(.10f,radius*.25f);
        const int steps=std::clamp(static_cast<int>(std::ceil((std::min)(length,12.8f)/stepLength)),1,128);
        if (length>steps*stepLength) delta*=steps*stepLength/length;
        const Vec step=delta/static_cast<float>(steps);
        Vec result=start;
        for(int n=0;n<steps;++n) {
            Vec candidate=walls(result,result+step);
            for(int iteration=0;iteration<6;++iteration) {
                bool adjusted=false;
                for(const auto& b : others) {
                    if(!HeightOverlaps(candidate,height,b)) continue;
                    Vec normal(candidate.x-b.Position.x,0,candidate.z-b.Position.z);
                    const float r=radius+b.Radius+.001f;
                    float distance=normal.Length();
                    if(distance>=r) continue;
                    if(distance<.00001f) {
                        normal=Vec(result.x-b.Position.x,0,result.z-b.Position.z);
                        distance=normal.Length();
                        if(distance<.00001f) { normal=Vec(1,0,0); distance=1; }
                    }
                    normal/=distance;
                    Vec corrected(b.Position.x+normal.x*r,candidate.y,b.Position.z+normal.z*r);
                    candidate=walls(result,corrected);
                    adjusted=true;
                }
                if(!adjusted) break;
            }
            if(Clear(candidate,radius,height,others)) result=candidate;
            else {
                // No feasible move in a tight corner: retain the last valid XZ.
                // Keep existing gravity/grounding rather than lifting either actor.
                result.y=candidate.y;
            }
        }
        return result;
    }
}
