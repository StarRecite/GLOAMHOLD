#pragma once

#include "IndexBuffer.h"
#include "SurfaceCollision.h"
#include "Material.h"
#include "Object.h"
#include "Shader.h"
#include "Texture.h"
#include "VertexBuffer.h"

#include <memory>
#include <cstdint>
#include <string>
#include <vector>
#include <wrl/client.h>

namespace RandomDungeon { struct Layout; }

// 地下遺跡ステージの床・壁・天井と、接地／視界遮蔽用データを管理するオブジェクト。
class FieldGround : public Object
{
private:
	struct VisionObstacle
	{
		DirectX::SimpleMath::Vector3 Min = DirectX::SimpleMath::Vector3::Zero;
		DirectX::SimpleMath::Vector3 Max = DirectX::SimpleMath::Vector3::Zero;
		std::string Name;
		bool CameraPassThrough = false;
	};

	struct GroundSurface
	{
		DirectX::SimpleMath::Vector3 Corners[4]{};
		std::string Name;
	};

	// ステージ形状を構成する頂点。
	std::vector<VERTEX_3D> m_Vertices;

	// 床を三角形2枚で描くためのインデックス。
	std::vector<unsigned int> m_Indices;

	// 頂点データをGPUへ渡すためのバッファ。
	VertexBuffer<VERTEX_3D> m_VertexBuffer;

	// インデックスデータをGPUへ渡すためのバッファ。
	IndexBuffer m_IndexBuffer;

	// ステージ表面へ適用するテクスチャ。
	Texture m_Texture;

	// 床の色や反射の設定。暗い雰囲気の画作りに合わせて調整する。
	std::unique_ptr<Material> m_Material;
	std::vector<VERTEX_3D> m_FloorVertices;
	std::vector<unsigned int> m_FloorIndices;
	VertexBuffer<VERTEX_3D> m_FloorVertexBuffer;
	IndexBuffer m_FloorIndexBuffer;
	Texture m_FloorTexture;
	std::vector<VisionObstacle> m_VisionObstacles;
	std::vector<GroundSurface> m_GroundSurfaces;
	std::shared_ptr<const RandomDungeon::Layout> m_DungeonLayout;
	bool m_TitlePreview = false;
	bool m_DungeonBossDoorOpen = false;
	bool m_DungeonBossDoorSealed = false;
	std::size_t m_DungeonDoorBatch = static_cast<std::size_t>(-1);
	std::size_t m_DungeonDoorSurface = 0;
	VertexBuffer<VERTEX_3D> m_BossFogVertexBuffer;
	Shader m_BossFogShader;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_BossFogTimeBuffer;
	float m_BossFogElapsedSec = 0.0f;
	bool m_BossFogReady = false;
	std::uint64_t m_SurfaceRevision = 0;
	std::vector<DirectX::SimpleMath::Matrix> m_DungeonTorchWalls;
	std::vector<std::size_t> m_DungeonTorchWallBatches;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_DungeonWallInstances;
	void CreateDungeonWallInstances();
	void DrawGeometry(Camera* cam, const DirectX::SimpleMath::Matrix* view,
		const DirectX::SimpleMath::Matrix* projection);
	void BindDungeonWallGeometry(ID3D11DeviceContext* context, bool shadowPass);
	void DrawDungeonWallInstances(ID3D11DeviceContext* context, unsigned first, unsigned count) const;
	bool IsDungeonFloorClear(const DirectX::SimpleMath::Vector3& from,
		const DirectX::SimpleMath::Vector3& to, float radius) const;
	std::uint64_t m_EditorRevision = 0;
	SurfaceCollision::World m_EffectSurfaces;
	struct WallDrawBatch {
		DirectX::SimpleMath::Vector3 Min,Max;
		unsigned FirstIndex=0,IndexCount=0;
		unsigned ExteriorFirst=0,ExteriorCount=0;
		float Opacity=1,HoldSec=0;
		DirectX::SimpleMath::Vector3 EdgeStart{}, EdgeEnd{}, FaceNormal{};
		std::size_t FadeGroup=0;
		bool Groupable=false;
	};
	std::vector<WallDrawBatch> m_WallDrawBatches;
	std::vector<std::vector<std::size_t>> m_WallFadeGroups;
	void BuildWallFadeGroups();
	float WallAttachedOpacity(std::size_t wallBatch) const;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_InsideWallRasterizer;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_WallPointLightShader;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_WallPbrPointLightShader;
	ID3D11PixelShader* GetCulledPointLightShader(bool edited, bool alpha);
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_WallPointLightBuffer;
	std::vector<VERTEX_3D> m_ExteriorVertices;
	std::vector<bool> m_OpenExteriorFaces;
	VertexBuffer<VERTEX_3D> m_ExteriorVertexBuffer;
	Shader m_ExteriorShader;
	void UpdateCameraVisibility(Camera* cam);
	void DrawExteriorMask();

	// 天井は床石Textureの縮小縞で波打って見えないよう、無地Materialで別描画する。
	std::vector<VERTEX_3D> m_CeilingVertices;
	std::vector<unsigned int> m_CeilingIndices;
	VertexBuffer<VERTEX_3D> m_CeilingVertexBuffer;
	IndexBuffer m_CeilingIndexBuffer;
	Texture m_CeilingTexture;
	std::unique_ptr<Material> m_CeilingMaterial;

	// 壁掛け松明の鉄製ブラケット一式。Stage meshへまとめ、10基でも追加Drawは1回だけにする。
	std::vector<VERTEX_3D> m_TorchFixtureVertices;
	std::vector<unsigned int> m_TorchFixtureIndices;
	struct TorchFixtureDraw {
		unsigned FirstIndex=0, IndexCount=0;
		int LightIndex=-1;
		DirectX::SimpleMath::Vector3 Position{};
		std::size_t WallBatch=static_cast<std::size_t>(-1);
	};
	std::vector<TorchFixtureDraw> m_StaticTorchFixtures;
	VertexBuffer<VERTEX_3D> m_TorchFixtureVertexBuffer;
	IndexBuffer m_TorchFixtureIndexBuffer;
	std::unique_ptr<Material> m_TorchFixtureMaterial;

	// 床の頂点、法線、UV、インデックスを作る。
	void BuildMesh();

public:
	explicit FieldGround(std::shared_ptr<const RandomDungeon::Layout> dungeon = {}, bool titlePreview = false);
	static void ReleaseSharedDungeonResources();
	static std::size_t GetSharedDungeonWallMeshCount();
	void OpenDungeonBossDoor();
	void SealDungeonBossDoor();
	void DrawBossFog(Camera* camera);
	bool HasRandomDungeon() const { return static_cast<bool>(m_DungeonLayout); }
	// Wall-local axes: +Y up and +Z into the playable area. The origin is at floor height on the wall face.
	static constexpr std::size_t MaxDungeonTorchWalls = 96;
	const std::vector<DirectX::SimpleMath::Matrix>& GetDungeonTorchWalls() const { return m_DungeonTorchWalls; }
	float GetDungeonTorchOpacity(std::size_t mount) const;
	float GetStaticTorchOpacity(int lightIndex) const;
	bool FindDungeonPath(const DirectX::SimpleMath::Vector3& from, const DirectX::SimpleMath::Vector3& to,
		float radius, std::vector<DirectX::SimpleMath::Vector3>& path) const;

	// メッシュ、バッファ、シェーダー、マテリアルを初期化する。
	void Init() override;

	// 現状は動かない床なので空。将来、崩れる床などを入れる時の入口。
	void Update() override;

	// カメラ行列を設定し、床を1枚のメッシュとして描画する。
	void Draw(Camera* cam) override;
	void DrawTitlePreview(const DirectX::SimpleMath::Matrix& view,
		const DirectX::SimpleMath::Matrix& projection);
	// Alpha walls follow opaque actors, with depth tests but no depth writes.
	void DrawTransparent(Camera* cam);
	std::size_t GetFadedWallCount() const;

	// 所有しているCPU側データとマテリアルを解放する。
	void Uninit() override;

	// 地面専用の下向きRay。現在の平面床の範囲内なら交点と法線を返す。
	bool RaycastGround(
		const DirectX::SimpleMath::Vector3& rayStart,
		float rayLength,
		DirectX::SimpleMath::Vector3& hitPosition,
		DirectX::SimpleMath::Vector3& hitNormal) const;

	// 視界Rayと壁AABBの最近接交点を返す。PlayerやEnemy自身はこの一覧へ含めない。
	bool RaycastVisionObstacle(
		const DirectX::SimpleMath::Vector3& rayStart,
		const DirectX::SimpleMath::Vector3& rayEnd,
		DirectX::SimpleMath::Vector3& hitPosition,
		std::string& hitName) const;

	// 敵の足元円を広げた壁AABBへ次位置が入る場合、追跡移動を止める。
	bool IsEnemyMovementBlocked(
		const DirectX::SimpleMath::Vector3& nextPosition,
		float radius) const;

	// Playerの通常移動・攻撃前進・回避・ノックバックを同じ壁一覧で解決する。
	DirectX::SimpleMath::Vector3 ResolveActorMovement(
		const DirectX::SimpleMath::Vector3& previousPosition,
		const DirectX::SimpleMath::Vector3& desiredPosition,
		float radius) const;

	// カメラ専用。半透明の壁・柱を通過するときも床と天井で止める。
	DirectX::SimpleMath::Vector3 ClipCameraPosition(
		const DirectX::SimpleMath::Vector3& focusPosition,
		const DirectX::SimpleMath::Vector3& desiredPosition,
		float margin,
		bool skipFadeableWalls = false) const;

	const SurfaceCollision::World& GetEffectSurfaces() const { return m_EffectSurfaces; }
	std::uint64_t GetSurfaceRevision() const { return m_SurfaceRevision; }
	std::size_t GetObstacleCount() const;
	std::size_t GetGroundSurfaceCount() const;
};
