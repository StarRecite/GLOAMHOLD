#include "PbrRender.h"
#include "PbrEnvironment.h"
#include "Renderer.h"
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace
{
    using Microsoft::WRL::ComPtr;
    using namespace DirectX::SimpleMath;
    struct alignas(16) MaterialConstants
    {
        PbrTuning::MaterialValues Values;
        DirectX::SimpleMath::Vector4 Source;
    };
    static_assert(sizeof(PbrTuning::MaterialValues) == 18 * 16);
    static_assert(offsetof(MaterialConstants, Source) == 18 * 16);
    static_assert(sizeof(MaterialConstants) == 19 * 16);
    static_assert(sizeof(PbrTuning::SceneValues) == 25 * 16);
    struct alignas(16) ScreenConstants
    {
        Matrix ViewProjection;
        Matrix InverseViewProjection;
        Matrix View;
        Vector4 Eye;
        Vector4 Viewport;
        Vector4 Options;
    };
    static_assert(sizeof(ScreenConstants) == 15 * 16);

    struct TransparentDraw
    {
        float DistanceSquared;
        size_t Order;
        unsigned Count, First, Instances, FirstInstance;
        int BaseVertex;
        Matrix World;
        MaterialConstants Material;
        ComPtr<ID3D11Buffer> OriginalMaterial;
        ComPtr<ID3D11InputLayout> Layout;
        ComPtr<ID3D11VertexShader> VS;
        ComPtr<ID3D11PixelShader> PS;
        std::array<ComPtr<ID3D11Buffer>, 2> Vertices;
        std::array<UINT, 2> Strides{}, Offsets{};
        ComPtr<ID3D11Buffer> Indices;
        DXGI_FORMAT IndexFormat;
        UINT IndexOffset;
        std::array<ComPtr<ID3D11ShaderResourceView>, 11> Maps;
    };

    ComPtr<ID3D11Buffer> g_MaterialBuffer;
    ComPtr<ID3D11Buffer> g_SceneBuffer;
    ComPtr<ID3D11Buffer> g_ScreenBuffer;
    ComPtr<ID3D11PixelShader> g_AlphaShadow;
    ComPtr<ID3D11Texture2D> g_Background;
    ComPtr<ID3D11ShaderResourceView> g_BackgroundView;
    ComPtr<ID3D11RenderTargetView> g_SurfaceTarget;
    ComPtr<ID3D11ShaderResourceView> g_SurfaceView;
    ComPtr<ID3D11RenderTargetView> g_ScreenEffectTarget;
    ComPtr<ID3D11ShaderResourceView> g_ScreenEffectView;
    ComPtr<ID3D11PixelShader> g_ScreenEffectShader;
    Matrix g_World, g_View, g_Projection;
    Vector3 g_Eye;
    MaterialConstants g_Current{};
    std::vector<TransparentDraw> g_Transparent;
    bool g_MaterialBound = false;
    bool g_CollectTransparents = false;
    bool g_Reflections = false;
    bool g_ScreenEffects = false;
    bool g_ShadowAlphaBound = false;
    bool g_SkipShadow = false;

    void EncodeLinearColor(Vector4& v)
    {
        const auto linear = [](float value)
        {
            return value <= .04045f ? value / 12.92f : std::pow((value + .055f) / 1.055f, 2.4f);
        };
        v.x = linear(v.x);
        v.y = linear(v.y);
        v.z = linear(v.z);
    }

    bool Queue(unsigned count, unsigned first, int base, unsigned instances, unsigned firstInstance,
        const Vector3* center)
    {
        if (!g_CollectTransparents || !PbrRender::IsBlendedMaterial() || Renderer::IsShadowPass()) return false;
        auto* context = Renderer::GetDeviceContext();
        auto& draw = g_Transparent.emplace_back();
        draw.Order = g_Transparent.size() - 1;
        draw.DistanceSquared = Vector3::DistanceSquared(g_Eye, center ? *center : g_World.Translation());
        draw.Count = count;
        draw.First = first;
        draw.BaseVertex = base;
        draw.Instances = instances;
        draw.FirstInstance = firstInstance;
        draw.World = g_World;
        draw.Material = g_Current;
        context->PSGetConstantBuffers(4, 1, draw.OriginalMaterial.GetAddressOf());
        context->IAGetInputLayout(draw.Layout.GetAddressOf());
        context->VSGetShader(draw.VS.GetAddressOf(), nullptr, nullptr);
        context->PSGetShader(draw.PS.GetAddressOf(), nullptr, nullptr);
        ID3D11Buffer* vertices[2]{};
        context->IAGetVertexBuffers(0, 2, vertices, draw.Strides.data(), draw.Offsets.data());
        for (size_t i = 0; i < draw.Vertices.size(); ++i) draw.Vertices[i].Attach(vertices[i]);
        context->IAGetIndexBuffer(draw.Indices.GetAddressOf(), &draw.IndexFormat, &draw.IndexOffset);
        ID3D11ShaderResourceView* maps[11]{};
        context->PSGetShaderResources(0, 11, maps);
        for (size_t i = 0; i < draw.Maps.size(); ++i) draw.Maps[i].Attach(maps[i]);
        return true;
    }

    bool PrepareBackground(ID3D11Texture2D* hdr)
    {
        if (!hdr) return false;
        if (!g_BackgroundView)
        {
            D3D11_TEXTURE2D_DESC desc{};
            hdr->GetDesc(&desc);
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            auto* device = Renderer::GetDevice();
            if (FAILED(device->CreateTexture2D(&desc, nullptr, g_Background.ReleaseAndGetAddressOf())) ||
                FAILED(device->CreateShaderResourceView(g_Background.Get(), nullptr, g_BackgroundView.GetAddressOf())))
                return false;
        }
        return true;
    }

    bool PrepareScreenTarget(ID3D11Texture2D* hdr, unsigned divisor, DXGI_FORMAT format,
        ComPtr<ID3D11RenderTargetView>& target, ComPtr<ID3D11ShaderResourceView>& view)
    {
        if (!hdr) return false;
        if (!view)
        {
            D3D11_TEXTURE2D_DESC desc{};
            hdr->GetDesc(&desc);
            desc.Width = (std::max)(1u, desc.Width / divisor);
            desc.Height = (std::max)(1u, desc.Height / divisor);
            desc.Format = format;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            ComPtr<ID3D11Texture2D> texture;
            auto* device = Renderer::GetDevice();
            if (FAILED(device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf())) ||
                FAILED(device->CreateRenderTargetView(texture.Get(), nullptr, target.ReleaseAndGetAddressOf())) ||
                FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, view.GetAddressOf())))
                return false;
        }
        return true;
    }
}

bool PbrRender::Initialize()
{
    return Renderer::CreateConstantBuffer(sizeof(MaterialConstants), g_MaterialBuffer.GetAddressOf()) &&
        Renderer::CreateConstantBuffer(sizeof(PbrTuning::SceneValues), g_SceneBuffer.GetAddressOf()) &&
        Renderer::CreateConstantBuffer(sizeof(ScreenConstants), g_ScreenBuffer.GetAddressOf());
}

void PbrRender::Shutdown()
{
    g_MaterialBound = false;
    g_MaterialBuffer.Reset();
    g_SceneBuffer.Reset();
    g_ScreenBuffer.Reset();
    g_AlphaShadow.Reset();
    g_ScreenEffectShader.Reset();
    g_ShadowAlphaBound = false;
    g_SkipShadow = false;
    PbrEnvironment::Shutdown();
    Resize();
    g_Transparent.clear();
}

void PbrRender::BeginFrame(bool world, ID3D11Texture2D* hdr)
{
    PbrTuning::BeginFrame(world);
    ResetShadowMaterial();
    ClearMaterial();
    g_Transparent.clear();
    g_CollectTransparents = world;
    auto scene = PbrTuning::Scene();
    scene.Options.y = static_cast<float>(PbrTuning::DiagnosticView());
    scene.Options.z = PbrTuning::FixedComparison() ? 1.0f : 0.0f;
    if (!world || scene.Options.x < .5f) scene = {};
    const int environment = scene.Options.z < .5f && scene.Options.y < .5f && scene.Environment.y > 0 ?
        static_cast<int>(scene.Environment.x + .5f) : 0;
    if (PbrEnvironment::Bind(environment)) scene.Environment.w = 5;
    else scene.Environment = {};
    const bool effectsAllowed = scene.Options.z < .5f && scene.Options.y < .5f;
    const bool ssr = effectsAllowed && scene.Reflections.x >= .5f && scene.Reflections.y > 0;
    g_ScreenEffects = ssr && PrepareScreenTarget(hdr, 2, DXGI_FORMAT_R16G16B16A16_FLOAT,
        g_ScreenEffectTarget, g_ScreenEffectView);
    if (g_ScreenEffects && !g_ScreenEffectShader)
        g_ScreenEffects = SUCCEEDED(Renderer::CreatePixelShader(g_ScreenEffectShader.GetAddressOf(), "Shader/pbrScreenEffectsPS.hlsl"));
    g_Reflections = g_ScreenEffects && ssr && PrepareScreenTarget(hdr, 1, DXGI_FORMAT_R8G8B8A8_UNORM,
        g_SurfaceTarget, g_SurfaceView);
    if (!g_Reflections) scene.Reflections = {};
    EncodeLinearColor(scene.PointColor);
    EncodeLinearColor(scene.SpotColor);
    EncodeLinearColor(scene.FogColor);
    auto* context = Renderer::GetDeviceContext();
    context->UpdateSubresource(g_SceneBuffer.Get(), 0, nullptr, &scene, 0, 0);
    context->PSSetConstantBuffers(12, 1, g_SceneBuffer.GetAddressOf());
    if (!world)
    {
        ID3D11ShaderResourceView* emptyMaps[8]{};
        context->PSSetShaderResources(3, 8, emptyMaps);
    }
}

bool PbrRender::BindMaterial(const PbrTuning::MaterialSource* source, const MATERIAL& original)
{
    if (Renderer::IsShadowPass())
    {
        ResetShadowMaterial();
        if (!source || !PbrTuning::HasAlphaOverrides()) return false;
        const auto material = PbrTuning::Resolve(*source);
        if (!material.Overridden || material.Values.Modes.y < .5f) return false;
        if (material.Values.Modes.y > 1.5f)
        {
            g_SkipShadow = true;
            return false;
        }
        if (!g_AlphaShadow && FAILED(Renderer::CreatePixelShader(g_AlphaShadow.GetAddressOf(), "Shader/pbrShadowAlphaPS.hlsl")))
            return false;
        const unsigned flags = original.TextureEnable ? (source->AvailableMaps & 1u) : 0u;
        const MaterialConstants data{material.Values, {1.0f, static_cast<float>(flags), 0, 0}};
        auto* context = Renderer::GetDeviceContext();
        context->UpdateSubresource(g_MaterialBuffer.Get(), 0, nullptr, &data, 0, 0);
        context->PSSetConstantBuffers(11, 1, g_MaterialBuffer.GetAddressOf());
        context->PSSetShader(g_AlphaShadow.Get(), nullptr, 0);
        g_ShadowAlphaBound = true;
        return false;
    }
    if (source)
    {
        const auto selected = PbrTuning::Resolve(*source);
        if (selected.Overridden)
        {
            const auto flags = original.TextureEnable ? source->AvailableMaps : source->AvailableMaps & ~1u;
            const auto& v = selected.Values;
            const bool specialized = v.Coat.x > 0 || std::abs(v.Coat.w) > .001f || v.Lobes.z > 0 || v.Lobes.w > 0 ||
                v.Film.x > 0 || v.Sheen.x > 0 || v.Sheen.y > 0 || v.Sheen.z > 0 || v.Modes.x > .5f ||
                v.DiffuseTransmission.w > 0;
            const bool tangentSpace = std::abs(v.Coat.w) > .001f ||
                ((flags & 2u) != 0 && v.Maps.y > .5f && v.Shape.w > 0) ||
                ((flags & 128u) != 0 && v.OtherMaps.z > .5f && v.Coat.x > 0) ||
                ((flags & 256u) != 0 && v.OtherMaps.w > .5f && PbrTuning::Scene().Environment.x > .5f);
            auto gpu = v;
            EncodeLinearColor(gpu.BaseColor);
            EncodeLinearColor(gpu.Emissive);
            EncodeLinearColor(gpu.SpecTint);
            EncodeLinearColor(gpu.Sheen);
            EncodeLinearColor(gpu.DiffuseTransmission);
            EncodeLinearColor(gpu.Subsurface);
            g_Current = {gpu, {1.0f, static_cast<float>(flags), specialized ? 1.0f : 0.0f, tangentSpace ? 1.0f : 0.0f}};
            auto* context = Renderer::GetDeviceContext();
            context->UpdateSubresource(g_MaterialBuffer.Get(), 0, nullptr, &g_Current, 0, 0);
            if (!original.TextureEnable)
            {
                ID3D11ShaderResourceView* emptyBase = nullptr;
                context->PSSetShaderResources(0, 1, &emptyBase);
            }
            if (!g_MaterialBound)
                context->PSSetConstantBuffers(11, 1, g_MaterialBuffer.GetAddressOf());
            g_MaterialBound = true;
            return true;
        }
    }
    ClearMaterial();
    return false;
}

void PbrRender::ClearMaterial()
{
    if (!g_MaterialBound) return;
    ID3D11Buffer* empty = nullptr;
    Renderer::GetDeviceContext()->PSSetConstantBuffers(11, 1, &empty);
    g_MaterialBound = false;
}

void PbrRender::ResetShadowMaterial()
{
    g_SkipShadow = false;
    if (!g_ShadowAlphaBound) return;
    auto* context = Renderer::GetDeviceContext();
    context->PSSetShader(nullptr, nullptr, 0);
    ID3D11Buffer* empty = nullptr;
    context->PSSetConstantBuffers(11, 1, &empty);
    g_ShadowAlphaBound = false;
}

bool PbrRender::UsesAlphaTestOrBlend(const PbrTuning::MaterialSource& source)
{
    const auto material = PbrTuning::Resolve(source);
    return material.Overridden && material.Values.Modes.y > .5f;
}

bool PbrRender::IsBlendedMaterial()
{
    return g_MaterialBound && g_Current.Values.Modes.y > 1.5f;
}

void PbrRender::SetWorld(const Matrix& world) { g_World = world; }
void PbrRender::SetView(const Matrix& view, const Vector3& eye) { g_View = view; g_Eye = eye; }
void PbrRender::SetProjection(const Matrix& projection) { g_Projection = projection; }

void PbrRender::Resize()
{
    g_BackgroundView.Reset();
    g_Background.Reset();
    g_SurfaceTarget.Reset();
    g_SurfaceView.Reset();
    g_ScreenEffectTarget.Reset();
    g_ScreenEffectView.Reset();
    g_Reflections = false;
    g_ScreenEffects = false;
}

ID3D11RenderTargetView* PbrRender::SurfaceTarget() { return g_Reflections ? g_SurfaceTarget.Get() : nullptr; }
ID3D11ShaderResourceView* PbrRender::SurfaceData() { return g_Reflections ? g_SurfaceView.Get() : nullptr; }

ID3D11ShaderResourceView* PbrRender::ApplyScreenEffects(ID3D11ShaderResourceView* hdr, ID3D11ShaderResourceView* depth,
    const D3D11_VIEWPORT& viewport)
{
    if (!g_ScreenEffects) return nullptr;
    auto* context = Renderer::GetDeviceContext();
    const D3D11_VIEWPORT half{viewport.TopLeftX * .5f, viewport.TopLeftY * .5f,
        std::floor(viewport.Width * .5f), std::floor(viewport.Height * .5f), 0, 1};
    context->RSSetViewports(1, &half);
    context->OMSetRenderTargets(1, g_ScreenEffectTarget.GetAddressOf(), nullptr);
    BindScreenConstants(viewport, false);
    ID3D11ShaderResourceView* views[]{depth, SurfaceData()};
    context->PSSetShaderResources(0, 1, &hdr);
    context->PSSetShaderResources(14, 2, views);
    context->PSSetShader(g_ScreenEffectShader.Get(), nullptr, 0);
    context->Draw(3, 0);
    ID3D11ShaderResourceView* empty[2]{};
    context->PSSetShaderResources(0, 1, empty);
    context->PSSetShaderResources(14, 2, empty);
    return g_ScreenEffectView.Get();
}

void PbrRender::BindScreenConstants(const D3D11_VIEWPORT& vp, bool refraction)
{
    const Matrix viewProjection = g_View * g_Projection;
    const ScreenConstants data{viewProjection.Transpose(), viewProjection.Invert().Transpose(), g_View.Transpose(),
        {g_Eye.x, g_Eye.y, g_Eye.z, 0}, {vp.TopLeftX, vp.TopLeftY, vp.Width, vp.Height},
        {refraction ? 1.0f : 0.0f, 0, 0, 0}};
    auto* context = Renderer::GetDeviceContext();
    context->UpdateSubresource(g_ScreenBuffer.Get(), 0, nullptr, &data, 0, 0);
    context->PSSetConstantBuffers(13, 1, g_ScreenBuffer.GetAddressOf());
}

void PbrRender::DrawIndexed(unsigned count, unsigned first, int baseVertex, const Vector3* center)
{
    if (Renderer::IsShadowPass() && g_SkipShadow) return;
    if (Queue(count, first, baseVertex, 0, 0, center)) return;
    Renderer::GetDeviceContext()->DrawIndexed(count, first, baseVertex);
    Renderer::NotifyDrawCall();
}

void PbrRender::DrawIndexedInstanced(unsigned count, unsigned instances, unsigned firstInstance, const Vector3* center)
{
    if (Renderer::IsShadowPass() && g_SkipShadow) return;
    if (Queue(count, 0, 0, instances, firstInstance, center)) return;
    Renderer::GetDeviceContext()->DrawIndexedInstanced(count, instances, 0, 0, firstInstance);
    Renderer::NotifyDrawCall();
}

void PbrRender::DrawTransparents(ID3D11Texture2D* hdr, ID3D11RenderTargetView* target, ID3D11DepthStencilView* depth,
    ID3D11ShaderResourceView* depthResource, const D3D11_VIEWPORT& viewport)
{
    g_CollectTransparents = false;
    if (g_Transparent.empty()) return;
    auto* context = Renderer::GetDeviceContext();
    const bool samplesBackground = std::any_of(g_Transparent.begin(), g_Transparent.end(), [](const auto& draw)
    {
        return draw.Material.Values.Modes.x < .5f && draw.Material.Values.Transmission.x > 0;
    });
    const bool refraction = samplesBackground && depthResource && PrepareBackground(hdr);
    if (refraction)
    {
        context->OMSetRenderTargets(0, nullptr, nullptr);
        context->CopyResource(g_Background.Get(), hdr);
        ID3D11ShaderResourceView* backgroundViews[]{g_BackgroundView.Get(), depthResource};
        context->PSSetShaderResources(13, 2, backgroundViews);
    }
    context->OMSetRenderTargets(1, &target, depth);
    BindScreenConstants(viewport, refraction);

    ComPtr<ID3D11BlendState> previousBlend;
    ComPtr<ID3D11DepthStencilState> previousDepth;
    float blendFactor[4]{};
    UINT blendMask = 0, stencil = 0;
    context->OMGetBlendState(previousBlend.GetAddressOf(), blendFactor, &blendMask);
    context->OMGetDepthStencilState(previousDepth.GetAddressOf(), &stencil);
    const Matrix previousWorld = g_World;
    Renderer::SetDepthEnable(false);
    Renderer::SetBlendState(BS_ALPHABLEND);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->PSSetConstantBuffers(11, 1, g_MaterialBuffer.GetAddressOf());
    g_MaterialBound = true;
    std::sort(g_Transparent.begin(), g_Transparent.end(), [](const auto& left, const auto& right)
    {
        if (left.DistanceSquared != right.DistanceSquared) return left.DistanceSquared > right.DistanceSquared;
        return left.Order < right.Order;
    });
    for (auto& draw : g_Transparent)
    {
        Renderer::SetWorldMatrix(&draw.World);
        context->UpdateSubresource(g_MaterialBuffer.Get(), 0, nullptr, &draw.Material, 0, 0);
        context->VSSetConstantBuffers(4, 1, draw.OriginalMaterial.GetAddressOf());
        context->PSSetConstantBuffers(4, 1, draw.OriginalMaterial.GetAddressOf());
        context->IASetInputLayout(draw.Layout.Get());
        context->VSSetShader(draw.VS.Get(), nullptr, 0);
        context->PSSetShader(draw.PS.Get(), nullptr, 0);
        ID3D11Buffer* vertices[]{draw.Vertices[0].Get(), draw.Vertices[1].Get()};
        context->IASetVertexBuffers(0, 2, vertices, draw.Strides.data(), draw.Offsets.data());
        context->IASetIndexBuffer(draw.Indices.Get(), draw.IndexFormat, draw.IndexOffset);
        ID3D11ShaderResourceView* maps[11]{};
        for (size_t i = 0; i < draw.Maps.size(); ++i) maps[i] = draw.Maps[i].Get();
        context->PSSetShaderResources(0, 11, maps);
        if (draw.Instances)
            context->DrawIndexedInstanced(draw.Count, draw.Instances, 0, 0, draw.FirstInstance);
        else
            context->DrawIndexed(draw.Count, draw.First, draw.BaseVertex);
    }
    g_Transparent.clear();
    ClearMaterial();
    Matrix world = previousWorld;
    Renderer::SetWorldMatrix(&world);
    ID3D11ShaderResourceView* empty[2]{};
    context->PSSetShaderResources(13, 2, empty);
    ID3D11ShaderResourceView* emptyMaps[8]{};
    context->PSSetShaderResources(3, 8, emptyMaps);
    if (refraction) BindScreenConstants(viewport, false);
    context->OMSetBlendState(previousBlend.Get(), blendFactor, blendMask);
    context->OMSetDepthStencilState(previousDepth.Get(), stencil);
}
