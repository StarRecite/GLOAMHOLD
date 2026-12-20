#include "AttackMotionBlur.h"
#include "CpuSkinnedMesh.h"
#include "GameTuning.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

using namespace DirectX::SimpleMath;
using Microsoft::WRL::ComPtr;

namespace
{
    constexpr int RibbonVerticesPerSegment = 18;
    constexpr float MinOpacity = .001f;

    float Smooth(float value, float low, float high)
    {
        const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    bool CreateVertexBuffer(size_t count, ComPtr<ID3D11Buffer>& buffer)
    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = static_cast<UINT>(sizeof(VERTEX_3D) * count);
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return SUCCEEDED(Renderer::GetDevice()->CreateBuffer(&desc, nullptr, buffer.GetAddressOf()));
    }

    bool Upload(ID3D11Buffer* buffer, const VERTEX_3D* vertices, size_t count)
    {
        auto* context = Renderer::GetDeviceContext();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
        std::memcpy(mapped.pData, vertices, count * sizeof(VERTEX_3D));
        context->Unmap(buffer, 0);
        return true;
    }

    void BindVertices(ID3D11Buffer* buffer)
    {
        const UINT stride = sizeof(VERTEX_3D), offset = 0;
        Renderer::GetDeviceContext()->IASetVertexBuffers(0, 1, &buffer, &stride, &offset);
    }
}

void AttackMotionBlur::Initialize()
{
    if (GameTuning::Action().AttackMotionBlurEnabled >= .5f) PrepareResources();
}

bool AttackMotionBlur::PrepareResources()
{
    if (m_Ready || m_Failed) return m_Ready;
    try
    {
        m_Shader.Create("Shader/unlitTextureVS.hlsl", "Shader/attackMotionBlurPS.hlsl");
        m_Material.Create(MATERIAL{});
        D3D11_RASTERIZER_DESC raster{};
        raster.FillMode = D3D11_FILL_SOLID;
        raster.CullMode = D3D11_CULL_NONE;
        raster.DepthClipEnable = TRUE;
        D3D11_DEPTH_STENCIL_DESC depth{};
        depth.DepthEnable = TRUE;
        depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        // Exactly coincident geometry must not tint the live player.
        depth.DepthFunc = D3D11_COMPARISON_LESS;
        if (!CreateVertexBuffer((BladeCapacity - 1) * RibbonVerticesPerSegment, m_RibbonBuffer) ||
            FAILED(Renderer::GetDevice()->CreateRasterizerState(&raster, m_RibbonRaster.GetAddressOf())) ||
            FAILED(Renderer::GetDevice()->CreateDepthStencilState(&depth, m_ReadOnlyDepth.GetAddressOf())))
            throw std::runtime_error("could not create ribbon resources");
        m_RibbonVertices.reserve((BladeCapacity - 1) * RibbonVerticesPerSegment);
        m_Ready = true;
    }
    catch (const std::exception& error)
    {
        m_Failed = true;
        std::cout << "[AttackMotionBlur] " << error.what() << '\n';
    }
    return m_Ready;
}

void AttackMotionBlur::Reset()
{
    m_BladeHead = m_BladeCount = m_NextBody = m_LastBodyAttack = m_SwordSegments = 0;
    m_BodyVisible = m_ConnectBlade = false;
    m_Clock = 0.0;
    m_LastBodyTime = -1.0;
    for (auto& sample : m_BodySamples) sample.Time = -1.0;
}

void AttackMotionBlur::RecordBlade(const Blade& blade, int attack, float dt)
{
    if (m_BladeCount == BladeCapacity)
    {
        m_BladeHead = (m_BladeHead + 1) % BladeCapacity;
        --m_BladeCount;
    }
    const int index = (m_BladeHead + m_BladeCount) % BladeCapacity;
    auto& next = m_BladeSamples[index];
    next = {blade, m_Clock, 0.0f, attack, false};
    if (m_ConnectBlade && m_BladeCount > 0)
    {
        const auto& previous = m_BladeSamples[(index + BladeCapacity - 1) % BladeCapacity];
        const float length = Vector3::Distance(blade.Grip, blade.Tip);
        const float tipTravel = Vector3::Distance(blade.Tip, previous.Pose.Tip);
        const float gripTravel = Vector3::Distance(blade.Grip, previous.Pose.Grip);
        const float elapsed = static_cast<float>(m_Clock - previous.Time);
        if (previous.Attack == attack && gripTravel < length * .65f && elapsed <= (std::max)(.05f, dt + .0001f))
        {
            next.Weight = Smooth(tipTravel / ((std::max)(elapsed, .001f) * length), 1.25f, 6.0f);
            next.ConnectPrevious = tipTravel > .001f;
        }
    }
    m_ConnectBlade = true;
    ++m_BladeCount;
}

void AttackMotionBlur::RecordBody(const CpuSkinnedMesh& mesh, const Matrix& world, int attack, float dt)
{
    static const std::string mixamo[] = {"mixamorig:Spine1", "mixamorig:RightForeArm", "mixamorig:LeftHand", "mixamorig:RightLeg"};
    static const std::string hunter[] = {"Chest", "ForeArm.R", "Hand.L", "LowerLeg.R"};
    std::array<Vector3, LandmarkCount> landmarks;
    landmarks[0] = world.Translation();
    for (int i = 0; i < LandmarkCount - 1; ++i)
    {
        Matrix joint;
        landmarks[i + 1] = mesh.GetBoneModelTransform(mixamo[i], joint) || mesh.GetBoneModelTransform(hunter[i], joint)
            ? Vector3::Transform(joint.Translation(), world) : landmarks[0];
    }
    float speed = 0.0f;
    if (m_LastBodyAttack == attack && Vector3::DistanceSquared(landmarks[0], m_LastLandmarks[0]) < 1.0f)
    {
        for (int i = 0; i < LandmarkCount; ++i)
            speed = (std::max)(speed, Vector3::Distance(landmarks[i], m_LastLandmarks[i]) / (std::max)(dt, .001f));
    }
    m_LastLandmarks = landmarks;
    m_LastBodyAttack = attack;
    const float weight = Smooth(speed, 2.5f, 10.0f);
    if (weight < .01f || (m_LastBodyTime >= 0.0 && m_Clock - m_LastBodyTime < 1.0 / 31.0)) return;

    const auto& vertices = mesh.GetDrawVertices();
    if (vertices.empty()) return;
    if (vertices.size() != m_BodyVertexCount)
    {
        m_BodySamples = {};
        m_BodyVertexCount = vertices.size();
    }
    auto& sample = m_BodySamples[m_NextBody];
    if (!sample.Vertices && !CreateVertexBuffer(vertices.size(), sample.Vertices)) return;
    if (!Upload(sample.Vertices.Get(), vertices.data(), vertices.size())) return;
    sample.World = world;
    sample.Time = m_Clock;
    sample.Weight = weight;
    m_NextBody = (m_NextBody + 1) % BodyCapacity;
    m_LastBodyTime = m_Clock;
}

void AttackMotionBlur::Draw(CpuSkinnedMesh& mesh, const Matrix& world,
    const Blade* blade, int attack, bool frozen, float dt)
{
    m_SwordSegments = 0;
    m_BodyVisible = false;
    const auto& tuning = GameTuning::Action();
    const float sword = std::clamp(tuning.AttackMotionBlurSwordStrength, 0.0f, 1.0f);
    const float body = std::clamp(tuning.AttackMotionBlurBodyStrength, 0.0f, 1.0f);
    if (tuning.AttackMotionBlurEnabled < .5f || (sword <= 0.0f && body <= 0.0f) ||
        !mesh.IsLastPoseDrawable() || mesh.DidUseBasePoseFallback())
    {
        Reset();
        return;
    }
    if (!attack && m_BladeCount == 0 && m_LastBodyTime < 0.0) return;
    if (!PrepareResources()) return;

    dt = std::clamp(dt, 0.0f, .1f);
    m_Clock += dt;
    const float duration = std::clamp(tuning.AttackMotionBlurDurationSec, .025f, .15f);
    auto age = [&](double time) { return static_cast<float>(m_Clock - time); };
    while (m_BladeCount > 0 && age(m_BladeSamples[m_BladeHead].Time) >= duration + .02f)
    {
        m_BladeHead = (m_BladeHead + 1) % BladeCapacity;
        --m_BladeCount;
    }
    if (!blade || sword <= 0.0f)
    {
        m_BladeCount = 0;
        m_ConnectBlade = false;
    }
    else if (attack && !frozen && dt > 0.0f) RecordBlade(*blade, attack, dt);
    else m_ConnectBlade = false;

    if (body <= 0.0f) { for (auto& sample : m_BodySamples) sample.Time = -1.0; m_LastBodyTime = -1.0; }
    if (attack && !frozen && body > 0.0f && dt > 0.0f) RecordBody(mesh, world, attack, dt);
    else m_LastBodyAttack = 0;

    const BodySample* ghost = nullptr;
    float ghostOpacity = 0.0f;
    float closest = duration;
    if (m_LastBodyTime >= 0.0 && age(m_LastBodyTime) < duration)
    {
        for (const auto& sample : m_BodySamples)
        {
            const float delay = age(sample.Time);
            if (sample.Time < 0.0 || delay < .008f || delay >= duration) continue;
            const float distance = std::abs(delay - duration * .42f);
            if (distance >= closest) continue;
            ghost = &sample;
            closest = distance;
            ghostOpacity = body * .44f * sample.Weight * (1.0f - Smooth(delay, duration * .42f, duration));
        }
    }
    else m_LastBodyTime = -1.0;

    m_RibbonVertices.clear();
    const float rows[] = {.14f, .54f, .90f, 1.0f};
    const float edgeFade[] = {0.0f, .42f, 1.0f, 0.0f};
    for (int i = 1; i < m_BladeCount; ++i)
    {
        const auto& a = m_BladeSamples[(m_BladeHead + i - 1) % BladeCapacity];
        const auto& b = m_BladeSamples[(m_BladeHead + i) % BladeCapacity];
        if (!b.ConnectPrevious) continue;
        const float alphaA = a.Weight * (1.0f - Smooth(age(a.Time), 0.0f, duration));
        const float alphaB = b.Weight * (1.0f - Smooth(age(b.Time), 0.0f, duration));
        if ((std::max)(alphaA, alphaB) * sword < MinOpacity) continue;
        for (int row = 0; row < 3; ++row)
        {
            const auto write = [&](const BladeSample& sample, int edge, float alpha)
            {
                VERTEX_3D vertex{};
                vertex.position = Vector3::Lerp(sample.Pose.Grip, sample.Pose.Tip, rows[edge]);
                vertex.color = Color(1.0f, 1.0f, 1.0f, alpha * edgeFade[edge]);
                m_RibbonVertices.push_back(vertex);
            };
            write(a, row, alphaA); write(a, row + 1, alphaA); write(b, row + 1, alphaB);
            write(a, row, alphaA); write(b, row + 1, alphaB); write(b, row, alphaB);
        }
    }
    if (ghostOpacity < MinOpacity && m_RibbonVertices.empty()) return;

    auto* context = Renderer::GetDeviceContext();
    ComPtr<ID3D11DepthStencilState> depth;
    ComPtr<ID3D11BlendState> blend;
    UINT stencil = 0, mask = 0;
    FLOAT factors[4]{};
    context->OMGetDepthStencilState(depth.GetAddressOf(), &stencil);
    context->OMGetBlendState(blend.GetAddressOf(), factors, &mask);
    context->OMSetDepthStencilState(m_ReadOnlyDepth.Get(), 0);
    Renderer::SetBlendState(BS_ALPHABLEND);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_Shader.SetGPU();
    m_Material.SetGPU();
    MATERIAL material{};

    if (ghost && ghostOpacity >= MinOpacity)
    {
        Matrix ghostWorld = ghost->World;
        Renderer::SetWorldMatrix(&ghostWorld);
        material.Diffuse = Color(.42f, .46f, .50f, ghostOpacity);
        m_Material.SetMaterial(material);
        BindVertices(ghost->Vertices.Get());
        m_BodyVisible = mesh.DrawMotionBlurBody();
    }
    if (!m_RibbonVertices.empty() && Upload(m_RibbonBuffer.Get(), m_RibbonVertices.data(), m_RibbonVertices.size()))
    {
        ComPtr<ID3D11RasterizerState> raster;
        context->RSGetState(raster.GetAddressOf());
        context->RSSetState(m_RibbonRaster.Get());
        Matrix identity = Matrix::Identity;
        Renderer::SetWorldMatrix(&identity);
        material.Diffuse = Color(.82f, .86f, .88f, sword * .72f);
        m_Material.SetMaterial(material);
        BindVertices(m_RibbonBuffer.Get());
        context->Draw(static_cast<UINT>(m_RibbonVertices.size()), 0);
        Renderer::NotifyDrawCall();
        m_SwordSegments = static_cast<int>(m_RibbonVertices.size()) / RibbonVerticesPerSegment;
        context->RSSetState(raster.Get());
    }
    context->OMSetDepthStencilState(depth.Get(), stencil);
    context->OMSetBlendState(blend.Get(), factors, mask);
}
