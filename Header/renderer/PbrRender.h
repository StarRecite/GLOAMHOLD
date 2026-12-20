#pragma once

#include "PbrTuning.h"
#include <d3d11.h>

namespace PbrRender
{
    bool Initialize();
    void Shutdown();
    void BeginFrame(bool world, ID3D11Texture2D* hdr);
    bool BindMaterial(const PbrTuning::MaterialSource* source, const MATERIAL& original);
    void ClearMaterial();
    void ResetShadowMaterial();
    bool UsesAlphaTestOrBlend(const PbrTuning::MaterialSource& source);
    bool IsBlendedMaterial();
    void SetWorld(const DirectX::SimpleMath::Matrix& world);
    void SetView(const DirectX::SimpleMath::Matrix& view, const DirectX::SimpleMath::Vector3& eye);
    void SetProjection(const DirectX::SimpleMath::Matrix& projection);
    void Resize();
    void BindScreenConstants(const D3D11_VIEWPORT& viewport, bool refraction);
    ID3D11RenderTargetView* SurfaceTarget();
    ID3D11ShaderResourceView* SurfaceData();
    ID3D11ShaderResourceView* ApplyScreenEffects(ID3D11ShaderResourceView* hdr, ID3D11ShaderResourceView* depth,
        const D3D11_VIEWPORT& viewport);
    void DrawIndexed(unsigned count, unsigned first, int baseVertex = 0,
        const DirectX::SimpleMath::Vector3* sortCenter = nullptr);
    void DrawIndexedInstanced(unsigned count, unsigned instances, unsigned firstInstance,
        const DirectX::SimpleMath::Vector3* sortCenter = nullptr);
    void DrawTransparents(ID3D11Texture2D* hdr, ID3D11RenderTargetView* target, ID3D11DepthStencilView* depth,
        ID3D11ShaderResourceView* depthResource, const D3D11_VIEWPORT& viewport);
}
