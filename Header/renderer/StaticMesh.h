#pragma once

#include	<simplemath.h>
#include	<string>
#include	<vector>
#include	<memory>
#include	"Texture.h"
#include	"Mesh.h"
#include	"renderer.h"
#include "PbrMaterial.h"

class StaticMesh : public Mesh {
public:
	static void PrepareStageMesh();
    static void ClearPreparedMeshes();
    void Load(std::string filename, std::string texturedirectory="");

	const std::vector<MATERIAL>& GetMaterials() {
		return m_materials;
	}
	const PbrMaterial& GetPbrMaterial(size_t index) const { return m_pbrMaterials.at(index); }

	const std::vector<SUBSET>& GetSubsets() {
		return m_subsets;
	}

	const std::vector<std::string>& GetTextureNames() {
		return m_texturenames;
	}

	std::vector<std::unique_ptr<Texture>> GetTextures() {
		return std::move(m_textures);
	}

private:
	void LoadPbrMaterials(const std::string& filename, const std::string& textureDirectory);

	std::vector<MATERIAL> m_materials;	    // マテリアル情報
	std::vector<PbrMaterial> m_pbrMaterials;
	std::vector<std::string> m_texturenames;			// テクスチャ名
	std::vector<SUBSET> m_subsets;						// サブセット情報
	std::vector<std::unique_ptr<Texture>>	m_textures;	// テクスチャ群
};
