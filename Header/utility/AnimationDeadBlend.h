#pragma once
#include "SimpleMath.h"
#include <algorithm>
#include <cmath>
#include <string_view>

// Integrated, decaying source velocity. No outgoing clip evaluation is needed.
// Hamilton products below are explicit: SimpleMath's matrix composition uses
// row vectors, so mixing its quaternion product order with log/exp is ambiguous.
namespace AnimationDeadBlend
{
    using DirectX::SimpleMath::Vector3;
    using DirectX::SimpleMath::Quaternion;
    inline bool UsesUpperBodyProfile(std::string_view name)
    {
        if(!name.starts_with("mixamorig:"))return false;
        return name.find("Spine")!=name.npos || name.find("Neck")!=name.npos ||
            name.find("Head")!=name.npos || name.find("Shoulder")!=name.npos ||
            name.find("Arm")!=name.npos || name.find("Hand")!=name.npos;
    }
    inline Quaternion Multiply(const Quaternion& a, const Quaternion& b)
    {
        return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y,
            a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w,
            a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
    }
    inline Quaternion InverseUnit(const Quaternion& q) { return {-q.x,-q.y,-q.z,q.w}; }
    inline Vector3 RotationVector(Quaternion q, Vector3 fallback=Vector3::UnitX)
    {
        q.Normalize();
        const Vector3 xyz(q.x,q.y,q.z);
        const float length=xyz.Length();
        if(length<1e-7f){
            if(q.w>=0)return xyz*2.f;
            if(fallback.LengthSquared()<1e-10f)fallback=Vector3::UnitX;
            fallback.Normalize();return fallback*DirectX::XM_2PI;
        }
        return xyz*(2.f*std::atan2(length,q.w)/length);
    }
    inline Quaternion FromRotationVector(const Vector3& v)
    {
        const float angle=v.Length();
        const float scale=angle<1e-6f?.5f:std::sin(angle*.5f)/angle;
        Quaternion q(v.x*scale,v.y*scale,v.z*scale,std::cos(angle*.5f));q.Normalize();return q;
    }
    inline float Weight(float elapsed,float duration)
    {
        if(!(duration>1e-5f))return 1.f;
        const float u=std::clamp(elapsed/duration,0.f,1.f);
        return u*u*(3.f-2.f*u);
    }
    inline float PredictionTime(float elapsed,float duration)
    {
        if(!(duration>1e-5f))return 0.f;
        const float halfLife=duration*.35f;
        const float damping=.69314718056f/halfLife;
        return -std::expm1(-damping*std::clamp(elapsed,0.f,duration))/damping;
    }
    inline Vector3 Limit(Vector3 v,float maximum)
    {
        const float length=v.Length();
        return length>maximum && length>0?v*(maximum/length):v;
    }
    // The unique minimum-integrated-squared-jerk correction with prescribed
    // position, velocity and acceleration at both ends. Values are offsets
    // from the live destination motion, not absolute joint velocities.
    struct QuinticCorrection
    {
        Vector3 Position=Vector3::Zero, Velocity=Vector3::Zero, Acceleration=Vector3::Zero;
        float Duration=0.f;

        Vector3 Sample(float elapsed) const
        {
            if(!(Duration>1e-5f) || !std::isfinite(Duration) || !std::isfinite(elapsed) || elapsed>=Duration)
                return Vector3::Zero;
            const float u=std::clamp(elapsed/Duration,0.f,1.f);
            const Vector3 v=Velocity*Duration,a=Acceleration*(Duration*Duration);
            const Vector3 c3=Position*-10.f-v*6.f-a*1.5f;
            const Vector3 c4=Position*15.f+v*8.f+a*1.5f;
            const Vector3 c5=Position*-6.f-v*3.f-a*.5f;
            return Position+u*(v+u*(a*.5f+u*(c3+u*(c4+u*c5))));
        }
        Vector3 SampleVelocity(float elapsed) const
        {
            if(!(Duration>1e-5f) || !std::isfinite(Duration) || !std::isfinite(elapsed) || elapsed>=Duration)
                return Vector3::Zero;
            const float u=std::clamp(elapsed/Duration,0.f,1.f);
            const Vector3 v=Velocity*Duration,a=Acceleration*(Duration*Duration);
            const Vector3 c3=Position*-10.f-v*6.f-a*1.5f;
            const Vector3 c4=Position*15.f+v*8.f+a*1.5f;
            const Vector3 c5=Position*-6.f-v*3.f-a*.5f;
            return (v+u*(a+u*(c3*3.f+u*(c4*4.f+u*c5*5.f))))/Duration;
        }
        Vector3 SampleAcceleration(float elapsed) const
        {
            if(!(Duration>1e-5f) || !std::isfinite(Duration) || !std::isfinite(elapsed) || elapsed>=Duration)
                return Vector3::Zero;
            const float u=std::clamp(elapsed/Duration,0.f,1.f);
            const Vector3 a=Acceleration*(Duration*Duration),v=Velocity*Duration;
            const Vector3 c3=Position*-10.f-v*6.f-a*1.5f;
            const Vector3 c4=Position*15.f+v*8.f+a*1.5f;
            const Vector3 c5=Position*-6.f-v*3.f-a*.5f;
            return (a+u*(c3*6.f+u*(c4*12.f+u*c5*20.f)))/(Duration*Duration);
        }
    };
    struct RotationPath
    {
        Quaternion Relative=Quaternion::Identity;
        Vector3 Unwrapped=Vector3::Zero;
    };
    inline Vector3 UnwrapRotation(Quaternion q,const Vector3& reference)
    {
        // A continuous quaternion still has a logarithm seam at a full turn.
        // Pick the equivalent 4*pi branch nearest the previous rotation log.
        // Near +/-identity keep its axis instead of amplifying float noise.
        const Vector3 xyz(q.x,q.y,q.z);
        Vector3 value=RotationVector(q,reference),axis;
        if(xyz.LengthSquared()<1e-10f && reference.LengthSquared()>DirectX::XM_PI*DirectX::XM_PI){
            axis=reference;axis.Normalize();
            value=axis*(2.f*std::atan2(xyz.Dot(axis),q.w));
        }else if(value.LengthSquared()>1e-10f){axis=value;axis.Normalize();}
        else if(reference.LengthSquared()>1e-10f){axis=reference;axis.Normalize();}
        else axis=Vector3::UnitX;
        const float period=2.f*DirectX::XM_2PI;
        return value+axis*(period*std::round((reference-value).Dot(axis)/period));
    }
    struct Pose
    {
        Vector3 Position=Vector3::Zero, Scale=Vector3::One;
        Quaternion Rotation=Quaternion::Identity;
    };

    struct QuinticPoseCorrection
    {
        QuinticCorrection Position, Rotation, Scale;

        Pose Apply(const Pose& incoming,float elapsed) const
        {
            if(elapsed>=Position.Duration)return incoming;
            Quaternion rotation=Multiply(FromRotationVector(Rotation.Sample(elapsed)),incoming.Rotation);
            rotation.Normalize();
            return {incoming.Position+Position.Sample(elapsed),
                incoming.Scale+Scale.Sample(elapsed),rotation};
        }

        static QuinticPoseCorrection Capture(const Pose& source,const Pose& previous,const Pose& older,
            const Pose& incoming,const Pose& target0,const Pose& target1,const Pose& target2,
            float sourceDt,float olderDt,float targetDt,float duration)
        {
            const bool validSource=std::isfinite(sourceDt) && sourceDt>1e-5f && sourceDt<=.1f;
            const bool validOlder=validSource && std::isfinite(olderDt) && olderDt>1e-5f && olderDt<=.1f;
            const bool validTarget=std::isfinite(targetDt) && targetDt>1e-5f && targetDt<=.02f;
            const auto logDifference=[](Quaternion a,Quaternion b){
                Quaternion q=Multiply(a,InverseUnit(b));q.Normalize();
                if(q.w<0)q=-q;
                return RotationVector(q);
            };
            const Vector3 sourcePositionV=validSource?(source.Position-previous.Position)/sourceDt:Vector3::Zero;
            const Vector3 olderPositionV=validOlder?(previous.Position-older.Position)/olderDt:sourcePositionV;
            const Vector3 sourceScaleV=validSource?(source.Scale-previous.Scale)/sourceDt:Vector3::Zero;
            const Vector3 olderScaleV=validOlder?(previous.Scale-older.Scale)/olderDt:sourceScaleV;
            const Vector3 sourceRotationV=validSource?logDifference(source.Rotation,previous.Rotation)/sourceDt:Vector3::Zero;
            const Vector3 olderRotationV=validOlder?logDifference(previous.Rotation,older.Rotation)/olderDt:sourceRotationV;
            const Vector3 targetPositionV=validTarget?(target1.Position-target0.Position)/targetDt:Vector3::Zero;
            const Vector3 targetScaleV=validTarget?(target1.Scale-target0.Scale)/targetDt:Vector3::Zero;
            const Vector3 targetRotationV=validTarget?logDifference(target1.Rotation,target0.Rotation)/targetDt:Vector3::Zero;
            const float accelerationDt=(sourceDt+olderDt)*.5f;
            const auto sourceAcceleration=[&](Vector3 current,Vector3 prior){
                return validOlder && accelerationDt>1e-5f?(current-prior)/accelerationDt:Vector3::Zero;
            };
            const Vector3 targetPositionA=validTarget?(target2.Position-target1.Position*2.f+target0.Position)/(targetDt*targetDt):Vector3::Zero;
            const Vector3 targetScaleA=validTarget?(target2.Scale-target1.Scale*2.f+target0.Scale)/(targetDt*targetDt):Vector3::Zero;
            const Vector3 targetRotationA=validTarget?
                (logDifference(target2.Rotation,target1.Rotation)/targetDt-targetRotationV)/targetDt:Vector3::Zero;
            const float span=(std::max)(duration,.04f);
            const float positionLimit=(std::max)(1.f,source.Position.Length()*.2f);
            const Vector3 relativeRotation=logDifference(source.Rotation,incoming.Rotation);
            QuinticPoseCorrection result;
            result.Position={source.Position-incoming.Position,
                Limit(sourcePositionV-targetPositionV,positionLimit/span),
                Limit(sourceAcceleration(sourcePositionV,olderPositionV)-targetPositionA,positionLimit/(span*span)),duration};
            result.Rotation={relativeRotation,
                Limit(sourceRotationV-targetRotationV,DirectX::XM_PI/span),
                Limit(sourceAcceleration(sourceRotationV,olderRotationV)-targetRotationA,DirectX::XM_PI/(span*span)),duration};
            result.Scale={source.Scale-incoming.Scale,
                Limit(sourceScaleV-targetScaleV,2.f/span),
                Limit(sourceAcceleration(sourceScaleV,olderScaleV)-targetScaleA,2.f/(span*span)),duration};
            return result;
        }
    };

    // Align the incoming clip once. Its joint motion is then evaluated at full
    // strength each frame while the fixed alignment fades out.
    struct IncomingOffset
    {
        Vector3 Position, Scale, Rotation;

        static IncomingOffset Between(const Pose& outgoing, const Pose& incoming)
        {
            Quaternion relative = Multiply(outgoing.Rotation, InverseUnit(incoming.Rotation));
            if (relative.w < 0.0f) relative = -relative;
            return {outgoing.Position - incoming.Position, outgoing.Scale - incoming.Scale,
                RotationVector(relative)};
        }

        Pose Apply(const Pose& incoming, float elapsed, float duration) const
        {
            if (!(duration > 1e-5f) || elapsed >= duration) return incoming;
            return ApplyWeighted(incoming, 1.0f - Weight(elapsed, duration));
        }

        Pose ApplyWeighted(const Pose& incoming, float weight) const
        {
            auto rotation = Multiply(FromRotationVector(Rotation * weight), incoming.Rotation);
            rotation.Normalize();
            return {incoming.Position + Position * weight, incoming.Scale + Scale * weight, rotation};
        }
    };
    inline Pose Evaluate(const Pose& source,const Pose& previous,const Pose& target,
        float historyDt,float elapsed,float duration,const RotationPath& previousPath,
        RotationPath& nextPath)
    {
        nextPath=previousPath;
        if(!(duration>1e-5f) || elapsed>=duration)return target;
        Pose predicted=source;
        const float prediction=PredictionTime(elapsed,duration);
        // Reject stale/invalid velocity samples (e.g. a paused editor or hitch).
        if(std::isfinite(historyDt) && historyDt>1e-5f && historyDt<=.1f){
            const float horizon=(std::max)(PredictionTime(duration,duration),1e-5f);
            const float positionLimit=(std::max)(1.f,source.Position.Length()*.2f);
            const Vector3 velocity=Limit((source.Position-previous.Position)/historyDt,positionLimit/horizon);
            predicted.Position+=velocity*prediction;
            Quaternion difference=Multiply(source.Rotation,InverseUnit(previous.Rotation));
            if(difference.w<0)difference=-difference;
            const Vector3 omega=Limit(RotationVector(difference)/historyDt,.35f/horizon);
            predicted.Rotation=Multiply(FromRotationVector(omega*prediction),source.Rotation);
            predicted.Rotation.Normalize();
        }
        Quaternion path=Multiply(target.Rotation,InverseUnit(predicted.Rotation));path.Normalize();
        if(path.Dot(previousPath.Relative)<0)path=-path;
        nextPath.Relative=path;
        nextPath.Unwrapped=UnwrapRotation(path,previousPath.Unwrapped);
        const float alpha=Weight(elapsed,duration);
        Pose result;
        result.Position=Vector3::Lerp(predicted.Position,target.Position,alpha);
        result.Scale=Vector3::Lerp(source.Scale,target.Scale,alpha);
        result.Rotation=Multiply(FromRotationVector(nextPath.Unwrapped*alpha),predicted.Rotation);
        result.Rotation.Normalize();return result;
    }
}
