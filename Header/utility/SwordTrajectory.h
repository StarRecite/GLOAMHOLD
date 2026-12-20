#pragma once
#include "PoseGizmoMath.h"
#include <array>
#include <string>
#include <vector>

// All vectors are in model coordinates, never in the rotating hand frame.
// The editor and gameplay use this same, history-independent solver.
namespace SwordTrajectory
{
    using namespace DirectX::SimpleMath;
    struct Settings
    {
        float Strength=1.f, EaseIn=.12f, EaseOut=.12f, PoleDegrees=0.f;
        float Clavicle=8.f, ShoulderSwing=65.f, ShoulderTwist=35.f;
        float ElbowMin=5.f, ElbowMax=150.f, ElbowChange=75.f, ForearmTwist=65.f;
        float WristSwing=28.f, WristTwist=35.f;
        float CorrectionSpeed=360.f; // Maximum change of the correction, degrees/second.
        bool operator==(const Settings&) const = default;
    };
    struct Sample
    {
        float Time=0; // Progress through the edited interval, including 0 and 1.
        std::array<Quaternion,4> Offsets{Quaternion::Identity,Quaternion::Identity,Quaternion::Identity,Quaternion::Identity};
        bool operator==(const Sample&) const = default;
    };
    struct Segment
    {
        float Begin=0, End=1; // Source time; progress is measured through the clip time map.
        Vector3 From=Vector3::UnitY, To=Vector3::UnitY, ArcNormal=Vector3::UnitZ;
        Vector3 PoleFrom=Vector3::UnitZ, PoleTo=Vector3::UnitZ;
        std::string Hand, Upper, Lower, Clavicle, GeometryNode;
        Vector3 GripLocal{}, TipLocal=Vector3::UnitY; // GeometryNode, or Hand when empty.
        Settings Limits;
        std::vector<Sample> Samples;
        bool operator==(const Segment&) const = default;
    };
    inline Vector3 Unit(Vector3 v,Vector3 fallback=Vector3::UnitY)
    {if(!std::isfinite(v.LengthSquared()) || v.LengthSquared()<1e-12f)return fallback;v.Normalize();return v;}
    inline Vector3 Perpendicular(const Vector3& axis,Vector3 guide)
    {
        guide-=axis*guide.Dot(axis);
        if(guide.LengthSquared()<1e-10f){
            const Vector3 basis=std::abs(axis.x)<.6f?Vector3::UnitX:Vector3::UnitZ;
            guide=basis-axis*basis.Dot(axis);
        }
        return Unit(guide,Vector3::UnitZ);
    }
    inline Vector3 Normal(Vector3 from,Vector3 to,Vector3 guide)
    {
        from=Unit(from);to=Unit(to);Vector3 n=from.Cross(to);
        return n.LengthSquared()>1e-10f?Unit(n):Perpendicular(from,guide);
    }
    inline Vector3 Arc(Vector3 from,Vector3 to,float t,Vector3 normal)
    {
        from=Unit(from);to=Unit(to);if(t<=0)return from;if(t>=1)return to;
        const float dot=std::clamp(from.Dot(to),-1.f,1.f);
        Vector3 tangent=to-from*dot;
        const float sine=tangent.Length();
        if(dot>0 && sine<1e-5f)return Unit(Vector3::Lerp(from,to,t));
        tangent=sine>1e-5f?tangent/sine:Unit(Perpendicular(from,normal).Cross(from));
        const float angle=std::atan2(sine,dot);
        return Unit(from*std::cos(angle*t)+tangent*std::sin(angle*t));
    }
    inline Quaternion Aim(Vector3 from,Vector3 to,Vector3 guide)
    {
        from=Unit(from);to=Unit(to);const float dot=std::clamp(from.Dot(to),-1.f,1.f);
        Vector3 axis=from.Cross(to);const float sine=axis.Length();
        if(sine<1e-6f)return dot>0?Quaternion::Identity:Quaternion::CreateFromAxisAngle(Perpendicular(from,guide),DirectX::XM_PI);
        return Quaternion::CreateFromAxisAngle(axis/sine,std::atan2(sine,dot));
    }
    inline float Smooth(float x){x=std::clamp(x,0.f,1.f);return x*x*(3-2*x);}
    inline float Weight(float t,const Settings& s)
    {return s.Strength*(s.EaseIn>0?Smooth(t/s.EaseIn):1.f)*(s.EaseOut>0?Smooth((1-t)/s.EaseOut):1.f);}
    inline float Angle(Quaternion q)
    {q.Normalize();return 2*std::acos(std::clamp(std::abs(q.w),0.f,1.f));}
    inline Quaternion Twist(Quaternion q,Vector3 axis)
    {
        axis=Unit(axis);if(q.w<0)q=-q;
        const Vector3 v(q.x,q.y,q.z);
        const Vector3 projection=axis*v.Dot(axis);
        Quaternion twist(projection.x,projection.y,projection.z,q.w);
        if(twist.LengthSquared()<1e-10f)return Quaternion::Identity;twist.Normalize();return twist;
    }
    inline Quaternion Cap(Quaternion q,float degrees)
    {const float a=Angle(q),cap=DirectX::XMConvertToRadians(degrees);return a>cap&&a>1e-7f?Quaternion::Slerp(Quaternion::Identity,q,cap/a):q;}
    inline Quaternion Limit(Quaternion value,Quaternion reference,Vector3 axis,float swing,float twist)
    {
        const Matrix delta=Matrix::CreateFromQuaternion(value)*Matrix::CreateFromQuaternion(reference).Transpose();
        Quaternion q=Quaternion::CreateFromRotationMatrix(delta);q.Normalize();
        const Quaternion axial=Twist(q,axis);
        const Quaternion lateral=Quaternion::CreateFromRotationMatrix(delta*Matrix::CreateFromQuaternion(axial).Transpose());
        Quaternion result=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(Cap(lateral,swing))*
            Matrix::CreateFromQuaternion(Cap(axial,twist))*Matrix::CreateFromQuaternion(reference));
        result.Normalize();return result;
    }
    struct Joint
    {
        Vector3 Position{}, Scale=Vector3::One;
        Quaternion Rotation=Quaternion::Identity;
    };
    struct Chain
    {
        Matrix Parent=Matrix::Identity;
        std::array<Joint,4> Joints; // optional clavicle (identity), upper arm, forearm, hand
        bool HasClavicle=false;
        Vector3 HandAxis=Vector3::UnitY; // Wrist to knuckles, independent of the blade axis.
        Vector3 GripLocal{},TipLocal=Vector3::UnitY;
        Vector3 TorsoA{},TorsoB{};float TorsoRadius=0;
    };
    struct Result
    {
        std::array<Quaternion,4> Rotations;
        Vector3 Target{},Actual{},Grip{},Elbow{},Pole{};
        float Error=0,DirectionError=0,GripError=0;
        bool Limited=false;
    };
    inline std::array<Matrix,4> Forward(const Chain& c,const std::array<Quaternion,4>& rotations)
    {
        std::array<Matrix,4> model;
        for(int i=0;i<4;++i)model[i]=Matrix::CreateScale(c.Joints[i].Scale)*Matrix::CreateFromQuaternion(rotations[i])*
            Matrix::CreateTranslation(c.Joints[i].Position)*(i?model[i-1]:c.Parent);
        return model;
    }
    inline Result Solve(const Chain& c,Vector3 direction,Vector3 fallbackPole,const Settings& s,float influence)
    {
        Result out;std::array<Quaternion,4> original;
        for(int i=0;i<4;++i)out.Rotations[i]=original[i]=c.Joints[i].Rotation;
        auto model=Forward(c,original);const auto source=model;
        const Vector3 originalGrip=Vector3::Transform(c.GripLocal,model[3]);
        const Vector3 originalTip=Vector3::Transform(c.TipLocal,model[3]);
        const float length=Vector3::Distance(originalGrip,originalTip);
        const Vector3 sourceDirection=Unit(originalTip-originalGrip);
        direction=Unit(direction);out.Target=originalGrip+direction*length;
        const Quaternion aim=Aim(sourceDirection,direction,fallbackPole);
        const Quaternion weighted=Quaternion::Slerp(Quaternion::Identity,aim,std::clamp(influence,0.f,1.f));
        const Matrix aimMatrix=Matrix::CreateFromQuaternion(weighted);
        const Vector3 effective=Unit(Vector3::TransformNormal(sourceDirection,aimMatrix));
        Matrix desiredHand=source[3]*aimMatrix;desiredHand.Translation(Vector3::Zero);
        const Vector3 target=originalGrip+effective*length-Vector3::TransformNormal(c.TipLocal,desiredHand);
        const float a=Vector3::Distance(model[1].Translation(),model[2].Translation());
        const float b=Vector3::Distance(model[2].Translation(),model[3].Translation());
        auto update=[&]{model=Forward(c,out.Rotations);};
        auto setModelRotation=[&](int j,const Matrix& desired,float swing,float twist,Vector3 axis){
            Matrix pr,r;PoseGizmoMath::Rotation(j?model[j-1]:c.Parent,pr);PoseGizmoMath::Rotation(desired,r);
            Quaternion local=Quaternion::CreateFromRotationMatrix(r*pr.Transpose());local.Normalize();
            out.Rotations[j]=Limit(local,original[j],axis,swing,twist);update();
        };
        auto align=[&](int j,Vector3 from,Vector3 to,float swing,float twist,Vector3 axis){
            const Matrix desired=model[j]*Matrix::CreateFromQuaternion(Aim(from,to,fallbackPole));
            setModelRotation(j,desired,swing,twist,axis);
        };
        if(a>1e-6f && b>1e-6f && length>1e-6f && influence>0 && (Angle(weighted)>1e-5f || std::abs(s.PoleDegrees)>1e-5f)){
            // A small clavicle contribution follows the attack, not a fixed replacement pose.
            if(c.HasClavicle){
                const Quaternion share=Cap(Quaternion::Slerp(Quaternion::Identity,weighted,.15f),s.Clavicle);
                setModelRotation(0,model[0]*Matrix::CreateFromQuaternion(share),s.Clavicle,s.Clavicle,c.Joints[1].Position);
            }
            const Vector3 shoulder=model[1].Translation();
            Vector3 axis=Unit(target-shoulder,Unit(source[3].Translation()-shoulder));
            const float sourceFlex=std::acos(std::clamp((source[2].Translation()-source[1].Translation()).Dot(
                source[3].Translation()-source[2].Translation())/(a*b),-1.f,1.f));
            const float minFlex=(std::min)(sourceFlex,DirectX::XMConvertToRadians(s.ElbowMin));
            const float maxFlex=(std::max)(sourceFlex,DirectX::XMConvertToRadians(s.ElbowMax));
            const float minReach=std::sqrt((std::max)(0.f,a*a+b*b+2*a*b*std::cos(maxFlex)));
            const float maxReach=std::sqrt((std::max)(0.f,a*a+b*b+2*a*b*std::cos(minFlex)));
            const float distance=std::clamp(Vector3::Distance(target,shoulder),(std::max)(minReach,1e-5f),(std::max)(maxReach,1e-5f));
            Vector3 pole=source[2].Translation()-source[1].Translation();pole-=axis*pole.Dot(axis);
            const float bendConfidence=Smooth(pole.Length()/((std::max)(a*.08f,1e-5f)));
            pole=Arc(Perpendicular(axis,fallbackPole),Perpendicular(axis,pole),bendConfidence,axis);
            // Choose the elbow plane toward the desired forearm orientation. This
            // reduces wrist bending before allocating axial twist to the forearm.
            Matrix handLocal,handRotation,lowerRotation;
            PoseGizmoMath::Rotation(source[3]*source[2].Invert(),handLocal);
            PoseGizmoMath::Rotation(desiredHand,handRotation);
            lowerRotation=handLocal.Transpose()*handRotation;
            const Vector3 wantedElbow=target-Unit(Vector3::TransformNormal(c.Joints[3].Position,lowerRotation))*b;
            const Vector3 wantedPole=Perpendicular(axis,wantedElbow-shoulder);
            float swivel=PoseGizmoMath::SignedAngle(pole,wantedPole,axis);
            const float cap=DirectX::XMConvertToRadians(75.f);
            swivel=std::clamp(swivel,-cap,cap)*.85f+DirectX::XMConvertToRadians(s.PoleDegrees)*influence;
            pole=Vector3::TransformNormal(pole,Matrix::CreateFromAxisAngle(axis,std::clamp(swivel,-cap,cap)));
            out.Pole=pole;
            const float projection=(a*a-b*b+distance*distance)/(2*distance);
            const Vector3 elbow=shoulder+axis*projection+pole*std::sqrt((std::max)(0.f,a*a-projection*projection));
            const Vector3 wrist=shoulder+axis*distance;
            align(1,model[2].Translation()-shoulder,elbow-shoulder,s.ShoulderSwing,s.ShoulderTwist,c.Joints[2].Position);
            align(2,model[3].Translation()-model[2].Translation(),wrist-model[2].Translation(),s.ElbowChange,s.ForearmTwist,c.Joints[3].Position);
            // Allocate twist in anatomical bone axes measured from actual child offsets.
            for(int j:{1,2}){
                Matrix handR;PoseGizmoMath::Rotation(model[3],handR);
                Quaternion residual=Quaternion::CreateFromRotationMatrix(handR.Transpose()*handRotation);
                const Vector3 bone=Unit(model[j+1].Translation()-model[j].Translation());
                Quaternion share=Twist(residual,bone);
                share=Quaternion::Slerp(Quaternion::Identity,share,j==1?.25f:.8f);
                setModelRotation(j,model[j]*Matrix::CreateFromQuaternion(share),j==1?s.ShoulderSwing:s.ElbowChange,
                    j==1?s.ShoulderTwist:s.ForearmTwist,c.Joints[j+1].Position);
                if(j==1)align(2,model[3].Translation()-model[2].Translation(),wrist-model[2].Translation(),s.ElbowChange,s.ForearmTwist,c.Joints[3].Position);
            }
            setModelRotation(3,desiredHand,s.WristSwing,s.WristTwist,c.HandAxis);
            // Reject new torso penetration or an inverted elbow; shorten the
            // correction (rotations only), never the bones or the equipment.
            auto clearance=[&](const std::array<Matrix,4>& pose){
                float minimum=1e9f;const Vector3 span=c.TorsoB-c.TorsoA;
                for(int bone=1;bone<3;++bone)for(float t:{.35f,.65f,1.f}){
                    const Vector3 p=Vector3::Lerp(pose[bone].Translation(),pose[bone+1].Translation(),t);
                    const float u=span.LengthSquared()>1e-10f?std::clamp((p-c.TorsoA).Dot(span)/span.LengthSquared(),0.f,1.f):0;
                    minimum=(std::min)(minimum,Vector3::Distance(p,c.TorsoA+span*u));
                }return minimum;
            };
            const float safe=(std::min)(c.TorsoRadius,clearance(source));
            const auto solved=out.Rotations;
            auto safePose=[&]{
                const Vector3 u=Unit(model[2].Translation()-model[1].Translation());
                const Vector3 v=Unit(model[3].Translation()-model[2].Translation());
                const float flex=std::acos(std::clamp(u.Dot(v),-1.f,1.f));
                const Vector3 reach=Unit(model[3].Translation()-model[1].Translation());
                const Vector3 actualPole=Perpendicular(reach,model[2].Translation()-model[1].Translation());
                return clearance(model)+a*.005f>=safe && flex>=minFlex-.005f && flex<=maxFlex+.005f && actualPole.Dot(pole)>0;
            };
            if(!safePose()){
                out.Limited=true;float low=0,high=1;
                // Continuous maximum safe influence avoids discrete backtracking
                // steps appearing as elbow pops between neighboring samples.
                for(int iteration=0;iteration<12;++iteration){
                    const float ratio=(low+high)*.5f;
                    for(int j=0;j<4;++j)out.Rotations[j]=Quaternion::Slerp(original[j],solved[j],ratio);update();
                    if(safePose())low=ratio;else high=ratio;
                }
                for(int j=0;j<4;++j)out.Rotations[j]=Quaternion::Slerp(original[j],solved[j],low);update();
            }
        }
        out.Grip=Vector3::Transform(c.GripLocal,model[3]);out.Actual=Vector3::Transform(c.TipLocal,model[3]);out.Elbow=model[2].Translation();
        out.Error=Vector3::Distance(out.Target,out.Actual);out.GripError=Vector3::Distance(out.Grip,originalGrip);
        out.DirectionError=DirectX::XMConvertToDegrees(std::acos(std::clamp(Unit(out.Actual-out.Grip).Dot(direction),-1.f,1.f)));
        out.Limited=out.Limited||out.Error>(std::max)(length*.015f,1e-5f);return out;
    }

    inline Vector3 Log(Quaternion q)
    {
        q.Normalize();if(q.w<0)q=-q;const Vector3 axis(q.x,q.y,q.z);const float sine=axis.Length();
        return sine>1e-7f?axis*(2*std::atan2(sine,std::clamp(q.w,0.f,1.f))/sine):Vector3::Zero;
    }
    inline Quaternion Exp(const Vector3& v)
    {const float angle=v.Length();return angle>1e-7f?Quaternion::CreateFromAxisAngle(v/angle,angle):Quaternion::Identity;}
    inline Result ApplySamples(const Chain& c,const Segment& path,float t,Vector3 direction,Vector3 pole)
    {
        Result result;const auto& samples=path.Samples;
        auto next=std::upper_bound(samples.begin(),samples.end(),t,[](float time,const Sample& sample){return time<sample.Time;});
        const auto& a=next==samples.begin()?samples.front():*std::prev(next);
        const auto& b=next==samples.end()?samples.back():*next;
        const float fraction=b.Time>a.Time?std::clamp((t-a.Time)/(b.Time-a.Time),0.f,1.f):0;
        std::array<Quaternion,4> original;
        for(int j=0;j<4;++j){
            original[j]=c.Joints[j].Rotation;
            const Quaternion delta=Quaternion::Slerp(a.Offsets[j],b.Offsets[j],fraction);
            result.Rotations[j]=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(delta)*Matrix::CreateFromQuaternion(original[j]));
            result.Rotations[j].Normalize();
        }
        const auto source=Forward(c,original),model=Forward(c,result.Rotations);
        const Vector3 grip=Vector3::Transform(c.GripLocal,source[3]),tip=Vector3::Transform(c.TipLocal,source[3]);
        result.Target=grip+Unit(direction)*Vector3::Distance(grip,tip);
        result.Grip=Vector3::Transform(c.GripLocal,model[3]);result.Actual=Vector3::Transform(c.TipLocal,model[3]);
        const Vector3 upper=source[2].Translation()-source[1].Translation();
        const Vector3 reach=Unit(source[3].Translation()-source[1].Translation());
        const float bent=Smooth((upper-reach*upper.Dot(reach)).Length()/(std::max)(upper.Length()*.08f,1e-5f));
        const Vector3 guide=Arc(Perpendicular(reach,pole),Perpendicular(reach,upper),bent,reach);
        result.Pole=Vector3::TransformNormal(guide,Matrix::CreateFromAxisAngle(reach,DirectX::XMConvertToRadians(path.Limits.PoleDegrees)));
        result.Elbow=model[2].Translation();
        result.Error=Vector3::Distance(result.Actual,result.Target);result.GripError=Vector3::Distance(result.Grip,grip);
        result.DirectionError=DirectX::XMConvertToDegrees(std::acos(std::clamp(Unit(result.Actual-result.Grip).Dot(Unit(direction)),-1.f,1.f)));
        result.Limited=result.Error>(std::max)(Vector3::Distance(grip,tip)*.015f,1e-5f);return result;
    }
    inline bool SafeCorrection(const Chain& c,const std::array<Quaternion,4>& offsets,const Settings& limits,float gain)
    {
        std::array<Quaternion,4> original,rotations;
        for(int j=0;j<4;++j){
            original[j]=c.Joints[j].Rotation;
            rotations[j]=Quaternion::CreateFromRotationMatrix(Matrix::CreateFromQuaternion(Quaternion::Slerp(Quaternion::Identity,offsets[j],gain))*Matrix::CreateFromQuaternion(original[j]));
        }
        const auto source=Forward(c,original),pose=Forward(c,rotations);
        const Vector3 su=Unit(source[2].Translation()-source[1].Translation()),sv=Unit(source[3].Translation()-source[2].Translation());
        const Vector3 u=Unit(pose[2].Translation()-pose[1].Translation()),v=Unit(pose[3].Translation()-pose[2].Translation());
        const float sourceFlex=std::acos(std::clamp(su.Dot(sv),-1.f,1.f)),flex=std::acos(std::clamp(u.Dot(v),-1.f,1.f));
        if(flex<(std::min)(sourceFlex,DirectX::XMConvertToRadians(limits.ElbowMin))-.005f ||
           flex>(std::max)(sourceFlex,DirectX::XMConvertToRadians(limits.ElbowMax))+.005f)return false;
        const Vector3 axis=Unit(pose[3].Translation()-pose[1].Translation());
        if(su.Cross(sv).Length()>.08f){
            const Vector3 oldPole=Perpendicular(axis,source[2].Translation()-source[1].Translation());
            const Vector3 pole=Perpendicular(axis,pose[2].Translation()-pose[1].Translation());
            if(oldPole.Dot(pole)<.05f)return false;
        }
        if(c.TorsoRadius>0){
            auto clearance=[&](const std::array<Matrix,4>& models){
                float value=1e9f;const Vector3 span=c.TorsoB-c.TorsoA;
                for(int j=1;j<3;++j)for(float t:{.35f,.65f,1.f}){
                    const Vector3 p=Vector3::Lerp(models[j].Translation(),models[j+1].Translation(),t);
                    const float k=span.LengthSquared()>1e-10f?std::clamp((p-c.TorsoA).Dot(span)/span.LengthSquared(),0.f,1.f):0;
                    value=(std::min)(value,Vector3::Distance(p,c.TorsoA+span*k));
                }return value;
            };
            const float epsilon=Vector3::Distance(source[1].Translation(),source[2].Translation())*.005f;
            if(clearance(pose)+epsilon<(std::min)(c.TorsoRadius,clearance(source)))return false;
        }
        return true;
    }
    inline void Stabilize(std::vector<Sample>& samples,const std::vector<Chain>& chains,float duration,const Settings& limits)
    {
        if(samples.size()<3 || chains.size()!=samples.size())return;
        using Vectors=std::array<Vector3,4>;
        std::vector<Vectors> raw(samples.size()),smooth(samples.size());
        for(size_t f=0;f<samples.size();++f)for(int j=0;j<4;++j)raw[f][j]=Log(samples[f].Offsets[j]);
        // Smooth in the source-relative rotation-vector space. Identity is the
        // reference at both ends, so original attack character remains intact.
        for(size_t f=1;f+1<samples.size();++f){
            float weight=0;
            for(size_t k=0;k<samples.size();++k){
                const float seconds=(samples[k].Time-samples[f].Time)*duration;
                if(std::abs(seconds)>.14f)continue;
                const float w=std::exp(-.5f*seconds*seconds/(.045f*.045f));weight+=w;
                for(int j=0;j<4;++j)smooth[f][j]+=raw[k][j]*w;
            }
            for(int j=0;j<4;++j)smooth[f][j]/=(std::max)(weight,1e-8f);
        }
        const float speed=DirectX::XMConvertToRadians(limits.CorrectionSpeed);
        auto capStep=[&](size_t f,size_t previous){
            const float maximum=std::abs(samples[f].Time-samples[previous].Time)*duration*speed;
            for(int j=0;j<4;++j){Vector3 d=smooth[f][j]-smooth[previous][j];const float length=d.Length();
                if(length>maximum)smooth[f][j]=smooth[previous][j]+d*(maximum/length);}
        };
        for(int iteration=0;iteration<6;++iteration){
            smooth.front()={};smooth.back()={};
            for(size_t f=1;f<samples.size();++f)capStep(f,f-1);
            smooth.back()={};for(size_t f=samples.size()-1;f>0;--f)capStep(f-1,f);
        }
        for(size_t f=0;f<samples.size();++f)for(int j=0;j<4;++j)samples[f].Offsets[j]=Exp(smooth[f][j]);
        // A common safe gain preserves the temporal bound even if a difficult
        // pose needs less correction. Per-frame clamping would reintroduce pops.
        float gain=1;
        for(size_t f=1;f+1<samples.size();++f){
            if(SafeCorrection(chains[f],samples[f].Offsets,limits,gain))continue;
            float low=0,high=gain;
            for(int iteration=0;iteration<14;++iteration){const float mid=(low+high)*.5f;
                if(SafeCorrection(chains[f],samples[f].Offsets,limits,mid))low=mid;else high=mid;}
            gain=low;
        }
        // Enforce swing/twist caps uniformly as well. This avoids changing the
        // anatomical clamp branch independently on two neighboring samples.
        for(size_t f=1;f+1<samples.size();++f)for(int j=0;j<4;++j){
            const Vector3 axis=j<3?chains[f].Joints[j+1].Position:chains[f].HandAxis;
            const float swing=j==0?limits.Clavicle:j==1?limits.ShoulderSwing:j==2?limits.ElbowChange:limits.WristSwing;
            const float twist=j==0?limits.Clavicle:j==1?limits.ShoulderTwist:j==2?limits.ForearmTwist:limits.WristTwist;
            const Quaternion q=samples[f].Offsets[j];
            auto allowed=[&](float g){const auto scaled=Quaternion::Slerp(Quaternion::Identity,q,g);
                const auto clamped=Limit(scaled,Quaternion::Identity,axis,swing,twist);return std::abs(scaled.Dot(clamped))>1-1e-6f;};
            if(allowed(gain))continue;float low=0,high=gain;
            for(int iteration=0;iteration<14;++iteration){float mid=(low+high)*.5f;if(allowed(mid))low=mid;else high=mid;}gain=low;
        }
        for(auto& sample:samples)for(auto& q:sample.Offsets)q=Quaternion::Slerp(Quaternion::Identity,q,gain);
        samples.front().Offsets=Sample{}.Offsets;samples.back().Offsets=Sample{}.Offsets;
    }
}
