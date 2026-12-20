#include "PbrMaterial.h"
#include <assimp/scene.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <unordered_map>

namespace
{
    UINT g_BoundMapCount = 0;

    std::shared_ptr<Texture> LoadMap(const aiScene& scene, const aiString& texturePath,
        const std::string& directory, const std::string& asset)
    {
        const std::string source = texturePath.C_Str();
        const aiTexture* embedded = scene.GetEmbeddedTexture(source.c_str());
        if (embedded && embedded->mHeight != 0) return {};
        const auto filename = std::filesystem::path(source).filename();
        const auto path = (std::filesystem::path(directory) / filename).lexically_normal().generic_string();
        const auto key = embedded ? asset + "|" + source : path;
        // These optional surfaces are loaded by model creation on the render thread.
        // Share resources across the player and enemies while their model is in use.
        static std::unordered_map<std::string, std::weak_ptr<Texture>> cache;
        if (const auto it = cache.find(key); it != cache.end())
            if (auto loaded = it->second.lock()) return loaded;

        try
        {
            auto texture = std::make_shared<Texture>();
            if (embedded)
                texture->LoadFromFemory(reinterpret_cast<const unsigned char*>(embedded->pcData),
                    static_cast<int>(embedded->mWidth));
            else
                texture->Load(path);
            cache[key] = texture;
            return texture;
        }
        catch (const std::exception& error)
        {
            std::cout << "[ModelPbr] Optional map unavailable: " << path << ' ' << error.what() << '\n';
            return {};
        }
    }

    bool TexturePath(const aiMaterial& material, aiTextureType type, aiString& path, unsigned int index = 0)
    {
        unsigned int uv = 0;
        return material.GetTexture(type, index, &path, nullptr, &uv) == AI_SUCCESS && uv == 0;
    }

    std::string DisplayPath(const aiScene& scene, const aiString& texture, const std::string& directory)
    {
        if (scene.GetEmbeddedTexture(texture.C_Str())) return std::string("Embedded ") + texture.C_Str();
        return (std::filesystem::path(directory) / std::filesystem::path(texture.C_Str()).filename()).generic_string();
    }
}

PbrMaterial PbrMaterial::Load(const aiScene& scene, const aiMaterial& material, const std::string& textureDirectory,
    const std::string& asset, unsigned int materialIndex, const MATERIAL& original)
{
    using PbrTuning::Map;
    PbrMaterial result;
    aiString name;
    material.Get(AI_MATKEY_NAME, name);
    result.m_Source.SetIdentity(asset, name.C_Str(), materialIndex);
    auto& defaults = result.m_Source.Defaults;
    aiString baseTexture;
    if (original.TextureEnable)
    {
        const bool known = TexturePath(material, aiTextureType_DIFFUSE, baseTexture)
            || TexturePath(material, aiTextureType_BASE_COLOR, baseTexture);
        result.m_Source.SetMap(Map::BaseColor, known ? DisplayPath(scene, baseTexture, textureDirectory) : asset);
        defaults.Maps.x = 1.0f;
    }
    else
    {
        defaults.BaseColor = {original.Diffuse.x, original.Diffuse.y, original.Diffuse.z, 0};
    }
    float roughness = result.m_Roughness;
    float metallic = result.m_Metallic;
    if (material.Get(AI_MATKEY_ROUGHNESS_FACTOR, roughness) == AI_SUCCESS && std::isfinite(roughness))
        result.m_Roughness = std::clamp(roughness, .10f, 1.0f);
    const bool hasMetallic = material.Get(AI_MATKEY_METALLIC_FACTOR, metallic) == AI_SUCCESS && std::isfinite(metallic);
    if (hasMetallic) result.m_Metallic = std::clamp(metallic, 0.0f, 1.0f);

    constexpr std::array types{aiTextureType_NORMALS, aiTextureType_DIFFUSE_ROUGHNESS,
        aiTextureType_METALNESS, aiTextureType_SPECULAR, aiTextureType_AMBIENT_OCCLUSION,
        aiTextureType_EMISSIVE, aiTextureType_CLEARCOAT};
    constexpr std::array roles{Map::Normal, Map::Roughness, Map::Metallic, Map::Specular,
        Map::AO, Map::Emissive, Map::CoatNormal};
    for (size_t index = 0; index < types.size(); ++index)
    {
        aiString path;
        bool hasMap = TexturePath(material, types[index], path, types[index] == aiTextureType_CLEARCOAT ? 2u : 0u);
        // The Hunter FBX exporter stores its authored roughness map as a
        // shininess texture. A genuine gloss map has the opposite convention.
        if (!hasMap && types[index] == aiTextureType_DIFFUSE_ROUGHNESS &&
            TexturePath(material, aiTextureType_SHININESS, path))
            hasMap = std::string(path.C_Str()).find("roughness") != std::string::npos;
        if (!hasMap && types[index] == aiTextureType_EMISSIVE)
            hasMap = TexturePath(material, aiTextureType_EMISSION_COLOR, path);
        if (!hasMap) continue;
        result.m_Maps[index] = LoadMap(scene, path, textureDirectory, asset);
        if (!result.m_Maps[index]) continue;
        result.m_Source.SetMap(roles[index], DisplayPath(scene, path, textureDirectory));
        if (index < 4) result.m_Flags |= 1u << index;
    }
    const auto bentNormal = std::filesystem::path(asset).stem().string() + "_BentNormal.png";
    std::error_code pathError;
    if (std::filesystem::exists(std::filesystem::path(textureDirectory) / bentNormal, pathError))
    {
        const aiString texture(bentNormal);
        result.m_Maps[7] = LoadMap(scene, texture, textureDirectory, asset);
        if (result.m_Maps[7]) result.m_Source.SetMap(Map::BentNormal, DisplayPath(scene, texture, textureDirectory));
    }
    const auto available = [&](Map map)
    {
        return (result.m_Source.AvailableMaps & (1u << static_cast<unsigned int>(map))) != 0;
    };
    defaults.Maps.y = available(Map::Normal) ? 1.0f : 0.0f;
    defaults.Maps.z = available(Map::Roughness) ? 1.0f : 0.0f;
    defaults.Maps.w = available(Map::Metallic) ? 1.0f : 0.0f;
    defaults.Shape.x = available(Map::Roughness) ? 1.0f : result.m_Roughness;
    defaults.Shape.y = available(Map::Metallic) ? 1.0f : result.m_Metallic;
    defaults.BaseColor.w = available(Map::Specular) ? 1.0f : 0.0f;
    defaults.OtherMaps = {available(Map::AO) ? 1.0f : 0.0f, available(Map::Emissive) ? 1.0f : 0.0f,
        available(Map::CoatNormal) ? 1.0f : 0.0f, available(Map::BentNormal) ? 1.0f : 0.0f};
    if (available(Map::Emissive)) defaults.Emissive.w = 1.0f;
    else if (original.Emission.x > 0 || original.Emission.y > 0 || original.Emission.z > 0)
        defaults.Emissive = {original.Emission.x, original.Emission.y, original.Emission.z, 1};
    if (result.m_Flags != 0 || hasMetallic) result.m_Flags |= 16u;
    return result;
}

void PbrMaterial::Configure(MATERIAL& material) const
{
    material.Pbr = {static_cast<float>(m_Flags), m_Roughness, m_Metallic, 0.0f};
}

void PbrMaterial::Bind(bool edited) const
{
    if (Renderer::IsShadowPass()) return;
    std::array<ID3D11ShaderResourceView*, 8> views{};
    const UINT count = edited ? static_cast<UINT>(m_Maps.size()) : (m_Flags != 0 ? 4u : 0u);
    for (size_t index = 0; index < count; ++index)
        if (m_Maps[index])
        {
            m_Maps[index]->Upload();
            views[index] = m_Maps[index]->GetShaderResourceView();
        }
    const UINT slots = (std::max)(count, g_BoundMapCount);
    if (slots) Renderer::GetDeviceContext()->PSSetShaderResources(3, slots, views.data());
    g_BoundMapCount = count;
}
