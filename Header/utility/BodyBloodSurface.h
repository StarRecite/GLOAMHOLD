#pragma once
#include "SurfaceCollision.h"
#include <atomic>
#include <map>
#include <cstdint>

// Topology stays in model space. Queries and decals reuse the exact CPU-skinned
// draw vertices; this class never evaluates bones or writes a shared texture.
namespace BodyBlood {
using DirectX::SimpleMath::Vector2;
using DirectX::SimpleMath::Vector3;
using DirectX::SimpleMath::Matrix;
inline std::atomic_uint64_t NextInstance{1};
constexpr int MarkCapacity=24, VerticesPerMark=1536, ReceiverCapacity=16;
struct Hit {
    float Fraction=1;
    Vector3 Position{},Normal{},Barycentric{};
    uint64_t Receiver=0;
    int Triangle=-1;
};
struct Triangle {std::array<unsigned,3> Index; unsigned Material=0;};
struct Anchor {int Triangle=0; Vector3 Barycentric{}; Vector2 UV{};};
struct Mark {
    std::array<Anchor,VerticesPerMark> Vertices{};
    Anchor Center;
    float Age=0,Life=0,Opacity=0,Size=0;
    int Count=0,Variant=0;
};
inline Vector3 Unit(Vector3 v,Vector3 fallback=Vector3::UnitY) {
    if(v.LengthSquared()<1e-14f)return fallback;
    v.Normalize();return v;
}
class Surface {
    struct Node {Vector3 Min,Max; int Left=-1,Right=-1,Begin=0,End=0;};
    std::vector<Triangle> m_Triangles;
    std::vector<std::array<int,3>> m_Neighbors;
    std::vector<Node> m_Nodes;
    std::vector<int> m_Order;
    uint64_t m_Revision=~uint64_t(0),m_Instance=NextInstance.fetch_add(1);
    unsigned m_Cursor=0;
    template<class V> void Bounds(Node& n,const std::vector<V>& pose) {
        n.Min=Vector3(1e30f);n.Max=Vector3(-1e30f);
        for(int i=n.Begin;i<n.End;++i)for(unsigned v:m_Triangles[m_Order[i]].Index) {
            n.Min=Vector3::Min(n.Min,pose[v].position);n.Max=Vector3::Max(n.Max,pose[v].position);
        }
    }
    template<class V> int BuildNode(int begin,int end,const std::vector<V>& pose) {
        Node node;node.Begin=begin;node.End=end;Bounds(node,pose);
        const int index=static_cast<int>(m_Nodes.size());m_Nodes.push_back(node);
        if(end-begin>8) {
            const Vector3 d=node.Max-node.Min;
            const int axis=d.x>d.y?(d.x>d.z?0:2):(d.y>d.z?1:2),middle=(begin+end)/2;
            auto center=[&](int t){float v=0;for(auto i:m_Triangles[t].Index)v+=(&pose[i].position.x)[axis];return v;};
            std::nth_element(m_Order.begin()+begin,m_Order.begin()+middle,m_Order.begin()+end,
                [&](int a,int b){return center(a)<center(b);});
            const int left=BuildNode(begin,middle,pose),right=BuildNode(middle,end,pose);
            m_Nodes[index].Left=left;m_Nodes[index].Right=right;
        }
        return index;
    }
    template<class V> void Refit(int index,const std::vector<V>& pose) {
        auto& n=m_Nodes[index];
        if(n.Left<0){Bounds(n,pose);return;}
        Refit(n.Left,pose);Refit(n.Right,pose);
        n.Min=Vector3::Min(m_Nodes[n.Left].Min,m_Nodes[n.Right].Min);
        n.Max=Vector3::Max(m_Nodes[n.Left].Max,m_Nodes[n.Right].Max);
    }
    template<class V> Vector3 Normal(int t,const std::vector<V>& pose)const {
        const auto& i=m_Triangles[t].Index;
        Vector3 n=(pose[i[1]].position-pose[i[0]].position).Cross(pose[i[2]].position-pose[i[0]].position);
        if(n.Dot(pose[i[0]].normal+pose[i[1]].normal+pose[i[2]].normal)<0)n=-n;
        return Unit(n);
    }
    template<class V> void Query(int index,const Vector3&a,const Vector3&b,float radius,
        const std::vector<V>&pose,Hit& hit,unsigned& tests)const {
        const auto& node=m_Nodes[index];
        if(!SurfaceCollision::SegmentBounds(a,Vector3::Lerp(a,b,hit.Fraction),node.Min-Vector3(radius),node.Max+Vector3(radius)))return;
        if(node.Left>=0){Query(node.Left,a,b,radius,pose,hit,tests);Query(node.Right,a,b,radius,pose,hit,tests);return;}
        for(int j=node.Begin;j<node.End;++j) {
            ++tests;const int t=m_Order[j];const auto& i=m_Triangles[t].Index;
            const Vector3 p0=pose[i[0]].position,e0=pose[i[1]].position-p0,e1=pose[i[2]].position-p0;
            const Vector3 n=Normal(t,pose);
            const float d0=(a-p0).Dot(n),d1=(b-p0).Dot(n);
            if(d0<-.00001f||d1>=d0||d1>radius)continue;
            const float fraction=std::clamp((d0-radius)/(d0-d1),0.f,1.f);
            if(fraction>=hit.Fraction)continue;
            Vector3 p=Vector3::Lerp(a,b,fraction);p-=n*(p-p0).Dot(n);
            const Vector3 v=p-p0;const float aa=e0.Dot(e0),ab=e0.Dot(e1),bb=e1.Dot(e1),denom=aa*bb-ab*ab;
            if(denom<1e-18f)continue;
            const float u=(v.Dot(e0)*bb-v.Dot(e1)*ab)/denom,w=(v.Dot(e1)*aa-v.Dot(e0)*ab)/denom;
            if(u<-.0001f||w<-.0001f||u+w>1.0001f)continue;
            hit={fraction,p,n,Vector3(1-u-w,u,w),m_Instance,t};
        }
    }
public:
    // Allocated once. Keeping this pool off the stack also permits local mesh
    // objects in tools; its size never grows during play.
    std::vector<Mark> Marks=std::vector<Mark>(MarkCapacity);
    unsigned Refits=0,ClippedMarks=0,RejectedMarks=0;
    bool Initialized()const{return !m_Triangles.empty();}
    uint64_t Instance()const{return m_Instance;}
    size_t TriangleCount()const{return m_Triangles.size();}
    size_t MemoryBytes()const{return sizeof(*this)+Marks.capacity()*sizeof(Mark)+m_Triangles.capacity()*sizeof(Triangle)+m_Neighbors.capacity()*sizeof(std::array<int,3>)+m_Nodes.capacity()*sizeof(Node)+m_Order.capacity()*sizeof(int);}
    const Triangle& GetTriangle(int t)const{return m_Triangles.at(t);}
    void ClearMarks(){for(auto&m:Marks){m.Life=0;m.Count=0;}m_Cursor=0;}
    void Reset(){ClearMarks();m_Triangles.clear();m_Neighbors.clear();m_Nodes.clear();m_Order.clear();m_Revision=~uint64_t(0);m_Instance=NextInstance.fetch_add(1);Refits=ClippedMarks=RejectedMarks=0;}
    template<class V> void Init(std::vector<Triangle> triangles,const std::vector<unsigned>& weld,const std::vector<V>& pose) {
        Reset();m_Triangles=std::move(triangles);m_Neighbors.resize(m_Triangles.size(),{-1,-1,-1});
        // Welding only identical bind positions AND skin weights joins UV seams,
        // not neighboring arms/torso or disconnected layers of armor.
        std::map<std::pair<unsigned,unsigned>,std::pair<int,int>> edges;
        for(int t=0;t<static_cast<int>(m_Triangles.size());++t)for(int e=0;e<3;++e) {
            unsigned a=weld[m_Triangles[t].Index[e]],b=weld[m_Triangles[t].Index[(e+1)%3]];
            if(a>b)std::swap(a,b);auto result=edges.emplace(std::make_pair(a,b),std::make_pair(t,e));
            if(!result.second){auto [other,edge]=result.first->second;
                if(m_Neighbors[other][edge]<0){m_Neighbors[t][e]=other;m_Neighbors[other][edge]=t;}}
        }
        m_Order.resize(m_Triangles.size());std::iota(m_Order.begin(),m_Order.end(),0);
        if(!m_Order.empty())BuildNode(0,static_cast<int>(m_Order.size()),pose);
    }
    template<class V> void Sync(uint64_t revision,const std::vector<V>& pose) {
        if(m_Revision==revision||m_Nodes.empty())return;
        Refit(0,pose);m_Revision=revision;++Refits;
    }
    template<class V> Vector3 Point(const Anchor&a,const std::vector<V>&pose)const {
        const auto&i=m_Triangles[a.Triangle].Index;
        return pose[i[0]].position*a.Barycentric.x+pose[i[1]].position*a.Barycentric.y+pose[i[2]].position*a.Barycentric.z;
    }
    template<class V> bool Sweep(const Vector3&a,const Vector3&b,float radius,const Matrix& world,
        const std::vector<V>&pose,Hit& hit,unsigned& tests)const {
        if(m_Nodes.empty())return false;
        const Matrix inv=world.Invert();const float scale=Vector3::TransformNormal(Vector3::UnitX,world).Length();
        if(scale<.000001f)return false;
        const float previousFraction=hit.Fraction;
        Query(0,Vector3::Transform(a,inv),Vector3::Transform(b,inv),radius/scale,pose,hit,tests);
        if(hit.Fraction>=previousFraction)return false;
        hit.Position=Vector3::Transform(hit.Position,world);hit.Normal=Unit(Vector3::TransformNormal(hit.Normal,world));return true;
    }
    template<class V> bool Stamp(const Hit& hit,const Matrix&world,const std::vector<V>&pose,float size,float opacity,float life) {
        if(hit.Receiver!=m_Instance||hit.Triangle<0||opacity<=0)return false;
        size=std::clamp(size,.04f,.8f);
        for(auto&m:Marks)if(m.Life>0&&(Vector3::Transform(Point(m.Center,pose),world)-hit.Position).LengthSquared()<size*size*.16f)return false;
        Mark& mark=Marks[m_Cursor%MarkCapacity];mark.Count=0;mark.Life=0;
        mark.Center={hit.Triangle,hit.Barycentric,{}};mark.Size=size;mark.Variant=m_Cursor%4;
        const Vector3 n=hit.Normal,u=Unit(n.Cross(std::fabs(n.y)>.9f?Vector3::UnitX:Vector3::UnitY)),v=n.Cross(u);
        struct ClipVertex {Vector3 P,Bary;Vector2 UV;};
        std::array<int,768> queue{};int head=0,tail=1;queue[0]=hit.Triangle;
        bool limited=false;
        while(head<tail) {
            const int t=queue[head++];const auto&idx=m_Triangles[t].Index;
            if(Unit(Vector3::TransformNormal(Normal(t,pose),world)).Dot(n)<.35f)continue;
            std::array<ClipVertex,12> poly{},out{};int count=3;
            for(int k=0;k<3;++k) {
                const Vector3 p=Vector3::Transform(pose[idx[k]].position,world),d=p-hit.Position;
                poly[k]={p,Vector3(k==0?1.f:0.f,k==1?1.f:0.f,k==2?1.f:0.f),Vector2(d.Dot(u)/(2*size)+.5f,d.Dot(v)/(2*size)+.5f)};
            }
            const Vector3 axes[]{u,-u,v,-v,n,-n};
            for(int plane=0;plane<6&&count;++plane) {
                const float extent=plane<4?size:size*.45f;
                int result=0;auto prev=poly[count-1];float pd=extent-(prev.P-hit.Position).Dot(axes[plane]);
                for(int k=0;k<count;++k) {
                    auto cur=poly[k];const float cd=extent-(cur.P-hit.Position).Dot(axes[plane]);
                    if((pd>=0)!=(cd>=0)) {const float f=pd/(pd-cd);out[result++]={Vector3::Lerp(prev.P,cur.P,f),Vector3::Lerp(prev.Bary,cur.Bary,f),Vector2::Lerp(prev.UV,cur.UV,f)};}
                    if(cd>=0)out[result++]=cur;prev=cur;pd=cd;
                }
                poly=out;count=result;
            }
            if(count<3)continue;
            if(mark.Count+(count-2)*3>VerticesPerMark){limited=true;break;}
            for(int k=1;k<count-1;++k)for(int j:{0,k,k+1})mark.Vertices[mark.Count++]={t,poly[j].Bary,poly[j].UV};
            for(int neighbor:m_Neighbors[t])if(neighbor>=0&&std::find(queue.begin(),queue.begin()+tail,neighbor)==queue.begin()+tail) {
                if(tail==static_cast<int>(queue.size())){limited=true;continue;}queue[tail++]=neighbor;
            }
        }
        if(mark.Count==0){++RejectedMarks;return false;}
        if(limited)++ClippedMarks;
        mark.Age=0;mark.Life=std::clamp(life,.2f,90.f);mark.Opacity=std::clamp(opacity,0.f,.9f);++m_Cursor;return true;
    }
    void Update(float dt){for(auto&m:Marks)if(m.Life>0){m.Age+=(std::max)(0.f,dt);if(m.Age>=m.Life)m.Life=0;}}
    int Count()const{return static_cast<int>(std::count_if(Marks.begin(),Marks.end(),[](const Mark&m){return m.Life>0;}));}
    template<class V,class Emit> void DrawVertices(const Matrix&world,const std::vector<V>&pose,Emit emit)const {
        for(const auto&m:Marks)if(m.Life>0) {
            const float alpha=m.Opacity*(1-std::clamp((m.Age/m.Life-.75f)/.25f,0.f,1.f));
            for(int k=0;k<m.Count;++k) {
                const auto&a=m.Vertices[k];const auto&i=m_Triangles[a.Triangle].Index;
                const Vector3 normal=Unit(Vector3::TransformNormal(pose[i[0]].normal*a.Barycentric.x+pose[i[1]].normal*a.Barycentric.y+pose[i[2]].normal*a.Barycentric.z,world));
                emit(Vector3::Transform(Point(a,pose),world)+normal*.003f,normal,a.UV+Vector2(static_cast<float>(m.Variant),0),alpha,.85f);
            }
        }
    }
};
}
