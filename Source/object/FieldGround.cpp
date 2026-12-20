#include "FieldGround.h"
#include "FlameTorch.h"
#include "PointLighting.h"
#include "GameTuning.h"
#include "development/StageObjectEditor.h"
#include "Application.h"
#include "Camera.h"
#include "CameraVisibility.h"
#include "Enemy.h"
#include "Game.h"
#include "HunterPlayer.h"
#include "SceneLighting.h"
#include "RandomDungeon.h"
#include "DungeonWallLayout.h"
#include "StageSurface.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <limits>
#include <utility>

using namespace DirectX::SimpleMath;

namespace
{
	// Player/Enemy wall collision already treats the actor as 4.5 units tall.
	// Ceiling heights are derived from this value instead of an unrelated visual-only constant.
	constexpr float ActorCollisionHeight = 4.5f;
	constexpr float MinimumCeilingClearance = ActorCollisionHeight * 2.0f;
	constexpr unsigned ExteriorFaceVertexCount = 6;
	constexpr unsigned DungeonWallIndices = 30;

	struct DungeonWallInstance
	{
		Vector3 Minimum;
		Vector3 Extent;
	};
	static_assert(offsetof(DungeonWallInstance, Extent) == 12 && sizeof(DungeonWallInstance) == 24);

	struct DungeonWallResources
	{
		VertexBuffer<VERTEX_3D> Vertices;
		IndexBuffer Indices;
		ComPtr<ID3D11VertexShader> VertexShader;
		ComPtr<ID3D11VertexShader> ShadowVertexShader;
		ComPtr<ID3D11InputLayout> Layout;
		ComPtr<ID3D11InputLayout> ShadowLayout;
		Texture WallTexture;
		Texture FloorTexture;
		Texture CeilingTexture;
		Material StoneMaterial;
		Material CeilingMaterial;
		bool MaterialsReady = false;
	};
	std::unique_ptr<DungeonWallResources> g_DungeonWallResources;
	constexpr UINT WallPointLightBufferSlot = 10;
	constexpr char WallPointLightShaderFile[] = "wallCullPointLightsPS.cso";
	constexpr char WallPointLightShaderSource[] = "Shader/wallCullPointLightsPS.hlsl";

	struct alignas(16) WallPointLightConstants
	{
		std::array<std::uint32_t, PointLighting::MaxLights> Indices{};
		std::uint32_t Count = 0;
		std::array<std::uint32_t, 3> Padding{};
	};
	static_assert(PointLighting::MaxLights == 32 && sizeof(WallPointLightConstants) == 144);

	bool LightCanReachWall(const Vector4& light, const Vector3& lower, const Vector3& upper)
	{
		if (!std::isfinite(light.x) || !std::isfinite(light.y) || !std::isfinite(light.z) || !std::isfinite(light.w) ||
			!(lower.x <= upper.x && lower.y <= upper.y && lower.z <= upper.z)) return true;

		const auto axisGap = [](double point, double minimum, double maximum)
		{
			return (std::max)({minimum - point, 0.0, point - maximum});
		};
		const double x = axisGap(light.x, lower.x, upper.x);
		const double y = axisGap(light.y, lower.y, upper.y);
		const double z = axisGap(light.z, lower.z, upper.z);
		const double scale = (std::max)({1.0,
			std::fabs(static_cast<double>(lower.x)), std::fabs(static_cast<double>(upper.x)),
			std::fabs(static_cast<double>(lower.y)), std::fabs(static_cast<double>(upper.y)),
			std::fabs(static_cast<double>(lower.z)), std::fabs(static_cast<double>(upper.z)),
			std::fabs(static_cast<double>(light.x)), std::fabs(static_cast<double>(light.y)),
			std::fabs(static_cast<double>(light.z)), std::fabs(static_cast<double>(light.w))});
		// Keep boundary lights so GPU interpolation and distance rounding cannot remove a contribution.
		const double padding = .001 + 32.0 * std::numeric_limits<float>::epsilon() * scale;
		const double range = (std::max)(static_cast<double>(light.w), static_cast<double>(.1f)) + padding;
		return x * x + y * y + z * z <= range * range;
	}

	WallPointLightConstants SelectWallPointLights(const PointLighting::Constants& lights,
		const Vector3& lower, const Vector3& upper)
	{
		WallPointLightConstants selected{};
		const int count = std::clamp(lights.Count, 0, PointLighting::MaxLights);
		for (int index = 0; index < count; ++index)
		{
			if (LightCanReachWall(lights.Lights[index].PositionRange, lower, upper))
				selected.Indices[selected.Count++] = static_cast<std::uint32_t>(index);
		}
		return selected;
	}

	// Keep draw order and merge adjacent ranges when they use the same point lights.
	template<class VisitRanges, class DrawRange>
	void DrawWithCulledPointLights(ID3D11DeviceContext* context, ID3D11PixelShader* shader,
		ID3D11Buffer* buffer, Shader& stockShader, VisitRanges visit, DrawRange drawRange)
	{
		Microsoft::WRL::ComPtr<ID3D11Buffer> previousBuffer;
		context->PSGetConstantBuffers(WallPointLightBufferSlot, 1, previousBuffer.GetAddressOf());
		context->PSSetConstantBuffers(WallPointLightBufferSlot, 1, &buffer);
		context->PSSetShader(shader, nullptr, 0);

		const auto& lights = SceneLighting::GetPointLights();
		WallPointLightConstants pending{};
		unsigned first = 0;
		unsigned count = 0;
		const auto flush = [&]
		{
			if (!count) return;
			context->UpdateSubresource(buffer, 0, nullptr, &pending, 0, 0);
			drawRange(count, first);
		};
		visit([&](unsigned start, unsigned size, const Vector3& lower, const Vector3& upper)
		{
			const auto selected = SelectWallPointLights(lights, lower, upper);
			if (count && first + count == start && pending.Count == selected.Count && pending.Indices == selected.Indices)
			{
				count += size;
				return;
			}
			flush();
			first = start;
			count = size;
			pending = selected;
		});
		flush();

		context->PSSetConstantBuffers(WallPointLightBufferSlot, 1, previousBuffer.GetAddressOf());
		stockShader.SetGPU();
	}

	float CrossXZ(const Vector3& a, const Vector3& b)
	{
		return a.x * b.z - a.z * b.x;
	}

	bool ClipToFloorFootprint(const Vector3& start, const Vector3& end,
		const Vector3 (&corners)[4], float& enter, float& leave)
	{
		const float orientation = CrossXZ(corners[1] - corners[0], corners[2] - corners[0]);
		if (std::abs(orientation) < 0.00001f) return false;
		const float winding = orientation > 0.0f ? 1.0f : -1.0f;
		const Vector3 ray = end - start;
		constexpr unsigned order[]{0, 1, 3, 2};
		enter = 0.0f;
		leave = 1.0f;
		for (unsigned i = 0; i < 4; ++i)
		{
			const auto& origin = corners[order[i]];
			const Vector3 edge = corners[order[(i + 1) % 4]] - origin;
			const float startSide = winding * CrossXZ(edge, start - origin);
			const float travel = winding * CrossXZ(edge, ray);
			if (std::abs(travel) < 0.00001f)
			{
				if (startSide < 0.0f) return false;
				continue;
			}
			const float crossing = -startSide / travel;
			if (travel > 0.0f) enter = (std::max)(enter, crossing);
			else leave = (std::min)(leave, crossing);
			if (leave <= enter) return false;
		}
		return true;
	}

	bool LooksThroughExteriorFace(const Vector3& eye, const Vector3& target, const VERTEX_3D* face)
	{
		const auto& origin = face[0].position;
		const auto& normal = face[0].normal;
		const float eyeSide = (eye - origin).Dot(normal);
		const float targetSide = (target - origin).Dot(normal);
		if (eyeSide <= 0.0f || targetSide >= 0.0f) return false;
		const auto local = Vector3::Lerp(eye, target, eyeSide / (eyeSide - targetSide)) - origin;
		const auto vertical = face[1].position - origin;
		const auto horizontal = face[2].position - origin;
		const float y = local.Dot(vertical);
		const float x = local.Dot(horizontal);
		return x >= 0.0f && x <= horizontal.LengthSquared() && y >= 0.0f && y <= vertical.LengthSquared();
	}

	bool SegmentIntersectsAabb(
		const Vector3& start,
		const Vector3& end,
		const Vector3& boxMin,
		const Vector3& boxMax,
		float& hitRate)
	{
		const Vector3 direction = end - start;
		float minimumRate = 0.0f;
		float maximumRate = 1.0f;
		for (int axis = 0; axis < 3; ++axis)
		{
			const float origin = axis == 0 ? start.x : (axis == 1 ? start.y : start.z);
			const float delta = axis == 0 ? direction.x : (axis == 1 ? direction.y : direction.z);
			const float minimum = axis == 0 ? boxMin.x : (axis == 1 ? boxMin.y : boxMin.z);
			const float maximum = axis == 0 ? boxMax.x : (axis == 1 ? boxMax.y : boxMax.z);
			if (std::fabs(delta) <= 0.00001f)
			{
				if (origin < minimum || origin > maximum) return false;
				continue;
			}
			float first = (minimum - origin) / delta;
			float second = (maximum - origin) / delta;
			if (first > second) std::swap(first, second);
			minimumRate = (std::max)(minimumRate, first);
			maximumRate = (std::min)(maximumRate, second);
			if (minimumRate > maximumRate) return false;
		}
		hitRate = minimumRate;
		return true;
	}
}

FieldGround::FieldGround(std::shared_ptr<const RandomDungeon::Layout> dungeon, bool titlePreview)
	: m_DungeonLayout(std::move(dungeon)), m_TitlePreview(titlePreview) {}

void FieldGround::Init()
{
	BuildMesh();
	StageSurface::Load();
	if (m_DungeonLayout) CreateDungeonWallInstances();

	if (!m_Vertices.empty()) m_VertexBuffer.Create(m_Vertices);
	if (!m_Indices.empty()) m_IndexBuffer.Create(m_Indices);
	if (!m_FloorVertices.empty()) m_FloorVertexBuffer.Create(m_FloorVertices);
	if (!m_FloorIndices.empty()) m_FloorIndexBuffer.Create(m_FloorIndices);
	if (!m_CeilingVertices.empty()) m_CeilingVertexBuffer.Create(m_CeilingVertices);
	if (!m_CeilingIndices.empty()) m_CeilingIndexBuffer.Create(m_CeilingIndices);
	if (!m_TorchFixtureVertices.empty()) m_TorchFixtureVertexBuffer.Create(m_TorchFixtureVertices);
	if (!m_TorchFixtureIndices.empty()) m_TorchFixtureIndexBuffer.Create(m_TorchFixtureIndices);
	m_Shader.Create("Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl");
	std::error_code shaderError;
	const bool hasSource = std::filesystem::is_regular_file(WallPointLightShaderSource, shaderError);
	const char* wallShader = hasSource ?
		WallPointLightShaderSource : WallPointLightShaderFile;
	if (!m_TitlePreview && (hasSource || std::filesystem::is_regular_file(WallPointLightShaderFile, shaderError)) &&
		SUCCEEDED(Renderer::CreatePixelShader(m_WallPointLightShader.ReleaseAndGetAddressOf(), wallShader)))
	{
		D3D11_BUFFER_DESC desc{};
		desc.ByteWidth = static_cast<UINT>(sizeof(WallPointLightConstants));
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		Renderer::GetDevice()->CreateBuffer(&desc, nullptr, m_WallPointLightBuffer.ReleaseAndGetAddressOf());
	}
	if (!m_TitlePreview)
	{
		if (!m_ExteriorVertices.empty()) m_ExteriorVertexBuffer.Create(m_ExteriorVertices);
		m_ExteriorShader.Create("Shader/unlitTextureVS.hlsl", "Shader/stageExteriorPS.hlsl");
		if (m_DungeonLayout && m_DungeonLayout->hasBossRoom)
		{
			const auto low = m_DungeonLayout->bossDoorMin, high = m_DungeonLayout->bossDoorMax;
			constexpr float height = 12.0f; // Matches the dungeon ceiling in BuildMesh.
			const bool alongX = high.x - low.x > high.z - low.z;
			const float x0 = alongX ? low.x : (low.x + high.x) * .5f;
			const float x1 = alongX ? high.x : x0;
			const float z0 = alongX ? (low.z + high.z) * .5f : low.z;
			const float z1 = alongX ? z0 : high.z;
			const auto make = [](float x, float y, float z, float u, float v) {
				VERTEX_3D vertex{};
				vertex.position = {x, y, z};
				vertex.color = Color(1, 1, 1, 1);
				vertex.uv = {u, v};
				return vertex;
			};
			const auto a = make(x0, 0, z0, 0, 1);
			const auto b = make(x1, 0, z1, 1, 1);
			const auto c = make(x0, height, z0, 0, 0);
			const auto d = make(x1, height, z1, 1, 0);
			m_BossFogVertexBuffer.Create(std::vector<VERTEX_3D>{a, b, c, c, b, d, c, b, a, d, b, c});
			m_BossFogShader.Create("Shader/unlitTextureVS.hlsl", "Shader/bossFogPS.hlsl");
			D3D11_BUFFER_DESC fogTimeDesc{};
			fogTimeDesc.ByteWidth = 16;
			fogTimeDesc.Usage = D3D11_USAGE_DEFAULT;
			fogTimeDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			if (FAILED(Renderer::GetDevice()->CreateBuffer(&fogTimeDesc, nullptr, m_BossFogTimeBuffer.GetAddressOf())))
				throw std::runtime_error("Boss fog time buffer creation failed");
			m_BossFogReady = true;
		}
	}

	if (!m_DungeonLayout)
	{
		m_Texture.Load("assets/Generated/Environment/Wall/Wall_BaseColor.png",true);
		m_FloorTexture.Load("assets/Generated/Environment/Floor/Floor_BaseColor.png",true);
		m_CeilingTexture.Load("assets/Generated/Environment/Ceiling/Ceiling_BaseColor.png",true);
	}

	if (!m_DungeonLayout || !g_DungeonWallResources->MaterialsReady)
	{
		MATERIAL stoneMaterial{};
		stoneMaterial.Ambient = Color(0.16f, 0.17f, 0.20f, 1.0f);
		stoneMaterial.Diffuse = Color(0.58f, 0.61f, 0.66f, 1.0f);
		stoneMaterial.Specular = Color(0.06f, 0.06f, 0.07f, 1.0f);
		stoneMaterial.Emission = Color(0.0f, 0.0f, 0.0f, 1.0f);
		stoneMaterial.Shininess = 5.0f;
		stoneMaterial.TextureEnable = TRUE;
		// Only static stage receivers get the extra readability darkening. Animated
		// characters still receive the physically corresponding blocked point light,
		// without darkening their own shaded surface a second time.
		stoneMaterial.Dummy[0] = TRUE;
		if (!m_DungeonLayout) m_Material = std::make_unique<Material>();
		(m_DungeonLayout ? g_DungeonWallResources->StoneMaterial : *m_Material).Create(stoneMaterial);

		// A texture-free ceiling avoids moire/ripple bands when viewed at a shallow TPS angle.
		MATERIAL ceilingMaterial{};
		ceilingMaterial.Ambient = Color(0.20f, 0.23f, 0.30f, 1.0f);
		ceilingMaterial.Diffuse = Color(0.32f, 0.35f, 0.42f, 1.0f);
		ceilingMaterial.Specular = Color(0.0f, 0.0f, 0.0f, 1.0f);
		ceilingMaterial.Emission = Color(0.0f, 0.0f, 0.0f, 1.0f);
		ceilingMaterial.Shininess = 1.0f;
		ceilingMaterial.TextureEnable = TRUE;
		ceilingMaterial.Dummy[0] = TRUE;
		if (!m_DungeonLayout) m_CeilingMaterial = std::make_unique<Material>();
		(m_DungeonLayout ? g_DungeonWallResources->CeilingMaterial : *m_CeilingMaterial).Create(ceilingMaterial);
		if (m_DungeonLayout) g_DungeonWallResources->MaterialsReady = true;
	}

	if (m_DungeonLayout) return;

	m_TorchFixtureMaterial = std::make_unique<Material>();
	m_TorchFixtureMaterial->Create(FlameTorch::WallFixtureMaterial());

}

void FieldGround::CreateDungeonWallInstances()
{
	if (m_WallDrawBatches.empty()) return;
	std::vector<DungeonWallInstance> instances;
	instances.reserve(m_WallDrawBatches.size());
	for (const auto& wall : m_WallDrawBatches)
		instances.push_back({wall.Min, wall.Max - wall.Min});
	D3D11_BUFFER_DESC desc{};
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	desc.ByteWidth = static_cast<unsigned>(instances.size() * sizeof(DungeonWallInstance));
	D3D11_SUBRESOURCE_DATA data{};
	data.pSysMem = instances.data();
	if (FAILED(Renderer::GetDevice()->CreateBuffer(&desc, &data, m_DungeonWallInstances.ReleaseAndGetAddressOf())))
		throw std::runtime_error("Dungeon wall instance buffer creation failed");
}

void FieldGround::BindDungeonWallGeometry(ID3D11DeviceContext* context, bool shadowPass)
{
	auto& resources = *g_DungeonWallResources;
	resources.Vertices.SetGPU();
	resources.Indices.SetGPU();
	const unsigned stride = sizeof(DungeonWallInstance), offset = 0;
	context->IASetVertexBuffers(1, 1, m_DungeonWallInstances.GetAddressOf(), &stride, &offset);
	context->IASetInputLayout(shadowPass ? resources.ShadowLayout.Get() : resources.Layout.Get());
	context->VSSetShader(shadowPass ? resources.ShadowVertexShader.Get() : resources.VertexShader.Get(), nullptr, 0);
}

ID3D11PixelShader* FieldGround::GetCulledPointLightShader(bool edited, bool alpha)
{
	if (!m_WallPointLightBuffer || Renderer::IsShadowPass() || alpha) return nullptr;
	if (!edited) return m_WallPointLightShader.Get();
	constexpr char source[] = "Shader/wallPbrPointLightsPS.hlsl";
	if (!m_WallPbrPointLightShader)
	{
		std::error_code error;
		if (std::filesystem::is_regular_file(source, error))
			Renderer::CreatePixelShader(m_WallPbrPointLightShader.GetAddressOf(), source);
	}
	return m_WallPbrPointLightShader.Get();
}

void FieldGround::DrawDungeonWallInstances(ID3D11DeviceContext* context, unsigned first, unsigned count) const
{
	PbrRender::DrawIndexedInstanced(DungeonWallIndices, count, first);
}

void FieldGround::ReleaseSharedDungeonResources()
{
	StageSurface::Clear();
	g_DungeonWallResources.reset();
}

std::size_t FieldGround::GetSharedDungeonWallMeshCount()
{
	return g_DungeonWallResources ? 1 : 0;
}

void FieldGround::OpenDungeonBossDoor()
{
	if (!m_DungeonLayout || m_DungeonBossDoorOpen) return;
	m_DungeonBossDoorOpen = true;
	m_DungeonBossDoorSealed = false;
	// The gate is the final wall instance. Open it without rebuilding the dungeon
	// or invalidating unrelated blood stains.
	if (m_DungeonDoorBatch < m_WallDrawBatches.size())
	{
		m_EffectSurfaces.SetActive(m_DungeonDoorSurface, 5, false);
		if (!m_VisionObstacles.empty()) m_VisionObstacles.pop_back();
	}
}

void FieldGround::SealDungeonBossDoor()
{
	if (!m_DungeonLayout || !m_DungeonBossDoorOpen || m_DungeonBossDoorSealed) return;
	m_DungeonBossDoorSealed = true;
	if (m_DungeonDoorBatch < m_WallDrawBatches.size())
	{
		const auto& door = m_WallDrawBatches[m_DungeonDoorBatch];
		m_VisionObstacles.push_back({door.Min, door.Max, "DungeonBossFog", true});
	}
}

void FieldGround::DrawBossFog(Camera* camera)
{
	if (!m_BossFogReady || (m_DungeonBossDoorOpen && !m_DungeonBossDoorSealed)) return;
	if (camera) camera->SetCamera();
	auto* context = Renderer::GetDeviceContext();
	Matrix identity = Matrix::Identity;
	Renderer::SetWorldMatrix(&identity);
	Renderer::SetUV(0.0f, 0.0f, 1.0f, 1.0f);
	m_BossFogShader.SetGPU();
	m_BossFogVertexBuffer.SetGPU();
	float fogOpacity = 1.0f;
	if (camera && m_DungeonLayout)
	{
		const auto eye = camera->GetViewMatrix().Invert().Translation();
		const auto target = camera->GetTarget() + Vector3(0.0f, 2.4f, 0.0f);
		const auto& low = m_DungeonLayout->bossDoorMin;
		const auto& high = m_DungeonLayout->bossDoorMax;
		const Vector3 minimum(low.x - .12f, 0.0f, low.z - .12f);
		const Vector3 maximum(high.x + .12f, 12.0f, high.z + .12f);
		float entry = 0.0f;
		if (CameraVisibility::SegmentEntry(eye, target, minimum, maximum, .08f, entry) && entry < .98f)
			fogOpacity = .14f;
	}
	const Vector4 fogTime(m_BossFogElapsedSec, fogOpacity, 0, 0);
	Microsoft::WRL::ComPtr<ID3D11Buffer> previousFogBuffer;
	context->PSGetConstantBuffers(10, 1, previousFogBuffer.GetAddressOf());
	context->UpdateSubresource(m_BossFogTimeBuffer.Get(), 0, nullptr, &fogTime, 0, 0);
	context->PSSetConstantBuffers(10, 1, m_BossFogTimeBuffer.GetAddressOf());
	context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	// The disabled-write state still depth-tests against actors and walls.
	Renderer::SetDepthEnable(false);
	Renderer::SetBlendState(BS_ALPHABLEND);
	context->Draw(12, 0);
	Renderer::NotifyDrawCall();
	context->PSSetConstantBuffers(10, 1, previousFogBuffer.GetAddressOf());
	Renderer::SetBlendState(BS_NONE);
	Renderer::SetDepthEnable(true);
}

void FieldGround::Update()
{
    if (m_DungeonLayout)
	{
		m_BossFogElapsedSec += Application::GetDeltaTime();
		if (m_BossFogElapsedSec > 4096.0f) m_BossFogElapsedSec = 0.0f;
		return;
	}
    const auto revision=StageObjectEditor::GetRevision();if(revision==m_EditorRevision)return;
    BuildMesh();
    // Topology can change after addition/deletion. Never write beyond the old allocation.
    if(!m_Vertices.empty()){m_VertexBuffer.Create(m_Vertices);m_IndexBuffer.Create(m_Indices);}
    if(!m_FloorVertices.empty()){m_FloorVertexBuffer.Create(m_FloorVertices);m_FloorIndexBuffer.Create(m_FloorIndices);}
    if(!m_CeilingVertices.empty()){m_CeilingVertexBuffer.Create(m_CeilingVertices);m_CeilingIndexBuffer.Create(m_CeilingIndices);}
    if(!m_TorchFixtureVertices.empty()){m_TorchFixtureVertexBuffer.Create(m_TorchFixtureVertices);m_TorchFixtureIndexBuffer.Create(m_TorchFixtureIndices);}
    if(!m_ExteriorVertices.empty())m_ExteriorVertexBuffer.Create(m_ExteriorVertices);
    m_EditorRevision=revision;
}
void FieldGround::Draw(Camera* cam)
{
	if (cam) DrawGeometry(cam, nullptr, nullptr);
}

void FieldGround::DrawTitlePreview(const Matrix& view, const Matrix& projection)
{
	if (m_TitlePreview) DrawGeometry(nullptr, &view, &projection);
}

void FieldGround::DrawGeometry(Camera* cam, const Matrix* view, const Matrix* projection)
{
	const bool shadowPass = Renderer::IsShadowPass();
	if (cam) cam->SetCamera();
	else
	{
		Matrix previewView = *view, previewProjection = *projection;
		Renderer::SetViewMatrix(&previewView);
		Renderer::SetProjectionMatrix(&previewProjection);
	}
	Renderer::SetModelPbrTarget(ModelPbrTarget::Count);
	if (!shadowPass && cam) UpdateCameraVisibility(cam);

	Matrix world = Matrix::Identity;
	Renderer::SetWorldMatrix(&world);
	Renderer::SetUV(0.0f, 0.0f, 1.0f, 1.0f);

	ID3D11DeviceContext* deviceContext = Renderer::GetDeviceContext();
	deviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_Shader.SetGPU();
	const auto bindWallGeometry = [&]
	{
		if (m_DungeonLayout) BindDungeonWallGeometry(deviceContext, shadowPass);
		else
		{
			m_VertexBuffer.SetGPU();
			m_IndexBuffer.SetGPU();
		}
	};
	bindWallGeometry();
	(m_DungeonLayout ? g_DungeonWallResources->WallTexture : m_Texture).SetGPU();
	const bool editedWall = (m_DungeonLayout ? g_DungeonWallResources->StoneMaterial : *m_Material)
		.SetGPU(&PbrTuning::StageMaterial(PbrTuning::Surface::Wall));
	StageSurface::Bind(PbrTuning::Surface::Wall);

	const auto drawIndexed = [&](std::size_t count, unsigned first = 0)
	{
		PbrRender::DrawIndexed(static_cast<UINT>(count), first);
	};
	const auto drawWallRange = [&](unsigned count, unsigned first)
	{
		if (m_DungeonLayout) DrawDungeonWallInstances(deviceContext, first, count);
		else drawIndexed(count, first);
	};
	const auto wallDrawCount = m_DungeonLayout ?
		(m_DungeonDoorBatch < m_WallDrawBatches.size() ? m_DungeonDoorBatch : m_WallDrawBatches.size()) : m_Indices.size();
	const auto drawOpaqueWallRanges = [&]
	{
		unsigned first = 0;
		if (!shadowPass && PbrRender::IsBlendedMaterial())
		{
			for (const auto& batch : m_WallDrawBatches)
			{
				if (m_DungeonLayout && batch.FirstIndex >= wallDrawCount) continue;
				if (batch.Opacity < .999f) continue;
				const auto center = (batch.Min + batch.Max) * .5f;
				if (m_DungeonLayout)
					PbrRender::DrawIndexedInstanced(DungeonWallIndices, batch.IndexCount, batch.FirstIndex, &center);
				else
					PbrRender::DrawIndexed(batch.IndexCount, batch.FirstIndex, 0, &center);
			}
			return;
		}
		if (!shadowPass)
		{
			for (const auto& batch : m_WallDrawBatches)
			{
				if (m_DungeonLayout && batch.FirstIndex >= wallDrawCount) continue;
				if (batch.Opacity >= .999f) continue;
				if (batch.FirstIndex > first) drawWallRange(batch.FirstIndex - first, first);
				first = batch.FirstIndex + batch.IndexCount;
			}
		}
		if (first < wallDrawCount) drawWallRange(static_cast<unsigned>(wallDrawCount) - first, first);
	};

	if (m_DungeonLayout && !shadowPass)
	{
		// Prime the world depth with opaque dungeon faces so occluded stone
		// pixels skip lighting. The color pass uses the same geometry and depth test.
		deviceContext->PSSetShader(nullptr, nullptr, 0);
		if (!PbrRender::UsesAlphaTestOrBlend(PbrTuning::StageMaterial(PbrTuning::Surface::Wall)))
			drawOpaqueWallRanges();
		const auto drawDepth = [&](auto& vertices, auto& indices, std::size_t count)
		{
			if (count == 0) return;
			vertices.SetGPU();
			indices.SetGPU();
			deviceContext->DrawIndexed(static_cast<UINT>(count), 0, 0);
		};
		m_Shader.SetGPU();
		deviceContext->PSSetShader(nullptr, nullptr, 0);
		// Depth-only passes must leave cutout holes and blended surfaces for the color pass.
		if (!PbrRender::UsesAlphaTestOrBlend(PbrTuning::StageMaterial(PbrTuning::Surface::Floor)))
			drawDepth(m_FloorVertexBuffer, m_FloorIndexBuffer, m_FloorIndices.size());
		if (!PbrRender::UsesAlphaTestOrBlend(PbrTuning::StageMaterial(PbrTuning::Surface::Ceiling)))
			drawDepth(m_CeilingVertexBuffer, m_CeilingIndexBuffer, m_CeilingIndices.size());
		m_Shader.SetGPU();
		bindWallGeometry();
	}

	// Merge adjacent opaque batches. Shadows retain the complete architecture;
	// alpha walls are drawn only after the opaque actors have filled depth.
	auto* wallPointShader = m_TitlePreview ? nullptr : GetCulledPointLightShader(editedWall,
		editedWall && PbrRender::UsesAlphaTestOrBlend(PbrTuning::StageMaterial(PbrTuning::Surface::Wall)));
	const auto hasCompleteWallBounds = [&]
	{
		unsigned end = 0;
		for (const auto& batch : m_WallDrawBatches)
		{
			if (m_DungeonLayout && batch.FirstIndex >= wallDrawCount) continue;
			if (end > wallDrawCount || batch.FirstIndex != end || batch.IndexCount > wallDrawCount - end) return false;
			end += batch.IndexCount;
		}
		return end == wallDrawCount;
	};
	if (wallPointShader && hasCompleteWallBounds())
	{
		DrawWithCulledPointLights(deviceContext, wallPointShader, m_WallPointLightBuffer.Get(), m_Shader,
			[&](auto submit)
			{
				for (const auto& batch : m_WallDrawBatches)
					if (batch.Opacity >= .999f && (!m_DungeonLayout || batch.FirstIndex < wallDrawCount))
						submit(batch.FirstIndex, batch.IndexCount, batch.Min, batch.Max);
			}, drawWallRange);
	}
	else
	{
		drawOpaqueWallRanges();
	}
	if (m_DungeonLayout) m_Shader.SetGPU();
	if (!m_TorchFixtureIndices.empty())
	{
		Renderer::SetWorldMatrix(&world);
		m_TorchFixtureVertexBuffer.SetGPU();
		m_TorchFixtureIndexBuffer.SetGPU();
		m_TorchFixtureMaterial->SetGPU();
		const bool anyFaded = std::any_of(m_StaticTorchFixtures.begin(), m_StaticTorchFixtures.end(),
			[&](const TorchFixtureDraw& fixture) { return WallAttachedOpacity(fixture.WallBatch) < .999f; });
		if (!anyFaded)
		{
			deviceContext->DrawIndexed(static_cast<UINT>(m_TorchFixtureIndices.size()), 0, 0);
			Renderer::NotifyDrawCall();
		}
		else for (const auto& fixture : m_StaticTorchFixtures)
		{
			if (WallAttachedOpacity(fixture.WallBatch) < .999f) continue;
			deviceContext->DrawIndexed(fixture.IndexCount, fixture.FirstIndex, 0);
			Renderer::NotifyDrawCall();
		}
		Renderer::SetWorldMatrix(&world);
	}
	if (!m_FloorIndices.empty())
	{
		m_FloorVertexBuffer.SetGPU();
		m_FloorIndexBuffer.SetGPU();
		(m_DungeonLayout ? g_DungeonWallResources->FloorTexture : m_FloorTexture).SetGPU();
		const bool editedFloor = (m_DungeonLayout ? g_DungeonWallResources->StoneMaterial : *m_Material)
			.SetGPU(&PbrTuning::StageMaterial(PbrTuning::Surface::Floor));
		StageSurface::Bind(PbrTuning::Surface::Floor);
		auto* floorPointShader = m_TitlePreview ? nullptr : GetCulledPointLightShader(editedFloor,
			editedFloor && PbrRender::UsesAlphaTestOrBlend(PbrTuning::StageMaterial(PbrTuning::Surface::Floor)));
		constexpr unsigned FloorIndicesPerSurface = 6;
		if (floorPointShader && m_FloorIndices.size() == FloorIndicesPerSurface * m_GroundSurfaces.size())
		{
			DrawWithCulledPointLights(deviceContext, floorPointShader, m_WallPointLightBuffer.Get(), m_Shader,
				[&](auto submit)
				{
					unsigned firstIndex = 0;
					for (const auto& surface : m_GroundSurfaces)
					{
						auto lower = surface.Corners[0];
						auto upper = lower;
						for (const auto& corner : surface.Corners)
						{
							lower = Vector3::Min(lower, corner);
							upper = Vector3::Max(upper, corner);
						}
						submit(firstIndex, FloorIndicesPerSurface, lower, upper);
						firstIndex += FloorIndicesPerSurface;
					}
				}, drawIndexed);
		}
		else
		{
			PbrRender::DrawIndexed(static_cast<UINT>(m_FloorIndices.size()), 0);
		}
	}

	if (!m_CeilingIndices.empty())
	{
		m_CeilingVertexBuffer.SetGPU();
		m_CeilingIndexBuffer.SetGPU();
		(m_DungeonLayout ? g_DungeonWallResources->CeilingTexture : m_CeilingTexture).SetGPU();
		(m_DungeonLayout ? g_DungeonWallResources->CeilingMaterial : *m_CeilingMaterial)
			.SetGPU(&PbrTuning::StageMaterial(PbrTuning::Surface::Ceiling));
		StageSurface::Bind(PbrTuning::Surface::Ceiling);
		PbrRender::DrawIndexed(static_cast<UINT>(m_CeilingIndices.size()), 0);
	}
	if (!shadowPass && !m_TitlePreview) DrawExteriorMask();

}

void FieldGround::DrawExteriorMask()
{
	if (m_ExteriorVertices.empty()) return;
	auto* context = Renderer::GetDeviceContext();
	m_ExteriorShader.SetGPU();
	m_ExteriorVertexBuffer.SetGPU();

	// Back-face culling leaves the lit interior intact. An opening is needed
	// only where this camera actually looks through the wall at an actor.
	unsigned first = 0;
	for (unsigned face = 0; face < m_OpenExteriorFaces.size(); ++face)
	{
		const bool removedDoor = m_DungeonDoorBatch < m_WallDrawBatches.size() &&
			face * ExteriorFaceVertexCount == m_WallDrawBatches[m_DungeonDoorBatch].ExteriorFirst;
		if (!m_OpenExteriorFaces[face] && !removedDoor) continue;
		const unsigned opening = face * ExteriorFaceVertexCount;
		if (opening > first)
		{
			context->Draw(opening - first, first);
			Renderer::NotifyDrawCall();
		}
		first = opening + ExteriorFaceVertexCount;
	}
	const auto count = static_cast<unsigned>(m_ExteriorVertices.size());
	if (count > first)
	{
		context->Draw(count - first, first);
		Renderer::NotifyDrawCall();
	}
}

void FieldGround::UpdateCameraVisibility(Camera* cam)
{
	const auto& tuning=GameTuning::Camera();
	// Turning off collision also lets the eye leave the room. The exterior
	// must open in that mode even though there is no selective wall sweep.
	const bool passThrough = tuning.CollisionEnabled < .5f || CameraVisibility::UseWallPassThrough(
		tuning.CollisionEnabled, tuning.WallPassThroughEnabled, tuning.WallFadeEnabled, tuning.WallOpacity);
	const float dt=CameraVisibility::Safe(Application::GetDeltaTime(),0,0,.1f);
	std::vector<Vector3> targets;
	std::vector<const GroundSurface*> viewedFloors;
	auto* game=Game::GetInstance();auto* player=game?game->GetFirstObject<Player>():nullptr;
	if(player && tuning.WallFadeEnabled>=.5f) {
		const auto addTarget = [&](const Vector3& feet) {
			for (float y : {1.2f, 2.8f, 4.2f}) targets.push_back(feet + Vector3(0, y, 0));
			if (!passThrough) return;
			for (const auto& floor : m_GroundSurfaces)
			{
				float enter, leave;
				if (ClipToFloorFootprint(feet, feet, floor.Corners, enter, leave) &&
					std::find(viewedFloors.begin(), viewedFloors.end(), &floor) == viewedFloors.end())
					viewedFloors.push_back(&floor);
			}
		};
		addTarget(player->GetPosition());
		const float range=CameraVisibility::Safe(tuning.WallFadeEnemyRange,24,1,80);
		const Matrix vp=cam->GetViewMatrix()*cam->GetProjectionMatrix();
		for(auto* enemy:game->GetObjects<Enemy>()) {
			if(!enemy||!enemy->IsAlive()||Vector3::DistanceSquared(enemy->GetPosition(),player->GetPosition())>range*range)continue;
			const auto p=enemy->GetPosition()+Vector3(0,2.8f,0);
			const auto clip=Vector4::Transform(Vector4(p.x,p.y,p.z,1),vp);
			if(clip.w>.01f && std::abs(clip.x)<clip.w*1.2f && std::abs(clip.y)<clip.w*1.3f &&
				(!passThrough || player->IsEnemyVisibleForHud(*enemy)))addTarget(enemy->GetPosition());
		}
	}
	const float radius=CameraVisibility::Safe(tuning.WallFadeRadius,.8f,0,3);
	const float opacity=CameraVisibility::Safe(tuning.WallOpacity,.22f,0,1);
	// The riposte view can orbit away from the ordinary camera position.
	const auto eye = cam->GetViewMatrix().Invert().Translation();
	const auto& view = cam->GetViewMatrix();
	const auto& projection = cam->GetProjectionMatrix();
	const Vector3 forward(view._13, view._23, view._33);
	// Cover the frustum immediately ahead of the lens, including screen edges
	// that may be blocked without hitting any of the character sample rays.
	const float frontDepth = .55f;
	const float frontRadius = frontDepth *
		std::sqrt(1.0f / (projection._11 * projection._11) + 1.0f / (projection._22 * projection._22));
	const auto front = eye + forward * frontDepth;
	std::vector<bool> immediate(m_WallDrawBatches.size(), false);
	for(std::size_t batchIndex = 0; batchIndex < m_WallDrawBatches.size(); ++batchIndex) {
		auto& batch = m_WallDrawBatches[batchIndex];
		float entry;
		const bool nearLens = !targets.empty() &&
			CameraVisibility::SegmentEntry(eye + forward * CameraVisibility::NearPlane, front,
				batch.Min, batch.Max, frontRadius, entry);
		const bool inside = passThrough && !targets.empty() && CameraVisibility::Contains(eye, batch.Min, batch.Max);
		bool looksThroughExterior = false;
		for (unsigned i = batch.ExteriorFirst; i < batch.ExteriorFirst + batch.ExteriorCount; i += ExteriorFaceVertexCount)
		{
			const auto* face = &m_ExteriorVertices[i];
			const Vector3 normal = face[0].normal;
			const bool looksAtRoom = passThrough && (eye - face[0].position).Dot(normal) > 0.0f &&
				std::any_of(viewedFloors.begin(), viewedFloors.end(), [&](const auto* floor) {
					// The whole nearby room is visible through its exterior walls, even
					// if the player-centre ray happens to cross a different wall at a corner.
					const Vector3 inward(-normal.x, 0.0f, -normal.z);
					const float faceDepth = (batch.Max - batch.Min).Dot(Vector3(std::abs(normal.x), 0, std::abs(normal.z)));
					const Vector3 offset = inward * std::clamp(faceDepth * .55f + .10f, .2f, 1.5f);
					float enter, leave;
					return ClipToFloorFootprint(face[0].position + offset, face[2].position + offset,
						floor->Corners, enter, leave) && leave - enter > .01f;
				});
			const bool open = looksAtRoom || (passThrough && std::any_of(targets.begin(), targets.end(), [&](const auto& target) {
				return LooksThroughExteriorFace(eye, target, face);
			}));
			m_OpenExteriorFaces[i / ExteriorFaceVertexCount] = open;
			looksThroughExterior |= open;
		}
		bool blocked = nearLens || inside || looksThroughExterior;
		for(const auto& target:targets) {
			if (blocked) break;
			float t;
			// Desired position keeps the same wall selected while collision moves
			// the camera in front of it; the actual camera covers enemy occlusion.
			if((CameraVisibility::SegmentEntry(eye,target,batch.Min,batch.Max,radius,t)&&t<.98f) ||
			   (!cam->IsRiposteCameraActive() &&
				CameraVisibility::SegmentEntry(cam->GetDesiredPosition(),target,batch.Min,batch.Max,radius,t)&&t<.98f)) {blocked=true;break;}
		}
		batch.HoldSec=blocked?.12f:(std::max)(0.f,batch.HoldSec-dt);
		immediate[batchIndex] = nearLens || inside || looksThroughExterior;
	}
	if (m_DungeonLayout)
	{
		// Open the two faces of the corner crossed by a sight ray. Read only the
		// original hits so a corner does not propagate around the whole dungeon.
		std::vector<bool> cornerHit(m_WallDrawBatches.size(), false);
		std::vector<bool> cornerImmediate(m_WallDrawBatches.size(), false);
		for (std::size_t i = 0; i < m_WallDrawBatches.size(); ++i)
		{
			const auto& a = m_WallDrawBatches[i];
			if (a.HoldSec <= 0 || !a.Groupable) continue;
			for (std::size_t j = 0; j < m_WallDrawBatches.size(); ++j)
			{
				const auto& b = m_WallDrawBatches[j];
				if (!b.Groupable || std::abs(a.FaceNormal.Dot(b.FaceNormal)) > .01f) continue;
				for (const Vector3 corner : {a.EdgeStart, a.EdgeEnd})
				{
					if (Vector3::DistanceSquared(corner, b.EdgeStart) > .01f &&
						Vector3::DistanceSquared(corner, b.EdgeEnd) > .01f) continue;
					const Vector3 low = corner + Vector3(-radius, 0, -radius);
					const Vector3 high = corner + Vector3(radius, 12, radius);
					float entry;
					const bool crossesCorner = CameraVisibility::Contains(eye, low, high) ||
						std::any_of(targets.begin(), targets.end(), [&](const Vector3& target) {
							return CameraVisibility::SegmentEntry(eye, target, low, high, radius, entry);
						});
					if (crossesCorner) { cornerHit[j] = true; cornerImmediate[j] = cornerImmediate[j] || immediate[i]; }
				}
			}
		}
		for (std::size_t i = 0; i < cornerHit.size(); ++i)
			if (cornerHit[i]) { m_WallDrawBatches[i].HoldSec = .12f; immediate[i] = immediate[i] || cornerImmediate[i]; }
	}
	// Group membership is resolved when geometry is built. A hit on one segment
	// opens the complete contiguous edge without selecting parallel corridors.
	for (const auto& group : m_WallFadeGroups)
	{
		const bool blocked = std::any_of(group.begin(), group.end(), [&](std::size_t index) {
			return m_WallDrawBatches[index].HoldSec > 0.0f;
		});
		const bool openNow = std::any_of(group.begin(), group.end(), [&](std::size_t index) {
			return immediate[index];
		});
		const float targetOpacity = !targets.empty() && blocked ? opacity : 1.0f;
		for (std::size_t index : group)
		{
			auto& batch = m_WallDrawBatches[index];
			batch.Opacity = CameraVisibility::ApproachOpacity(batch.Opacity, targetOpacity, dt,
				tuning.WallFadeInSec, tuning.WallFadeOutSec);
			if (openNow && !targets.empty()) batch.Opacity = (std::min)(batch.Opacity, opacity);
			// An L corner is one visibility opening. Do not leave the adjoining
			// exterior mask opaque while both wall faces are faded.
			if (openNow && !targets.empty())
				for (unsigned face = batch.ExteriorFirst; face < batch.ExteriorFirst + batch.ExteriorCount; face += ExteriorFaceVertexCount)
					m_OpenExteriorFaces[face / ExteriorFaceVertexCount] = true;
		}
	}
}

std::size_t FieldGround::GetFadedWallCount() const
{
	return std::count_if(m_WallDrawBatches.begin(),m_WallDrawBatches.end(),[](const auto& b){return b.Opacity<.999f;});
}

float FieldGround::GetDungeonTorchOpacity(std::size_t mount) const
{
	if (mount >= m_DungeonTorchWallBatches.size()) return 1.0f;
	return WallAttachedOpacity(m_DungeonTorchWallBatches[mount]);
}

float FieldGround::GetStaticTorchOpacity(int lightIndex) const
{
	const auto it = std::find_if(m_StaticTorchFixtures.begin(), m_StaticTorchFixtures.end(),
		[&](const TorchFixtureDraw& fixture) { return fixture.LightIndex == lightIndex; });
	return it == m_StaticTorchFixtures.end() ? 1.0f : WallAttachedOpacity(it->WallBatch);
}

float FieldGround::WallAttachedOpacity(std::size_t index) const
{
	if (index >= m_WallDrawBatches.size()) return 1.0f;
	const auto& tuning = GameTuning::Camera();
	const float wallTarget = std::clamp(tuning.WallOpacity, 0.0f, 1.0f);
	if (wallTarget >= .999f) return 1.0f;
	const float fade = std::clamp((1.0f - m_WallDrawBatches[index].Opacity) /
		(1.0f - wallTarget), 0.0f, 1.0f);
	return 1.0f - fade * (1.0f - std::clamp(tuning.TorchFadeOpacity, 0.0f, 1.0f));
}

void FieldGround::DrawTransparent(Camera* cam)
{
	if(!cam||Renderer::IsShadowPass()||!GetFadedWallCount())return;
	std::vector<const WallDrawBatch*> sorted;
	for(const auto& batch:m_WallDrawBatches)if(batch.Opacity<.999f)sorted.push_back(&batch);
	const auto eye=cam->GetViewMatrix().Invert().Translation();
	std::sort(sorted.begin(),sorted.end(),[&](auto* a,auto* b){return Vector3::DistanceSquared((a->Min+a->Max)*.5f,eye)>Vector3::DistanceSquared((b->Min+b->Max)*.5f,eye);});
	auto* context=Renderer::GetDeviceContext();
	ID3D11DepthStencilState* depth=nullptr;UINT stencil=0;context->OMGetDepthStencilState(&depth,&stencil);
	ID3D11BlendState* blend=nullptr;FLOAT factors[4];UINT mask;context->OMGetBlendState(&blend,factors,&mask);
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterizer;
	context->RSGetState(rasterizer.GetAddressOf());
	// Existing "disabled" state disables depth writes, while retaining LESS_EQUAL.
	Renderer::SetDepthEnable(false);Renderer::SetBlendState(BS_ALPHABLEND);
	cam->SetCamera();Matrix world=Matrix::Identity;Renderer::SetWorldMatrix(&world);Renderer::SetUV(0,0,1,1);
	Renderer::SetModelPbrTarget(ModelPbrTarget::Count);
	context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	if (!m_DungeonLayout && m_TorchFixtureMaterial)
	{
		m_Shader.SetGPU();
		m_Texture.SetGPU();
		m_TorchFixtureVertexBuffer.SetGPU();
		m_TorchFixtureIndexBuffer.SetGPU();
		m_TorchFixtureMaterial->SetGPU();
		for (const auto& fixture : m_StaticTorchFixtures)
		{
			const float alpha = WallAttachedOpacity(fixture.WallBatch);
			if (alpha <= 0.0f || alpha >= .999f) continue;
			MATERIAL material = FlameTorch::WallFixtureMaterial();
			material.Diffuse.w = alpha;
			m_TorchFixtureMaterial->SetMaterial(material);
			context->DrawIndexed(fixture.IndexCount, fixture.FirstIndex, 0);
			Renderer::NotifyDrawCall();
		}
		m_TorchFixtureMaterial->SetMaterial(FlameTorch::WallFixtureMaterial());
	}
	m_Shader.SetGPU();
	if (m_DungeonLayout)
	{
		BindDungeonWallGeometry(context, false);
		g_DungeonWallResources->WallTexture.SetGPU();
	}
	else
	{
		m_VertexBuffer.SetGPU();
		m_IndexBuffer.SetGPU();
		m_Texture.SetGPU();
	}
	auto& wallMaterial = m_DungeonLayout ? g_DungeonWallResources->StoneMaterial : *m_Material;
	const bool editedWall = wallMaterial.SetGPU(&PbrTuning::StageMaterial(PbrTuning::Surface::Wall));
	StageSurface::Bind(PbrTuning::Surface::Wall);
	auto* pointShader = GetCulledPointLightShader(editedWall,
		editedWall && PbrRender::UsesAlphaTestOrBlend(PbrTuning::StageMaterial(PbrTuning::Surface::Wall)));
	Microsoft::WRL::ComPtr<ID3D11Buffer> previousPointLightBuffer;
	if (pointShader)
	{
		context->PSGetConstantBuffers(WallPointLightBufferSlot, 1, previousPointLightBuffer.GetAddressOf());
		context->PSSetConstantBuffers(WallPointLightBufferSlot, 1, m_WallPointLightBuffer.GetAddressOf());
		context->PSSetShader(pointShader, nullptr, 0);
	}
	const auto& pointLights = SceneLighting::GetPointLights();
	bool insideRasterizerActive = false;
	for(const auto* batch:sorted) {
		if (m_DungeonDoorBatch < m_WallDrawBatches.size() &&
			batch == &m_WallDrawBatches[m_DungeonDoorBatch]) continue;
		const bool inside = CameraVisibility::Contains(eye, batch->Min, batch->Max);
		if (inside && !m_InsideWallRasterizer)
		{
			D3D11_RASTERIZER_DESC desc{};
			if (rasterizer)
				rasterizer->GetDesc(&desc);
			else
			{
				desc.FillMode = D3D11_FILL_SOLID;
				desc.DepthClipEnable = TRUE;
			}
			// Show the inside face of the wall while the eye passes through it.
			desc.CullMode = D3D11_CULL_NONE;
			Renderer::GetDevice()->CreateRasterizerState(&desc, m_InsideWallRasterizer.GetAddressOf());
		}
		const bool useInsideRasterizer = inside && m_InsideWallRasterizer.Get();
		if (useInsideRasterizer != insideRasterizerActive)
		{
			context->RSSetState(useInsideRasterizer ? m_InsideWallRasterizer.Get() : rasterizer.Get());
			insideRasterizerActive = useInsideRasterizer;
		}
		wallMaterial.SetDiffuse(Color(.58f,.61f,.66f,batch->Opacity));wallMaterial.Update();
		if (pointShader)
		{
			const auto selected = SelectWallPointLights(pointLights, batch->Min, batch->Max);
			context->UpdateSubresource(m_WallPointLightBuffer.Get(), 0, nullptr, &selected, 0, 0);
		}
		if (m_DungeonLayout) DrawDungeonWallInstances(context, batch->FirstIndex, batch->IndexCount);
		else
		{
			context->DrawIndexed(batch->IndexCount, batch->FirstIndex, 0);
			Renderer::NotifyDrawCall();
		}
	}
	wallMaterial.SetDiffuse(Color(.58f,.61f,.66f,1));wallMaterial.Update();
	if (pointShader)
	{
		context->PSSetConstantBuffers(WallPointLightBufferSlot, 1, previousPointLightBuffer.GetAddressOf());
		m_Shader.SetGPU();
	}
	if (m_DungeonLayout && !pointShader) m_Shader.SetGPU();
	if (insideRasterizerActive) context->RSSetState(rasterizer.Get());
	context->OMSetDepthStencilState(depth,stencil);context->OMSetBlendState(blend,factors,mask);
	if(depth)depth->Release();if(blend)blend->Release();
}

void FieldGround::Uninit()
{
	m_InsideWallRasterizer.Reset();
	m_WallPointLightShader.Reset();
	m_WallPbrPointLightShader.Reset();
	m_WallPointLightBuffer.Reset();
	m_Material.reset();
	m_CeilingMaterial.reset();
	m_TorchFixtureMaterial.reset();
	m_Vertices.clear();
	m_Indices.clear();
	m_FloorVertices.clear();
	m_FloorIndices.clear();
	m_CeilingVertices.clear();
	m_CeilingIndices.clear();
	m_ExteriorVertices.clear();
	m_OpenExteriorFaces.clear();
	m_TorchFixtureVertices.clear();
	m_TorchFixtureIndices.clear();
	m_StaticTorchFixtures.clear();
	m_VisionObstacles.clear();
	m_GroundSurfaces.clear();
	m_WallDrawBatches.clear();
	m_WallFadeGroups.clear();
	m_DungeonTorchWalls.clear();
	m_DungeonTorchWallBatches.clear();
	if (m_DungeonWallInstances)
	{
		ID3D11Buffer* buffer = nullptr;
		const unsigned zero = 0;
		Renderer::GetDeviceContext()->IASetVertexBuffers(1, 1, &buffer, &zero, &zero);
		m_DungeonWallInstances.Reset();
	}
	m_EffectSurfaces.Clear();
	m_DungeonLayout.reset();
}

bool FieldGround::RaycastVisionObstacle(
	const Vector3& rayStart,
	const Vector3& rayEnd,
	Vector3& hitPosition,
	std::string& hitName) const
{
	bool found = false;
	float nearestRate = 1.0f;
	for (const VisionObstacle& obstacle : m_VisionObstacles)
	{
		float hitRate = 0.0f;
		if (!SegmentIntersectsAabb(rayStart, rayEnd, obstacle.Min, obstacle.Max, hitRate)) continue;
		if (hitRate < 0.0f || hitRate > nearestRate) continue;
		nearestRate = hitRate;
		hitName = obstacle.Name;
		found = true;
	}
	if (found) hitPosition = Vector3::Lerp(rayStart, rayEnd, nearestRate);
	return found;
}

bool FieldGround::IsEnemyMovementBlocked(const Vector3& nextPosition, float radius) const
{
	if (m_DungeonLayout) return !IsDungeonFloorClear(nextPosition, nextPosition, radius);
	const float expandedRadius = (std::max)(radius, 0.0f);
	for (const VisionObstacle& obstacle : m_VisionObstacles)
	{
		const bool verticalOverlap =
			nextPosition.y + ActorCollisionHeight >= obstacle.Min.y && nextPosition.y <= obstacle.Max.y + 0.25f;
		if (verticalOverlap &&
			nextPosition.x >= obstacle.Min.x - expandedRadius &&
			nextPosition.x <= obstacle.Max.x + expandedRadius &&
			nextPosition.z >= obstacle.Min.z - expandedRadius &&
			nextPosition.z <= obstacle.Max.z + expandedRadius)
		{
			return true;
		}
	}
	return false;
}

Vector3 FieldGround::ResolveActorMovement(
	const Vector3& previousPosition,
	const Vector3& desiredPosition,
	float radius) const
{
	auto collides = [this, radius](const Vector3& position)
	{
		if (m_DungeonLayout) return !IsDungeonFloorClear(position, position, radius);
		const float safeRadius = (std::max)(radius, 0.0f);
		for (const VisionObstacle& obstacle : m_VisionObstacles)
		{
			const bool verticalOverlap =
				position.y + ActorCollisionHeight >= obstacle.Min.y && position.y <= obstacle.Max.y + 0.25f;
			if (!verticalOverlap) continue;
			if (position.x >= obstacle.Min.x - safeRadius &&
				position.x <= obstacle.Max.x + safeRadius &&
				position.z >= obstacle.Min.z - safeRadius &&
				position.z <= obstacle.Max.z + safeRadius)
			{
				return true;
			}
		}
		return false;
	};

	// Resolve X and Z separately so diagonal movement can slide along walls.
	Vector3 result = previousPosition;
	result.y = desiredPosition.y;
	Vector3 xCandidate = result;
	xCandidate.x = desiredPosition.x;
	if (m_DungeonLayout ? IsDungeonFloorClear(result, xCandidate, radius) : !collides(xCandidate))
		result.x = xCandidate.x;
	Vector3 zCandidate = result;
	zCandidate.z = desiredPosition.z;
	if (m_DungeonLayout ? IsDungeonFloorClear(result, zCandidate, radius) : !collides(zCandidate))
		result.z = zCandidate.z;
	return result;
}

Vector3 FieldGround::ClipCameraPosition(
	const Vector3& focusPosition,
	const Vector3& desiredPosition,
	float margin,
	bool skipFadeableWalls) const
{
	const float radius=CameraVisibility::Safe(margin,.32f,.12f,5.f);
	float nearest=1;
	for(const auto& obstacle:m_VisionObstacles) {
		if (skipFadeableWalls && obstacle.CameraPassThrough) continue;
		float t;
		if(CameraVisibility::SegmentEntry(focusPosition,desiredPosition,obstacle.Min,obstacle.Max,radius,t))nearest=(std::min)(nearest,t);
	}
	// Include actual floor/stair/ceiling faces; actor movement and AI still use
	// their original colliders. This prevents a downward orbit entering the floor.
	SurfaceCollision::Hit hit;unsigned tests=0;
	if(m_EffectSurfaces.Sweep(focusPosition,desiredPosition,radius,hit,tests,false,skipFadeableWalls))nearest=(std::min)(nearest,hit.Fraction);
	if(nearest>=1)return desiredPosition;
	const float distance=Vector3::Distance(focusPosition,desiredPosition);
	return Vector3::Lerp(focusPosition,desiredPosition,(std::max)(0.f,nearest-.002f/(std::max)(distance,.001f)));
}

bool FieldGround::RaycastGround(
	const Vector3& rayStart,
	float rayLength,
	Vector3& hitPosition,
	Vector3& hitNormal) const
{
	const float length = (std::max)(rayLength, 0.0f);
	if (m_DungeonLayout)
	{
		if (rayStart.y < -0.001f || rayStart.y > length || !IsDungeonFloorClear(rayStart, rayStart, 0.0f))
			return false;
		hitPosition = Vector3(rayStart.x, 0.0f, rayStart.z);
		hitNormal = Vector3::UnitY;
		return true;
	}
	float nearestDistance = (std::numeric_limits<float>::max)();
	bool found = false;
	auto sampleTriangle = [&rayStart](const Vector3& a, const Vector3& b, const Vector3& c, float& height, Vector3& normal)
	{
		const float denominator = (b.z-c.z)*(a.x-c.x)+(c.x-b.x)*(a.z-c.z);
		if (std::fabs(denominator) < 0.00001f) return false;
		const float wa = ((b.z-c.z)*(rayStart.x-c.x)+(c.x-b.x)*(rayStart.z-c.z))/denominator;
		const float wb = ((c.z-a.z)*(rayStart.x-c.x)+(a.x-c.x)*(rayStart.z-c.z))/denominator;
		const float wc = 1.0f-wa-wb;
		if (wa < -0.0001f || wb < -0.0001f || wc < -0.0001f) return false;
		height = wa*a.y+wb*b.y+wc*c.y;
		normal = (b-a).Cross(c-a); if (normal.LengthSquared() < 0.00001f) normal=Vector3::UnitY; else normal.Normalize();
		if (normal.y < 0.0f) normal=-normal;
		return true;
	};
	for (const GroundSurface& surface : m_GroundSurfaces)
	{
		float height=0.0f; Vector3 normal=Vector3::UnitY;
		if (!sampleTriangle(surface.Corners[0],surface.Corners[1],surface.Corners[2],height,normal) &&
			!sampleTriangle(surface.Corners[2],surface.Corners[1],surface.Corners[3],height,normal)) continue;
		const float distance = rayStart.y - height;
		if (distance < -0.001f || distance > length || distance >= nearestDistance) continue;
		nearestDistance = distance;
		hitPosition = Vector3(rayStart.x, height, rayStart.z);
		hitNormal = normal;
		found = true;
	}
	return found;
}

std::size_t FieldGround::GetObstacleCount() const
{
	return m_VisionObstacles.size();
}

std::size_t FieldGround::GetGroundSurfaceCount() const
{
	return m_GroundSurfaces.size();
}

namespace
{
	int DungeonCell(float coordinate)
	{
		return static_cast<int>(std::floor((coordinate - RandomDungeon::CellBoundary(0)) /
			RandomDungeon::CellSize));
	}
}

bool FieldGround::IsDungeonFloorClear(const Vector3& from, const Vector3& to, float radius) const
{
	if (!std::isfinite(from.x) || !std::isfinite(from.z) || !std::isfinite(to.x) ||
		!std::isfinite(to.z) || !std::isfinite(radius)) return false;
	const float clearance = (std::max)(0.0f, radius);
	if ((!m_DungeonBossDoorOpen || m_DungeonBossDoorSealed) && RandomDungeon::BossDoorBlocks(*m_DungeonLayout,
		{from.x, from.z}, {to.x, to.z}, clearance)) return false;
	const float left = (std::min)(from.x, to.x) - clearance;
	const float right = (std::max)(from.x, to.x) + clearance;
	const float top = (std::min)(from.z, to.z) - clearance;
	const float bottom = (std::max)(from.z, to.z) + clearance;
	if (left < RandomDungeon::CellBoundary(0) || top < RandomDungeon::CellBoundary(0) ||
		right >= RandomDungeon::CellBoundary(RandomDungeon::Side) ||
		bottom >= RandomDungeon::CellBoundary(RandomDungeon::Side)) return false;
	for (int z = DungeonCell(top); z <= DungeonCell(bottom); ++z)
		for (int x = DungeonCell(left); x <= DungeonCell(right); ++x)
			if (!m_DungeonLayout->IsFloor(x, z)) return false;
	return true;
}

bool FieldGround::FindDungeonPath(const Vector3& from, const Vector3& to, float radius,
	std::vector<Vector3>& path) const
{
	path.clear();
	if (!m_DungeonLayout || !IsDungeonFloorClear(from, from, radius) ||
		!IsDungeonFloorClear(to, to, radius)) return false;
	if (IsDungeonFloorClear(from, to, radius))
	{
		path.push_back(to);
		return true;
	}

	constexpr int side = RandomDungeon::Side;
	const auto inGrid = [](int x, int z) { return x >= 0 && x < side && z >= 0 && z < side; };
	const auto center = [](int x, int z) {
		const auto point = RandomDungeon::CellCenter(x, z);
		return Vector3(point.x, 0.0f, point.z);
	};
	std::array<int, side * side> parent;
	parent.fill(-2); // -2 unseen, -1 an initial neighbor of the actor.
	std::array<int, side * side> queue{};
	std::size_t count = 0;
	const int startX = DungeonCell(from.x), startZ = DungeonCell(from.z);
	const int goalX = DungeonCell(to.x), goalZ = DungeonCell(to.z);
	for (int z = startZ - 1; z <= startZ + 1; ++z)
		for (int x = startX - 1; x <= startX + 1; ++x)
			if (inGrid(x, z) && IsDungeonFloorClear(from, center(x, z), radius))
			{
				const int index = z * side + x;
				parent[index] = -1;
				queue[count++] = index;
			}
	constexpr int offsets[][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
	for (std::size_t head = 0; head < count; ++head)
	{
		const int current = queue[head];
		const int x = current % side, z = current / side;
		const Vector3 position = center(x, z);
		if (std::abs(x - goalX) <= 1 && std::abs(z - goalZ) <= 1 &&
			IsDungeonFloorClear(position, to, radius))
		{
			path.push_back(to);
			for (int step = current; step >= 0; step = parent[step])
				path.push_back(center(step % side, step / side));
			std::reverse(path.begin(), path.end());
			return true;
		}
		for (const auto& offset : offsets)
		{
			const int nx = x + offset[0], nz = z + offset[1];
			if (!inGrid(nx, nz)) continue;
			const int next = nz * side + nx;
			if (parent[next] != -2 || !IsDungeonFloorClear(position, center(nx, nz), radius)) continue;
			parent[next] = current;
			queue[count++] = next;
		}
	}
	return false;
}

void FieldGround::BuildWallFadeGroups()
{
	m_WallFadeGroups.clear();
	const std::size_t count = m_WallDrawBatches.size();
	std::vector<std::size_t> parent(count);
	for (std::size_t i = 0; i < count; ++i) parent[i] = i;
	const auto root = [&](std::size_t index) {
		while (parent[index] != index)
		{
			parent[index] = parent[parent[index]];
			index = parent[index];
		}
		return index;
	};
	const auto horizontal = [](Vector3 value) { value.y = 0.0f; return value; };
	for (std::size_t i = 0; i < count; ++i)
	{
		const auto& a = m_WallDrawBatches[i];
		if (!a.Groupable) continue;
		const Vector3 a0 = horizontal(a.EdgeStart), a1 = horizontal(a.EdgeEnd);
		Vector3 tangent = a1 - a0;
		const float length = tangent.Length();
		if (length < .01f) continue;
		tangent /= length;
		for (std::size_t j = i + 1; j < count; ++j)
		{
			const auto& b = m_WallDrawBatches[j];
			if (!b.Groupable) continue;
			const Vector3 b0 = horizontal(b.EdgeStart), b1 = horizontal(b.EdgeEnd);
			Vector3 direction = b1 - b0;
			if (direction.LengthSquared() < .0001f) continue;
			direction.Normalize();
			// Join perpendicular faces only when their physical endpoints meet.
			// This keeps unrelated nearby corridors in separate fade groups.
			if (std::abs(a.FaceNormal.Dot(b.FaceNormal)) < .01f)
			{
				// Dungeon corners are opened locally; unioning them would fade the entire perimeter.
				if (m_DungeonLayout) continue;
				const float toleranceSquared = .12f * .12f;
				if (Vector3::DistanceSquared(a0, b0) <= toleranceSquared ||
					Vector3::DistanceSquared(a0, b1) <= toleranceSquared ||
					Vector3::DistanceSquared(a1, b0) <= toleranceSquared ||
					Vector3::DistanceSquared(a1, b1) <= toleranceSquared)
					parent[root(j)] = root(i);
				continue;
			}
			if (std::abs(a.FaceNormal.Dot(b.FaceNormal)) < .999f) continue;
			if (std::abs(tangent.Dot(direction)) < .999f) continue;
			const auto distanceToLine = [&](const Vector3& point) {
				const Vector3 offset = point - a0;
				return (offset - tangent * offset.Dot(tangent)).Length();
			};
			// Matching direction alone would merge parallel passages. Both ends
			// must lie on the same physical face and their spans must touch.
			if (distanceToLine(b0) > .12f || distanceToLine(b1) > .12f) continue;
			const float bStart = (b0 - a0).Dot(tangent);
			const float bEnd = (b1 - a0).Dot(tangent);
			const float low = (std::min)(bStart, bEnd), high = (std::max)(bStart, bEnd);
			if (high < -.12f || low > length + .12f) continue;
			parent[root(j)] = root(i);
		}
	}
	std::vector<std::size_t> groupOfRoot(count, count);
	for (std::size_t i = 0; i < count; ++i)
	{
		const std::size_t representative = root(i);
		auto& group = groupOfRoot[representative];
		if (group == count)
		{
			group = m_WallFadeGroups.size();
			m_WallFadeGroups.emplace_back();
		}
		m_WallDrawBatches[i].FadeGroup = group;
		m_WallFadeGroups[group].push_back(i);
	}
	// Fixed-stage brackets share a mesh but retain separate index ranges.
	for (auto& fixture : m_StaticTorchFixtures)
	{
		float best = 9.0f;
		for (std::size_t i = 0; i < count; ++i)
		{
			const auto& wall = m_WallDrawBatches[i];
			if (!wall.Groupable) continue;
			const float dx = fixture.Position.x - std::clamp(fixture.Position.x, wall.Min.x, wall.Max.x);
			const float dz = fixture.Position.z - std::clamp(fixture.Position.z, wall.Min.z, wall.Max.z);
			const float distance = dx * dx + dz * dz;
			if (distance < best) { best = distance; fixture.WallBatch = i; }
		}
	}
}

void FieldGround::BuildMesh()
{
	m_DungeonDoorBatch = static_cast<std::size_t>(-1);
	++m_SurfaceRevision;
	m_WallDrawBatches.clear();
	m_WallFadeGroups.clear();
	m_ExteriorVertices.clear();
	m_Vertices.clear();
	m_Indices.clear();
	m_FloorVertices.clear();
	m_FloorIndices.clear();
	m_CeilingVertices.clear();
	m_CeilingIndices.clear();
	m_TorchFixtureVertices.clear();
	m_TorchFixtureIndices.clear();
	m_StaticTorchFixtures.clear();
	m_VisionObstacles.clear();
	m_GroundSurfaces.clear();
	m_DungeonTorchWalls.clear();
	m_DungeonTorchWallBatches.clear();
	m_EffectSurfaces.Clear();
	m_EditorRevision = StageObjectEditor::GetRevision();

	const Color corridorFloorColor(0.43f, 0.48f, 0.58f, 1.0f);
	const Color combatFloorColor(0.58f, 0.55f, 0.55f, 1.0f);
	const Color finalFloorColor(0.55f, 0.52f, 0.60f, 1.0f);
	const Color wallColor(0.39f, 0.43f, 0.53f, 1.0f);
	const Color ceilingColor(0.30f, 0.34f, 0.43f, 1.0f);
	const Color pillarColor(0.36f, 0.38f, 0.47f, 1.0f);

	auto addFace = [](std::vector<VERTEX_3D>& vertices, std::vector<unsigned int>& indices,
		const Vector3& a, const Vector3& b, const Vector3& c, const Vector3& d,
		const Vector3& normal, const Color& color, float repeatU, float repeatV)
	{
		const unsigned int base = static_cast<unsigned int>(vertices.size());
		VERTEX_3D face[4]{};
		face[0].position = a; face[0].uv = Vector2(0.0f, repeatV);
		face[1].position = b; face[1].uv = Vector2(0.0f, 0.0f);
		face[2].position = c; face[2].uv = Vector2(repeatU, repeatV);
		face[3].position = d; face[3].uv = Vector2(repeatU, 0.0f);
		for (VERTEX_3D& vertex : face)
		{
			vertex.normal = normal;
			vertex.color = color;
			vertices.emplace_back(vertex);
		}
		indices.insert(indices.end(), { base, base + 1, base + 2, base + 2, base + 1, base + 3 });
	};

	auto addBoxGeometry = [&addFace](std::vector<VERTEX_3D>& vertices, std::vector<unsigned int>& indices,
		const Vector3& minimum, const Vector3& maximum, const Color& color)
	{
		const float sizeX = (std::max)(maximum.x - minimum.x, 0.1f);
		const float sizeY = (std::max)(maximum.y - minimum.y, 0.1f);
		const float sizeZ = (std::max)(maximum.z - minimum.z, 0.1f);
		const float uvX = (std::max)(sizeX / 3.0f, 0.25f);
		const float uvY = (std::max)(sizeY / 3.0f, 0.25f);
		const float uvZ = (std::max)(sizeZ / 3.0f, 0.25f);
		addFace(vertices, indices,
			Vector3(minimum.x, minimum.y, minimum.z), Vector3(minimum.x, maximum.y, minimum.z),
			Vector3(maximum.x, minimum.y, minimum.z), Vector3(maximum.x, maximum.y, minimum.z),
			-Vector3::UnitZ, color, uvX, uvY);
		addFace(vertices, indices,
			Vector3(maximum.x, minimum.y, maximum.z), Vector3(maximum.x, maximum.y, maximum.z),
			Vector3(minimum.x, minimum.y, maximum.z), Vector3(minimum.x, maximum.y, maximum.z),
			Vector3::UnitZ, color, uvX, uvY);
		addFace(vertices, indices,
			Vector3(minimum.x, minimum.y, maximum.z), Vector3(minimum.x, maximum.y, maximum.z),
			Vector3(minimum.x, minimum.y, minimum.z), Vector3(minimum.x, maximum.y, minimum.z),
			-Vector3::UnitX, color, uvZ, uvY);
		addFace(vertices, indices,
			Vector3(maximum.x, minimum.y, minimum.z), Vector3(maximum.x, maximum.y, minimum.z),
			Vector3(maximum.x, minimum.y, maximum.z), Vector3(maximum.x, maximum.y, maximum.z),
			Vector3::UnitX, color, uvZ, uvY);
		addFace(vertices, indices,
			Vector3(minimum.x, maximum.y, minimum.z), Vector3(minimum.x, maximum.y, maximum.z),
			Vector3(maximum.x, maximum.y, minimum.z), Vector3(maximum.x, maximum.y, maximum.z),
			Vector3::UnitY, color, uvX, uvZ);
	};

	auto applyTransform = [](std::vector<VERTEX_3D>& vertices, std::size_t first,
		const Vector3& baseCenter, const StageObjectEditor::Transform& transform)
	{
		const Matrix rotation = Matrix::CreateFromYawPitchRoll(transform.Rotation.y, transform.Rotation.x, transform.Rotation.z);
		for (std::size_t i=first; i<vertices.size(); ++i) {
			Vector3 local=vertices[i].position-baseCenter;
			local=Vector3(local.x*transform.Scale.x,local.y*transform.Scale.y,local.z*transform.Scale.z);
			vertices[i].position=Vector3::Transform(local,rotation)+transform.Position;
			vertices[i].normal=Vector3::TransformNormal(vertices[i].normal,rotation); vertices[i].normal.Normalize();
		}
	};
	auto boundsOf = [](const std::vector<VERTEX_3D>& vertices, std::size_t first)
	{
		Vector3 minimum((std::numeric_limits<float>::max)()), maximum(-(std::numeric_limits<float>::max)());
		for (std::size_t i=first;i<vertices.size();++i) { minimum=Vector3::Min(minimum,vertices[i].position); maximum=Vector3::Max(maximum,vertices[i].position); }
		return std::pair<Vector3,Vector3>(minimum,maximum);
	};
	// Register the same transformed faces used for rendering, with stable IDs.
    auto registerFaces = [this](const std::vector<VERTEX_3D>& vertices, size_t first, const std::string& id, bool cameraPassThrough = false) {
        for(size_t i=first;i+3<vertices.size();i+=4)
        {
            const int kind=&vertices==&m_FloorVertices?1:(&vertices==&m_CeilingVertices?2:0);
            m_EffectSurfaces.Add({vertices[i].position,vertices[i+1].position,vertices[i+3].position,vertices[i+2].position},vertices[i].normal,id,cameraPassThrough,
                kind,{vertices[i].uv,vertices[i+1].uv,vertices[i+3].uv,vertices[i+2].uv});
        }
    };
	if (m_DungeonLayout)
	{
		constexpr float ceiling = 12.0f;
		constexpr int side = RandomDungeon::Side;
		const auto floor = [this](int x, int z) { return m_DungeonLayout->IsFloor(x, z); };
		const auto boundary = RandomDungeon::CellBoundary;
		// Use the same floor occupancy for draws, ground checks and movement.
		// Merge neighboring strips before building collision and rendering data.
		std::array<bool, side * side> used{};
		for (int z = 0; z < side; ++z)
			for (int x = 0; x < side; ++x)
			{
				if (!floor(x, z) || used[z * side + x]) continue;
				int xEnd = x + 1;
				while (xEnd < side && floor(xEnd, z) && !used[z * side + xEnd]) ++xEnd;
				const auto canExtend = [&](int row) {
					for (int column = x; column < xEnd; ++column)
						if (!floor(column, row) || used[row * side + column]) return false;
					return true;
				};
				int zEnd = z + 1;
				while (zEnd < side && canExtend(zEnd)) ++zEnd;
				for (int row = z; row < zEnd; ++row)
					std::fill(used.begin() + row * side + x, used.begin() + row * side + xEnd, true);

				const float x0 = boundary(x), x1 = boundary(xEnd), z0 = boundary(z), z1 = boundary(zEnd);
				const std::string id = "dungeon.floor." + std::to_string(m_GroundSurfaces.size());
				GroundSurface surface{{{x0, 0, z1}, {x1, 0, z1}, {x0, 0, z0}, {x1, 0, z0}}, id};
				std::size_t first = m_FloorVertices.size();
				// This quad order runs U along Z and V along X. Use world-sized
				// tiles even when the merged rectangle is a long, narrow strip.
				addFace(m_FloorVertices, m_FloorIndices, surface.Corners[0], surface.Corners[1],
					surface.Corners[2], surface.Corners[3], Vector3::UnitY, corridorFloorColor,
					(z1 - z0) / 4.0f, (x1 - x0) / 4.0f);
				registerFaces(m_FloorVertices, first, id);
				m_GroundSurfaces.push_back(std::move(surface));
			}
		// Like the authored stage before e43545bc, keep a continuous underside
		// above walls as well as walkable cells. Fading a corner must not reveal sky.
		addFace(m_CeilingVertices,m_CeilingIndices,{boundary(0),ceiling,boundary(0)},
			{boundary(side),ceiling,boundary(0)},{boundary(0),ceiling,boundary(side)},
			{boundary(side),ceiling,boundary(side)},-Vector3::UnitY,ceilingColor,
			(boundary(side)-boundary(0))/4.f,(boundary(side)-boundary(0))/4.f);
		registerFaces(m_CeilingVertices,0,"dungeon.ceiling.continuous");

		if (!g_DungeonWallResources)
		{
			auto resources = std::make_unique<DungeonWallResources>();
			std::vector<VERTEX_3D> vertices;
			std::vector<unsigned> indices;
			addBoxGeometry(vertices, indices, Vector3::Zero, Vector3::One, wallColor);
			for (auto& vertex : vertices) vertex.uv *= 3.0f;
			resources->Vertices.Create(vertices);
			resources->Indices.Create(indices);
			resources->WallTexture.Load("assets/Generated/Environment/Wall/Wall_BaseColor.png",true);
			resources->FloorTexture.Load("assets/Generated/Environment/Floor/Floor_BaseColor.png",true);
			resources->CeilingTexture.Load("assets/Generated/Environment/Ceiling/Ceiling_BaseColor.png",true);
			D3D11_INPUT_ELEMENT_DESC layout[] = {
				{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0},
				{"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0},
				{"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0},
				{"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0},
				{"WALLMIN", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
				{"WALLEXTENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 1, 12, D3D11_INPUT_PER_INSTANCE_DATA, 1},
			};
			if (FAILED(Renderer::CreateVertexShader(resources->VertexShader.GetAddressOf(), resources->Layout.GetAddressOf(),
				layout, ARRAYSIZE(layout), "Shader/dungeonWallVS.hlsl")))
				throw std::runtime_error("Dungeon wall instance shader creation failed");
			D3D11_INPUT_ELEMENT_DESC shadowLayout[] = {layout[0], layout[1], layout[2], layout[3], layout[4], layout[5]};
			if (FAILED(Renderer::CreateVertexShader(resources->ShadowVertexShader.GetAddressOf(), resources->ShadowLayout.GetAddressOf(),
				shadowLayout, ARRAYSIZE(shadowLayout), "Shader/dungeonWallShadowVS.hlsl")))
				throw std::runtime_error("Dungeon wall shadow shader creation failed");
			g_DungeonWallResources = std::move(resources);
		}
		std::vector<VERTEX_3D> collisionVertices;
		std::vector<unsigned> collisionIndices;
		collisionVertices.reserve(20);
		collisionIndices.reserve(DungeonWallIndices);
		const auto addDungeonWall = [&](const Vector3& minimum, const Vector3& maximum, unsigned outwardFace) {
			collisionVertices.clear();
			collisionIndices.clear();
			const auto instance = static_cast<unsigned>(m_WallDrawBatches.size());
			const auto exteriorFirst = static_cast<unsigned>(m_ExteriorVertices.size());
			const std::string id = "dungeon.wall." + std::to_string(m_WallDrawBatches.size());
			addBoxGeometry(collisionVertices, collisionIndices, minimum, maximum, wallColor);
			registerFaces(collisionVertices, 0, id, true);
			m_VisionObstacles.push_back({minimum, maximum, id, true});
			for (unsigned index : {0u, 1u, 2u, 2u, 1u, 3u})
			{
				auto vertex = collisionVertices[outwardFace * 4 + index];
				vertex.position += vertex.normal * 0.06f;
				m_ExteriorVertices.push_back(vertex);
			}
			m_WallDrawBatches.push_back({minimum, maximum, instance, 1, exteriorFirst, ExteriorFaceVertexCount});
			auto& batch = m_WallDrawBatches.back();
			batch.EdgeStart = collisionVertices[outwardFace * 4].position;
			batch.EdgeEnd = collisionVertices[outwardFace * 4 + 2].position;
			batch.FaceNormal = collisionVertices[outwardFace * 4].normal;
			batch.Groupable = true;
		};
		constexpr float cornerClearance = 5.0f;
		constexpr float torchSpacingAlongWall = 16.0f;
		constexpr float minTorchSeparation = 10.0f;
		m_DungeonTorchWalls.reserve(MaxDungeonTorchWalls);
		const auto mountTorches = [&](bool alongX, int direction, int row, int start, int end, float edge)
		{
			const float length = boundary(end) - boundary(start);
			if (length < 2.0f * cornerClearance) return;
			const auto count = 1 + static_cast<int>((length - 2.0f * cornerClearance) / torchSpacingAlongWall);
			const float first = (boundary(start) + boundary(end) - (count - 1) * torchSpacingAlongWall) * 0.5f;
			const Vector3 inward = alongX ? Vector3(0, 0, static_cast<float>(-direction)) :
				Vector3(static_cast<float>(-direction), 0, 0);
			const Vector3 tangent = Vector3::UnitY.Cross(inward);
			for (int slot = 0; slot < count && m_DungeonTorchWalls.size() < MaxDungeonTorchWalls; ++slot)
			{
				const float coordinate = first + slot * torchSpacingAlongWall;
				const int column = static_cast<int>((coordinate - boundary(0)) / RandomDungeon::CellSize);
				const int innerRow = row - direction;
				constexpr std::array neighborOffsets{-1, 0, 1};
				// Leave an uninterrupted strip of floor behind each bracket so the mount
				// remains clear of inside corners, door returns and narrow recesses.
				if (!std::all_of(neighborOffsets.begin(), neighborOffsets.end(), [&](int offset)
					{ return alongX ? floor(column + offset, innerRow) : floor(innerRow, column + offset); })) continue;
				const Vector3 position = alongX ? Vector3(coordinate, 0, edge) : Vector3(edge, 0, coordinate);
				const auto tooClose = [&](const Matrix& other)
				{
					return Vector3::DistanceSquared(other.Translation(), position) < minTorchSeparation * minTorchSeparation;
				};
				if (std::any_of(m_DungeonTorchWalls.begin(), m_DungeonTorchWalls.end(), tooClose)) continue;
				Matrix wall(tangent, Vector3::UnitY, inward);
				wall.Translation(position);
				m_DungeonTorchWalls.push_back(wall);
				m_DungeonTorchWallBatches.push_back(m_WallDrawBatches.size() - 1);
			}
		};
		for (const auto& run : RandomDungeon::BuildWallRuns(*m_DungeonLayout))
		{
			addDungeonWall({run.minimum.x, 0, run.minimum.z}, {run.maximum.x, ceiling, run.maximum.z},
				run.alongX ? (run.direction < 0 ? 0 : 1) : (run.direction < 0 ? 2 : 3));
			// Visibility joins use the shared floor boundary, not offset outer faces.
			auto& batch = m_WallDrawBatches.back();
			batch.EdgeStart = {run.edgeStart.x, 0, run.edgeStart.z};
			batch.EdgeEnd = {run.edgeEnd.x, 0, run.edgeEnd.z};
			const float edge = run.alongX ? run.edgeStart.z : run.edgeStart.x;
			mountTorches(run.alongX, run.direction, run.row, run.start, run.end, edge);
		}

		if (m_DungeonLayout->hasBossRoom && !m_DungeonBossDoorOpen)
		{
			m_DungeonDoorBatch = m_WallDrawBatches.size();
			m_DungeonDoorSurface = m_EffectSurfaces.Size();
			const auto low = m_DungeonLayout->bossDoorMin, high = m_DungeonLayout->bossDoorMax;
			addDungeonWall({low.x, 0, low.z}, {high.x, ceiling, high.z},
				(high.x - low.x > high.z - low.z) ? 0 : 2);
			m_WallDrawBatches.back().Groupable = false;
		}

		BuildWallFadeGroups();
		m_OpenExteriorFaces.assign(m_ExteriorVertices.size() / ExteriorFaceVertexCount, false);
		m_EffectSurfaces.Build();
		return;
	}
	int floorNumber=0, wallNumber=0, pillarNumber=0;

	auto addFloor = [this, &addFace, &applyTransform, &floorNumber, &registerFaces](
		float minX, float maxX, float minZ, float maxZ, float height,
		const Color& color, const char* name)
	{
		const float repeatU = (std::max)((maxX - minX) / 4.0f, 1.0f);
		const float repeatV = (std::max)((maxZ - minZ) / 4.0f, 1.0f);
		const Vector3 center((minX+maxX)*0.5f,height,(minZ+maxZ)*0.5f);
		StageObjectEditor::Transform initial{}; initial.Position=center;
		const std::string id=std::string("stage.floor.")+name;
		const std::string label="床_"+(floorNumber++<9?std::string("0"):std::string())+std::to_string(floorNumber);
		StageObjectEditor::Ensure(id.c_str(),label.c_str(),"床","Procedural/StoneFloor",initial,Vector3((maxX-minX)*0.5f,0.05f,(maxZ-minZ)*0.5f));
		for (const auto& instance : StageObjectEditor::Instances(id)) {
		const auto& transform=instance.Current;
		const std::size_t first=m_FloorVertices.size();
		addFace(m_FloorVertices, m_FloorIndices,
			Vector3(minX, height, maxZ), Vector3(maxX, height, maxZ),
			Vector3(minX, height, minZ), Vector3(maxX, height, minZ),
			Vector3::UnitY, color, repeatU, repeatV);
		applyTransform(m_FloorVertices,first,center,transform);
        registerFaces(m_FloorVertices,first,instance.Id);
		GroundSurface surface{}; for(int i=0;i<4;++i) surface.Corners[i]=m_FloorVertices[first+i].position; surface.Name=name;
		m_GroundSurfaces.push_back(surface);
		}
	};

	auto addCeiling = [this, &addFace, &ceilingColor, &applyTransform, &boundsOf, &registerFaces](
		float minX, float maxX, float minZ, float maxZ, float height, const std::string& name)
	{
		const float repeatU = (std::max)((maxX - minX) / 4.0f, 1.0f);
		const float repeatV = (std::max)((maxZ - minZ) / 4.0f, 1.0f);
		// Reverse the floor winding so the underside is visible from gameplay space.
		const Vector3 center((minX+maxX)*0.5f,height,(minZ+maxZ)*0.5f); StageObjectEditor::Transform initial{}; initial.Position=center;
		const std::string id="stage.ceiling."+name;
		StageObjectEditor::Ensure(id.c_str(),"天井_01","天井","Procedural/StoneCeiling",initial,Vector3((maxX-minX)*0.5f,0.18f,(maxZ-minZ)*0.5f));
		for (const auto& instance : StageObjectEditor::Instances(id)) {
		const auto& transform=instance.Current;
		const std::size_t first=m_CeilingVertices.size();
		addFace(m_CeilingVertices, m_CeilingIndices,
			Vector3(minX, height, minZ), Vector3(maxX, height, minZ),
			Vector3(minX, height, maxZ), Vector3(maxX, height, maxZ),
			-Vector3::UnitY, ceilingColor, repeatU, repeatV);
		applyTransform(m_CeilingVertices,first,center,transform); registerFaces(m_CeilingVertices,first,instance.Id); const auto bounds=boundsOf(m_CeilingVertices,first);
		m_VisionObstacles.push_back({bounds.first-Vector3(0,0.02f,0),bounds.second+Vector3(0,0.35f,0),instance.Id});
		}
	};

	auto addSolid = [this, &addBoxGeometry, &applyTransform, &boundsOf, &registerFaces](
		const Vector3& minimum, const Vector3& maximum, const Color& color, const std::string& name,
		const char* category, const std::string& label)
	{
		const Vector3 center=(minimum+maximum)*0.5f; StageObjectEditor::Transform initial{}; initial.Position=center;
		const std::string id=std::string("stage.")+(std::string(category)=="柱"?"pillar.":"wall.")+name;
		StageObjectEditor::Ensure(id.c_str(),label.c_str(),category,"Procedural/Stone",initial,(maximum-minimum)*0.5f);
		for (const auto& instance : StageObjectEditor::Instances(id)) {
		const auto& transform=instance.Current;
		const std::size_t first=m_Vertices.size();
		const unsigned firstIndex=static_cast<unsigned>(m_Indices.size());
		addBoxGeometry(m_Vertices, m_Indices, minimum, maximum, color);
		applyTransform(m_Vertices,first,center,transform);
		// Camera queries may skip only geometry that has a matching wall fade batch.
		registerFaces(m_Vertices,first,instance.Id,true);
		const auto bounds=boundsOf(m_Vertices,first);
		m_VisionObstacles.push_back({bounds.first,bounds.second,instance.Id,true});
		const auto exteriorFirst = static_cast<unsigned>(m_ExteriorVertices.size());
		// Build black exterior only along spans that have no floor on the
		// outward side. A single wall can straddle a room or passage boundary.
		for (std::size_t face = first; face + 3 < m_Vertices.size(); face += 4)
		{
			const auto& a = m_Vertices[face];
			const auto& b = m_Vertices[face + 1];
			const auto& c = m_Vertices[face + 2];
			const auto& d = m_Vertices[face + 3];
			Vector3 outward(a.normal.x, 0.0f, a.normal.z);
			if (outward.LengthSquared() < 0.25f) continue;
			outward.Normalize();
			const auto start = (a.position + b.position) * .5f + outward * .10f;
			const auto end = (c.position + d.position) * .5f + outward * .10f;
			std::vector<std::pair<float, float>> interiorSpans;
			for (const auto& floor : m_GroundSurfaces)
			{
				float enter, leave;
				if (ClipToFloorFootprint(start, end, floor.Corners, enter, leave))
					interiorSpans.emplace_back(enter, leave);
			}
			std::sort(interiorSpans.begin(), interiorSpans.end());
			const auto addExteriorSpan = [&](float from, float to)
			{
				if (to - from < .00001f) return;
				// The outward depth bias separates adjacent masks at convex corners.
				// Overlap their physical ends while keeping the floor-cut edges exact.
				const float faceWidth = Vector3::Distance(a.position, c.position);
				if (faceWidth < .00001f) return;
				const float overlap = (std::min)(.12f, .25f * faceWidth) / faceWidth;
				const float first = from == 0.0f ? from - overlap : from;
				const float last = to == 1.0f ? to + overlap : to;
				const Vector3 points[]{a.position + (c.position - a.position) * first,
					b.position + (d.position - b.position) * first, a.position + (c.position - a.position) * last,
					b.position + (d.position - b.position) * last};
				for (unsigned index : {0u, 1u, 2u, 2u, 1u, 3u})
				{
					auto vertex = a;
					// Depth-test ahead of the wall and wall-mounted flame effects.
					vertex.position = points[index] + a.normal * .06f;
					m_ExteriorVertices.push_back(vertex);
				}
			};
			float exteriorStart = 0.0f;
			for (const auto& [enter, leave] : interiorSpans)
			{
				addExteriorSpan(exteriorStart, enter);
				exteriorStart = (std::max)(exteriorStart, leave);
			}
			addExteriorSpan(exteriorStart, 1.0f);
		}
		m_WallDrawBatches.push_back({bounds.first,bounds.second,firstIndex,static_cast<unsigned>(m_Indices.size())-firstIndex,
			exteriorFirst, static_cast<unsigned>(m_ExteriorVertices.size()) - exteriorFirst});
		auto& batch = m_WallDrawBatches.back();
		std::size_t longFace = first;
		float longest = -1.0f;
		for (std::size_t face = first; face < first + 16; face += 4)
		{
			Vector3 horizontal = m_Vertices[face + 2].position - m_Vertices[face].position;
			horizontal.y = 0.0f;
			if (horizontal.LengthSquared() > longest)
			{
				longest = horizontal.LengthSquared();
				longFace = face;
			}
		}
		batch.EdgeStart = m_Vertices[longFace].position;
		batch.EdgeEnd = m_Vertices[longFace + 2].position;
		batch.FaceNormal = m_Vertices[longFace].normal;
		batch.Groupable = std::string(category) == "壁";
		}
	};
	auto addWallX = [&addSolid, &wallColor, &wallNumber](
		float minX, float maxX, float z, float floorY, float wallHeight, const std::string& name)
	{
		const int n=++wallNumber; addSolid(Vector3(minX,floorY,z-0.45f),Vector3(maxX,floorY+wallHeight,z+0.45f),wallColor,name,"壁","壁_"+(n<10?std::string("0"):std::string())+std::to_string(n));
	};
	auto addWallZ = [&addSolid, &wallColor, &wallNumber](
		float x, float minZ, float maxZ, float floorY, float wallHeight, const std::string& name)
	{
		const int n=++wallNumber; addSolid(Vector3(x-0.45f,floorY,minZ),Vector3(x+0.45f,floorY+wallHeight,maxZ),wallColor,name,"壁","壁_"+(n<10?std::string("0"):std::string())+std::to_string(n));
	};
	auto addPillar = [&addSolid, &pillarColor, &pillarNumber](
		float x, float z, float floorY, float pillarHeight, const std::string& name)
	{
		const int n=++pillarNumber; addSolid(Vector3(x-1.15f,floorY,z-1.15f),Vector3(x+1.15f,floorY+pillarHeight,z+1.15f),pillarColor,name,"柱","柱_"+(n<10?std::string("0"):std::string())+std::to_string(n));
	};
	// The ceiling uses one editable height. Its default also sets the top of the walls.
	constexpr float ceilingHeight = 26.0f;
	static_assert(ceilingHeight >= MinimumCeilingClearance,
		"The dungeon ceiling must be at least twice the actor collision height.");

	// 無骨な鉄製の壁固定部、斜めアーム、補強、受け籠、燃料を1つのMeshへBatchする。
	for (int i = 0; i < PointLighting::MaxLights; ++i)
	{
		if (m_TitlePreview && i >= 2) break;
		StageObjectEditor::GetTorchTransform(i, PointLighting::Positions[i]+Vector3(0,GameTuning::Torch().TorchHeightOffset,0));
		if (!StageObjectEditor::TorchEnabled(i)) continue;
		const Vector3 flame = PointLighting::Positions[i];
		const Vector3 anchor = PointLighting::WallAnchors[i];
		const Vector3 normal = PointLighting::WallNormals[i];
		const std::size_t fixtureFirst = m_TorchFixtureVertices.size();
		const unsigned firstFixtureIndex = static_cast<unsigned>(m_TorchFixtureIndices.size());
		FlameTorch::AppendWallFixture(m_TorchFixtureVertices, m_TorchFixtureIndices, anchor, flame, normal);
		StageObjectEditor::Transform torchInitial{};
		torchInitial.Position=flame+Vector3(0,GameTuning::Torch().TorchHeightOffset,0);
		char torchId[32]{}, torchLabel[32]{}; sprintf_s(torchId,"stage.torch.%02d",i+1); sprintf_s(torchLabel,"松明_%02d",i+1);
		const auto& torchTransform=StageObjectEditor::Ensure(torchId,torchLabel,"松明","Procedural/WallTorch",torchInitial,Vector3(0.7f,1.25f,0.7f));
		applyTransform(m_TorchFixtureVertices,fixtureFirst,flame,torchTransform);
		m_StaticTorchFixtures.push_back({firstFixtureIndex,
			static_cast<unsigned>(m_TorchFixtureIndices.size()) - firstFixtureIndex,
			i, torchTransform.Position});
	}
	// The entire route is level. Adjacent patches share edges at the turns and doors.
	addFloor(-8.0f, 8.0f, -14.0f, 18.0f, 0.0f, corridorFloorColor, "EntranceFloor");
	addFloor(-7.0f, 7.0f, -34.0f, -14.0f, 0.0f, corridorFloorColor, "WidePassageFloor");
	if (!m_TitlePreview)
	{
		addFloor(-7.0f, 13.0f, -48.0f, -34.0f, 0.0f, corridorFloorColor, "FirstTurnFloor");
		addFloor(13.0f, 43.0f, -61.0f, -22.0f, 0.0f, combatFloorColor, "FirstArenaFloor");
		addFloor(24.0f, 38.0f, -110.0f, -61.0f, 0.0f, corridorFloorColor, "LowerPassageFloor");
		addFloor(24.0f, 38.0f, -132.0f, -110.0f, 0.0f, corridorFloorColor, "UpperPassageFloor");
		addFloor(10.0f, 38.0f, -148.0f, -132.0f, 0.0f, corridorFloorColor, "FinalTurnFloor");
		addFloor(-38.0f, 10.0f, -160.0f, -96.0f, 0.0f, finalFloorColor, "FinalArenaFloor");
	}

    // Share the authored ceiling's coordinate origin so its saved transform
    // also places the preview roof above the entrance, rather than shifting it.
	addCeiling(-38.5f, 43.5f, -160.5f, 18.5f, ceilingHeight, "DungeonCeiling");

	// Entrance room and its framed exit.
	addWallZ(-8.0f, -14.0f, 18.0f, 0.0f, ceilingHeight, "EntranceWestWall");
	addWallZ(8.0f, -14.0f, 18.0f, 0.0f, ceilingHeight, "EntranceEastWall");
	addWallX(-8.0f, 8.0f, 18.0f, 0.0f, ceilingHeight, "EntranceBackWall");
	addWallX(-8.0f, -7.0f, -14.0f, 0.0f, ceilingHeight, "EntranceExitLeft");
	addWallX(7.0f, 8.0f, -14.0f, 0.0f, ceilingHeight, "EntranceExitRight");
	addPillar(-5.4f, -9.0f, 0.0f, ceilingHeight, "EntrancePillarLeft");
	addPillar(5.4f, -9.0f, 0.0f, ceilingHeight, "EntrancePillarRight");

	// Wide L-shaped passage. The corner still hides the first arena until the Player turns.
	addWallZ(-7.0f, -38.0f, -14.0f, 0.0f, ceilingHeight, "PassageWestWall");
	addWallZ(7.0f, -34.0f, -14.0f, 0.0f, ceilingHeight, "PassageEastWall");
	if (m_TitlePreview) return;
	addWallX(7.0f, 13.0f, -34.0f, 0.0f, ceilingHeight, "TurnNorthWall");
	addWallX(-7.0f, 13.0f, -48.0f, 0.0f, ceilingHeight, "TurnSouthWall");
	addWallZ(-7.0f, -48.0f, -38.0f, 0.0f, ceilingHeight, "TurnDeadEndWall");

	// First combat room. Pillars stay on the perimeter, leaving the 30x39 centre open.
	addWallX(13.0f, 43.0f, -22.0f, 0.0f, ceilingHeight, "FirstArenaNorthWall");
	addWallX(13.0f, 24.0f, -61.0f, 0.0f, ceilingHeight, "FirstArenaSouthLeft");
	addWallX(38.0f, 43.0f, -61.0f, 0.0f, ceilingHeight, "FirstArenaSouthRight");
	addWallZ(13.0f, -61.0f, -48.0f, 0.0f, ceilingHeight, "FirstArenaWestLower");
	addWallZ(13.0f, -34.0f, -22.0f, 0.0f, ceilingHeight, "FirstArenaWestUpper");
	addWallZ(43.0f, -61.0f, -22.0f, 0.0f, ceilingHeight, "FirstArenaEastWall");
	addPillar(17.5f, -26.5f, 0.0f, ceilingHeight, "FirstArenaNorthWestPillar");
	addPillar(38.5f, -26.5f, 0.0f, ceilingHeight, "FirstArenaNorthEastPillar");
	addPillar(39.0f, -56.5f, 0.0f, ceilingHeight, "FirstArenaSouthEastPillar");

	// Connecting corridor. Retain existing wall IDs for the stage editor.
	addWallZ(24.0f, -92.0f, -61.0f, 0.0f, ceilingHeight, "LowerPassageWestWall");
	addWallZ(38.0f, -92.0f, -61.0f, 0.0f, ceilingHeight, "LowerPassageEastWall");
	addWallZ(24.0f, -110.0f, -92.0f, 0.0f, ceilingHeight, "StairWestWall");
	addWallZ(38.0f, -110.0f, -92.0f, 0.0f, ceilingHeight, "StairEastWall");
	addWallZ(24.0f, -132.0f, -110.0f, 0.0f, ceilingHeight, "UpperPassageWestWall");
	addWallZ(38.0f, -132.0f, -110.0f, 0.0f, ceilingHeight, "UpperPassageEastWall");

	// Final left turn and enlarged arena. Pillars follow the four room corners so the
	// entrance and central lock-on combat space remain unobstructed.
	addWallX(10.0f, 24.0f, -132.0f, 0.0f, ceilingHeight, "FinalTurnNorthWall");
	addWallX(10.0f, 38.0f, -148.0f, 0.0f, ceilingHeight, "FinalTurnSouthWall");
	addWallZ(38.0f, -148.0f, -132.0f, 0.0f, ceilingHeight, "FinalTurnEastWall");
	addWallX(-38.0f, 10.0f, -96.0f, 0.0f, ceilingHeight, "FinalArenaNorthWall");
	addWallX(-38.0f, 10.0f, -160.0f, 0.0f, ceilingHeight, "FinalArenaSouthWall");
	addWallZ(-38.0f, -160.0f, -96.0f, 0.0f, ceilingHeight, "FinalArenaWestWall");
	addWallZ(10.0f, -160.0f, -148.0f, 0.0f, ceilingHeight, "FinalArenaEastLower");
	addWallZ(10.0f, -132.0f, -96.0f, 0.0f, ceilingHeight, "FinalArenaEastUpper");
	addPillar(4.0f, -103.0f, 0.0f, ceilingHeight, "FinalArenaNorthEastPillar");
	addPillar(-32.0f, -103.0f, 0.0f, ceilingHeight, "FinalArenaNorthWestPillar");
	addPillar(-32.0f, -153.0f, 0.0f, ceilingHeight, "FinalArenaSouthWestPillar");
	addPillar(4.0f, -153.0f, 0.0f, ceilingHeight, "FinalArenaSouthEastPillar");

	BuildWallFadeGroups();
	m_OpenExteriorFaces.assign(m_ExteriorVertices.size() / ExteriorFaceVertexCount, false);
	m_EffectSurfaces.Build();
}
