#pragma once
#include <SimpleMath.h>
#include <algorithm>
#include <cmath>

// Shared by the camera clearance and stage visibility queries. No actor collider
// or AI line-of-sight data is modified when a wall becomes transparent.
namespace CameraVisibility {
using DirectX::SimpleMath::Vector3;
inline constexpr float NearPlane = .1f;
inline constexpr float WideFovDegrees = 76.0f;

class ViewFrustum
{
public:
    ViewFrustum(const Vector3& eye, Vector3 direction, float verticalFov, float aspect)
        : m_Eye(eye)
    {
        direction.Normalize();
        m_Forward = direction;
        m_Right = Vector3::UnitY.Cross(direction);
        m_Right.Normalize();
        m_Up = direction.Cross(m_Right);
        m_HeightSlope = std::tan(verticalFov * .5f);
        m_WidthSlope = m_HeightSlope * aspect;
        m_HeightPadding = std::sqrt(1.0f + m_HeightSlope * m_HeightSlope);
        m_WidthPadding = std::sqrt(1.0f + m_WidthSlope * m_WidthSlope);
    }

    const Vector3& GetEye() const { return m_Eye; }

    bool IntersectsSphere(const Vector3& center, float radius) const
    {
        const Vector3 offset = center - m_Eye;
        const float depth = offset.Dot(m_Forward);
        return depth + radius >= NearPlane &&
            std::abs(offset.Dot(m_Right)) <= depth * m_WidthSlope + radius * m_WidthPadding &&
            std::abs(offset.Dot(m_Up)) <= depth * m_HeightSlope + radius * m_HeightPadding;
    }

private:
    Vector3 m_Eye, m_Forward, m_Right, m_Up;
    float m_HeightSlope, m_WidthSlope, m_HeightPadding, m_WidthPadding;
};

inline float NearPlaneClearance(float aspectRatio) {
    const float halfHeight = std::tan(DirectX::XMConvertToRadians(WideFovDegrees * .5f));
    return NearPlane * std::sqrt(1.0f + halfHeight * halfHeight * (1.0f + aspectRatio * aspectRatio));
}

inline float RecoverBoom(float current, float available, float recoveryStep) {
    return std::clamp(current + (std::max)(0.0f, recoveryStep), 0.0f, available);
}

inline float Safe(float v,float fallback,float lo,float hi) {
    return std::clamp(std::isfinite(v)?v:fallback,lo,hi);
}
inline bool UseWallPassThrough(float collision, float passThrough, float fade, float opacity) {
	return collision >= .5f && passThrough >= .5f && fade >= .5f && Safe(opacity, 1.f, 0.f, 1.f) < .999f;
}
inline bool Contains(const Vector3& point, const Vector3& minimum, const Vector3& maximum) {
    return point.x >= minimum.x && point.x <= maximum.x &&
        point.y >= minimum.y && point.y <= maximum.y &&
        point.z >= minimum.z && point.z <= maximum.z;
}
inline bool SegmentEntry(const Vector3& start,const Vector3& end,
    const Vector3& minimum,const Vector3& maximum,float radius,float& fraction) {
    const Vector3 r((std::max)(0.f,radius)),lo=minimum-r,hi=maximum+r,d=end-start;
    float enter=0,exit=1;
    for(int axis=0;axis<3;++axis) {
        const float p=(&start.x)[axis],v=(&d.x)[axis];
        if(std::abs(v)<1e-7f){if(p<(&lo.x)[axis]||p>(&hi.x)[axis])return false;continue;}
        float a=((&lo.x)[axis]-p)/v,b=((&hi.x)[axis]-p)/v;
        if(a>b)std::swap(a,b);enter=(std::max)(enter,a);exit=(std::min)(exit,b);
        if(enter>exit)return false;
    }
    fraction=enter;return true;
}
inline float ApproachOpacity(float current,float target,float dt,float inSeconds,float outSeconds) {
    current=Safe(current,1,0,1);target=Safe(target,1,0,1);dt=Safe(dt,0,0,.1f);
    const float duration=target<current?inSeconds:outSeconds;
    const float step=dt/Safe(duration,.15f,.01f,2.f);
    return current<target?(std::min)(target,current+step):(std::max)(target,current-step);
}
}
