#pragma once
#include "Texture.h"
#include "Renderer.h"
#include "PbrTuning.h"
#include <array>

// GPU copies are shared by stone and attached blood. Upload only at stage load.
namespace StageSurface {
inline constexpr const char* Names[]{"Wall","Floor","Ceiling"};
inline std::array<Texture,3> Normals;
inline std::string NormalPath(size_t i){const std::string name=Names[i];return "assets/Generated/Environment/"+name+"/"+name+"_Normal.png";}
inline void Load(){for(size_t i=0;i<Normals.size();++i)if(!Normals[i].GetShaderResourceView())Normals[i].Load(NormalPath(i),true);}
inline void Clear(){for(auto& map:Normals)map=Texture{};}
inline float NormalStrength(PbrTuning::Surface surface){
    const auto& scene=PbrTuning::Scene();
    if(scene.Options.x<.5f || scene.Lighting.w<.5f)return 0.f;
    const auto values=PbrTuning::Resolve(PbrTuning::StageMaterial(surface)).Values;
    return values.Maps.y>.5f?values.Shape.w:0.f;
}
inline void Bind(PbrTuning::Surface surface){auto* view=NormalStrength(surface)>0.f?Normals[static_cast<size_t>(surface)].GetShaderResourceView():nullptr;Renderer::GetDeviceContext()->PSSetShaderResources(3,1,&view);}
inline void BindBlood(){std::array<ID3D11ShaderResourceView*,3> views{};for(size_t i=0;i<3;++i)if(NormalStrength(static_cast<PbrTuning::Surface>(i))>0.f)views[i]=Normals[i].GetShaderResourceView();Renderer::GetDeviceContext()->PSSetShaderResources(18,3,views.data());}
}
