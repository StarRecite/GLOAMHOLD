#pragma once

#include "IndexBuffer.h"
#include "Material.h"
#include "Object.h"
#include "Texture.h"
#include "VertexBuffer.h"

#include <memory>
#include <vector>

class Texture2D : public Object
{
private:
	std::vector<VERTEX_3D> m_Vertices;
	std::vector<unsigned int> m_Indices;
	IndexBuffer m_IndexBuffer;
	VertexBuffer<VERTEX_3D> m_VertexBuffer;
	Texture m_Texture;
	std::unique_ptr<Material> m_Material;
	float m_NumU = 1.0f;
	float m_NumV = 1.0f;
	float m_SplitX = 1.0f;
	float m_SplitY = 1.0f;
	bool m_UseExplicitUV = false;
	float m_UOffset = 0.0f;
	float m_VOffset = 0.0f;
	float m_UWidth = 1.0f;
	float m_VHeight = 1.0f;
	bool m_UseScreenSize = false;

public:
	void Init() override;
	void Update() override;
	void Draw(Camera* camera) override;
	void Uninit() override;
	void SetTexture(const char* imageName);
	void SetPosition(const float& x, const float& y, const float& z);
	void SetPosition(const DirectX::SimpleMath::Vector3& position);
	void SetRotation(const float& x, const float& y, const float& z);
	void SetRotation(const DirectX::SimpleMath::Vector3& rotation);
	void SetScale(const float& x, const float& y, const float& z);
	void SetScale(const DirectX::SimpleMath::Vector3& scale);
	// Background images follow the current client size, including during fades.
	void SetScreenSizeEnabled(bool enabled) { m_UseScreenSize = enabled; }
	void SetUV(const float& numberU, const float& numberV, const float& splitX, const float& splitY);
	void SetUVRect(float u, float v, float width, float height);
};
