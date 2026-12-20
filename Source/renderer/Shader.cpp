#include	"Shader.h"
#include	"Renderer.h"
#include <stdexcept>
#include <utility>

//=======================================
//Shader作成
//=======================================
void Shader::Create(std::string vs, std::string ps)
{
	// 頂点データの定義
	D3D11_INPUT_ELEMENT_DESC layout[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,		0,	D3D11_APPEND_ALIGNED_ELEMENT,	D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,		0,	D3D11_APPEND_ALIGNED_ELEMENT,	D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT,	0,	D3D11_APPEND_ALIGNED_ELEMENT,	D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,			0,	D3D11_APPEND_ALIGNED_ELEMENT,   D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};

	unsigned int numElements = ARRAYSIZE(layout);
	ComPtr<ID3D11VertexShader> vertexShader;
	ComPtr<ID3D11InputLayout> vertexLayout;
	ComPtr<ID3D11PixelShader> pixelShader;

	// 頂点シェーダーオブジェクトを生成、同時に頂点レイアウトも生成
	HRESULT hr = Renderer::CreateVertexShader(
		vertexShader.GetAddressOf(),
		vertexLayout.GetAddressOf(),
		layout,
		numElements,
		vs.c_str()
		);
	if (FAILED(hr)) {
		throw std::runtime_error("CreateVertexShader failed: " + vs);
	}

	// ピクセルシェーダーを生成

	hr = Renderer::CreatePixelShader(			// ピクセルシェーダーオブジェクトを生成
		pixelShader.GetAddressOf(),
		ps.c_str()
		);
	if (FAILED(hr)) {
		throw std::runtime_error("CreatePixelShader failed: " + ps);
	}

	m_pVertexShader = std::move(vertexShader);
	m_pVertexLayout = std::move(vertexLayout);
	m_pPixelShader = std::move(pixelShader);
}

//=======================================
//GPUにデータを送る
//=======================================
void Shader::SetGPU()
{
	if (Renderer::IsShadowPass())
	{
		Renderer::SetShadowDepthShader();
		return;
	}

	ID3D11DeviceContext* devicecontext = Renderer::GetDeviceContext();

	devicecontext->VSSetShader(m_pVertexShader.Get(), nullptr, 0);		// 頂点シェーダーをセット
	devicecontext->PSSetShader(m_pPixelShader.Get(), nullptr, 0);		// ピクセルシェーダーをセット
	devicecontext->IASetInputLayout(m_pVertexLayout.Get());				// 頂点レイアウトセット
}

