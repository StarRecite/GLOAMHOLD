#include "FlameTorch.h"
#include "DungeonTorchSet.h"
#include "FieldGround.h"
#include "Application.h"
#include "CameraVisibility.h"
#include "GameTuning.h"
#include "Game.h"
#include "Material.h"
#include "HunterPlayer.h"
#include "PointLighting.h"
#include "Renderer.h"
#include "development/StageObjectEditor.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <d3dcompiler.h>
#if defined(_DEBUG)
#include <filesystem>
#include <fstream>
#endif

using namespace DirectX::SimpleMath;
namespace
{
	// A single GPU field is shared by the preview; no per-torch textures or readbacks.
	class SharedFlameFluid
	{
		struct Surface
		{
			Microsoft::WRL::ComPtr<ID3D11Texture2D> Texture;
			Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> Srv;
			Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> Uav;
		};
		Surface state[2], pressure[2], divergence, curl;
		Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader;
		Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
		int size = 0, currentState = 0, currentPressure = 0;
		float accumulated = 0, time = 0, resetSerial = 0;
		bool failed = false;
		int dispatches = 0;
		double submitMs = 0;
		struct Parameters { float values[16]; };
		bool CreateSurface(Surface& surface, DXGI_FORMAT format)
		{
			auto* device = Renderer::GetDevice();
			D3D11_TEXTURE2D_DESC desc{};
			desc.Width = desc.Height = size;
			desc.MipLevels = desc.ArraySize = 1;
			desc.Format = format;
			desc.SampleDesc.Count = 1;
			desc.Usage = D3D11_USAGE_DEFAULT;
			desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
			if (FAILED(device->CreateTexture2D(&desc, nullptr, surface.Texture.GetAddressOf()))) return false;
			if (FAILED(device->CreateShaderResourceView(surface.Texture.Get(), nullptr, surface.Srv.GetAddressOf()))) return false;
			if (FAILED(device->CreateUnorderedAccessView(surface.Texture.Get(), nullptr, surface.Uav.GetAddressOf()))) return false;
			return true;
		}
		bool Create(int requestedSize)
		{
			Release();
			size = requestedSize;
			Microsoft::WRL::ComPtr<ID3DBlob> code, errors;
			if (FAILED(D3DCompileFromFile(L"Shader/flameFluidCS.hlsl", nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
				"main", "cs_5_0", 0, 0, code.GetAddressOf(), errors.GetAddressOf())) ||
				FAILED(Renderer::GetDevice()->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, shader.GetAddressOf())) ||
				!Renderer::CreateConstantBuffer(sizeof(Parameters), constants.GetAddressOf()) ||
				!CreateSurface(state[0], DXGI_FORMAT_R16G16B16A16_FLOAT) ||
				!CreateSurface(state[1], DXGI_FORMAT_R16G16B16A16_FLOAT) ||
				!CreateSurface(pressure[0], DXGI_FORMAT_R32_FLOAT) ||
				!CreateSurface(pressure[1], DXGI_FORMAT_R32_FLOAT) ||
				!CreateSurface(divergence, DXGI_FORMAT_R32_FLOAT) ||
				!CreateSurface(curl, DXGI_FORMAT_R32_FLOAT))
			{
				Release(); failed = true; return false;
			}
			Reset();
			return true;
		}
		void Dispatch(int pass, float dt, const TorchTuning& tune,
			ID3D11ShaderResourceView* a, ID3D11ShaderResourceView* b, ID3D11ShaderResourceView* c,
			ID3D11UnorderedAccessView* stateOutput, ID3D11UnorderedAccessView* scalarOutput)
		{
			auto* context = Renderer::GetDeviceContext();
			Parameters p{{static_cast<float>(size), static_cast<float>(pass), dt, time,
				tune.FluidDensitySource, tune.FluidTemperatureSource, 0, 0,
				tune.FluidBuoyancy, tune.FluidUpwardSpeed, tune.FluidVorticity, 0,
				tune.FluidDensityDecay, tune.FluidTemperatureDecay, 0, 0}};
			context->UpdateSubresource(constants.Get(), 0, nullptr, &p, 0, 0);
			ID3D11ShaderResourceView* srvs[3]{a,b,c};
			ID3D11UnorderedAccessView* uavs[2]{stateOutput,scalarOutput};
			context->CSSetShaderResources(0, 3, srvs);
			context->CSSetUnorderedAccessViews(0, 2, uavs, nullptr);
			context->Dispatch((size + 7) / 8, (size + 7) / 8, 1);
			ID3D11ShaderResourceView* nullSrvs[3]{};
			ID3D11UnorderedAccessView* nullUavs[2]{};
			context->CSSetShaderResources(0, 3, nullSrvs);
			context->CSSetUnorderedAccessViews(0, 2, nullUavs, nullptr);
		}
	public:
		bool Ready() const { return size != 0; }
		unsigned Bytes() const { return static_cast<unsigned>(size * size * 32); }
		int Dispatches() const { return dispatches; }
		double SubmitMs() const { return submitMs; }
		void Release()
		{
			for (auto& s : state) s = {};
			for (auto& s : pressure) s = {};
			divergence = {}; curl = {};
			shader.Reset(); constants.Reset();
			size = currentState = currentPressure = 0;
			accumulated = time = 0;
			dispatches = 0; submitMs = 0;
			failed = false;
		}
		void Reset()
		{
			if (!size) return;
			const float zero[4]{};
			auto* context = Renderer::GetDeviceContext();
			for (auto& s : state) context->ClearUnorderedAccessViewFloat(s.Uav.Get(), zero);
			for (auto& s : pressure) context->ClearUnorderedAccessViewFloat(s.Uav.Get(), zero);
			context->ClearUnorderedAccessViewFloat(divergence.Uav.Get(), zero);
			context->ClearUnorderedAccessViewFloat(curl.Uav.Get(), zero);
			currentState = currentPressure = 0;
			accumulated = time = 0;
		}
		ID3D11ShaderResourceView* Update(float frameDt, const TorchTuning& tune)
		{
			const auto submitStart = std::chrono::steady_clock::now();
			const int requestedSize = tune.FluidResolution < 48 ? 32 : tune.FluidResolution < 96 ? 64 : 128;
			if (requestedSize != size && !failed && !Create(requestedSize)) return nullptr;
			if (!size) return nullptr;
			if (resetSerial != tune.FluidResetSerial) { resetSerial = tune.FluidResetSerial; Reset(); }
			const float step = 1.f / std::clamp(tune.FluidHz, 10.f, 60.f);
			accumulated = (std::min)(accumulated + std::clamp(frameDt, 0.f, .1f), step * 2.f);
			auto* context = Renderer::GetDeviceContext();
			ID3D11ComputeShader* previousShader = nullptr;
			ID3D11Buffer* previousBuffer = nullptr;
			ID3D11ShaderResourceView* previousSrvs[3]{};
			ID3D11UnorderedAccessView* previousUavs[2]{};
			context->CSGetShader(&previousShader, nullptr, nullptr);
			context->CSGetConstantBuffers(0, 1, &previousBuffer);
			context->CSGetShaderResources(0, 3, previousSrvs);
			context->CSGetUnorderedAccessViews(0, 2, previousUavs);
			context->CSSetShader(shader.Get(), nullptr, 0);
			context->CSSetConstantBuffers(0, 1, constants.GetAddressOf());
			int updates = 0;
			dispatches = 0;
			while (accumulated >= step && updates++ < 2)
			{
				accumulated -= step; time += step;
				Dispatch(2, step, tune, state[currentState].Srv.Get(), nullptr, nullptr, nullptr, curl.Uav.Get());
				Dispatch(0, step, tune, state[currentState].Srv.Get(), curl.Srv.Get(), nullptr, state[1-currentState].Uav.Get(), nullptr);
				currentState = 1-currentState;
				Dispatch(1, step, tune, state[currentState].Srv.Get(), nullptr, nullptr, state[1-currentState].Uav.Get(), nullptr);
				currentState = 1-currentState;
				Dispatch(3, step, tune, state[currentState].Srv.Get(), nullptr, nullptr, nullptr, divergence.Uav.Get());
				const int iterations = std::clamp(static_cast<int>(tune.FluidPressureIterations), 4, 40);
				dispatches += 5 + iterations;
				for (int i=0; i<iterations; ++i)
				{
					Dispatch(4, step, tune, nullptr, pressure[currentPressure].Srv.Get(), divergence.Srv.Get(), nullptr, pressure[1-currentPressure].Uav.Get());
					currentPressure = 1-currentPressure;
				}
				Dispatch(5, step, tune, state[currentState].Srv.Get(), pressure[currentPressure].Srv.Get(), nullptr, state[1-currentState].Uav.Get(), nullptr);
				currentState = 1-currentState;
			}
			context->CSSetShader(previousShader, nullptr, 0);
			context->CSSetConstantBuffers(0, 1, &previousBuffer);
			context->CSSetShaderResources(0, 3, previousSrvs);
			context->CSSetUnorderedAccessViews(0, 2, previousUavs, nullptr);
			if (previousShader) previousShader->Release();
			if (previousBuffer) previousBuffer->Release();
			for (auto* srv : previousSrvs) if (srv) srv->Release();
			for (auto* uav : previousUavs) if (uav) uav->Release();
			submitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - submitStart).count();
			return state[currentState].Srv.Get();
		}
	};
	SharedFlameFluid& FlameFluid() { static SharedFlameFluid fluid; return fluid; }
	float Saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }
	float FlameWidthProfile(int row)
	{
		constexpr float profile[FlameTorch::Rows]{ 1.0f, 0.82f, 0.58f, 0.34f, 0.035f };
		return profile[std::clamp(row, 0, FlameTorch::Rows - 1)];
	}
}

FlameTorch::FlameTorch(int lightIndex, Player* player) : m_LightIndex(lightIndex), m_Player(player) {}

bool FlameTorch::IsSharedFluidReady() { return FlameFluid().Ready(); }
unsigned FlameTorch::GetSharedFluidBytes() { return FlameFluid().Bytes(); }
int FlameTorch::GetSharedFluidDispatches() { return FlameFluid().Dispatches(); }
double FlameTorch::GetSharedFluidSubmitMilliseconds() { return FlameFluid().SubmitMs(); }

Vector3 FlameTorch::GetEmitterPosition() const
{
    const auto& transform=StageObjectEditor::GetTorchTransform(m_LightIndex,
        PointLighting::Positions[m_LightIndex]+Vector3(0,GameTuning::Torch().TorchHeightOffset,0));
    const Matrix rotation=Matrix::CreateFromYawPitchRoll(transform.Rotation.y,transform.Rotation.x,transform.Rotation.z);
    // FieldGround's fuel surface is local Y=0.08. Follow the same fixture transform.
    return transform.Position+Vector3::TransformNormal(Vector3(0,0.10f*transform.Scale.y,0),rotation);
}

void FlameTorch::BuildSimulation()
{
    const auto& tune = GameTuning::Torch();
	const auto& editorTransform=StageObjectEditor::GetTorchTransform(m_LightIndex,
		PointLighting::Positions[std::clamp(m_LightIndex,0,PointLighting::MaxLights-1)]+Vector3(0,tune.TorchHeightOffset,0));
	m_Scale=editorTransform.Scale; m_Rotation=editorTransform.Rotation;
    ResetSimulation(GetEmitterPosition(), 0.71f + static_cast<float>(m_LightIndex) * 1.913f);
}

void FlameTorch::ResetSimulation(const Vector3& position, float phase)
{
    m_Position = position;
    m_Phase = phase;
    m_Springs.clear();
    const auto& tune = GameTuning::Torch();
    for (int row = 0; row < Rows; ++row) {
        const float t = static_cast<float>(row) / (Rows - 1);
		const float y = t * tune.FlameHeight * std::fabs(m_Scale.y);
		const float halfWidth = tune.FlameWidth * std::fabs(m_Scale.x) * FlameWidthProfile(row) * 0.5f;
		const float slowSway = std::sin(m_Phase + t * 1.8f) * tune.NaturalNoiseStrength * 0.055f * t;
		const float asymmetry = row==0 ? 0.0f : std::sin(m_Phase * 1.7f + row * 1.31f) * 0.10f;
        for (int side = 0; side < 2; ++side) {
            Particle& p = m_Particles[row * 2 + side];
            const float sideWidth = halfWidth * (side == 0 ? 1.0f + asymmetry : 1.0f - asymmetry);
            p.rest = m_Position + Vector3(slowSway + (side == 0 ? -sideWidth : sideWidth), y, 0);
            p.position = p.rest; p.velocity = Vector3::Zero; p.fixed = row == 0;
        }
    }
    auto addSpring = [this](int a, int b) { m_Springs.push_back({ a, b, (m_Particles[a].rest - m_Particles[b].rest).Length() }); };
    for (int row = 0; row < Rows; ++row) addSpring(row * 2, row * 2 + 1);
    for (int row = 0; row < Rows - 1; ++row) {
        addSpring(row * 2, row * 2 + 2); addSpring(row * 2 + 1, row * 2 + 3);
        addSpring(row * 2, row * 2 + 3); addSpring(row * 2 + 1, row * 2 + 2);
    }
}

void FlameTorch::BuildIndices(std::vector<unsigned int>& indices, unsigned vertexBase)
{
    // One upright ribbon faces this torch's camera ray.
    for (int row = 0; row < Rows - 1; ++row) {
        const unsigned base = vertexBase + static_cast<unsigned>(row * 2);
        indices.insert(indices.end(), { base, base + 2, base + 1, base + 1, base + 2, base + 3 });
    }
    for (int spark = 0; spark < MaxSparks; ++spark) {
        const unsigned base = vertexBase + ParticleCount + spark * 4;
        indices.insert(indices.end(), { base, base + 1, base + 2, base + 2, base + 1, base + 3 });
    }
}

void FlameTorch::Init()
{
    BuildSimulation();
    if (m_Player) { m_PreviousPlayerPosition = m_Player->GetPosition(); m_HasPreviousPlayerPosition = true; }
    m_Indices.clear();
    BuildIndices(m_Indices, 0);
    for (int spark = 0; spark < MaxSparks; ++spark) {
        RespawnSpark(spark);
        m_Sparks[spark].age = m_Sparks[spark].life * (static_cast<float>(spark) / MaxSparks);
    }
    m_Vertices.resize(RenderVertexCount);
    BuildRenderVertices(nullptr);
    m_VertexBuffer.Create(m_Vertices); m_IndexBuffer.Create(m_Indices);
    m_Shader.Create("Shader/flameVS.hlsl", "Shader/flamePS.hlsl");
    Renderer::CreateConstantBuffer(sizeof(FlameConstants), m_ConstantBuffer.GetAddressOf());
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode=D3D11_FILL_SOLID;raster.CullMode=D3D11_CULL_NONE;raster.DepthClipEnable=TRUE;
    Renderer::GetDevice()->CreateRasterizerState(&raster,m_TwoSidedRasterizer.GetAddressOf());
#if defined(_DEBUG)
	constexpr int circleSegments = 24;
	m_DebugVertices.resize(ParticleCount + 2 + circleSegments * 2);
	for (const Spring& spring : m_Springs) m_DebugIndices.insert(m_DebugIndices.end(), { static_cast<unsigned>(spring.a), static_cast<unsigned>(spring.b) });
	m_DebugIndices.insert(m_DebugIndices.end(), { ParticleCount, ParticleCount + 1 });
	for (int i = 0; i < circleSegments; ++i) m_DebugIndices.insert(m_DebugIndices.end(), { static_cast<unsigned>(ParticleCount + 2 + i), static_cast<unsigned>(ParticleCount + 2 + (i + 1) % circleSegments) });
	for (int i = 0; i < circleSegments; ++i) m_DebugIndices.insert(m_DebugIndices.end(), { static_cast<unsigned>(ParticleCount + 2 + circleSegments + i), static_cast<unsigned>(ParticleCount + 2 + circleSegments + (i + 1) % circleSegments) });
	m_DebugVertexBuffer.Create(m_DebugVertices);
	m_DebugIndexBuffer.Create(m_DebugIndices);
#endif
}

void FlameTorch::RespawnSpark(int index)
{
	const float seed = m_Phase + index * 2.417f;
	Spark& spark = m_Sparks[index];
	spark.position = m_Position + Vector3(std::sin(seed) * 0.22f, 0.25f, std::cos(seed * 1.7f) * 0.22f);
	spark.velocity = Vector3(std::sin(seed * 2.3f) * 0.20f, 1.0f + 0.45f * std::sin(seed * 0.7f), std::cos(seed * 1.9f) * 0.20f);
	spark.age = 0.0f; spark.life = 0.55f + 0.45f * (0.5f + 0.5f * std::sin(seed));
}

void FlameTorch::Update()
{
	if (m_LightIndex == 0) s_CurrentMaxWindStrength = 0.0f;
	if (!StageObjectEditor::TorchEnabled(m_LightIndex)) {
        m_Springs.clear(); m_Sparks={}; m_Particles={}; m_InstanceId.clear(); m_CurrentWind=0; m_LastWind=Vector3::Zero;
        s_Winds[m_LightIndex]=s_TipOffsets[m_LightIndex]=Vector3::Zero;
		if (m_Player) { m_PreviousPlayerPosition=m_Player->GetPosition(); m_HasPreviousPlayerPosition=true; }
		return;
	}
	const auto& identity=StageObjectEditor::TorchEntry(m_LightIndex).InstanceId;
    if(m_InstanceId!=identity){m_InstanceId=identity; m_Time=0; BuildSimulation(); for(int i=0;i<MaxSparks;++i)RespawnSpark(i);}
    const auto timingStart = std::chrono::steady_clock::now();
    const auto& tune = GameTuning::Torch();
    const float dt = std::min(Application::GetDeltaTime(), 1.0f / 30.0f);
	const auto& editorTransform=StageObjectEditor::GetTorchTransform(m_LightIndex,
		PointLighting::Positions[std::clamp(m_LightIndex,0,PointLighting::MaxLights-1)]+Vector3(0,tune.TorchHeightOffset,0));
	m_Scale=editorTransform.Scale; m_Rotation=editorTransform.Rotation;
    m_Position = GetEmitterPosition();
    Simulate(dt);
    const Vector3 tipRest = (m_Particles[(Rows-1)*2].rest + m_Particles[(Rows-1)*2+1].rest) * 0.5f;
    const Vector3 tipPosition = (m_Particles[(Rows-1)*2].position + m_Particles[(Rows-1)*2+1].position) * 0.5f;
    s_TipOffsets[m_LightIndex] = tipPosition - tipRest;
    s_Winds[m_LightIndex] = m_LastWind;
    s_CurrentMaxWindStrength = (std::max)(s_CurrentMaxWindStrength, m_CurrentWind);
    s_AccumulatedUpdateMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - timingStart).count();
}

void FlameTorch::Simulate(float dt)
{
    m_Time += dt;
    m_CurrentWind = 0.0f;
    const auto& tune = GameTuning::Torch();
	for (int row = 0; row < Rows; ++row) {
		const float rate = static_cast<float>(row) / (Rows - 1);
		const float halfWidth = tune.FlameWidth * std::fabs(m_Scale.x) * FlameWidthProfile(row) * 0.5f;
		const float slowSway = std::sin(m_Time * 0.65f + m_Phase + rate * 1.8f) *
			tune.NaturalNoiseStrength * 0.055f * rate;
		const float asymmetry = row==0 ? 0.0f : std::sin(m_Time * 0.83f + m_Phase * 1.7f + row * 1.31f) * 0.10f;
		m_Particles[row * 2].rest = m_Position + Vector3(slowSway - halfWidth * (1.0f + asymmetry), rate * tune.FlameHeight*std::fabs(m_Scale.y), 0);
		m_Particles[row * 2 + 1].rest = m_Position + Vector3(slowSway + halfWidth * (1.0f - asymmetry), rate * tune.FlameHeight*std::fabs(m_Scale.y), 0);
	}
    std::array<Vector3, ParticleCount> force{};
    for (Spring& s : m_Springs) {
		s.restLength = (m_Particles[s.a].rest - m_Particles[s.b].rest).Length();
        Vector3 delta = m_Particles[s.b].position - m_Particles[s.a].position;
        const float length = delta.Length(); if (length < 0.0001f) continue;
        const Vector3 f = delta * ((length - s.restLength) * tune.SpringCoefficient / length);
        if (!m_Particles[s.a].fixed) force[s.a] += f;
        if (!m_Particles[s.b].fixed) force[s.b] -= f;
    }
    Vector3 wind = Vector3::Zero;
    if (m_Player) {
		const Vector3 playerPosition = m_Player->GetPosition();
        Vector3 distanceVector = playerPosition - m_Position; distanceVector.y = 0.0f;
        const float influence = Saturate(1.0f - distanceVector.Length() / (std::max)(tune.InfluenceRadius, 0.01f));
		if (m_HasPreviousPlayerPosition) wind = (playerPosition - m_PreviousPlayerPosition) / (std::max)(dt, 0.0001f);
		m_PreviousPlayerPosition = playerPosition; m_HasPreviousPlayerPosition = true;
		wind.y = 0.0f;
		const float playerSpeed = wind.Length();
		if (playerSpeed > 24.0f) wind *= 24.0f / playerSpeed;
		// 実速度帯で増幅率を変え、距離減衰を維持したままWalk < Run < Dodgeを明確にする。
		const float actionMultiplier = playerSpeed < 8.0f ? tune.WalkWindMultiplier :
			(playerSpeed < 17.0f ? tune.RunWindMultiplier : tune.DodgeWindMultiplier);
        wind *= influence * tune.PlayerWindPower * actionMultiplier;
        m_CurrentWind = wind.Length();
    }
    m_LastWind = wind;
    for (int i = 0; i < ParticleCount; ++i) {
        Particle& p = m_Particles[i]; if (p.fixed) { p.position = p.rest; p.velocity = Vector3::Zero; continue; }
        const float heightRate = static_cast<float>(i / 2) / (Rows - 1);
        const float noise = std::sin(m_Time * tune.NoiseFrequency + m_Phase + i * 1.37f) +
            0.5f * std::sin(m_Time * tune.NoiseFrequency * 2.31f + m_Phase * 1.9f + i);
        force[i] += -p.velocity * tune.Damping;
        force[i] += Vector3(0, tune.UpwardForce * (0.35f + heightRate), 0);
        force[i] += Vector3(noise * tune.NaturalNoiseStrength, 0, std::sin(m_Time * 2.7f + m_Phase + i) * tune.NaturalNoiseStrength * 0.45f);
        force[i] += wind * (0.35f + heightRate * 0.85f);
        p.velocity += force[i] * dt;
		const float speed = p.velocity.Length();
		if (speed > 12.0f) p.velocity *= 12.0f / speed;
        p.position += p.velocity * dt;
		Vector3 offset = p.position - p.rest;
		const float maxOffset = tune.FlameHeight * 0.85f;
		if (offset.LengthSquared() > maxOffset * maxOffset) { offset.Normalize(); p.position = p.rest + offset * maxOffset; }
    }
	const int activeSparks = std::clamp(static_cast<int>(tune.ParticleAmount), 0, MaxSparks);
	for (int i = 0; i < MaxSparks; ++i) {
		Spark& spark = m_Sparks[i];
		if (i >= activeSparks) { spark.age = spark.life + 1.0f; continue; }
		spark.age += dt;
		if (spark.age >= spark.life) RespawnSpark(i);
		spark.velocity += Vector3(0, 0.35f, 0) * dt;
		spark.velocity += wind * 0.12f * dt;
		spark.position += spark.velocity * dt;
	}
}

void FlameTorch::BeginMount(const Vector3& position, int id)
{
    m_Time = 0.0f;
    m_HasPreviousPlayerPosition = m_Player != nullptr;
    if (m_Player) m_PreviousPlayerPosition = m_Player->GetPosition();
    ResetSimulation(position, 0.71f + static_cast<float>(id) * 1.913f);
    m_Vertices.resize(RenderVertexCount);
    for (int i = 0; i < MaxSparks; ++i) {
        RespawnSpark(i);
        m_Sparks[i].age = m_Sparks[i].life * (static_cast<float>(i) / MaxSparks);
    }
}

void FlameTorch::MoveMount(const Vector3& position, float dt)
{
    const Vector3 offset = position - m_Position;
    if (offset != Vector3::Zero)
    {
        m_Position = position;
        for (Particle& particle : m_Particles) particle.position += offset;
        for (Spark& spark : m_Sparks) spark.position += offset;
    }
    if (dt > 0.0f) Simulate(dt);
}

void FlameTorch::BuildRenderVertices(Camera* camera, const Vector3* eye)
{
    Vector3 viewRight = Vector3::UnitX;
    float viewScale=1.0f, nearFade=1.0f;
    if (camera || eye)
    {
        Vector3 toCamera=(eye ? *eye : camera->GetPosition())-m_Position;
        const float distance=toCamera.Length();
        toCamera.y=0;
        if(toCamera.LengthSquared()>0.0001f)
        {toCamera.Normalize();viewRight=Vector3(-toCamera.z,0,toCamera.x);}
        // Scale about the bowl, never about the ribbon centre. Only very close
        // views shrink; this does not move the emitter, particles or Point Light.
        const float height=(std::max)(GameTuning::Torch().FlameHeight*std::fabs(m_Scale.y),0.1f);
        const float t=Saturate((distance/height-0.50f)/1.25f);
        viewScale=0.55f+0.45f*t*t*(3-2*t);
        const float fade=Saturate((distance/height-0.10f)/0.25f);
        nearFade=fade*fade*(3-2*fade);
    }
    {
        for (int row = 0; row < Rows; ++row) {
            const float v = static_cast<float>(row) / (Rows - 1);
            const Vector3 centre = m_Position+((m_Particles[row * 2].position + m_Particles[row * 2 + 1].position) * 0.5f-m_Position)*viewScale;
            const float width = (m_Particles[row * 2 + 1].position - m_Particles[row * 2].position).Length() * 0.5f*viewScale;
			Color colour;
			if (row == 0) colour = Color(1.0f, 0.72f, 0.20f, 0.92f);
			else if (row == 1) colour = Color(1.0f, 0.88f, 0.40f, 1.0f);
			else if (row == 2) colour = Color(1.0f, 0.47f, 0.055f, 0.96f);
			else if (row == 3) colour = Color(0.98f, 0.24f, 0.022f, 0.88f);
			else colour = Color(0.80f, 0.055f, 0.008f, 0.56f);
            colour.w*=nearFade;
            for (int side = 0; side < 2; ++side) { VERTEX_3D& out = m_Vertices[row * 2 + side]; out.position = centre + viewRight * (side ? width : -width); out.normal = Vector3::UnitY; out.color = colour; out.uv = Vector2(side ? 1.0f : 0.0f, 1.0f - v); }
        }
    }
	const unsigned sparkBase = Rows * 2;
	for (int i = 0; i < MaxSparks; ++i) {
		const Spark& spark = m_Sparks[i];
		const float life = spark.life > 0.0f ? Saturate(1.0f - spark.age / spark.life) : 0.0f;
		const float size = (0.035f + 0.055f * life)*viewScale;
		const Vector3 up(0, size, 0), right = viewRight * size;
		const Vector3 centre=m_Position+(spark.position-m_Position)*viewScale;
		const Vector3 corners[4]{centre-right-up,centre-right+up,centre+right-up,centre+right+up};
		// normal.x marks the existing spark quads for their small, soft round mask.
		for (int v = 0; v < 4; ++v) { VERTEX_3D& out=m_Vertices[sparkBase+i*4+v]; out.position=corners[v]; out.normal=Vector3::UnitX; out.color=Color(1.0f,0.45f,0.06f,life*nearFade); out.uv=Vector2((v&2)?1.0f:0.0f,(v&1)?1.0f:0.0f); }
	}
}

void FlameTorch::Draw(Camera* camera)
{
    DrawInternal(camera, nullptr, nullptr, nullptr);
}

void FlameTorch::DrawTitlePreview(const Matrix& view, const Matrix& projection, const Vector3& eye)
{
    DrawInternal(nullptr, &view, &projection, &eye);
}

void FlameTorch::DrawInternal(Camera* camera, const Matrix* view, const Matrix* projection, const Vector3* eye)
{
    if ((!camera && (!view || !projection || !eye)) || Renderer::IsShadowPass() || !StageObjectEditor::TorchEnabled(m_LightIndex)) return;
	const auto& identity=StageObjectEditor::TorchEntry(m_LightIndex).InstanceId;
    if(m_InstanceId!=identity){m_InstanceId=identity; m_Time=0; BuildSimulation(); for(int i=0;i<MaxSparks;++i)RespawnSpark(i);}
    const auto timingStart = std::chrono::steady_clock::now();
    const auto* ground = Game::GetInstance() ? Game::GetInstance()->GetFirstObject<FieldGround>() : nullptr;
    const float visibility = ground ? ground->GetStaticTorchOpacity(m_LightIndex) : 1.0f;
    if (visibility <= 0.0f) return;
    BuildRenderVertices(camera, eye);
    for (auto& vertex : m_Vertices) vertex.color.w *= visibility;
    m_VertexBuffer.Modify(m_Vertices);
    if (camera) camera->SetCamera();
    else { Matrix titleView = *view, titleProjection = *projection;
        Renderer::SetViewMatrix(&titleView); Renderer::SetProjectionMatrix(&titleProjection); }
    Matrix world = Matrix::Identity; Renderer::SetWorldMatrix(&world);
    const auto& torchTuning = GameTuning::Torch();
    ID3D11ShaderResourceView* fluidTexture = nullptr;
    if (m_LightIndex == 0 && !camera && torchTuning.FluidEnabled >= .5f)
        fluidTexture = FlameFluid().Update(Application::GetDeltaTime(), torchTuning);
    else if (m_LightIndex == 0 && !camera) FlameFluid().Release();
    FlameConstants cb{ m_Time, torchTuning.EmissiveIntensity, torchTuning.NoiseFrequency,
        torchTuning.FluidMix, fluidTexture ? 1.f : 0.f, {0,0,0} };
    Renderer::GetDeviceContext()->UpdateSubresource(m_ConstantBuffer.Get(), 0, nullptr, &cb, 0, 0);
    Renderer::GetDeviceContext()->PSSetConstantBuffers(6, 1, m_ConstantBuffer.GetAddressOf());
    Renderer::GetDeviceContext()->PSSetShaderResources(15, 1, &fluidTexture);
    // Depth testは維持し、半透明面自身はDepthを書かない。壁越し表示と面同士の欠けを防ぐ。
    Renderer::SetDepthEnable(false); Renderer::SetBlendState(BS_ADDITIVE);
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> previousRaster;
    Renderer::GetDeviceContext()->RSGetState(previousRaster.GetAddressOf());
    Renderer::GetDeviceContext()->RSSetState(m_TwoSidedRasterizer.Get());
#if defined(_DEBUG)
    static bool pipelineLogged=false;
    if(!pipelineLogged && std::filesystem::exists("torch-billboard-review.enabled"))
    {
        pipelineLogged=true;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth;
        Microsoft::WRL::ComPtr<ID3D11BlendState> blend;
        Renderer::GetDeviceContext()->OMGetDepthStencilState(depth.GetAddressOf(),nullptr);
        Renderer::GetDeviceContext()->OMGetBlendState(blend.GetAddressOf(),nullptr,nullptr);
        D3D11_DEPTH_STENCIL_DESC d{};D3D11_BLEND_DESC b{};depth->GetDesc(&d);blend->GetDesc(&b);
        std::ofstream log("torch-pipeline.txt");
        log<<"depthTest="<<d.DepthEnable<<" depthWrite="<<d.DepthWriteMask<<" compare="<<d.DepthFunc
           <<" blend="<<b.RenderTarget[0].BlendEnable<<" source="<<b.RenderTarget[0].SrcBlend<<" destination="<<b.RenderTarget[0].DestBlend<<'\n';
    }
#endif
    Renderer::GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_Shader.SetGPU(); m_VertexBuffer.SetGPU(); m_IndexBuffer.SetGPU();
    Renderer::GetDeviceContext()->DrawIndexed(static_cast<UINT>(m_Indices.size()), 0, 0); Renderer::NotifyDrawCall();
    ID3D11ShaderResourceView* noFluid = nullptr;
    Renderer::GetDeviceContext()->PSSetShaderResources(15, 1, &noFluid);
#if defined(_DEBUG)
	if (GameTuning::Torch().DebugDraw >= 0.5f)
	{
		constexpr int circleSegments = 24;
		for (int i = 0; i < ParticleCount; ++i) {
			m_DebugVertices[i].position = m_Particles[i].position;
			m_DebugVertices[i].color = m_Particles[i].fixed ? Color(0.1f,0.8f,1.0f,1) : Color(1.0f,0.7f,0.1f,1);
			m_DebugVertices[i].uv = Vector2(0.5f,0.5f);
		}
		m_DebugVertices[ParticleCount].position = m_Position;
		m_DebugVertices[ParticleCount + 1].position = m_Position + m_LastWind * 0.25f;
		for (int i = ParticleCount; i < ParticleCount + 2; ++i) { m_DebugVertices[i].color=Color(0.1f,1.0f,0.3f,1); m_DebugVertices[i].uv=Vector2(0.5f,0.5f); }
		for (int i = 0; i < circleSegments; ++i) {
			const float angle = DirectX::XM_2PI * i / circleSegments;
			VERTEX_3D& v=m_DebugVertices[ParticleCount+2+i]; v.position=m_Position+Vector3(std::cos(angle)*GameTuning::Torch().InfluenceRadius,0,std::sin(angle)*GameTuning::Torch().InfluenceRadius); v.color=Color(0.15f,0.65f,1.0f,0.7f); v.uv=Vector2(0.5f,0.5f);
			VERTEX_3D& lightRange=m_DebugVertices[ParticleCount+2+circleSegments+i]; lightRange.position=m_Position+Vector3(std::cos(angle)*GameTuning::Torch().LightRadius,0.04f,std::sin(angle)*GameTuning::Torch().LightRadius); lightRange.color=Color(1.0f,0.35f,0.08f,0.7f); lightRange.uv=Vector2(0.5f,0.5f);
		}
		m_DebugVertexBuffer.Modify(m_DebugVertices); m_DebugVertexBuffer.SetGPU(); m_DebugIndexBuffer.SetGPU();
		FlameConstants debugCb{m_Time,1.0f,0.0f,0,0,{0,0,0}}; Renderer::GetDeviceContext()->UpdateSubresource(m_ConstantBuffer.Get(),0,nullptr,&debugCb,0,0);
		Renderer::GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
		Renderer::GetDeviceContext()->DrawIndexed(static_cast<UINT>(m_DebugIndices.size()),0,0);
		Renderer::GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
		Renderer::GetDeviceContext()->Draw(ParticleCount,0);
	}
#endif
    Renderer::SetBlendState(BS_ALPHABLEND);
	Renderer::SetDepthEnable(true);
    Renderer::GetDeviceContext()->RSSetState(previousRaster.Get());
	s_AccumulatedDrawMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - timingStart).count();
}

void FlameTorch::Uninit() { if (m_LightIndex == 0) FlameFluid().Release(); m_Springs.clear(); m_Vertices.clear(); m_Indices.clear(); m_ConstantBuffer.Reset();m_TwoSidedRasterizer.Reset();
#if defined(_DEBUG)
	m_DebugVertices.clear(); m_DebugIndices.clear();
#endif
}

namespace
{
    // Same dimensions, material and ironwork as the existing fixed-stage brazier.
    const Vector3 DungeonTorchBowl(0.0f, 1.15f, 1.22f);
    constexpr unsigned TorchFixtureBoxCount = 13;
    // The largest generated room spans 11 cells (44 units) per side. A 64-unit
    // player ray covers its diagonal; the camera allowance includes the boom.
    constexpr float TorchViewDistance = 72.0f;
    constexpr float PlayerRayDistance = 64.0f;
    constexpr float PlayerRayRadius = 10.0f;
    constexpr float NearbyTorchDistance = 16.0f;
    constexpr float TorchViewRadius = 3.5f;
    constexpr std::size_t PreferredFlames = DungeonTorchSet::MaxActiveFlames - 2;

    bool AlongPlayerViewRay(const Vector3& player, const Vector3& forward, const Vector3& emitter)
    {
        const Vector3 offset = emitter - player;
        const float depth = offset.x * forward.x + offset.z * forward.z;
        if (depth < 0.0f || depth > PlayerRayDistance) return false;
        const float side = offset.x * forward.z - offset.z * forward.x;
        return side * side <= PlayerRayRadius * PlayerRayRadius;
    }

    void AddTorchBox(std::vector<VERTEX_3D>& vertices, std::vector<unsigned>& indices,
        const Vector3& center, const Vector3& x, const Vector3& y, const Vector3& z, const Color& color,
        bool oriented = true)
    {
        const auto addFace = [&](const Vector3& faceCenter, const Vector3& u, const Vector3& v, Vector3 normal)
        {
            normal.Normalize();
            const unsigned base = static_cast<unsigned>(vertices.size());
            const float repeatU = oriented ? 1.0f : (std::max)(u.Length() * 2.0f / 3.0f, 0.25f);
            const float repeatV = oriented ? 1.0f : (std::max)(v.Length() * 2.0f / 3.0f, 0.25f);
            vertices.push_back({faceCenter - u - v, normal, color, {0, repeatV}});
            vertices.push_back({faceCenter - u + v, normal, color, {0, 0}});
            vertices.push_back({faceCenter + u - v, normal, color, {repeatU, repeatV}});
            vertices.push_back({faceCenter + u + v, normal, color, {repeatU, 0}});
            indices.insert(indices.end(), {base, base + 1, base + 2, base + 2, base + 1, base + 3});
        };
        addFace(center - z, x, y, -z);
        addFace(center + z, -x, y, z);
        addFace(center - x, -z, y, -x);
        addFace(center + x, z, y, x);
        addFace(center + y, x, z, y);
        if (oriented) addFace(center - y, x, -z, -y);
    }

    float BoundedMountValue(float value, float minimum, float maximum, float fallback)
    {
        return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
    }
}

void FlameTorch::AppendWallFixture(std::vector<VERTEX_3D>& vertices, std::vector<unsigned>& indices,
    const Vector3& anchor, const Vector3& bowl, const Vector3& inward)
{
    const Color iron(0.58f, 0.61f, 0.66f, 1.0f);
    const Color darkIron(0.35f, 0.37f, 0.41f, 1.0f);
    const Color fuel(0.34f, 0.13f, 0.045f, 1.0f);
    const auto bar = [&](const Vector3& start, const Vector3& end, float width, float height, const Color& color)
    {
        const Vector3 halfLength = (end - start) * 0.5f;
        Vector3 longitudinal = halfLength;
        longitudinal.Normalize();
        Vector3 side = longitudinal.Cross(Vector3::UnitY);
        if (side.LengthSquared() <= 0.0001f) side = Vector3::UnitX;
        else side.Normalize();
        Vector3 up = side.Cross(longitudinal);
        up.Normalize();
        AddTorchBox(vertices, indices, (start + end) * 0.5f, side * width, up * height, halfLength, color);
    };
    const Vector3 tangent = inward.Cross(Vector3::UnitY);
    bar(anchor - inward * 0.10f, anchor + inward * 0.12f, 0.42f, 0.52f, darkIron);
    const Vector3 armStart = anchor + inward * 0.08f;
    const Vector3 armEnd = bowl - Vector3(0, 0.34f, 0);
    bar(armStart, armEnd, 0.11f, 0.11f, iron);
    bar(armStart - Vector3(0, 0.38f, 0), Vector3::Lerp(armStart, armEnd, 0.62f), 0.065f, 0.065f, darkIron);
    AddTorchBox(vertices, indices, bowl - Vector3(0, 0.19f, 0), {0.48f,0,0}, {0,0.06f,0}, {0,0,0.48f}, darkIron, false);
    for (float sign : {-1.0f, 1.0f})
    {
        const Vector3 side = bowl + inward * (sign * 0.42f);
        bar(side - tangent * 0.48f, side + tangent * 0.48f, 0.055f, 0.10f, iron);
        const Vector3 end = bowl + tangent * (sign * 0.42f);
        bar(end - inward * 0.48f, end + inward * 0.48f, 0.055f, 0.10f, iron);
        for (float secondSign : {-1.0f, 1.0f})
        {
            const Vector3 corner = bowl + tangent * (sign * 0.36f) + inward * (secondSign * 0.36f);
            bar(corner - Vector3(0,0.16f,0), corner + Vector3(0,0.17f,0), 0.045f, 0.045f, darkIron);
        }
    }
    AddTorchBox(vertices, indices, bowl - Vector3(0,0.015f,0), {0.30f,0,0}, {0,0.095f,0}, {0,0,0.30f}, fuel, false);
}

MATERIAL FlameTorch::WallFixtureMaterial()
{
    MATERIAL iron{};
    iron.Ambient = Color(0.10f, 0.11f, 0.13f, 1.0f);
    iron.Diffuse = Color(0.24f, 0.25f, 0.28f, 1.0f);
    iron.Specular = Color(0.32f, 0.34f, 0.38f, 1.0f);
    iron.Emission = Color(0, 0, 0, 1);
    iron.Shininess = 18.0f;
    return iron;
}

struct DungeonTorchSet::Resources
{
    Shader FixtureShader;
    Material FixtureMaterial;
    Microsoft::WRL::ComPtr<ID3D11Buffer> FixtureVertices;
    IndexBuffer FixtureIndices;
    unsigned FixtureIndexCount = 0;
    Shader FlameShader;
    VertexBuffer<VERTEX_3D> FlameVertices;
    IndexBuffer FlameIndices;
    Microsoft::WRL::ComPtr<ID3D11Buffer> FlameBuffer;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> FlameRasterizer;

    Resources()
    {
        std::vector<VERTEX_3D> vertices;
        std::vector<unsigned> indices;
        vertices.reserve(TorchFixtureBoxCount * 24);
        indices.reserve(TorchFixtureBoxCount * 36);
        FlameTorch::AppendWallFixture(vertices, indices, Vector3::Zero, DungeonTorchBowl, Vector3::UnitZ);
        FixtureIndexCount = static_cast<unsigned>(indices.size());
        if (!Renderer::CreateVertexBuffer(sizeof(VERTEX_3D), static_cast<unsigned>(vertices.size()),
            vertices.data(), FixtureVertices.GetAddressOf()))
            throw std::runtime_error("Dungeon torch fixture vertex buffer creation failed");
        FixtureIndices.Create(indices);
        FixtureShader.Create("Shader/litTextureVS.hlsl", "Shader/litTexturePS.hlsl");
        FixtureMaterial.Create(FlameTorch::WallFixtureMaterial());

        vertices.resize(FlameTorch::RenderVertexCount * MaxActiveFlames);
        indices.clear();
        indices.reserve(FlameTorch::RenderIndexCount * MaxActiveFlames);
        for (unsigned slot = 0; slot < MaxActiveFlames; ++slot)
            FlameTorch::BuildIndices(indices, slot * FlameTorch::RenderVertexCount);
        FlameVertices.Create(vertices);
        FlameIndices.Create(indices);
        FlameShader.Create("Shader/flameVS.hlsl", "Shader/flamePS.hlsl");
        if (!Renderer::CreateConstantBuffer(sizeof(FlameTorch::FlameConstants), FlameBuffer.GetAddressOf()))
            throw std::runtime_error("Dungeon torch flame constant buffer creation failed");
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        if (FAILED(Renderer::GetDevice()->CreateRasterizerState(&raster, FlameRasterizer.GetAddressOf())))
            throw std::runtime_error("Dungeon torch flame rasterizer creation failed");
    }
};

struct DungeonTorchSet::State
{
    struct Slot
    {
        FlameTorch Flame{-1, nullptr};
        int Mount = -1;
        float Opacity = 0.0f;
    };
    explicit State(const std::vector<Matrix>& walls, Player* player, const FieldGround* ground)
        : Walls(walls), World(walls.size()), Emitters(walls.size()),
          PlayerObject(player), Ground(ground)
    {
        for (auto& slot : Flames)
        {
            slot.Flame.m_Player = player;
            slot.Flame.m_Springs.reserve(FlameTorch::Rows + (FlameTorch::Rows - 1) * 4);
            slot.Flame.m_Vertices.resize(FlameTorch::RenderVertexCount);
        }
        DrawVertices.reserve(FlameTorch::RenderVertexCount * MaxActiveFlames);
    }
    std::vector<Matrix> Walls;
    std::vector<Matrix> World;
    std::vector<Vector3> Emitters;
    std::array<Slot, MaxActiveFlames> Flames;
    std::vector<VERTEX_3D> DrawVertices;
    Player* PlayerObject;
    const FieldGround* Ground;
    float Time = 0.0f;
    Vector3 MountOffset;
    Vector3 MountAngles;
    bool MountsDirty = true;
};

std::unique_ptr<DungeonTorchSet::Resources> DungeonTorchSet::s_Resources;

DungeonTorchSet::DungeonTorchSet(const std::vector<Matrix>& walls, Player* player, const FieldGround* ground)
    : m_State(std::make_unique<State>(walls, player, ground)) {}
DungeonTorchSet::~DungeonTorchSet() = default;

void DungeonTorchSet::ReleaseSharedResources() { s_Resources.reset(); }
std::size_t DungeonTorchSet::GetSharedFixtureCount() { return s_Resources ? 1 : 0; }
std::size_t DungeonTorchSet::GetSharedBufferCount() { return s_Resources ? 6 : 0; }

std::span<const Vector3> DungeonTorchSet::GetEmitterPositions() const
{
    return m_State ? std::span<const Vector3>(m_State->Emitters) : std::span<const Vector3>{};
}

std::array<DungeonTorchSet::ActiveTorch, DungeonTorchSet::MaxActiveFlames> DungeonTorchSet::GetActiveTorches() const
{
    std::array<ActiveTorch, MaxActiveFlames> active{};
    if (m_State)
        for (std::size_t i = 0; i < active.size(); ++i)
        {
            const auto& slot = m_State->Flames[i];
            active[i] = {slot.Mount, slot.Opacity};
        }
    return active;
}

float DungeonTorchSet::MountVisibility(std::size_t mount) const
{
    return m_State && m_State->Ground ? m_State->Ground->GetDungeonTorchOpacity(mount) : 1.0f;
}

bool DungeonTorchSet::SetParentWallTransform(std::size_t mount, const Matrix& wall)
{
    if (!m_State || mount >= m_State->Walls.size()) return false;
    m_State->Walls[mount] = wall;
    m_State->MountsDirty = true;
    UpdateMounts();
    return true;
}

std::size_t DungeonTorchSet::GetActiveParticleCount() const
{
    return GetActiveFlameCount() * FlameTorch::ParticleCount + GetActiveSparkCount();
}

std::size_t DungeonTorchSet::GetActiveFlameCount() const
{
    if (!m_State) return 0;
    return static_cast<std::size_t>(std::count_if(m_State->Flames.begin(), m_State->Flames.end(),
        [](const State::Slot& slot) { return slot.Mount >= 0; }));
}

std::size_t DungeonTorchSet::GetActiveSparkCount() const
{
    if (!m_State) return 0;
    std::size_t count = 0;
    for (const auto& slot : m_State->Flames)
        if (slot.Mount >= 0)
            count += std::count_if(slot.Flame.m_Sparks.begin(), slot.Flame.m_Sparks.end(),
                [](const FlameTorch::Spark& spark) { return spark.age < spark.life; });
    return count;
}

void DungeonTorchSet::Init()
{
    if (!m_State->Walls.empty() && !s_Resources) s_Resources = std::make_unique<Resources>();
    UpdateMounts();
}

void DungeonTorchSet::UpdateMounts()
{
    const auto& tuning = GameTuning::DungeonTorch();
    const Vector3 offset(BoundedMountValue(tuning.MountOffset.x, -0.30f, 0.30f, 0.0f),
        (BoundedMountValue(tuning.MountOffset.y, 2.40f, 3.60f, 2.65f) + DungeonTorchTuning::MountHeightLift)
            * DungeonTorchTuning::MountHeightScale,
        BoundedMountValue(tuning.MountOffset.z, -0.05f, 0.10f, 0.0f));
    const Vector3 angles(BoundedMountValue(tuning.MountRotationDeg.x, -10, 10, 0),
        BoundedMountValue(tuning.MountRotationDeg.y, -10, 10, 0),
        BoundedMountValue(tuning.MountRotationDeg.z, -10, 10, 0));
    auto& state = *m_State;
    if (!state.MountsDirty && state.MountOffset == offset && state.MountAngles == angles) return;
    state.MountsDirty = false;
    state.MountOffset = offset;
    state.MountAngles = angles;
    const Matrix mount = Matrix::CreateFromYawPitchRoll(DirectX::XMConvertToRadians(angles.y),
        DirectX::XMConvertToRadians(angles.x), DirectX::XMConvertToRadians(angles.z)) * Matrix::CreateTranslation(offset);
    const Vector3 emitter = DungeonTorchBowl + Vector3(0, 0.10f, 0);
    for (std::size_t i = 0; i < state.Walls.size(); ++i)
    {
        state.World[i] = mount * state.Walls[i];
        state.Emitters[i] = Vector3::Transform(emitter, state.World[i]);
    }
    for (auto& slot : state.Flames)
        if (slot.Mount >= 0) slot.Flame.MoveMount(state.Emitters[slot.Mount], 0.0f);
}

void DungeonTorchSet::Update()
{
    UpdateMounts();
    auto& state = *m_State;
    const float dt = std::clamp(Application::GetDeltaTime(), 0.0f, 1.0f / 30.0f);
    state.Time = std::fmod(state.Time + dt, 3600.0f);
    for (auto& slot : state.Flames)
        if (slot.Mount >= 0) slot.Flame.MoveMount(state.Emitters[slot.Mount], dt);
}

void DungeonTorchSet::UpdateActiveTorches(const Camera& camera)
{
    if (!m_State || m_State->Emitters.empty()) return;
    auto& state = *m_State;
    const float dt = std::clamp(Application::GetRawFrameTime(), 0.0f, 0.05f);
    const auto view = camera.GetVisibilityFrustum();
    const Vector3 player = state.PlayerObject ? state.PlayerObject->GetPosition() + Vector3(0.0f, 2.0f, 0.0f) : view.GetEye();
    const Vector3 forward = camera.GetForwardXZ();
    constexpr float viewDistanceSquared = TorchViewDistance * TorchViewDistance;
    constexpr float nearbyDistanceSquared = NearbyTorchDistance * NearbyTorchDistance;
    std::array<int, PreferredFlames> desired;
    std::array<float, PreferredFlames> scores;
    desired.fill(-1);
    scores.fill(0.0f);
    for (int i = 0; i < static_cast<int>(state.Emitters.size()); ++i)
    {
        const auto& emitter = state.Emitters[i];
        const float eyeDistanceSquared = Vector3::DistanceSquared(emitter, view.GetEye());
        const float playerDistanceSquared = Vector3::DistanceSquared(emitter, player);
        const bool nearby = playerDistanceSquared < nearbyDistanceSquared;
        const bool visible = eyeDistanceSquared < viewDistanceSquared && view.IntersectsSphere(emitter, TorchViewRadius);
        const bool alongRay = AlongPlayerViewRay(player, forward, emitter);
        if (!nearby && !visible && !alongRay) continue;
        const bool active = std::any_of(state.Flames.begin(), state.Flames.end(),
            [i](const State::Slot& slot) { return slot.Mount == i; });
        // Keep nearby illumination even when the player turns the camera away.
        const float score = (nearby ? 3.0f * viewDistanceSquared : 0.0f)
            + (alongRay ? 3.0f * viewDistanceSquared : 0.0f)
            + (visible ? 2.0f * viewDistanceSquared : 0.0f)
            - (std::min)(playerDistanceSquared, eyeDistanceSquared)
            + (active ? 16.0f : 0.0f);
        const auto insertion = std::upper_bound(scores.begin(), scores.end(), score, std::greater<float>{});
        if (insertion == scores.end()) continue;
        const auto index = static_cast<std::size_t>(insertion - scores.begin());
        std::move_backward(scores.begin() + index, scores.end() - 1, scores.end());
        std::move_backward(desired.begin() + index, desired.end() - 1, desired.end());
        scores[index] = score;
        desired[index] = i;
    }
    for (auto& slot : state.Flames)
    {
        if (slot.Mount < 0) continue;
        const bool selected = std::find(desired.begin(), desired.end(), slot.Mount) != desired.end();
        slot.Opacity = Saturate(slot.Opacity + (selected ? 5.0f : -4.0f) * dt);
        if (slot.Opacity == 0.0f && !selected) slot.Mount = -1;
    }
    for (const int mount : desired)
    {
        if (mount < 0 || std::any_of(state.Flames.begin(), state.Flames.end(),
            [mount](const State::Slot& slot) { return slot.Mount == mount; })) continue;
        const auto free = std::find_if(state.Flames.begin(), state.Flames.end(),
            [](const State::Slot& slot) { return slot.Mount < 0; });
        if (free == state.Flames.end()) break;
        free->Mount = mount;
        free->Opacity = Saturate(dt * 5.0f);
        free->Flame.BeginMount(state.Emitters[mount], mount);
    }
}

void DungeonTorchSet::Draw(Camera* camera)
{
    if (!camera || !s_Resources || !m_State || Renderer::IsShadowPass()) return;
    camera->SetCamera();
    Renderer::SetModelPbrTarget(ModelPbrTarget::Count);
    Renderer::SetUV(0, 0, 1, 1);
    auto* context = Renderer::GetDeviceContext();
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto& resources = *s_Resources;
    resources.FixtureShader.SetGPU();
    resources.FixtureMaterial.SetGPU();
    const UINT stride = sizeof(VERTEX_3D), offset = 0;
    context->IASetVertexBuffers(0, 1, resources.FixtureVertices.GetAddressOf(), &stride, &offset);
    resources.FixtureIndices.SetGPU();
    const auto view = camera->GetVisibilityFrustum();
    for (std::size_t i = 0; i < m_State->World.size(); ++i)
    {
        if (MountVisibility(i) < .999f) continue;
        const auto& emitter = m_State->Emitters[i];
        if (Vector3::DistanceSquared(emitter, view.GetEye()) >= TorchViewDistance * TorchViewDistance ||
            !view.IntersectsSphere(emitter, TorchViewRadius)) continue;
        Renderer::SetWorldMatrix(&m_State->World[i]);
        context->DrawIndexed(resources.FixtureIndexCount, 0, 0);
        Renderer::NotifyDrawCall();
    }
    Matrix identity = Matrix::Identity;
    Renderer::SetWorldMatrix(&identity);
}

void DungeonTorchSet::DrawTransparent(Camera* camera)
{
    if (!camera || !s_Resources || !m_State || Renderer::IsShadowPass()) return;
    auto* context = Renderer::GetDeviceContext();
    ID3D11DepthStencilState* depth = nullptr;
    UINT stencil = 0;
    context->OMGetDepthStencilState(&depth, &stencil);
    ID3D11BlendState* blend = nullptr;
    FLOAT factors[4]{};
    UINT mask = 0;
    context->OMGetBlendState(&blend, factors, &mask);
    Renderer::SetDepthEnable(false);
    Renderer::SetBlendState(BS_ALPHABLEND);
    camera->SetCamera();
    Renderer::SetModelPbrTarget(ModelPbrTarget::Count);
    Renderer::SetUV(0, 0, 1, 1);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto& resources = *s_Resources;
    resources.FixtureShader.SetGPU();
    resources.FixtureMaterial.SetGPU();
    const UINT stride = sizeof(VERTEX_3D), offset = 0;
    context->IASetVertexBuffers(0, 1, resources.FixtureVertices.GetAddressOf(), &stride, &offset);
    resources.FixtureIndices.SetGPU();
    const auto view = camera->GetVisibilityFrustum();
    for (std::size_t i = 0; i < m_State->World.size(); ++i)
    {
        const float opacity = MountVisibility(i);
        if (opacity <= 0.0f || opacity >= .999f) continue;
        const auto& emitter = m_State->Emitters[i];
        if (Vector3::DistanceSquared(emitter, view.GetEye()) >= TorchViewDistance * TorchViewDistance ||
            !view.IntersectsSphere(emitter, TorchViewRadius)) continue;
        MATERIAL material = FlameTorch::WallFixtureMaterial();
        material.Diffuse.w = opacity;
        resources.FixtureMaterial.SetMaterial(material);
        Renderer::SetWorldMatrix(&m_State->World[i]);
        context->DrawIndexed(resources.FixtureIndexCount, 0, 0);
        Renderer::NotifyDrawCall();
    }
    resources.FixtureMaterial.SetMaterial(FlameTorch::WallFixtureMaterial());
    Matrix identity = Matrix::Identity;
    Renderer::SetWorldMatrix(&identity);
    context->OMSetDepthStencilState(depth, stencil);
    context->OMSetBlendState(blend, factors, mask);
    if (depth) depth->Release();
    if (blend) blend->Release();
}

void DungeonTorchSet::DrawFlames(Camera* camera)
{
    if (!camera || !s_Resources || !m_State || Renderer::IsShadowPass()) return;
    auto& vertices = m_State->DrawVertices;
    vertices.clear();
    for (auto& slot : m_State->Flames)
    {
        if (slot.Mount < 0 || slot.Opacity <= 0.0f) continue;
        const float visibility = MountVisibility(static_cast<std::size_t>(slot.Mount));
        if (visibility <= 0.0f) continue;
        slot.Flame.BuildRenderVertices(camera);
        for (auto vertex : slot.Flame.m_Vertices)
        {
            vertex.color.w *= slot.Opacity * visibility;
            vertices.push_back(vertex);
        }
    }
    if (vertices.empty()) return;
    auto& resources = *s_Resources;
    resources.FlameVertices.Modify(vertices);
    camera->SetCamera();
    Matrix identity = Matrix::Identity;
    Renderer::SetWorldMatrix(&identity);
    const auto& tune = GameTuning::Torch();
    const FlameTorch::FlameConstants flame{m_State->Time, tune.EmissiveIntensity, tune.NoiseFrequency, 0.0f, 0.0f, {0,0,0}};
    auto* context = Renderer::GetDeviceContext();
    context->UpdateSubresource(resources.FlameBuffer.Get(), 0, nullptr, &flame, 0, 0);
    context->PSSetConstantBuffers(6, 1, resources.FlameBuffer.GetAddressOf());
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> oldRasterizer;
    context->RSGetState(oldRasterizer.GetAddressOf());
    context->RSSetState(resources.FlameRasterizer.Get());
    Renderer::SetDepthEnable(false);
    Renderer::SetBlendState(BS_ADDITIVE);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    resources.FlameShader.SetGPU();
    resources.FlameVertices.SetGPU();
    resources.FlameIndices.SetGPU();
    const auto count = static_cast<unsigned>(vertices.size()) / FlameTorch::RenderVertexCount;
    context->DrawIndexed(count * FlameTorch::RenderIndexCount, 0, 0);
    Renderer::NotifyDrawCall();
    context->RSSetState(oldRasterizer.Get());
    Renderer::SetBlendState(BS_ALPHABLEND);
    Renderer::SetDepthEnable(true);
}

void DungeonTorchSet::Uninit() { m_State.reset(); }
