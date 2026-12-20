#include "Texture.h"
#include "Renderer.h"
#include "StageResourceCache.h"
Texture::Texture() = default;
Texture::~Texture() = default;
bool Texture::Load(const std::string& filename,bool generateMipmaps)
{
    auto decoded = StageResourceCache::Decode(filename);
    m_width=decoded.width; m_height=decoded.height; m_bpp=decoded.channels;
	m_generateMipmaps=generateMipmaps;
    m_cpuPixels=std::move(decoded.pixels); m_srv.Reset();
    if (!StageResourceCache::PreparingCpu) Upload();
    return true;
}
bool Texture::LoadFromFemory(const unsigned char* data, int length)
{
    auto decoded = StageResourceCache::DecodeMemory(data,length);
    m_width=decoded.width; m_height=decoded.height; m_bpp=decoded.channels;
	m_generateMipmaps=false;
    m_cpuPixels=std::move(decoded.pixels); m_srv.Reset();
    if (!StageResourceCache::PreparingCpu) Upload();
    return true;
}
void Texture::Upload()
{
    if (m_srv || !m_cpuPixels) return;
    if (StageResourceCache::PreparingCpu) throw std::logic_error("GPU upload on resource worker");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=m_width; desc.Height=m_height; desc.MipLevels=m_generateMipmaps?0:1; desc.ArraySize=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1; desc.Usage=D3D11_USAGE_DEFAULT;
    desc.BindFlags=D3D11_BIND_SHADER_RESOURCE |
		(m_generateMipmaps?D3D11_BIND_RENDER_TARGET:0);
	if(m_generateMipmaps)desc.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem=m_cpuPixels.get(); data.SysMemPitch=m_width*4;
    ComPtr<ID3D11Texture2D> texture;
    auto* device=Renderer::GetDevice();
    if (FAILED(device->CreateTexture2D(&desc,m_generateMipmaps?nullptr:&data,texture.GetAddressOf())))
        throw std::runtime_error("CreateTexture2D failed");
    if (FAILED(device->CreateShaderResourceView(texture.Get(),nullptr,m_srv.GetAddressOf())))
        throw std::runtime_error("CreateShaderResourceView failed");
	if(m_generateMipmaps){
		auto* context=Renderer::GetDeviceContext();
		context->UpdateSubresource(texture.Get(),0,nullptr,m_cpuPixels.get(),m_width*4,0);
		context->GenerateMips(m_srv.Get());
	}
    m_cpuPixels.reset();
}
void Texture::SetGPU()
{
    Renderer::GetDeviceContext()->PSSetShaderResources(0,1,m_srv.GetAddressOf());
}
