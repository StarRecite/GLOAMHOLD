#include "PbrEnvironment.h"
#include "Renderer.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <wrl/client.h>

namespace
{
    using namespace DirectX::SimpleMath;
    using Microsoft::WRL::ComPtr;
    constexpr unsigned ReflectionEdge = 32;
    constexpr unsigned ReflectionMips = 6;
    constexpr unsigned DiffuseEdge = 8;
    constexpr unsigned Samples = 64;

    struct Environment
    {
        ComPtr<ID3D11ShaderResourceView> Diffuse;
        ComPtr<ID3D11ShaderResourceView> Reflection;
        bool Attempted = false;
    };

    std::array<Environment, 2> g_Environments;
    ComPtr<ID3D11ShaderResourceView> g_BrdfLut;
    bool g_Failed = false;
    int g_Bound = 0;

    float RadicalInverse(uint32_t bits)
    {
        bits = (bits << 16u) | (bits >> 16u);
        bits = ((bits & 0x00ff00ffu) << 8u) | ((bits & 0xff00ff00u) >> 8u);
        bits = ((bits & 0x0f0f0f0fu) << 4u) | ((bits & 0xf0f0f0f0u) >> 4u);
        bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xccccccccu) >> 2u);
        bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xaaaaaaaau) >> 1u);
        return static_cast<float>(bits) * 2.3283064365386963e-10f;
    }

    Vector3 CubeDirection(unsigned face, float u, float v)
    {
        const Vector3 faces[]{ {1, -v, -u}, {-1, -v, u}, {u, 1, v},
            {u, -1, -v}, {u, -v, 1}, {-u, -v, -1} };
        Vector3 direction = faces[face];
        direction.Normalize();
        return direction;
    }

    Vector3 Radiance(const Vector3& direction, int preset)
    {
        const Vector3 panelA(-.424264f, .707107f, -.565685f);
        const Vector3 panelB(.771517f, .154303f, .617213f);
        const float a = (std::max)(direction.Dot(panelA), 0.0f);
        const float b = (std::max)(direction.Dot(panelB), 0.0f);
        const float sky = .5f * (1.0f + direction.y);
        if (preset == 1)
            return Vector3(.025f, .03f, .045f) + Vector3(.13f, .15f, .19f) * sky +
                Vector3(3.5f, 3.3f, 3.0f) * std::pow(a, 40.0f) + Vector3(1.0f, 1.4f, 2.0f) * std::pow(b, 24.0f);
        return Vector3(.018f, .013f, .01f) + Vector3(.06f, .075f, .12f) * sky +
            Vector3(5.0f, 1.55f, .32f) * std::pow(a, 65.0f) + Vector3(.22f, .50f, 1.2f) * std::pow(b, 18.0f);
    }

    Vector3 Convolve(const Vector3& n, float roughness, bool diffuse, int preset)
    {
        if (!diffuse && roughness == 0) return Radiance(n, preset);
        const Vector3 up = std::abs(n.z) < .995f ? Vector3::UnitZ : Vector3::Up;
        Vector3 t = up.Cross(n);
        t.Normalize();
        const Vector3 b = n.Cross(t);
        const float alpha = roughness * roughness;
        Vector3 total = Vector3::Zero;
        float weights = 0;
        for (unsigned i = 0; i < Samples; ++i)
        {
            const float phi = DirectX::XM_2PI * (static_cast<float>(i) + .5f) / Samples;
            const float sample = RadicalInverse(i);
            const float cosTheta = diffuse ? std::sqrt(1 - sample) :
                std::sqrt((1 - sample) / (1 + (alpha * alpha - 1) * sample));
            const float sinTheta = std::sqrt((std::max)(0.0f, 1 - cosTheta * cosTheta));
            const Vector3 h = t * (std::cos(phi) * sinTheta) + b * (std::sin(phi) * sinTheta) + n * cosTheta;
            const Vector3 l = diffuse ? h : (2 * cosTheta) * h - n;
            const float weight = diffuse ? 1.0f : (std::max)(n.Dot(l), 0.0f);
            total += Radiance(l, preset) * weight;
            weights += weight;
        }
        return total / (std::max)(weights, .01f);
    }

    ComPtr<ID3D11ShaderResourceView> Cube(unsigned edge, unsigned mipCount, bool diffuse, int preset)
    {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = edge;
        desc.MipLevels = mipCount;
        desc.ArraySize = 6;
        desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
        constexpr size_t maxSubresources = 6 * ReflectionMips;
        std::array<std::vector<Vector4>, maxSubresources> texels;
        std::array<D3D11_SUBRESOURCE_DATA, maxSubresources> resources{};
        for (unsigned face = 0; face < 6; ++face)
            for (unsigned mip = 0; mip < mipCount; ++mip)
            {
                const unsigned index = D3D11CalcSubresource(mip, face, mipCount);
                const unsigned width = edge >> mip;
                const float roughness = mipCount > 1 ? static_cast<float>(mip) / (mipCount - 1) : 1.0f;
                auto& data = texels[index];
                data.reserve(width * width);
                for (unsigned y = 0; y < width; ++y)
                    for (unsigned x = 0; x < width; ++x)
                    {
                        const auto direction = CubeDirection(face, (x + .5f) * 2 / width - 1, (y + .5f) * 2 / width - 1);
                        const auto color = Convolve(direction, roughness, diffuse, preset);
                        data.emplace_back(color.x, color.y, color.z, 1.0f);
                    }
                resources[index].pSysMem = data.data();
                resources[index].SysMemPitch = width * sizeof(Vector4);
            }
        auto* device = Renderer::GetDevice();
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(device->CreateTexture2D(&desc, resources.data(), texture.GetAddressOf()))) return {};
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = desc.Format;
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
        view.TextureCube.MipLevels = mipCount;
        ComPtr<ID3D11ShaderResourceView> result;
        device->CreateShaderResourceView(texture.Get(), &view, result.GetAddressOf());
        return result;
    }

    ComPtr<ID3D11ShaderResourceView> BrdfLut()
    {
        constexpr unsigned edge = 64;
        std::array<Vector2, edge * edge> values{};
        for (unsigned y = 0; y < edge; ++y)
            for (unsigned x = 0; x < edge; ++x)
            {
                const float roughness = (y + .5f) / edge;
                const float alpha = roughness * roughness;
                const float a2 = alpha * alpha;
                const float noV = (x + .5f) / edge;
                const Vector3 v(std::sqrt(1.0f - noV * noV), 0, noV);
                float scale = 0, bias = 0;
                for (unsigned i = 0; i < Samples; ++i)
                {
                    const float phi = DirectX::XM_2PI * (i + .5f) / Samples;
                    const float sample = RadicalInverse(i);
                    const float cosTheta = std::sqrt((1.0f - sample) /
                        (1.0f + (a2 - 1.0f) * sample));
                    const float sinTheta = std::sqrt((std::max)(0.0f, 1.0f - cosTheta * cosTheta));
                    const Vector3 h(std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta);
                    const float voH = (std::max)(v.Dot(h), 0.0f);
                    const Vector3 l = 2.0f * voH * h - v;
                    const float noL = l.z;
                    if (noL <= 0) continue;
                    const float noH = h.z;
                    const auto smith = [a2](float cosine)
                    {
                        return 2.0f * cosine /
                            (cosine + std::sqrt(a2 + (1.0f - a2) * cosine * cosine));
                    };
                    const float visibility = smith(noL) * smith(noV) * voH /
                        (std::max)(noH * noV, 1e-5f);
                    const float fresnel = std::pow(1.0f - voH, 5.0f);
                    scale += (1.0f - fresnel) * visibility;
                    bias += fresnel * visibility;
                }
                values[y * edge + x] = Vector2(scale / Samples, bias / Samples);
            }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = desc.Height = edge;
        desc.MipLevels = desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R32G32_FLOAT;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{};
        data.pSysMem = values.data();
        data.SysMemPitch = edge * sizeof(Vector2);
        ComPtr<ID3D11Texture2D> texture;
        auto* device = Renderer::GetDevice();
        if (FAILED(device->CreateTexture2D(&desc, &data, texture.GetAddressOf()))) return {};
        ComPtr<ID3D11ShaderResourceView> view;
        device->CreateShaderResourceView(texture.Get(), nullptr, view.GetAddressOf());
        return view;
    }
}

bool PbrEnvironment::Bind(int preset)
{
    if (preset <= 0 || preset > static_cast<int>(g_Environments.size()))
    {
        if (g_Bound)
        {
            ID3D11ShaderResourceView* empty[2]{};
            Renderer::GetDeviceContext()->PSSetShaderResources(11, 2, empty);
            ID3D11ShaderResourceView* emptyLut = nullptr;
            Renderer::GetDeviceContext()->PSSetShaderResources(17, 1, &emptyLut);
            g_Bound = 0;
        }
        return false;
    }
    auto& environment = g_Environments[preset - 1];
    if (!environment.Attempted)
    {
        environment.Attempted = true;
        environment.Diffuse = Cube(DiffuseEdge, 1, true, preset);
        environment.Reflection = Cube(ReflectionEdge, ReflectionMips, false, preset);
    }
    if (!g_BrdfLut) g_BrdfLut = BrdfLut();
    if (!environment.Diffuse || !environment.Reflection || !g_BrdfLut)
    {
        g_Failed = true;
        Bind(0);
        return false;
    }
    g_Failed = false;
    if (g_Bound != preset)
    {
        ID3D11ShaderResourceView* views[]{environment.Diffuse.Get(), environment.Reflection.Get()};
        Renderer::GetDeviceContext()->PSSetShaderResources(11, 2, views);
        Renderer::GetDeviceContext()->PSSetShaderResources(17, 1, g_BrdfLut.GetAddressOf());
        g_Bound = preset;
    }
    return true;
}

void PbrEnvironment::Shutdown()
{
    g_Environments = {};
    g_BrdfLut.Reset();
    g_Bound = 0;
    g_Failed = false;
}

const char* PbrEnvironment::Status()
{
    return g_Failed ? "環境マップを作成できませんでした。IBLは無効です。" : "";
}
