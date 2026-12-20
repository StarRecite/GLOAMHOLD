#pragma once
#include <SimpleMath.h>
#include <algorithm>
#include <cmath>

// Row-vector transforms, matching CpuSkinnedMesh's offset * base * parent.
namespace PoseGizmoMath
{
    using namespace DirectX::SimpleMath;
    struct Ray { Vector3 Origin{}, Direction=Vector3::UnitZ; };
    inline Vector3 ScreenPan(const Matrix& view,float distance,float fovY,float viewportHeight,const Vector2& pixels)
    {
        if(!std::isfinite(distance) || !std::isfinite(viewportHeight) || distance<=0 || viewportHeight<=0 ||
            !std::isfinite(pixels.x) || !std::isfinite(pixels.y))return Vector3::Zero;
        const float unitsPerPixel=2.f*distance*std::tan(fovY*.5f)/viewportHeight;
        // Move the camera opposite to screen X and along screen Y so the
        // displayed model follows the pointer, independently of orbit angle.
        return Vector3::TransformNormal(Vector3(-pixels.x,pixels.y,0),view.Invert())*unitsPerPixel;
    }
    inline bool Rotation(const Matrix& value,Matrix& result)
    {
        Vector3 scale,position;Quaternion rotation;
        Matrix decomposed=value;
        if(!decomposed.Decompose(scale,rotation,position) || !std::isfinite(rotation.LengthSquared()) || rotation.LengthSquared()<1e-10f)return false;
        rotation.Normalize();result=Matrix::CreateFromQuaternion(rotation);return true;
    }
    inline bool WorldRotationOffset(const Quaternion& originalOffset,const Matrix& nodeModel,
        const Matrix& parentModel,const Matrix& modelWorld,const Matrix& worldDelta,Quaternion& result)
    {
        Matrix node,parent;
        if(!Rotation(nodeModel*modelWorld,node) || !Rotation(parentModel*modelWorld,parent))return false;
        const Matrix local=node*parent.Transpose();
        const Matrix baseline=Matrix::CreateFromQuaternion(originalOffset).Transpose()*local;
        result=Quaternion::CreateFromRotationMatrix(node*worldDelta*parent.Transpose()*baseline.Transpose());
        if(!std::isfinite(result.LengthSquared()) || result.LengthSquared()<1e-10f)return false;
        result.Normalize();return true;
    }
    inline Quaternion FromTo(Vector3 from,Vector3 to)
    {
        if(from.LengthSquared()<1e-10f || to.LengthSquared()<1e-10f)return Quaternion::Identity;
        from.Normalize();to.Normalize();const float dot=std::clamp(from.Dot(to),-1.f,1.f);
        if(dot>.999999f)return Quaternion::Identity;
        Vector3 axis=from.Cross(to);
        if(dot<-.999999f){axis=from.Cross(std::abs(from.x)<.8f?Vector3::UnitX:Vector3::UnitY);axis.Normalize();return Quaternion::CreateFromAxisAngle(axis,DirectX::XM_PI);}
        Quaternion q(axis.x,axis.y,axis.z,1.f+dot);q.Normalize();return q;
    }
    inline bool Plane(const Ray& ray,const Vector3& center,const Vector3& normal,Vector3& point)
    {
        const float d=ray.Direction.Dot(normal);if(std::abs(d)<.0001f)return false;
        const float t=(center-ray.Origin).Dot(normal)/d;
        if(!std::isfinite(t) || t<0)return false;point=ray.Origin+ray.Direction*t;return true;
    }
    inline bool Sphere(const Ray& ray,const Vector3& center,float radius,Vector3& direction,bool clampOutside=false,bool farSide=false)
    {
        if(!std::isfinite(radius) || radius<=.00001f)return false;
        const Vector3 v=ray.Origin-center;const float b=v.Dot(ray.Direction),c=v.LengthSquared()-radius*radius;
        float disc=b*b-c;
        if(disc<0){if(!clampOutside)return false;const float t=(std::max)(0.f,-b);direction=ray.Origin+ray.Direction*t-center;}
        else{
            const float root=std::sqrt(disc);
            float t=farSide?-b+root:-b-root;
            if(t<0)t=-b+root;
            if(t<0)return false;
            direction=ray.Origin+ray.Direction*t-center;
        }
        if(direction.LengthSquared()<1e-10f)return false;direction.Normalize();return true;
    }
    inline float SegmentDistance(const Vector2& p,const Vector2& a,const Vector2& b)
    {
        const Vector2 delta=b-a;const float length=delta.LengthSquared();
        return Vector2::Distance(p,a+delta*(length>1e-8f?std::clamp((p-a).Dot(delta)/length,0.f,1.f):0.f));
    }
    inline float SignedAngle(Vector3 from,Vector3 to,const Vector3& axis)
    {from.Normalize();to.Normalize();return std::atan2(axis.Dot(from.Cross(to)),std::clamp(from.Dot(to),-1.f,1.f));}
}
