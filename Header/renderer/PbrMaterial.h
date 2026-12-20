#pragma once

#include "Renderer.h"
#include "Texture.h"
#include "PbrTuning.h"
#include <array>
#include <memory>
#include <string>

struct aiMaterial;
struct aiScene;

// Optional texture layers for the lit model shader, ordered as PS slots t3–t6.
class PbrMaterial
{
public:
    static PbrMaterial Load(const aiScene& scene, const aiMaterial& material, const std::string& textureDirectory,
        const std::string& asset, unsigned int index, const MATERIAL& original);
    void Configure(MATERIAL& material) const;
    void Bind(bool edited) const;
    const PbrTuning::MaterialSource& Source() const { return m_Source; }

private:
    std::array<std::shared_ptr<Texture>, 8> m_Maps{};
    PbrTuning::MaterialSource m_Source;
    float m_Roughness = .55f;
    float m_Metallic = 0.0f;
    unsigned int m_Flags = 0;
};
