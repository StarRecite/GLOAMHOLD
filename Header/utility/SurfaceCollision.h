#pragma once
#include <SimpleMath.h>
#include <algorithm>
#include <array>
#include <numeric>
#include <string>
#include <vector>

// Surface queries owned by FieldGround. Faces come from its transformed render
// geometry; actor movement continues to use the existing movement colliders.
namespace SurfaceCollision {
using DirectX::SimpleMath::Vector2;
using DirectX::SimpleMath::Vector3;
struct Face {
    std::array<Vector3,4> Corners; // perimeter order
    Vector3 Normal, Min, Max;
    std::string ObjectId;
    std::array<Vector3,4> EdgeNormals{};
    bool CameraPassThrough = false;
    bool Active = true;
    int MaterialKind = -1;
    std::array<Vector2,4> TextureUV{};
    Vector2 SurfaceUV(const Vector3& point)const {
        const Vector3 u=Corners[1]-Corners[0],v=Corners[3]-Corners[0],p=point-Corners[0];
        const float uu=u.Dot(u),vv=v.Dot(v),uv=u.Dot(v),det=uu*vv-uv*uv;
        if(std::abs(det)<1e-10f)return TextureUV[0];
        const float a=(p.Dot(u)*vv-p.Dot(v)*uv)/det,b=(p.Dot(v)*uu-p.Dot(u)*uv)/det;
        return TextureUV[0]+(TextureUV[1]-TextureUV[0])*a+(TextureUV[3]-TextureUV[0])*b;
    }
};
struct Hit { float Fraction=1; Vector3 Position{}, Normal{}; int FaceIndex=-1; };
struct Vertex { Vector3 Position; Vector2 UV; };
struct Polygon { std::array<Vertex,12> Vertices{}; int Count=0; };
inline bool SegmentBounds(const Vector3& a,const Vector3& b,const Vector3& lo,const Vector3& hi) {
    float enter=0,exit=1; const Vector3 d=b-a;
    for(int k=0;k<3;++k) {
        const float p=(&a.x)[k],v=(&d.x)[k],mn=(&lo.x)[k],mx=(&hi.x)[k];
        if(std::fabs(v)<1e-8f){if(p<mn||p>mx)return false;continue;}
        float t=(mn-p)/v,u=(mx-p)/v;if(t>u)std::swap(t,u);
        enter=(std::max)(enter,t);exit=(std::min)(exit,u);if(enter>exit)return false;
    }
    return true;
}
inline Vector3 Inward(const Face& face,int edge) {
    const Vector3 a=face.Corners[edge],b=face.Corners[(edge+1)%4];
    Vector3 n=face.Normal.Cross(b-a);n.Normalize();
    const Vector3 center=(face.Corners[0]+face.Corners[1]+face.Corners[2]+face.Corners[3])*.25f;
    return (center-a).Dot(n)<0?-n:n;
}
inline bool Inside(const Face& f,const Vector3& p) {
    for(int i=0;i<4;++i)if((p-f.Corners[i]).Dot(f.EdgeNormals[i])<-.0001f)return false;
    return true;
}
// Clip a stain to exactly the struck convex face. UV is interpolated at edges,
// avoiding a floating quad across box edges/stair risers. No depth-screen proxy.
inline Polygon Clip(const Face& f,Polygon poly) {
    for(int edge=0;edge<4 && poly.Count;++edge) {
        Polygon out;const Vector3 n=f.EdgeNormals[edge],origin=f.Corners[edge];
        auto previous=poly.Vertices[poly.Count-1];float pd=(previous.Position-origin).Dot(n);
        for(int i=0;i<poly.Count;++i) {
            auto current=poly.Vertices[i];float cd=(current.Position-origin).Dot(n);
            if((pd>=0)!=(cd>=0)) {
                const float t=pd/(pd-cd);
                out.Vertices[out.Count++]={Vector3::Lerp(previous.Position,current.Position,t),Vector2::Lerp(previous.UV,current.UV,t)};
            }
            if(cd>=0)out.Vertices[out.Count++]=current;
            previous=current;pd=cd;
        }
        poly=out;
    }
    return poly;
}
class World {
    struct Node {Vector3 Min,Max;int Left=-1,Right=-1,Begin=0,End=0;};
    std::vector<Face> m_Faces;
    std::vector<int> m_Order;
    std::vector<Node> m_Nodes;
    int BuildNode(int begin,int end) {
        Node node;node.Begin=begin;node.End=end;node.Min=Vector3(1e30f);node.Max=Vector3(-1e30f);
        for(int i=begin;i<end;++i){auto&f=m_Faces[m_Order[i]];node.Min=Vector3::Min(node.Min,f.Min);node.Max=Vector3::Max(node.Max,f.Max);}
        const int index=static_cast<int>(m_Nodes.size());m_Nodes.push_back(node);
        if(end-begin>6) {
            const Vector3 size=node.Max-node.Min;const int axis=size.x>size.y?(size.x>size.z?0:2):(size.y>size.z?1:2);
            const int middle=(begin+end)/2;
            std::nth_element(m_Order.begin()+begin,m_Order.begin()+middle,m_Order.begin()+end,[&](int a,int b){return (&m_Faces[a].Min.x)[axis]+(&m_Faces[a].Max.x)[axis]<(&m_Faces[b].Min.x)[axis]+(&m_Faces[b].Max.x)[axis];});
            const int left=BuildNode(begin,middle),right=BuildNode(middle,end);
            m_Nodes[index].Left=left;m_Nodes[index].Right=right;
        }
        return index;
    }
    void QueryNode(int index,const Vector3&a,const Vector3&b,float radius,Hit&hit,unsigned& tests,bool verticalOnly,bool skipFadeableWalls) const {
        const auto& node=m_Nodes[index];const Vector3 r(radius);
        if(!SegmentBounds(a,b,node.Min-r,node.Max+r))return;
        if(node.Left>=0){QueryNode(node.Left,a,b,radius,hit,tests,verticalOnly,skipFadeableWalls);QueryNode(node.Right,a,b,radius,hit,tests,verticalOnly,skipFadeableWalls);return;}
        for(int j=node.Begin;j<node.End;++j) {
            const int fi=m_Order[j];const auto&f=m_Faces[fi];++tests;
            if(!f.Active || (skipFadeableWalls && f.CameraPassThrough))continue;
            if(verticalOnly && std::abs(f.Normal.y)>.6f)continue;
            const float d0=(a-f.Corners[0]).Dot(f.Normal),d1=(b-f.Corners[0]).Dot(f.Normal);
            // Only the exterior side receives a stain. A small radius detects
            // contact before the visible drop center goes inside a wall.
            if(d0<-.0001f || d1>=d0 || d1>radius)continue;
            const float t=std::clamp((d0-radius)/(d0-d1),0.f,1.f);if(t>hit.Fraction)continue;
            Vector3 p=Vector3::Lerp(a,b,t);p-=f.Normal*(p-f.Corners[0]).Dot(f.Normal);
            if(!Inside(f,p))continue;
            hit={t,p,f.Normal,fi};
        }
    }
public:
    void Clear(){m_Faces.clear();m_Order.clear();m_Nodes.clear();}
    void Add(const std::array<Vector3,4>& corners,const Vector3& outward,const std::string& id,bool cameraPassThrough=false,
        int materialKind=-1,const std::array<Vector2,4>& textureUV={}) {
        Face f{corners,outward,Vector3(1e30f),Vector3(-1e30f),id};f.Normal.Normalize();
        f.CameraPassThrough=cameraPassThrough;
        f.MaterialKind=materialKind;f.TextureUV=textureUV;
        for(auto&p:corners){f.Min=Vector3::Min(f.Min,p);f.Max=Vector3::Max(f.Max,p);}
        // Geometry is static between editor revisions; do not normalize edges per drop.
        for(int i=0;i<4;++i)f.EdgeNormals[i]=Inward(f,i);
        m_Faces.push_back(std::move(f));
    }
    void Build(){m_Order.resize(m_Faces.size());std::iota(m_Order.begin(),m_Order.end(),0);m_Nodes.clear();if(!m_Order.empty())BuildNode(0,static_cast<int>(m_Order.size()));}
    bool Sweep(const Vector3&a,const Vector3&b,float radius,Hit& hit,unsigned& tests,bool verticalOnly=false,bool skipFadeableWalls=false)const {
        hit={};if(!m_Nodes.empty())QueryNode(0,a,b,(std::max)(0.f,radius),hit,tests,verticalOnly,skipFadeableWalls);return hit.FaceIndex>=0;
    }
    const Face& GetFace(int i)const{return m_Faces[i];}
    void SetActive(size_t first,size_t count,bool active){for(size_t i=first;i<(std::min)(first+count,m_Faces.size());++i)m_Faces[i].Active=active;}
    size_t Size()const{return m_Faces.size();}
};
}
