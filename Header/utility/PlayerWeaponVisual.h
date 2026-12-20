#pragma once
#include "CpuSkinnedMesh.h"
#include "GameTuning.h"
#include "Material.h"
#include "MeshRenderer.h"
#include "PlayerWeaponAttachment.h"
#include "Shader.h"
#include "StaticMesh.h"
#include <exception>
#include <cmath>
#include <iostream>

// Independent preview resources; socket transforms are shared with gameplay.
// Both Hunter rigs own a skinned sword; use SetEmbeddedWeaponVisible on their meshes.
class PlayerWeaponVisual
{
public:
    bool Load(int model)
    {
        Reset();
        if (model != 0) return true;
        try
        {
            StaticMesh mesh;
            mesh.Load("assets/model/Weapons/HunterSword/HunterSword_GripFit.fbx", "assets/model/Weapons/HunterSword");
            m_Subsets = mesh.GetSubsets();
            if (m_Subsets.empty()) return false;
            // Existing equipment uses +Y as the rigid blade axis; its origin is
            // the grip socket. Measure the actual farthest blade end, not a scale guess.
            m_TipLocal=DirectX::SimpleMath::Vector3::Zero;
            for(const auto& vertex:mesh.GetVertices())
                if(vertex.position.y>m_TipLocal.y)m_TipLocal=DirectX::SimpleMath::Vector3(0,vertex.position.y,0);
            m_Renderer.Init(mesh);
            m_Shader.Create("Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl");
            m_Textures = mesh.GetTextures();
            for (size_t i = 0; i < mesh.GetMaterials().size(); ++i)
            {
                auto material = std::make_unique<Material>();
                material->Create(mesh.GetMaterials()[i], mesh.GetPbrMaterial(i));
                m_Materials.emplace_back(std::move(material));
            }
            m_Loaded = true;
            return true;
        }
        catch (const std::exception& error)
        {
            std::cout << "[PlayerWeaponPreview] " << error.what() << '\n';
            Reset();
            return false;
        }
    }

    void Reset()
    {
        m_Loaded = false;
        m_Subsets.clear();
        m_Materials.clear();
        m_Textures.clear();
        m_Renderer = MeshRenderer{};
        m_Shader = Shader{};
    }

    bool IsLoaded() const { return m_Loaded; }

    bool GetGripAndTip(const CpuSkinnedMesh& mesh,const DirectX::SimpleMath::Matrix& modelWorld,
        DirectX::SimpleMath::Vector3& grip,DirectX::SimpleMath::Vector3& tip) const
    {
        using namespace DirectX::SimpleMath;
        if(!m_Loaded || m_TipLocal.LengthSquared()<1e-8f)return false;
        Matrix hand;if(!mesh.GetRenderedBoneModelTransform("mixamorig:RightHand",hand))return false;
        const Matrix world=PlayerWeaponAttachment::PaladinHunterSword()*hand*modelWorld;
        grip=Vector3::Transform(Vector3::Zero,world);tip=Vector3::Transform(m_TipLocal,world);
        return std::isfinite(Vector3::DistanceSquared(grip,tip)) && Vector3::DistanceSquared(grip,tip)>1e-8f;
    }

    void ConfigureGrip(CpuSkinnedMesh& mesh) const
    {
        const bool paladinGrip = m_Loaded;
        mesh.SetRightHandWeaponGrip(paladinGrip);
        mesh.SetWeaponCarryPoseEnabled(paladinGrip);
    }

    void Draw(const CpuSkinnedMesh& mesh, const DirectX::SimpleMath::Matrix& modelWorld,
        bool visible = true)
    {
        if (!visible || !m_Loaded) return;
        DirectX::SimpleMath::Matrix hand;
        if (!mesh.GetRenderedBoneModelTransform("mixamorig:RightHand", hand)) return;
        const auto attachment = PlayerWeaponAttachment::PaladinHunterSword();
        auto world = attachment * hand * modelWorld;
        Renderer::SetWorldMatrix(&world);
        Renderer::SetModelPbrTarget(ModelPbrTarget::Sword);
        m_Shader.SetGPU();
        m_Renderer.BeforeDraw();
        for (const SUBSET& subset : m_Subsets)
        {
            if (subset.MaterialIdx >= m_Materials.size()) continue;
            m_Materials[subset.MaterialIdx]->SetGPU();
            if (m_Materials[subset.MaterialIdx]->isTextureEnable() &&
                subset.MaterialIdx < m_Textures.size() && m_Textures[subset.MaterialIdx])
                m_Textures[subset.MaterialIdx]->SetGPU();
            m_Renderer.DrawSubset(subset.IndexNum, subset.IndexBase, subset.VertexBase);
        }
    }

private:
    bool m_Loaded = false;
    DirectX::SimpleMath::Vector3 m_TipLocal{};
    MeshRenderer m_Renderer;
    Shader m_Shader;
    std::vector<SUBSET> m_Subsets;
    std::vector<std::unique_ptr<Material>> m_Materials;
    std::vector<std::unique_ptr<Texture>> m_Textures;
};
