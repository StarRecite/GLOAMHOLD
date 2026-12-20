#include "Renderer.h"
#include "StageResourceCache.h"
#include "development/PerformanceProfiler.h"
#include "Application.h"
#include "GameTuning.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <compare>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <utility>
#include <vector>
#include <ScreenGrab.h>
#include <wincodec.h>
#include <wrl/client.h>
#include "PbrRender.h"
#if defined(_DEBUG) || defined(CODEX_RELEASE_COMBAT_QA)
#include "../../Tools/Validation/BloodReviewCapture.h"
#endif


using namespace DirectX::SimpleMath;

namespace
{
	using Microsoft::WRL::ComPtr;
	using ShaderBytes = std::vector<unsigned char>;

	struct ModelLightingConstants
	{
		Vector4 EyeAndEnabled;
		Vector4 MaterialAdjustments;
	};
	static_assert(sizeof(ModelLightingConstants) == 32);
	Vector3 g_ModelEye{};
	bool g_WorldComposited = false;

	struct InputElementKey
	{
		std::string Semantic;
		UINT SemanticIndex;
		DXGI_FORMAT Format;
		UINT Slot;
		UINT Offset;
		D3D11_INPUT_CLASSIFICATION Classification;
		UINT StepRate;

		auto operator<=>(const InputElementKey&) const = default;
	};

	struct VertexShaderResources
	{
		ShaderBytes Bytecode;
		ComPtr<ID3D11VertexShader> Shader;
		ComPtr<ID3D11InputLayout> Layout;
	};

	struct PixelShaderResources
	{
		ShaderBytes Bytecode;
		ComPtr<ID3D11PixelShader> Shader;
	};

	using VertexShaderKey = std::pair<std::string, std::vector<InputElementKey>>;
	// リトライをまたいで再利用する。バイトコードが変われば同じファイル名でも更新する。
	std::map<VertexShaderKey, VertexShaderResources> g_VertexShaders;
	std::map<std::string, PixelShaderResources> g_PixelShaders;

	HRESULT ReadShaderBytes(const char* path, const char* profile, ShaderBytes& bytes)
	{
		void* data = nullptr;
		int size = 0;
		const HRESULT result = Renderer::CompileShader(path, "main", profile, &data, &size);
		const std::unique_ptr<unsigned char[]> memory(static_cast<unsigned char*>(data));
		if (FAILED(result)) return result;
		if (!memory || size <= 0) return E_FAIL;
		bytes.assign(memory.get(), memory.get() + size);
		return S_OK;
	}
}

//Direct3Dのバージョン
D3D_FEATURE_LEVEL Renderer::m_FeatureLevel = D3D_FEATURE_LEVEL_11_0;

// デバイス＝DirectXの各種機能を作る ※ID3D11で始まるポインタ型の変数は、解放する必要がある
ID3D11Device* Renderer::m_pDevice{};
// コンテキスト＝描画関連を司る機能
ID3D11DeviceContext* Renderer::m_pDeviceContext{};
// スワップチェイン＝ダブルバッファ機能
IDXGISwapChain* Renderer::m_pSwapChain{};
ID3D11RenderTargetView* Renderer::m_pBackBufferView{};
// レンダーターゲット＝描画先を表す機能
ID3D11RenderTargetView* Renderer::m_pRenderTargetView{};
ID3D11Texture2D* Renderer::m_pHdrTexture{};
ID3D11ShaderResourceView* Renderer::m_pHdrShaderResourceView{};
ID3D11Texture2D* Renderer::m_pBloomTexture[2]{};
ID3D11RenderTargetView* Renderer::m_pBloomRenderTargetView[2]{};
ID3D11ShaderResourceView* Renderer::m_pBloomShaderResourceView[2]{};
ID3D11VertexShader* Renderer::m_pFullscreenVertexShader{};
ID3D11PixelShader* Renderer::m_pFadePixelShader{};
ID3D11BlendState* Renderer::m_pFadeBlendState{};
ID3D11PixelShader* Renderer::m_pBloomExtractPixelShader{};
ID3D11PixelShader* Renderer::m_pBloomBlurPixelShader{};
ID3D11PixelShader* Renderer::m_pBloomCompositePixelShader{};
ID3D11Buffer* Renderer::m_pBloomBuffer{};
ID3D11SamplerState* Renderer::m_pBloomSamplerState{};
// デプスバッファ
ID3D11DepthStencilView* Renderer::m_pDepthStencilView{};
ID3D11DepthStencilView* Renderer::m_pReadOnlyDepthView{};
ID3D11ShaderResourceView* Renderer::m_pScreenDepthView{};
ID3D11RasterizerState* Renderer::m_pRasterizerState{};
ID3D11Texture2D* Renderer::m_pShadowTexture{};
ID3D11DepthStencilView* Renderer::m_pShadowDepthStencilView{};
ID3D11ShaderResourceView* Renderer::m_pShadowShaderResourceView{};
ID3D11SamplerState* Renderer::m_pShadowSamplerState{};
ID3D11RasterizerState* Renderer::m_pShadowRasterizerState{};
ID3D11Buffer* Renderer::m_pShadowBuffer{};
ID3D11VertexShader* Renderer::m_pShadowVertexShader{};
ID3D11InputLayout* Renderer::m_pShadowVertexLayout{};
D3D11_VIEWPORT Renderer::m_MainViewport{};
bool Renderer::m_IsShadowPass = false;
int Renderer::m_ShadowMapSize = 0;
int Renderer::m_ShadowDepthBias = 0;
float Renderer::m_ShadowSlopeBias = 0.0f;
int Renderer::m_ShadowDrawCalls = 0;
int Renderer::m_ShadowCasterCount = 0;
float Renderer::m_ShadowPassMilliseconds = 0.0f;
bool Renderer::m_WorldPostProcessEnabled = false;
bool Renderer::m_CombatPostActive = false;
float Renderer::m_AttackPostRemaining = 0.f, Renderer::m_AttackPostDuration = 0.f, Renderer::m_AttackPostStrength = 0.f;
float Renderer::m_ParryPostRemaining = 0.f, Renderer::m_ParryPostDuration = 0.f, Renderer::m_ParryPostStrength = 0.f;
float Renderer::m_HitPostRemaining = 0.f, Renderer::m_HitPostDuration = 0.f, Renderer::m_HitPostStrength = 0.f;
float Renderer::m_RipostePostRemaining = 0.f, Renderer::m_RipostePostDuration = 0.f, Renderer::m_RipostePostStrength = 0.f;
bool Renderer::m_DebugLayerEnabled = false;
Matrix Renderer::m_LightViewProjection = Matrix::Identity;
Matrix Renderer::m_DirectionalLightViewProjection = Matrix::Identity;
ID3D11Texture2D* Renderer::m_pTorchShadowTexture{};
ID3D11DepthStencilView* Renderer::m_pTorchShadowDepthStencilView[Renderer::MaxTorchShadowMaps]{};
ID3D11ShaderResourceView* Renderer::m_pTorchShadowShaderResourceView{};
Matrix Renderer::m_TorchLightViewProjection[Renderer::MaxTorchShadowMaps]{ Matrix::Identity, Matrix::Identity, Matrix::Identity };
Vector4 Renderer::m_TorchShadowParameters[Renderer::MaxTorchShadowMaps]{};
int Renderer::m_TorchShadowCount = 0;
SHADOW_CONSTANTS Renderer::m_ShadowConstants{};

namespace
{
	std::chrono::steady_clock::time_point g_ShadowPassBegin;
}

ID3D11Buffer* Renderer::m_pWorldBuffer{}; // ワールド行列
ID3D11Buffer* Renderer::m_pViewBuffer{}; // ビュー行列
ID3D11Buffer* Renderer::m_pModelLightingBuffer{};
ID3D11Buffer* Renderer::m_pProjectionBuffer{}; // プロジェクション行列

ID3D11Buffer* Renderer::m_pPointLightBuffer{};
ID3D11Buffer* Renderer::m_pPlayerFillBuffer{};
ID3D11Buffer* Renderer::m_pLightBuffer{};//ライト設定(平行光源)
ID3D11Buffer* Renderer::m_pMaterialBuffer{};	//マテリアル設定
ID3D11Buffer* Renderer::m_pTextureBuffer;

// デプスステンシルステート
ID3D11DepthStencilState* Renderer::m_pDepthStateEnable{};
ID3D11DepthStencilState* Renderer::m_pDepthStateDisable{};

ID3D11BlendState* Renderer::m_pBlendState[MAX_BLENDSTATE]; // ブレンドステート配列
ID3D11BlendState* Renderer::m_pBlendStateATC{}; // 特定のアルファテストとカバレッジ（ATC）用のブレンドステート
Color Renderer::m_ClearColor = Color(0.015f, 0.012f, 0.016f, 1.0f);
bool Renderer::m_BlackWorldBackground = false;



//--------------------------------------------------------------------------------------
//初期化処理
//--------------------------------------------------------------------------------------
HRESULT Renderer::Init()
{
	HRESULT hr = S_OK;

	// デバイス、スワップチェーン作成
	DXGI_SWAP_CHAIN_DESC swapChainDesc{};
	swapChainDesc.BufferCount = 1; // バックバッファの数を1に設定（ダブルバッファリング）
	swapChainDesc.BufferDesc.Width = Application::GetWidth(); // バッファの幅をウィンドウサイズに合わせる
	swapChainDesc.BufferDesc.Height = Application::GetHeight(); // バッファの高さをウィンドウサイズに合わせる
	swapChainDesc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // バッファのピクセルフォーマットを設定
	swapChainDesc.BufferDesc.RefreshRate.Numerator = 60; // リフレッシュレートを設定（Hz）
	swapChainDesc.BufferDesc.RefreshRate.Denominator = 1;
	swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; // バッファの使用用途を設定
	swapChainDesc.OutputWindow = Application::GetWindow(); // スワップチェーンのターゲットウィンドウを設定
	swapChainDesc.SampleDesc.Count = 1; // マルチサンプリングの設定（アンチエイリアスのサンプル数とクオリティ）
	swapChainDesc.SampleDesc.Quality = 0; //同上
	swapChainDesc.Windowed = TRUE; // ウィンドウモード（フルスクリーンではなく、ウィンドウモードで実行）

	if (!IsWindow(swapChainDesc.OutputWindow))
		return HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);

	// 成功した組だけをRendererに渡し、失敗した試行の出力はその場で解放する。
	const auto createDevice = [&swapChainDesc](UINT flags) -> HRESULT
	{
		Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain;
		Microsoft::WRL::ComPtr<ID3D11Device> device;
		Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
		D3D_FEATURE_LEVEL featureLevel{};
		const HRESULT result = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE,
			nullptr, flags, nullptr, 0, D3D11_SDK_VERSION, &swapChainDesc,
			swapChain.GetAddressOf(), device.GetAddressOf(), &featureLevel, context.GetAddressOf());
		if (FAILED(result)) return result;
		if (!swapChain || !device || !context) return E_UNEXPECTED;

		m_pSwapChain = swapChain.Detach();
		m_pDevice = device.Detach();
		m_pDeviceContext = context.Detach();
		m_FeatureLevel = featureLevel;
		return result;
	};

	UINT deviceFlags = 0;
#if defined(_DEBUG)
	deviceFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
	hr = createDevice(deviceFlags);
#if defined(_DEBUG)
	if (hr == DXGI_ERROR_SDK_COMPONENT_MISSING)
	{
		deviceFlags &= ~D3D11_CREATE_DEVICE_DEBUG;
		hr = createDevice(deviceFlags);
	}
#endif
	if (FAILED(hr) && IsWindow(swapChainDesc.OutputWindow))
	{
		std::cerr << "[Renderer] D3D11 device creation failed (0x" << std::hex
			<< static_cast<unsigned long>(hr) << std::dec << "), retrying once\n";
		hr = createDevice(deviceFlags);
	}
#if defined(_DEBUG)
	m_DebugLayerEnabled = SUCCEEDED(hr) && (deviceFlags & D3D11_CREATE_DEVICE_DEBUG) != 0;
#endif
	if (FAILED(hr)) return hr;

	// Application owns F11/Alt+Enter borderless switching. DXGI must not also
	// start its automatic exclusive fullscreen path for the same shortcut.
	IDXGIFactory* swapChainFactory = nullptr;
	if (SUCCEEDED(m_pSwapChain->GetParent(__uuidof(IDXGIFactory),
		reinterpret_cast<void**>(&swapChainFactory))))
	{
		swapChainFactory->MakeWindowAssociation(Application::GetWindow(),
			DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
		swapChainFactory->Release();
	}

	// レンダーターゲットビュー・デプスステンシルバッファ・デプスステンシルビュー作成
	hr = CreateRenderAndDepthResources();
	if (FAILED(hr)) return hr;

	// ビューポート設定
	m_MainViewport.Width = (FLOAT)Application::GetWidth();
	m_MainViewport.Height = (FLOAT)Application::GetHeight();
	m_MainViewport.MinDepth = 0.0f;
	m_MainViewport.MaxDepth = 1.0f;
	m_MainViewport.TopLeftX = 0;
	m_MainViewport.TopLeftY = 0;
	m_pDeviceContext->RSSetViewports(1, &m_MainViewport);


	// ラスタライザステート設定
	D3D11_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.FillMode = D3D11_FILL_SOLID; //ソリッド
	//rasterizerDesc.FillMode = D3D11_FILL_WIREFRAME; //ワイヤーフレーム
	rasterizerDesc.CullMode = D3D11_CULL_BACK; //ポリゴン裏をカリング
	//rasterizerDesc.CullMode = D3D11_CULL_FRONT; //ポリゴン表をカリング
	//rasterizerDesc.CullMode = D3D11_CULL_NONE; //カリングしない(裏も表も表示される)
	rasterizerDesc.DepthClipEnable = TRUE;
	rasterizerDesc.MultisampleEnable = FALSE;
	hr = m_pDevice->CreateRasterizerState(&rasterizerDesc, &m_pRasterizerState);
	if (FAILED(hr)) return hr;
	m_pDeviceContext->RSSetState(m_pRasterizerState);

	// ブレンド ステート生成
	D3D11_BLEND_DESC BlendDesc{};
	BlendDesc.AlphaToCoverageEnable = FALSE;                     // アルファ・トゥ・カバレッジを無効化（透明度をカバレッジとして利用しない）
	BlendDesc.IndependentBlendEnable = TRUE;                     // 各レンダーターゲットに対して個別のブレンド設定を有効化
	BlendDesc.RenderTarget[0].BlendEnable = FALSE;               // ブレンドを無効に設定（不透明な描画）
	BlendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;  // ソース（描画するピクセル）のアルファ値を使用
	BlendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA; // デスティネーション（既存のピクセル）の逆アルファ値を使用
	BlendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;      // ソースとデスティネーションを加算する操作
	BlendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;   // ソースのアルファ値をそのまま使用
	BlendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO; // デスティネーションのアルファ値を無視
	BlendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD; // アルファ値に対して加算操作を行う
	BlendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL; // レンダーターゲットのカラーチャンネル書き込みマスク
	BlendDesc.RenderTarget[1] = BlendDesc.RenderTarget[0];
	hr = m_pDevice->CreateBlendState(&BlendDesc, &m_pBlendState[0]);
	if (FAILED(hr)) return hr;

	// ブレンド ステート生成 (アルファ ブレンド用)
	//BlendDesc.AlphaToCoverageEnable = TRUE;
	BlendDesc.RenderTarget[0].BlendEnable = TRUE;
	hr = m_pDevice->CreateBlendState(&BlendDesc, &m_pBlendState[1]);
	if (FAILED(hr)) return hr;

	// ブレンド ステート生成 (加算合成用)
	BlendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
	hr = m_pDevice->CreateBlendState(&BlendDesc, &m_pBlendState[2]);
	if (FAILED(hr)) return hr;

	// ブレンド ステート生成 (減算合成用)
	BlendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_REV_SUBTRACT;
	hr = m_pDevice->CreateBlendState(&BlendDesc, &m_pBlendState[3]);
	if (FAILED(hr)) return hr;

	SetBlendState(BS_ALPHABLEND);

	// デプスステンシルステート設定
	D3D11_DEPTH_STENCIL_DESC depthStencilDesc{};
	depthStencilDesc.DepthEnable = TRUE;
	depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
	depthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
	depthStencilDesc.StencilEnable = FALSE;

	hr = m_pDevice->CreateDepthStencilState(&depthStencilDesc, &m_pDepthStateEnable); //深度有効ステート
	if (FAILED(hr)) return hr;

	depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	hr = m_pDevice->CreateDepthStencilState(&depthStencilDesc, &m_pDepthStateDisable); //深度無効ステート
	if (FAILED(hr)) return hr;

	m_pDeviceContext->OMSetDepthStencilState(m_pDepthStateEnable, NULL);

	// サンプラーステート設定
	D3D11_SAMPLER_DESC smpDesc{};
	smpDesc.Filter = D3D11_FILTER_ANISOTROPIC;
	smpDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
	smpDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
	smpDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
	smpDesc.MaxAnisotropy = 4;
	smpDesc.MaxLOD = D3D11_FLOAT32_MAX;

	ID3D11SamplerState* samplerState{};
	hr = m_pDevice->CreateSamplerState(&smpDesc, &samplerState);
	if (FAILED(hr)) return hr;

	m_pDeviceContext->PSSetSamplers(0, 1, &samplerState);
	samplerState->Release();

	// 定数バッファ生成
	D3D11_BUFFER_DESC bufferDesc{};
	bufferDesc.ByteWidth = sizeof(Matrix);
	bufferDesc.Usage = D3D11_USAGE_DEFAULT;
	bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bufferDesc.CPUAccessFlags = 0;
	bufferDesc.MiscFlags = 0;
	bufferDesc.StructureByteStride = sizeof(float);

	hr = m_pDevice->CreateBuffer(&bufferDesc, NULL, &m_pWorldBuffer);
	m_pDeviceContext->VSSetConstantBuffers(0, 1, &m_pWorldBuffer);
	if (FAILED(hr)) return hr;

	hr = m_pDevice->CreateBuffer(&bufferDesc, NULL, &m_pViewBuffer);
	m_pDeviceContext->VSSetConstantBuffers(1, 1, &m_pViewBuffer);
	if (FAILED(hr)) return hr;

	hr = m_pDevice->CreateBuffer(&bufferDesc, NULL, &m_pProjectionBuffer);
	m_pDeviceContext->VSSetConstantBuffers(2, 1, &m_pProjectionBuffer);
	if (FAILED(hr)) return hr;

	bufferDesc.ByteWidth = sizeof(ModelLightingConstants);
	hr = m_pDevice->CreateBuffer(&bufferDesc, nullptr, &m_pModelLightingBuffer);
	if (FAILED(hr)) return hr;
	const ModelLightingConstants modelLighting{};
	m_pDeviceContext->UpdateSubresource(m_pModelLightingBuffer, 0, nullptr, &modelLighting, 0, 0);
	m_pDeviceContext->PSSetConstantBuffers(9, 1, &m_pModelLightingBuffer);
	if (!PbrRender::Initialize()) return E_FAIL;


	bufferDesc.ByteWidth = sizeof(PointLighting::Constants);
    hr = m_pDevice->CreateBuffer(&bufferDesc, nullptr, &m_pPointLightBuffer);
    if (FAILED(hr)) return hr;
    m_pDeviceContext->PSSetConstantBuffers(7, 1, &m_pPointLightBuffer);
    SetPointLights(PointLighting::Constants{});
    bufferDesc.ByteWidth = sizeof(PlayerFillLight::Constants);
    hr = m_pDevice->CreateBuffer(&bufferDesc, nullptr, &m_pPlayerFillBuffer);
    if (FAILED(hr)) return hr;
    SetPlayerFillLight(PlayerFillLight::Constants{});
    bufferDesc.ByteWidth = sizeof(LIGHT);
	hr = m_pDevice->CreateBuffer(&bufferDesc, NULL, &m_pLightBuffer);
	m_pDeviceContext->VSSetConstantBuffers(3, 1, &m_pLightBuffer);
	if (FAILED(hr)) return hr;
	m_pDeviceContext->PSSetConstantBuffers(3, 1, &m_pLightBuffer);

	//ライト初期化
	LIGHT light{};
	light.Enable = true;
	light.Direction = Vector4(0.5f, -1.0f, 0.8f, 0.0f);	//方向
	light.Direction.Normalize();
	light.Diffuse = Color(1.5f, 1.5f, 1.5f, 1.0f);	//平行光源の強さと色
	light.Ambient = Color(0.2f, 0.2f, 0.2f, 1.0f);	//環境光の強さと色
	SetLight(light);


	bufferDesc.ByteWidth = sizeof(MATERIAL);
	hr = m_pDevice->CreateBuffer(&bufferDesc, NULL, &m_pMaterialBuffer);
	m_pDeviceContext->VSSetConstantBuffers(4, 1, &m_pMaterialBuffer);
	m_pDeviceContext->PSSetConstantBuffers(4, 1, &m_pMaterialBuffer);
	if (FAILED(hr)) return hr;

	//マテリアル初期化
	MATERIAL material{};
	material.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
	material.Ambient = Color(1.0f, 1.0f, 1.0f, 1.0f);
	SetMaterial(material);


	bufferDesc.ByteWidth = sizeof(Matrix);
	hr = m_pDevice->CreateBuffer(&bufferDesc, NULL, &m_pTextureBuffer);
	m_pDeviceContext->VSSetConstantBuffers(5, 1, &m_pTextureBuffer);
	if (FAILED(hr))return hr;
	//UV初期化
	SetUV(0, 0, 1, 1);

	hr = CreateShadowPipeline();
	if (FAILED(hr)) return hr;
	hr = CreateBloomPipeline();
	if (FAILED(hr)) return hr;

	return S_OK;
}

//--------------------------------------------------------------------------------------
// レンダーターゲットビュー・デプスステンシルバッファ・デプスステンシルビュー作成
//--------------------------------------------------------------------------------------
HRESULT Renderer::CreateRenderAndDepthResources()
{
	// レンダーターゲットビュー作成
	ID3D11Texture2D* renderTarget{};
	HRESULT hr = m_pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (LPVOID*)&renderTarget);
	if (FAILED(hr)) return hr;
	if (renderTarget != nullptr) hr = m_pDevice->CreateRenderTargetView(renderTarget, NULL, &m_pBackBufferView);
	D3D11_TEXTURE2D_DESC bufferDesc{};
	renderTarget->GetDesc(&bufferDesc);
	renderTarget->Release();
	if (FAILED(hr)) return hr;

	D3D11_TEXTURE2D_DESC hdrDesc{};
	hdrDesc.Width = bufferDesc.Width;
	hdrDesc.Height = bufferDesc.Height;
	hdrDesc.MipLevels = 1;
	hdrDesc.ArraySize = 1;
	hdrDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	hdrDesc.SampleDesc.Count = 1;
	hdrDesc.Usage = D3D11_USAGE_DEFAULT;
	hdrDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	hr = m_pDevice->CreateTexture2D(&hdrDesc, nullptr, &m_pHdrTexture);
	if (FAILED(hr)) return hr;
	hr = m_pDevice->CreateRenderTargetView(m_pHdrTexture, nullptr, &m_pRenderTargetView);
	if (FAILED(hr)) return hr;
	hr = m_pDevice->CreateShaderResourceView(m_pHdrTexture, nullptr, &m_pHdrShaderResourceView);
	if (FAILED(hr)) return hr;
	for (int i = 0; i < 2; ++i)
	{
		// Bloom is a low-frequency glow; quarter resolution keeps the flame softness at one quarter of the previous blur cost.
		hdrDesc.Width = (std::max)(bufferDesc.Width / 4, 1u);
		hdrDesc.Height = (std::max)(bufferDesc.Height / 4, 1u);
		hr = m_pDevice->CreateTexture2D(&hdrDesc, nullptr, &m_pBloomTexture[i]);
		if (FAILED(hr)) return hr;
		hr = m_pDevice->CreateRenderTargetView(m_pBloomTexture[i], nullptr, &m_pBloomRenderTargetView[i]);
		if (FAILED(hr)) return hr;
		hr = m_pDevice->CreateShaderResourceView(m_pBloomTexture[i], nullptr, &m_pBloomShaderResourceView[i]);
		if (FAILED(hr)) return hr;
	}

	// デプスステンシルバッファ作成
	// ※（デプスバッファ = 深度バッファ = Zバッファ）→奥行を判定して前後関係を正しく描画できる
	Microsoft::WRL::ComPtr<ID3D11Texture2D> depthStencile;
	D3D11_TEXTURE2D_DESC textureDesc{};
	textureDesc.Width = bufferDesc.Width;
	textureDesc.Height = bufferDesc.Height;
	textureDesc.MipLevels = 1;                            // ミップレベルは1（ミップマップは使用しない）
	textureDesc.ArraySize = 1;                            // テクスチャの配列サイズ（通常1）
	textureDesc.Format = DXGI_FORMAT_R16_TYPELESS;
	textureDesc.SampleDesc.Count = 1;                     // スワップチェーンと同じサンプル設定
	textureDesc.SampleDesc.Quality = 0;                   // 同上
	textureDesc.Usage = D3D11_USAGE_DEFAULT;              // 使用方法はデフォルト（GPUで使用）
	textureDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
	textureDesc.CPUAccessFlags = 0;                       // CPUからのアクセスは不要
	textureDesc.MiscFlags = 0;                            // その他のフラグは設定なし
	hr = m_pDevice->CreateTexture2D(&textureDesc, nullptr, depthStencile.GetAddressOf());
	if (FAILED(hr)) return hr;

	// デプスステンシルビュー作成
	D3D11_DEPTH_STENCIL_VIEW_DESC depthStencilViewDesc{};
	depthStencilViewDesc.Format = DXGI_FORMAT_D16_UNORM;
	depthStencilViewDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D; // ビューの次元を2Dテクスチャとして設定（2Dテクスチャ用のデプスステンシルビュー）
	depthStencilViewDesc.Flags = 0; // 特別なフラグは設定しない（デフォルトの動作）
	hr = m_pDevice->CreateDepthStencilView(depthStencile.Get(), &depthStencilViewDesc, &m_pDepthStencilView);
	if (FAILED(hr)) return hr;
	depthStencilViewDesc.Flags = D3D11_DSV_READ_ONLY_DEPTH;
	hr = m_pDevice->CreateDepthStencilView(depthStencile.Get(), &depthStencilViewDesc, &m_pReadOnlyDepthView);
	if (FAILED(hr)) return hr;
	D3D11_SHADER_RESOURCE_VIEW_DESC depthResource{};
	depthResource.Format = DXGI_FORMAT_R16_UNORM;
	depthResource.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	depthResource.Texture2D.MipLevels = 1;
	hr = m_pDevice->CreateShaderResourceView(depthStencile.Get(), &depthResource, &m_pScreenDepthView);
	if (FAILED(hr)) return hr;

	return S_OK;
}

HRESULT Renderer::CreateBloomPipeline()
{
	void* shaderObject = nullptr;
	int shaderObjectSize = 0;
	HRESULT hr = CompileShader("Shader/fullscreenVS.hlsl", "main", "vs_5_0", &shaderObject, &shaderObjectSize);
	if (FAILED(hr)) return hr;
	hr = m_pDevice->CreateVertexShader(shaderObject, shaderObjectSize, nullptr, &m_pFullscreenVertexShader);
	delete[] static_cast<unsigned char*>(shaderObject);
	if (FAILED(hr)) return hr;
	if (FAILED(CreatePixelShader(&m_pBloomExtractPixelShader, "Shader/bloomExtractPS.hlsl"))) return E_FAIL;
	if (FAILED(CreatePixelShader(&m_pBloomBlurPixelShader, "Shader/bloomBlurPS.hlsl"))) return E_FAIL;
	if (FAILED(CreatePixelShader(&m_pBloomCompositePixelShader, "Shader/bloomCompositePS.hlsl"))) return E_FAIL;
	// Screen images must never tile across the opposite viewport edge. Keep the
	// existing filtering; only change addressing from the material sampler's WRAP.
	D3D11_SAMPLER_DESC sampler{};
	sampler.Filter = D3D11_FILTER_ANISOTROPIC;
	sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sampler.MaxAnisotropy = 4;
	sampler.MaxLOD = D3D11_FLOAT32_MAX;
	hr = m_pDevice->CreateSamplerState(&sampler, &m_pBloomSamplerState);
	if (FAILED(hr)) return hr;
	// Black source, constant-alpha normal blending, no texture/size dependency.
    const char fadeSource[] = "float4 main():SV_Target{return float4(0,0,0,1);}";
    ID3DBlob* fadeBlob = nullptr;
    hr = D3DCompile(fadeSource, sizeof(fadeSource)-1, "SceneFade", nullptr, nullptr,
        "main", "ps_5_0", 0, 0, &fadeBlob, nullptr);
    if (FAILED(hr)) return hr;
    hr = m_pDevice->CreatePixelShader(fadeBlob->GetBufferPointer(), fadeBlob->GetBufferSize(), nullptr, &m_pFadePixelShader);
    fadeBlob->Release();
    if (FAILED(hr)) return hr;
    D3D11_BLEND_DESC blend{};
    auto& target = blend.RenderTarget[0];
    target.BlendEnable = TRUE;
    target.SrcBlend = D3D11_BLEND_BLEND_FACTOR;
    target.DestBlend = D3D11_BLEND_INV_BLEND_FACTOR;
    target.BlendOp = D3D11_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D11_BLEND_ONE;
    target.DestBlendAlpha = D3D11_BLEND_ZERO;
    target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = m_pDevice->CreateBlendState(&blend, &m_pFadeBlendState);
    if (FAILED(hr)) return hr;
    return CreateConstantBuffer(48, &m_pBloomBuffer) ? S_OK : E_FAIL;
}

HRESULT Renderer::CreateShadowPipeline()
{
	D3D11_INPUT_ELEMENT_DESC layout[] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};
	HRESULT hr = CreateVertexShader(
		&m_pShadowVertexShader,
		&m_pShadowVertexLayout,
		layout,
		ARRAYSIZE(layout),
		"Shader/shadowDepthVS.hlsl");
	if (FAILED(hr)) return hr;

	D3D11_BUFFER_DESC bufferDesc{};
	bufferDesc.ByteWidth = sizeof(SHADOW_CONSTANTS);
	bufferDesc.Usage = D3D11_USAGE_DEFAULT;
	bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	hr = m_pDevice->CreateBuffer(&bufferDesc, nullptr, &m_pShadowBuffer);
	if (FAILED(hr)) return hr;
	m_pDeviceContext->VSSetConstantBuffers(6, 1, &m_pShadowBuffer);
	m_pDeviceContext->PSSetConstantBuffers(6, 1, &m_pShadowBuffer);

	D3D11_SAMPLER_DESC samplerDesc{};
	samplerDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
	samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_BORDER;
	samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;
	samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
	samplerDesc.BorderColor[0] = 1.0f;
	samplerDesc.BorderColor[1] = 1.0f;
	samplerDesc.BorderColor[2] = 1.0f;
	samplerDesc.BorderColor[3] = 1.0f;
	samplerDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
	samplerDesc.MinLOD = 0.0f;
	samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
	hr = m_pDevice->CreateSamplerState(&samplerDesc, &m_pShadowSamplerState);
	if (FAILED(hr)) return hr;

	hr = EnsureShadowMap(2048);
	if (FAILED(hr)) return hr;
	return EnsureTorchShadowMaps();
}

HRESULT Renderer::EnsureTorchShadowMaps()
{
	if (m_pTorchShadowTexture) return S_OK;
	D3D11_TEXTURE2D_DESC textureDesc{};
	textureDesc.Width = TorchShadowMapSize;
	textureDesc.Height = TorchShadowMapSize;
	textureDesc.MipLevels = 1;
	textureDesc.ArraySize = MaxTorchShadowMaps;
	textureDesc.Format = DXGI_FORMAT_R32_TYPELESS;
	textureDesc.SampleDesc.Count = 1;
	textureDesc.Usage = D3D11_USAGE_DEFAULT;
	textureDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
	HRESULT hr = m_pDevice->CreateTexture2D(&textureDesc, nullptr, &m_pTorchShadowTexture);
	if (FAILED(hr)) return hr;
	for (int i = 0; i < MaxTorchShadowMaps; ++i)
	{
		D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
		dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
		dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
		dsvDesc.Texture2DArray.MipSlice = 0;
		dsvDesc.Texture2DArray.FirstArraySlice = i;
		dsvDesc.Texture2DArray.ArraySize = 1;
		hr = m_pDevice->CreateDepthStencilView(m_pTorchShadowTexture, &dsvDesc, &m_pTorchShadowDepthStencilView[i]);
		if (FAILED(hr)) return hr;
	}
	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
	srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
	srvDesc.Texture2DArray.MostDetailedMip = 0;
	srvDesc.Texture2DArray.MipLevels = 1;
	srvDesc.Texture2DArray.FirstArraySlice = 0;
	srvDesc.Texture2DArray.ArraySize = MaxTorchShadowMaps;
	return m_pDevice->CreateShaderResourceView(m_pTorchShadowTexture, &srvDesc, &m_pTorchShadowShaderResourceView);
}

HRESULT Renderer::EnsureShadowMap(int mapSize)
{
	mapSize = mapSize <= 1024 ? 1024 : (mapSize <= 2048 ? 2048 : 4096);
	if (m_pShadowTexture && m_ShadowMapSize == mapSize) return S_OK;

	ID3D11ShaderResourceView* nullSrv = nullptr;
	m_pDeviceContext->PSSetShaderResources(1, 1, &nullSrv);
	SAFE_RELEASE(m_pShadowShaderResourceView);
	SAFE_RELEASE(m_pShadowDepthStencilView);
	SAFE_RELEASE(m_pShadowTexture);

	D3D11_TEXTURE2D_DESC textureDesc{};
	textureDesc.Width = static_cast<UINT>(mapSize);
	textureDesc.Height = static_cast<UINT>(mapSize);
	textureDesc.MipLevels = 1;
	textureDesc.ArraySize = 1;
	textureDesc.Format = DXGI_FORMAT_R32_TYPELESS;
	textureDesc.SampleDesc.Count = 1;
	textureDesc.Usage = D3D11_USAGE_DEFAULT;
	textureDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
	HRESULT hr = m_pDevice->CreateTexture2D(&textureDesc, nullptr, &m_pShadowTexture);
	if (FAILED(hr)) return hr;

	D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
	dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
	dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
	hr = m_pDevice->CreateDepthStencilView(m_pShadowTexture, &dsvDesc, &m_pShadowDepthStencilView);
	if (FAILED(hr)) return hr;

	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
	srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	srvDesc.Texture2D.MipLevels = 1;
	hr = m_pDevice->CreateShaderResourceView(m_pShadowTexture, &srvDesc, &m_pShadowShaderResourceView);
	if (SUCCEEDED(hr)) m_ShadowMapSize = mapSize;
	return hr;
}

HRESULT Renderer::EnsureShadowRasterizer(int depthBias, float slopeScaledBias)
{
	if (m_pShadowRasterizerState && m_ShadowDepthBias == depthBias &&
		std::fabs(m_ShadowSlopeBias - slopeScaledBias) < 0.0001f)
	{
		return S_OK;
	}
	SAFE_RELEASE(m_pShadowRasterizerState);
	D3D11_RASTERIZER_DESC rasterizerDesc{};
	rasterizerDesc.FillMode = D3D11_FILL_SOLID;
	rasterizerDesc.CullMode = D3D11_CULL_BACK;
	rasterizerDesc.DepthClipEnable = TRUE;
	rasterizerDesc.DepthBias = depthBias;
	rasterizerDesc.SlopeScaledDepthBias = slopeScaledBias;
	rasterizerDesc.DepthBiasClamp = 0.01f;
	const HRESULT hr = m_pDevice->CreateRasterizerState(&rasterizerDesc, &m_pShadowRasterizerState);
	if (SUCCEEDED(hr))
	{
		m_ShadowDepthBias = depthBias;
		m_ShadowSlopeBias = slopeScaledBias;
	}
	return hr;
}

void Renderer::UpdateShadowConstants(float strength, bool pcfEnabled, int pcfRadius, bool enabled,
	int dominantPointLightIndex, float pointLightShadowAmount,
	const Vector3& playerFootPosition, float contactShadowStrength, float contactShadowRadius)
{
	if (!m_pShadowBuffer) return;
	m_ShadowConstants.LightViewProjection = m_LightViewProjection.Transpose();
	m_ShadowConstants.Parameters = Vector4(
		std::clamp(strength, 0.0f, 1.0f),
		m_ShadowMapSize > 0 ? 1.0f / static_cast<float>(m_ShadowMapSize) : 0.0f,
		pcfEnabled ? static_cast<float>(std::clamp(pcfRadius, 0, 2)) : 0.0f,
		enabled ? 1.0f : 0.0f);
	m_ShadowConstants.PlayerShadowParameters = Vector4(
		static_cast<float>(dominantPointLightIndex),
		std::clamp(pointLightShadowAmount, 0.0f, 1.0f),
		std::clamp(contactShadowStrength, 0.0f, 0.5f),
		(std::max)(contactShadowRadius, 0.05f));
	m_ShadowConstants.PlayerFootPosition = Vector4(playerFootPosition.x, playerFootPosition.y, playerFootPosition.z, enabled ? 1.0f : 0.0f);
	UploadShadowConstants();
}

void Renderer::UploadShadowConstants()
{
	if (!m_pShadowBuffer) return;
	for (int i = 0; i < MaxTorchShadowMaps; ++i)
	{
		m_ShadowConstants.TorchLightViewProjection[i] = m_TorchLightViewProjection[i].Transpose();
		m_ShadowConstants.TorchShadowParameters[i] = m_TorchShadowParameters[i];
	}
	m_pDeviceContext->UpdateSubresource(m_pShadowBuffer, 0, nullptr, &m_ShadowConstants, 0, 0);
	m_pDeviceContext->VSSetConstantBuffers(6, 1, &m_pShadowBuffer);
	m_pDeviceContext->PSSetConstantBuffers(6, 1, &m_pShadowBuffer);
}

bool Renderer::BeginShadowPass(
	const Vector3& focusPosition,
	const Vector3& requestedLightDirection,
	int mapSize,
	float areaSize,
	float nearPlane,
	float farPlane,
	int depthBias,
	float slopeScaledBias,
	float strength,
	bool pcfEnabled,
	int pcfRadius,
	int casterCount,
	int dominantPointLightIndex,
	float pointLightShadowAmount,
	const Vector3& playerFootPosition,
	float contactShadowStrength,
	float contactShadowRadius)
{
	if (FAILED(EnsureShadowMap(mapSize)) || FAILED(EnsureShadowRasterizer(depthBias, slopeScaledBias)))
	{
		DisableShadow();
		return false;
	}

	Vector3 lightDirection = requestedLightDirection;
	if (lightDirection.LengthSquared() < 0.0001f) lightDirection = Vector3(-0.45f, -1.0f, 0.55f);
	lightDirection.Normalize();
	areaSize = (std::max)(8.0f, areaSize);
	nearPlane = (std::max)(0.01f, nearPlane);
	farPlane = (std::max)(nearPlane + 1.0f, farPlane);

	Vector3 up = std::fabs(lightDirection.y) > 0.98f ? Vector3::Forward : Vector3::Up;
	Vector3 lightRight = up.Cross(lightDirection);
	lightRight.Normalize();
	Vector3 lightUp = lightDirection.Cross(lightRight);
	lightUp.Normalize();

	// 投影中心を1 texel単位へ固定し、Player追従時のShadow Mapの泳ぎを抑える。
	const float worldUnitsPerTexel = areaSize / static_cast<float>(m_ShadowMapSize);
	Vector3 snappedFocus = focusPosition;
	const float rightCoordinate = focusPosition.Dot(lightRight);
	const float upCoordinate = focusPosition.Dot(lightUp);
	snappedFocus += lightRight * (std::round(rightCoordinate / worldUnitsPerTexel) * worldUnitsPerTexel - rightCoordinate);
	snappedFocus += lightUp * (std::round(upCoordinate / worldUnitsPerTexel) * worldUnitsPerTexel - upCoordinate);

	const float lightDistance = farPlane * 0.45f;
	const Vector3 lightPosition = snappedFocus - lightDirection * lightDistance;
	const Matrix lightView = Matrix::CreateLookAt(lightPosition, snappedFocus, lightUp);
	const Matrix lightProjection = Matrix::CreateOrthographic(areaSize, areaSize, nearPlane, farPlane);
	m_LightViewProjection = lightView * lightProjection;
	m_DirectionalLightViewProjection = m_LightViewProjection;
	UpdateShadowConstants(strength, pcfEnabled, pcfRadius, true,
		dominantPointLightIndex, pointLightShadowAmount, playerFootPosition,
		contactShadowStrength, contactShadowRadius);

	ID3D11ShaderResourceView* nullSrv = nullptr;
	m_pDeviceContext->PSSetShaderResources(1, 1, &nullSrv);
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, m_pShadowDepthStencilView);
	m_pDeviceContext->ClearDepthStencilView(m_pShadowDepthStencilView, D3D11_CLEAR_DEPTH, 1.0f, 0);
	D3D11_VIEWPORT shadowViewport{};
	shadowViewport.Width = static_cast<float>(m_ShadowMapSize);
	shadowViewport.Height = static_cast<float>(m_ShadowMapSize);
	shadowViewport.MinDepth = 0.0f;
	shadowViewport.MaxDepth = 1.0f;
	m_pDeviceContext->RSSetViewports(1, &shadowViewport);
	m_pDeviceContext->RSSetState(m_pShadowRasterizerState);
	m_pDeviceContext->OMSetDepthStencilState(m_pDepthStateEnable, 0);
	m_IsShadowPass = true;
	m_ShadowDrawCalls = 0;
	m_ShadowCasterCount = casterCount;
	g_ShadowPassBegin = std::chrono::steady_clock::now();
	return true;
}

void Renderer::EndShadowPass()
{
	if (!m_IsShadowPass) return;
	const auto end = std::chrono::steady_clock::now();
	m_ShadowPassMilliseconds = std::chrono::duration<float, std::milli>(end - g_ShadowPassBegin).count();
	m_IsShadowPass = false;
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
	m_pDeviceContext->RSSetState(m_pRasterizerState);
	m_pDeviceContext->RSSetViewports(1, &m_MainViewport);
	m_pDeviceContext->PSSetShaderResources(1, 1, &m_pShadowShaderResourceView);
	m_pDeviceContext->PSSetSamplers(1, 1, &m_pShadowSamplerState);
}

void Renderer::DisableShadow()
{
	m_IsShadowPass = false;
	m_ShadowDrawCalls = 0;
	m_ShadowCasterCount = 0;
	m_ShadowPassMilliseconds = 0.0f;
	UpdateShadowConstants(0.0f, false, 0, false);
	ID3D11ShaderResourceView* nullSrv = nullptr;
	m_pDeviceContext->PSSetShaderResources(1, 1, &nullSrv);
}

void Renderer::SetShadowDepthShader()
{
	PbrRender::ResetShadowMaterial();
	m_pDeviceContext->VSSetShader(m_pShadowVertexShader, nullptr, 0);
	m_pDeviceContext->PSSetShader(nullptr, nullptr, 0);
	m_pDeviceContext->IASetInputLayout(m_pShadowVertexLayout);
}

void Renderer::NotifyDrawCall()
{
	if (m_IsShadowPass) ++m_ShadowDrawCalls;
}

//--------------------------------------------------------------------------------------
//終了処理
//--------------------------------------------------------------------------------------
void Renderer::Uninit()
{
	if (m_pDeviceContext) m_pDeviceContext->ClearState();
	PbrRender::Shutdown();
	SAFE_RELEASE(m_pReadOnlyDepthView);
	SAFE_RELEASE(m_pScreenDepthView);
	g_VertexShaders.clear();
	g_PixelShaders.clear();
	SAFE_RELEASE(m_pBloomBuffer);
	SAFE_RELEASE(m_pBloomSamplerState);
	SAFE_RELEASE(m_pBloomCompositePixelShader);
	SAFE_RELEASE(m_pBloomBlurPixelShader);
	SAFE_RELEASE(m_pBloomExtractPixelShader);
	SAFE_RELEASE(m_pFullscreenVertexShader);
	SAFE_RELEASE(m_pFadePixelShader);
	SAFE_RELEASE(m_pFadeBlendState);
	for (int i = 0; i < 2; ++i)
	{
		SAFE_RELEASE(m_pBloomShaderResourceView[i]);
		SAFE_RELEASE(m_pBloomRenderTargetView[i]);
		SAFE_RELEASE(m_pBloomTexture[i]);
	}
	SAFE_RELEASE(m_pHdrShaderResourceView);
	SAFE_RELEASE(m_pHdrTexture);
	SAFE_RELEASE(m_pBackBufferView);
	SAFE_RELEASE(m_pShadowVertexLayout);
	SAFE_RELEASE(m_pShadowVertexShader);
	SAFE_RELEASE(m_pShadowBuffer);
	SAFE_RELEASE(m_pShadowRasterizerState);
	SAFE_RELEASE(m_pShadowSamplerState);
	SAFE_RELEASE(m_pShadowShaderResourceView);
	SAFE_RELEASE(m_pShadowDepthStencilView);
	SAFE_RELEASE(m_pShadowTexture);
	SAFE_RELEASE(m_pTorchShadowShaderResourceView);
	for (int i = 0; i < MaxTorchShadowMaps; ++i) SAFE_RELEASE(m_pTorchShadowDepthStencilView[i]);
	SAFE_RELEASE(m_pTorchShadowTexture);
	SAFE_RELEASE(m_pRasterizerState);

	SAFE_RELEASE(m_pLightBuffer);
	SAFE_RELEASE(m_pPointLightBuffer);
	SAFE_RELEASE(m_pPlayerFillBuffer);
	SAFE_RELEASE(m_pMaterialBuffer);
	SAFE_RELEASE(m_pTextureBuffer);

	SAFE_RELEASE(m_pWorldBuffer);
	SAFE_RELEASE(m_pViewBuffer);
	SAFE_RELEASE(m_pModelLightingBuffer);
	SAFE_RELEASE(m_pProjectionBuffer);

	SAFE_RELEASE(m_pDepthStateEnable);
	SAFE_RELEASE(m_pDepthStateDisable);
	for (int i = 0; i < MAX_BLENDSTATE; i++)
	{
		SAFE_RELEASE(m_pBlendState[i]);
	}

	SAFE_RELEASE(m_pDepthStencilView);
	SAFE_RELEASE(m_pRenderTargetView);
	SAFE_RELEASE(m_pSwapChain);
	SAFE_RELEASE(m_pDeviceContext);
	SAFE_RELEASE(m_pDevice);
}

//--------------------------------------------------------------------------------------
//描画開始
//--------------------------------------------------------------------------------------
void Renderer::DrawStart(bool blackWorldBackground)
{
	PbrRender::BeginFrame(m_WorldPostProcessEnabled, m_pHdrTexture);
	g_WorldComposited = false;
	m_BlackWorldBackground = blackWorldBackground;
	const Color background = blackWorldBackground ? Color(0, 0, 0, 1) : m_ClearColor;
	const float clearColor[4] = { background.x, background.y, background.z, background.w };

	// 描画先のキャンバスと使用する深度バッファを指定する
	ID3D11RenderTargetView* sceneTarget = m_WorldPostProcessEnabled ? m_pRenderTargetView : m_pBackBufferView;
	ID3D11RenderTargetView* targets[]{sceneTarget, PbrRender::SurfaceTarget()};
	m_pDeviceContext->OMSetRenderTargets(targets[1] ? 2u : 1u, targets, m_pDepthStencilView);
	if (targets[1])
	{
		constexpr float empty[4]{};
		m_pDeviceContext->ClearRenderTargetView(targets[1], empty);
	}
	// 描画先キャンバスを塗りつぶす
	m_pDeviceContext->ClearRenderTargetView(sceneTarget, clearColor);
	// 深度バッファをリセットする
	m_pDeviceContext->ClearDepthStencilView(m_pDepthStencilView, D3D11_CLEAR_DEPTH, 1.0f, 0);
	m_pDeviceContext->RSSetState(m_pRasterizerState);
	m_pDeviceContext->RSSetViewports(1, &m_MainViewport);
	m_pDeviceContext->PSSetSamplers(1, 1, &m_pShadowSamplerState);
	if (m_pShadowShaderResourceView)
	{
		m_pDeviceContext->PSSetShaderResources(1, 1, &m_pShadowShaderResourceView);
	}
	if (m_pTorchShadowShaderResourceView)
	{
		m_pDeviceContext->PSSetShaderResources(2, 1, &m_pTorchShadowShaderResourceView);
	}
}

void Renderer::DrawPbrTransparency()
{
	if (!m_WorldPostProcessEnabled) return;
	PbrRender::DrawTransparents(m_pHdrTexture, m_pRenderTargetView, m_pReadOnlyDepthView,
		m_pScreenDepthView, m_MainViewport);
	// Particle and camera-faded wall passes still use the original world depth.
	m_pDeviceContext->OMSetRenderTargets(1, &m_pRenderTargetView, m_pDepthStencilView);
}

void Renderer::ResetTorchCharacterShadows()
{
	m_TorchShadowCount = 0;
	for (int i = 0; i < MaxTorchShadowMaps; ++i)
	{
		m_TorchLightViewProjection[i] = Matrix::Identity;
		m_TorchShadowParameters[i] = Vector4(-1.0f, 0.0f, 0.0f, 0.0f);
	}
	ID3D11ShaderResourceView* nullSrv = nullptr;
	m_pDeviceContext->PSSetShaderResources(2, 1, &nullSrv);
	UploadShadowConstants();
}

bool Renderer::BeginTorchCharacterShadowPass(int slot, int lightIndex,
	const Vector3& lightPosition, const Vector3& targetPosition,
	float farPlane, float opacity, int casterCount,
	int depthBias, float slopeScaledBias)
{
	if (slot < 0 || slot >= MaxTorchShadowMaps || FAILED(EnsureTorchShadowMaps()) ||
		FAILED(EnsureShadowRasterizer(depthBias, slopeScaledBias))) return false;
	Vector3 forward = targetPosition - lightPosition;
	if (forward.LengthSquared() < 0.001f) return false;
	forward.Normalize();
	const Vector3 up = std::fabs(forward.y) > 0.98f ? Vector3::Forward : Vector3::Up;
	const Matrix lightView = Matrix::CreateLookAt(lightPosition, targetPosition, up);
	const Matrix lightProjection = Matrix::CreatePerspectiveFieldOfView(
		DirectX::XMConvertToRadians(100.0f), 1.0f, 0.08f, (std::max)(farPlane, 3.0f));
	m_TorchLightViewProjection[slot] = lightView * lightProjection;
	m_TorchShadowParameters[slot] = Vector4(
		static_cast<float>(lightIndex), std::clamp(opacity, 0.0f, 0.95f),
		1.0f / static_cast<float>(TorchShadowMapSize), 1.0f);
	m_TorchShadowCount = (std::max)(m_TorchShadowCount, slot + 1);

	ID3D11ShaderResourceView* nullSrv = nullptr;
	m_pDeviceContext->PSSetShaderResources(2, 1, &nullSrv);
	m_LightViewProjection = m_TorchLightViewProjection[slot];
	m_ShadowConstants.LightViewProjection = m_LightViewProjection.Transpose();
	UploadShadowConstants();
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, m_pTorchShadowDepthStencilView[slot]);
	m_pDeviceContext->ClearDepthStencilView(m_pTorchShadowDepthStencilView[slot], D3D11_CLEAR_DEPTH, 1.0f, 0);
	D3D11_VIEWPORT viewport{};
	viewport.Width = static_cast<float>(TorchShadowMapSize);
	viewport.Height = static_cast<float>(TorchShadowMapSize);
	viewport.MinDepth = 0.0f;
	viewport.MaxDepth = 1.0f;
	m_pDeviceContext->RSSetViewports(1, &viewport);
	m_pDeviceContext->RSSetState(m_pShadowRasterizerState);
	m_pDeviceContext->OMSetDepthStencilState(m_pDepthStateEnable, 0);
	m_IsShadowPass = true;
	m_ShadowCasterCount = casterCount;
	return true;
}

void Renderer::EndTorchCharacterShadowPass()
{
	if (!m_IsShadowPass) return;
	m_IsShadowPass = false;
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
	m_pDeviceContext->RSSetState(m_pRasterizerState);
	m_pDeviceContext->RSSetViewports(1, &m_MainViewport);
}

void Renderer::FinalizeTorchCharacterShadows(float distanceFadeStart, float borderFade)
{
	// Return b6 to the directional transform used by the normal color pass.
	// The torch transforms remain in their dedicated array fields.
	m_LightViewProjection = m_DirectionalLightViewProjection;
	m_ShadowConstants.LightViewProjection = m_LightViewProjection.Transpose();
	m_ShadowConstants.TorchShadowRenderingParameters = Vector4(
		std::clamp(distanceFadeStart, 0.0f, 0.95f),
		std::clamp(borderFade, 0.04f, 0.20f), 0.0f, 0.0f);
#if defined(_DEBUG)
	// Explicit review only: use the original shader's parameter interpretation.
	static const bool legacyTorchReview = std::filesystem::exists("torch-shadow-before.enabled");
	if (legacyTorchReview)
		m_ShadowConstants.TorchShadowRenderingParameters = Vector4(
			GameTuning::Shadow().TorchCharacterShadowReceiverDarkening, 0.025f, 0, 0);
#endif
	UploadShadowConstants();
	m_pDeviceContext->PSSetShaderResources(2, 1, &m_pTorchShadowShaderResourceView);
	m_pDeviceContext->PSSetSamplers(1, 1, &m_pShadowSamplerState);
}

void Renderer::SetCombatPostActive(bool enabled)
{
	m_CombatPostActive = enabled;
	if (!enabled) m_AttackPostRemaining = m_ParryPostRemaining = m_HitPostRemaining = m_RipostePostRemaining = 0.f;
}

void Renderer::TriggerAttackPost(float strength, float durationSec)
{
	if (!m_CombatPostActive || strength <= 0.f || durationSec <= 0.f) return;
	m_AttackPostStrength = std::clamp(strength, 0.f, 1.f);
	m_AttackPostDuration = std::clamp(durationSec, 0.f, .6f);
	m_AttackPostRemaining = m_AttackPostDuration;
}

void Renderer::TriggerParryPost(float strength, float durationSec)
{
	if (!m_CombatPostActive || strength <= 0.f || durationSec <= 0.f) return;
	m_ParryPostStrength = std::clamp(strength, 0.f, 1.f);
	m_ParryPostDuration = std::clamp(durationSec, 0.f, .6f);
	m_ParryPostRemaining = m_ParryPostDuration;
}

void Renderer::TriggerHitPost(float strength, float durationSec, bool riposte)
{
	if (!m_CombatPostActive || strength <= 0.f || durationSec <= 0.f) return;
	auto& activeStrength = riposte ? m_RipostePostStrength : m_HitPostStrength;
	auto& duration = riposte ? m_RipostePostDuration : m_HitPostDuration;
	auto& remaining = riposte ? m_RipostePostRemaining : m_HitPostRemaining;
	activeStrength = std::clamp(strength, 0.f, 1.f);
	duration = std::clamp(durationSec, 0.f, .6f);
	remaining = duration;
}

void Renderer::ApplyBloom()
{
#if defined(_DEBUG)
	static bool reviewLegacySampler = false;
#endif
	ID3D11SamplerState* previousSampler = nullptr;
	m_pDeviceContext->PSGetSamplers(0, 1, &previousSampler);
#if defined(_DEBUG)
	if (!reviewLegacySampler)
#endif
		m_pDeviceContext->PSSetSamplers(0, 1, &m_pBloomSamplerState);
	struct BloomConstants
	{
		Vector2 TexelSize;
		float Threshold;
		float Intensity;
		float BlurRadius;
		float Enabled;
		float BlackWorldBackground;
		float Padding;
		float AttackPulse;
		float ParryPulse;
		float HitPulse;
		float RipostePulse;
	};
	const TorchTuning& tuning = GameTuning::Torch();
	BloomConstants constants{ Vector2(4.0f / Application::GetWidth(), 0.0f),
		tuning.BloomThreshold, tuning.BloomIntensity, tuning.BlurRadius,
		tuning.BloomEnabled, m_BlackWorldBackground ? 1.0f : 0.0f, 0.0f,
		0.f, 0.f, 0.f, 0.f };
	const auto& pbr = PbrTuning::Scene();
	const bool compare = pbr.Options.x >= .5f && (PbrTuning::FixedComparison() || PbrTuning::DiagnosticView() != 0);
	if (m_CombatPostActive && !compare)
	{
		constants.AttackPulse = m_AttackPostStrength * std::clamp(m_AttackPostRemaining / (std::max)(m_AttackPostDuration, .001f), 0.f, 1.f);
		constants.ParryPulse = m_ParryPostStrength * std::clamp(m_ParryPostRemaining / (std::max)(m_ParryPostDuration, .001f), 0.f, 1.f);
		constants.HitPulse = m_HitPostStrength * std::clamp(m_HitPostRemaining / (std::max)(m_HitPostDuration, .001f), 0.f, 1.f);
		constants.RipostePulse = m_RipostePostStrength * std::clamp(m_RipostePostRemaining / (std::max)(m_RipostePostDuration, .001f), 0.f, 1.f);
	}
	const float postDt = std::clamp(Application::GetDeltaTime(), 0.f, .1f);
	m_AttackPostRemaining = (std::max)(0.f, m_AttackPostRemaining - postDt);
	m_ParryPostRemaining = (std::max)(0.f, m_ParryPostRemaining - postDt);
	m_HitPostRemaining = (std::max)(0.f, m_HitPostRemaining - postDt);
	m_RipostePostRemaining = (std::max)(0.f, m_RipostePostRemaining - postDt);
	if (compare) constants.Enabled = 0;
	else if (pbr.Options.x >= .5f && pbr.WhiteBalanceBloom.z >= .5f)
	{
		constants.Enabled = pbr.WhiteBalanceBloom.z >= 1.5f ? 1.0f : 0.0f;
		constants.Intensity = pbr.WhiteBalanceBloom.w;
	}
	const bool bloom = constants.Enabled > 0 && constants.Intensity > 0;
	if (!bloom) constants.Enabled = 0;
	ID3D11ShaderResourceView* nullResources[2]{};
	m_pDeviceContext->PSSetShaderResources(0, 2, nullResources);
	m_pDeviceContext->OMSetDepthStencilState(m_pDepthStateDisable, 0);
	m_pDeviceContext->OMSetBlendState(m_pBlendState[BS_NONE], nullptr, 0xffffffff);
	m_pDeviceContext->IASetInputLayout(nullptr);
	m_pDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	m_pDeviceContext->VSSetShader(m_pFullscreenVertexShader, nullptr, 0);
	m_pDeviceContext->PSSetConstantBuffers(6, 1, &m_pBloomBuffer);

	if (bloom)
	{
		D3D11_VIEWPORT quarterViewport = m_MainViewport;
		quarterViewport.Width *= .25f;
		quarterViewport.Height *= .25f;
		m_pDeviceContext->RSSetViewports(1, &quarterViewport);
		m_pDeviceContext->OMSetRenderTargets(1, &m_pBloomRenderTargetView[0], nullptr);
		m_pDeviceContext->PSSetShaderResources(0, 1, &m_pHdrShaderResourceView);
		m_pDeviceContext->UpdateSubresource(m_pBloomBuffer, 0, nullptr, &constants, 0, 0);
		m_pDeviceContext->PSSetShader(m_pBloomExtractPixelShader, nullptr, 0);
		m_pDeviceContext->Draw(3, 0);

		m_pDeviceContext->PSSetShaderResources(0, 1, nullResources);
		m_pDeviceContext->OMSetRenderTargets(1, &m_pBloomRenderTargetView[1], nullptr);
		m_pDeviceContext->PSSetShaderResources(0, 1, &m_pBloomShaderResourceView[0]);
		m_pDeviceContext->PSSetShader(m_pBloomBlurPixelShader, nullptr, 0);
		m_pDeviceContext->Draw(3, 0);

		m_pDeviceContext->PSSetShaderResources(0, 1, nullResources);
		constants.TexelSize = Vector2(0.0f, 4.0f / Application::GetHeight());
		m_pDeviceContext->OMSetRenderTargets(1, &m_pBloomRenderTargetView[0], nullptr);
		m_pDeviceContext->PSSetShaderResources(0, 1, &m_pBloomShaderResourceView[1]);
		m_pDeviceContext->UpdateSubresource(m_pBloomBuffer, 0, nullptr, &constants, 0, 0);
		m_pDeviceContext->Draw(3, 0);
	}
	else m_pDeviceContext->UpdateSubresource(m_pBloomBuffer, 0, nullptr, &constants, 0, 0);

	m_pDeviceContext->PSSetShaderResources(0, 1, nullResources);
	auto* effects = PbrRender::ApplyScreenEffects(m_pHdrShaderResourceView, m_pScreenDepthView, m_MainViewport);
	m_pDeviceContext->RSSetViewports(1, &m_MainViewport);
	m_pDeviceContext->OMSetRenderTargets(1, &m_pBackBufferView, nullptr);
	ID3D11ShaderResourceView* finalResources[2]{ m_pHdrShaderResourceView, bloom ? m_pBloomShaderResourceView[0] : nullptr };
	m_pDeviceContext->PSSetShaderResources(0, 2, finalResources);
	const bool fog = pbr.Options.x >= .5f && !compare && pbr.Fog.x >= .5f;
	if (fog)
	{
		PbrRender::BindScreenConstants(m_MainViewport, false);
		m_pDeviceContext->PSSetShaderResources(14, 1, &m_pScreenDepthView);
	}
	if (effects) m_pDeviceContext->PSSetShaderResources(16, 1, &effects);
	m_pDeviceContext->PSSetShader(m_pBloomCompositePixelShader, nullptr, 0);
	m_pDeviceContext->Draw(3, 0);
	m_pDeviceContext->PSSetShaderResources(0, 2, nullResources);
	if (fog) m_pDeviceContext->PSSetShaderResources(14, 1, nullResources);
	if (effects) m_pDeviceContext->PSSetShaderResources(16, 1, nullResources);
	// Restore tiled sampling for wall/floor textures and other world materials.
	m_pDeviceContext->PSSetSamplers(0, 1, &previousSampler);
	SAFE_RELEASE(previousSampler);
#if defined(_DEBUG)
	#include "../../Tools/Validation/BloomEdgeChecks.inl"
#endif
}

//--------------------------------------------------------------------------------------
//描画終了
//--------------------------------------------------------------------------------------
void Renderer::DrawSceneFade(float alpha)
{
    if (alpha <= 0) return;
    alpha = std::clamp(alpha, 0.0f, 1.0f);
    // Use actual backbuffer extent, including any letterbox region after resize.
    ID3D11Texture2D* buffer = nullptr;
    if (FAILED(m_pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&buffer)))) return;
    D3D11_TEXTURE2D_DESC desc{}; buffer->GetDesc(&desc); buffer->Release();
    D3D11_VIEWPORT viewport{0,0,static_cast<float>(desc.Width),static_cast<float>(desc.Height),0,1};
    ID3D11BlendState* blend = nullptr; FLOAT factor[4]{}; UINT mask = 0;
    m_pDeviceContext->OMGetBlendState(&blend, factor, &mask);
    m_pDeviceContext->RSSetState(m_pRasterizerState); // scissor disabled
    m_pDeviceContext->RSSetViewports(1, &viewport);
    // No DSV bound: neither depth testing nor writing can hide the overlay.
    m_pDeviceContext->OMSetRenderTargets(1, &m_pBackBufferView, nullptr);
    const FLOAT fadeFactor[4]{alpha,alpha,alpha,alpha};
    m_pDeviceContext->OMSetBlendState(m_pFadeBlendState, fadeFactor, 0xffffffff);
    m_pDeviceContext->IASetInputLayout(nullptr);
    m_pDeviceContext->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_pDeviceContext->VSSetShader(m_pFullscreenVertexShader, nullptr, 0);
    m_pDeviceContext->GSSetShader(nullptr, nullptr, 0);
    m_pDeviceContext->PSSetShader(m_pFadePixelShader, nullptr, 0);
    m_pDeviceContext->Draw(3,0);
    m_pDeviceContext->OMSetBlendState(blend, factor, mask);
    SAFE_RELEASE(blend);
    m_pDeviceContext->RSSetViewports(1, &m_MainViewport);
    // The next DrawStart and each material bind their render targets/shaders/layout.
}

void Renderer::CompositeWorldBeforeUi()
{
	if (g_WorldComposited || !m_WorldPostProcessEnabled) return;
	PerformanceProfiler::Scope profile(PerformanceProfiler::Section::Bloom);
	ApplyBloom();
	g_WorldComposited = true;
}

bool Renderer::DrawEnd(float fadeAlpha)
{
	CompositeWorldBeforeUi();
	PbrTuning::EndFrame();
	DrawSceneFade(fadeAlpha);
#if defined(_DEBUG) || defined(CODEX_RELEASE_COMBAT_QA)
    if(!BloodReviewCapture::Path.empty()) {
        ID3D11Texture2D* frame=nullptr;
        if(SUCCEEDED(m_pSwapChain->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&frame)))) {
            const bool jpeg=BloodReviewCapture::Path.ends_with(L".jpg");
            DirectX::SaveWICTextureToFile(m_pDeviceContext,frame,jpeg?GUID_ContainerFormatJpeg:GUID_ContainerFormatPng,BloodReviewCapture::Path.c_str());
            frame->Release();
        }
        BloodReviewCapture::Path.clear();
    }
#endif
#if defined(_DEBUG)
    static const bool transitionReview = std::filesystem::exists("scene-transition-review.enabled");
    static unsigned transitionFrame=0;
    if (transitionReview) {
        std::filesystem::create_directories("SceneTransitionFrames");
        if (transitionFrame % 4 == 0 || fadeAlpha >= 1.0f) {
            wchar_t path[128]; swprintf_s(path,L"SceneTransitionFrames/frame_%05u.png",transitionFrame);
            ID3D11Texture2D* frame=nullptr;
            if (SUCCEEDED(m_pSwapChain->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&frame)))) {
                DirectX::SaveWICTextureToFile(m_pDeviceContext,frame,GUID_ContainerFormatPng,path);
                frame->Release();
            }
        }
        ++transitionFrame;
    }
#endif
	// Application側で60 FPSへ制御しているため、ここで再度VSync待ちを入れない。
	// Explicit integration-review capture: our rendered backbuffer only (no desktop capture).
	static const bool hunterReview = std::filesystem::exists("hunter-motion-validation.enabled");
	static unsigned reviewFrame=0, savedFrame=0;
	if (hunterReview && m_WorldPostProcessEnabled && (++reviewFrame % 6)==0)
	{
		std::filesystem::create_directories("MotionFrames");
		wchar_t filename[100];swprintf_s(filename,L"MotionFrames/frame_%05u.jpg",savedFrame++);
		ID3D11Texture2D* image=nullptr;
		if(SUCCEEDED(m_pSwapChain->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&image))))
		{
			DirectX::SaveWICTextureToFile(m_pDeviceContext,image,GUID_ContainerFormatJpeg,filename);
			image->Release();
		}
	}
	// 二重待ちで16.67 ms境界を越え、48 FPS前後へ落ちる環境差を防ぐ。
#if defined(_DEBUG)
    // Record only this game's rendered backbuffer for an explicitly requested review.
    static const bool polishCapture=std::filesystem::exists("attack-polish-capture.enabled");
    static const bool bodyCapture=std::filesystem::exists("attack1-body-review.enabled");
    static unsigned polishFrame=0, polishSaved=0;
    static double polishTime=0;
    if(polishCapture && m_WorldPostProcessEnabled)
    {
        polishTime+=Application::GetRawFrameTime();
        if((++polishFrame%(bodyCapture?1:3))==0)
        {
            std::filesystem::create_directories("AttackPolishFrames");
            static std::ofstream times("AttackPolishFrames/times.csv");
            wchar_t filename[100]; swprintf_s(filename,L"AttackPolishFrames/frame_%05u.jpg",polishSaved);
            ID3D11Texture2D* frame=nullptr;
            if(SUCCEEDED(m_pSwapChain->GetBuffer(0,__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&frame))))
            {
                if(SUCCEEDED(DirectX::SaveWICTextureToFile(m_pDeviceContext,frame,GUID_ContainerFormatJpeg,filename)))
                    times << polishSaved++ << ',' << polishTime << std::endl;
                frame->Release();
            }
        }
    }
#endif
	{
		PerformanceProfiler::Scope profile(PerformanceProfiler::Section::Present);
		const HRESULT result=m_pSwapChain->Present(0,0);
#if defined(_DEBUG)
        static const bool presentationAudit=std::filesystem::exists("feedback-sprint-review.enabled");
        static unsigned presentationFrames=0;
        if(presentationAudit && (++presentationFrames<=8 || presentationFrames%600==0))
        {
            static std::ofstream audit("presentation_status.csv");
            audit<<presentationFrames<<','<<std::hex<<static_cast<unsigned long>(result)<<std::dec<<'\n'<<std::flush;
        }
#endif
		return result==S_OK;
	}
}

//--------------------------------------------------------------------------------------
// ライトを設定
//--------------------------------------------------------------------------------------
void Renderer::SetLight(LIGHT Light)
{
	//ライトの設定をGPU側へ送る
	m_pDeviceContext->UpdateSubresource(
		m_pLightBuffer, 0, NULL, &Light, 0, 0);
}

//--------------------------------------------------------------------------------------
// 画面クリア色を設定
//--------------------------------------------------------------------------------------
void Renderer::SetClearColor(Color color)
{
	// 暗い背景など、シーン側から頻繁に調整したい色を保持する。
	m_ClearColor = color;
}

//--------------------------------------------------------------------------------------
// マテリアルを設定
//--------------------------------------------------------------------------------------
void Renderer::SetMaterial(MATERIAL Material)
{
	PbrRender::ClearMaterial();
	m_pDeviceContext->UpdateSubresource(
		m_pMaterialBuffer, 0, NULL, &Material, 0, 0);
}

//--------------------------------------------------------------------------------------
// UV情報を設定
//--------------------------------------------------------------------------------------
void Renderer::SetUV(float u,float v,float uw, float vh)
{
	//UVの行列作成
	Matrix mat = Matrix::CreateScale(uw, vh, 1.0f);
	mat *= Matrix::CreateTranslation(u, v, 0.0f).Transpose();

	m_pDeviceContext->UpdateSubresource(
		m_pTextureBuffer, 0, NULL, &mat, 0, 0);
}





//--------------------------------------------------------------------------------------
// 深度ステンシルの有効・無効を設定
//--------------------------------------------------------------------------------------
void Renderer::SetDepthEnable(bool Enable)
{
	if (Enable)
	{
		// 深度テストを有効にするステンシルステートをセット
		m_pDeviceContext->OMSetDepthStencilState(m_pDepthStateEnable, NULL);
	}
	else
	{
		// 深度テストを無効にするステンシルステートをセット
		m_pDeviceContext->OMSetDepthStencilState(m_pDepthStateDisable, NULL);
	}
}

//--------------------------------------------------------------------------------------
// アルファテストとカバレッジ（ATC）の有効・無効を設定
//--------------------------------------------------------------------------------------
void Renderer::SetATCEnable(bool Enable)
{
	// ブレンドファクター（透明度などの調整に使用）
	float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	if (Enable)
	{
		// アルファテストとカバレッジ (ATC) を有効にするブレンドステートをセット
		m_pDeviceContext->OMSetBlendState(m_pBlendStateATC, blendFactor, 0xffffffff);
	}
	else
	{
		// 通常のブレンドステートをセット
		m_pDeviceContext->OMSetBlendState(m_pBlendState[0], blendFactor, 0xffffffff);
	}
}

//--------------------------------------------------------------------------------------
//
//--------------------------------------------------------------------------------------
void Renderer::SetWorldViewProjection2D()
{
	Matrix world = Matrix::Identity;			// 単位行列にする
	world = world.Transpose();			// 転置
	m_pDeviceContext->UpdateSubresource(m_pWorldBuffer, 0, NULL, &world, 0, 0);

	Matrix view = Matrix::Identity;			// 単位行列にする
	view = view.Transpose();			// 転置
	m_pDeviceContext->UpdateSubresource(m_pViewBuffer, 0, NULL, &view, 0, 0);

	// 2D描画を左上原点にする
	Matrix projection = DirectX::XMMatrixOrthographicOffCenterLH(
		0.0f,
		static_cast<float>(Application::GetWidth()),	// ビューボリュームの最小Ｘ
		static_cast<float>(Application::GetHeight()),	// ビューボリュームの最小Ｙ
		0.0f,											// ビューボリュームの最大Ｙ
		0.0f,
		1.0f);

	projection = projection.Transpose();

	m_pDeviceContext->UpdateSubresource(m_pProjectionBuffer, 0, NULL, &projection, 0, 0);
}

//--------------------------------------------------------------------------------------
// ワールド行列を設定
//--------------------------------------------------------------------------------------
void Renderer::SetWorldMatrix(Matrix* WorldMatrix)
{
	if (!IsShadowPass()) PbrRender::SetWorld(*WorldMatrix);
	Matrix world;
	world = WorldMatrix->Transpose(); // 転置

	// ワールド行列をGPU側へ送る
	m_pDeviceContext->UpdateSubresource(m_pWorldBuffer, 0, NULL, &world, 0, 0);
}

//--------------------------------------------------------------------------------------
// ビュー行列を設定
//--------------------------------------------------------------------------------------
void Renderer::SetViewMatrix(Matrix* ViewMatrix)
{
	Matrix view;
	view = ViewMatrix->Transpose(); // 転置

	// ビュー行列をGPU側へ送る
	m_pDeviceContext->UpdateSubresource(m_pViewBuffer, 0, NULL, &view, 0, 0);
	if (!IsShadowPass())
	{
		g_ModelEye = ViewMatrix->Invert().Translation();
		PbrRender::SetView(*ViewMatrix, g_ModelEye);
	}
}

void Renderer::SetModelPbrTarget(ModelPbrTarget target)
{
	PbrTuning::SetTarget(target);
	if (IsShadowPass()) return;
	const ModelPbrTuning defaults{};
	const auto& tuning = target == ModelPbrTarget::Count ? defaults : GameTuning::ModelPbr(target);
	const ModelLightingConstants modelLighting{
		// The scene PBR master switch must also select the legacy model lighting path.
		// Otherwise metallic armor keeps its BRDF while the scene's IBL is gone.
		{ g_ModelEye.x, g_ModelEye.y, g_ModelEye.z,
		  tuning.Enabled >= 0.5f && PbrTuning::Scene().Options.x >= 0.5f ? 1.0f : 0.0f },
		{ tuning.RoughnessOffset, tuning.MetallicOffset, tuning.AmbientFactor,
		  target == ModelPbrTarget::Count ? 0.0f : static_cast<float>(static_cast<int>(target) + 1) }
	};
	m_pDeviceContext->UpdateSubresource(m_pModelLightingBuffer, 0, nullptr, &modelLighting, 0, 0);
}

//--------------------------------------------------------------------------------------
// プロジェクション行列を設定
//--------------------------------------------------------------------------------------
void Renderer::SetProjectionMatrix(Matrix* ProjectionMatrix)
{
	if (!IsShadowPass()) PbrRender::SetProjection(*ProjectionMatrix);
	Matrix projection;
	projection = ProjectionMatrix->Transpose(); // 転置

	// プロジェクション行列をGPU側へ送る
	m_pDeviceContext->UpdateSubresource(m_pProjectionBuffer, 0, NULL, &projection, 0, 0);
}

//--------------------------------------------------------------------------------------
// ウィンドウをリサイズして画面の縦横比を維持する
//--------------------------------------------------------------------------------------
HRESULT Renderer::ResizeWindow(int width, int height)
{
	// スワップチェインが存在しない場合は処理しない
	if (!m_pSwapChain)return S_FALSE;
	if (width <= 0 || height <= 0) return S_FALSE;
	// ResizeBuffers fails if the immediate context still owns any backbuffer
	// references. Unbind targets and screen textures before releasing views.
	m_pDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
	ID3D11ShaderResourceView* nullScreenResources[2]{};
	m_pDeviceContext->PSSetShaderResources(0, 2, nullScreenResources);
	m_pDeviceContext->PSSetShaderResources(13, 2, nullScreenResources);
	PbrRender::Resize();
	SAFE_RELEASE(m_pReadOnlyDepthView);
	SAFE_RELEASE(m_pScreenDepthView);

	// 既存のレンダーターゲットビューを解放
	if (m_pRenderTargetView) {
		m_pRenderTargetView->Release();
		m_pRenderTargetView = nullptr;
	}
	SAFE_RELEASE(m_pBackBufferView);
	SAFE_RELEASE(m_pHdrShaderResourceView);
	SAFE_RELEASE(m_pHdrTexture);
	for (int i = 0; i < 2; ++i)
	{
		SAFE_RELEASE(m_pBloomShaderResourceView[i]);
		SAFE_RELEASE(m_pBloomRenderTargetView[i]);
		SAFE_RELEASE(m_pBloomTexture[i]);
	}

	// 既存のデプスステンシルビューを解放
	if (m_pDepthStencilView) {
		m_pDepthStencilView->Release();
		m_pDepthStencilView = nullptr;
	}

	// スワップチェインのバッファサイズを新しいウィンドウサイズに合わせて変更
	m_pDeviceContext->Flush();
	HRESULT hr = m_pSwapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
	if (FAILED(hr))
	{
		// Restore renderable views of the unchanged buffers if resize is rejected.
		CreateRenderAndDepthResources();
		return hr;
	}

	// レンダーターゲットビュー・デプスステンシルバッファ・デプスステンシルビュー作成
	hr = CreateRenderAndDepthResources();
	if (FAILED(hr)) return hr;

	D3D11_VIEWPORT vi = {};
	vi.Width = static_cast<float>(width);
	vi.Height = static_cast<float>(height);
	vi.MinDepth = 0.0f;
	vi.MaxDepth = 1.0f;

	// ビューポートを設定
	m_pDeviceContext->RSSetViewports(1, &vi);
	m_MainViewport = vi;

	return S_OK;
}

//--------------------------------------------------------------------------------------
// シェーダーをファイル拡張子に合わせてコンパイル
//--------------------------------------------------------------------------------------
HRESULT Renderer::CompileShader(const char* szFileName, LPCSTR szEntryPoint, LPCSTR szShaderModel, void** ppShaderObject, int* pShaderObjectSize)
{
	// Lighting/post-process shaders use source-backed bytecode so tuning fixes cannot be hidden by stale .cso files.
	const std::string shaderName(szFileName);
	const std::string shaderFileName = std::filesystem::path(shaderName).filename().string();
#if defined(_DEBUG)
	if (shaderName == "Shader/litTexturePS.hlsl" && std::filesystem::exists("torch-shadow-before.enabled"))
	{
		auto code = StageResourceCache::Compile("TorchShadowBefore/litTexturePS.hlsl");
		auto* bytes = new unsigned char[code.size()];
		std::memcpy(bytes, code.data(), code.size());
		*ppShaderObject = bytes; *pShaderObjectSize = static_cast<int>(code.size());
		return S_OK;
	}
#endif
    if ((shaderName.find("litTexture") != std::string::npos && shaderName.find("unlit") == std::string::npos) ||
		shaderName.find("bloom") != std::string::npos || shaderName.find("fullscreenVS") != std::string::npos ||
		shaderFileName == "wallCullPointLightsPS.hlsl" || shaderFileName == "wallPbrPointLightsPS.hlsl" ||
		shaderFileName == "dungeonWallShadowVS.hlsl" ||
		shaderFileName == "shadowDepthVS.hlsl" || shaderFileName == "pbrShadowAlphaPS.hlsl" || shaderFileName == "pbrScreenEffectsPS.hlsl") {
        auto code = StageResourceCache::Compile(szFileName);
        auto* bytes = new unsigned char[code.size()];
        std::memcpy(bytes,code.data(),code.size());
        *ppShaderObject = bytes; *pShaderObjectSize = static_cast<int>(code.size());
        return S_OK;
    }
    //拡張子csoのファイル名を作成
	auto csoPath = std::filesystem::path(szFileName);
	csoPath.replace_extension(".cso");
	const std::string csoName = csoPath.string();
	const char* csoFileName = csoName.c_str();

	//csoファイルがあれば開く
	FILE* fp;
	int ret = fopen_s(&fp, csoFileName, "rb");
	if (ret == 0)
	{
		// ファイルサイズを取得
		fseek(fp, 0, SEEK_END);
		int size = ftell(fp);
		fseek(fp, 0, SEEK_SET);

		// バイナリデータを読み込み用にメモリ確保
		unsigned char* byteArray = new unsigned char[size];
		fread(byteArray, size, 1, fp);
		fclose(fp);

		// 呼び出し元にポインタとサイズを渡す
		*ppShaderObject = byteArray;
		*pShaderObjectSize = size;
	}
	//csoファイルがなければhlslファイルをコンパイルする
	else
	{
		HRESULT hr = S_OK;
		WCHAR	filename[512];
		size_t 	wLen = 0;
		int err = 0;

		// 文字コードを Shift-JIS → UTF-16 に変換
		setlocale(LC_ALL, "japanese");  // ロケールを設定（Windows特有）
		err = mbstowcs_s(&wLen, filename, 512, szFileName, _TRUNCATE);

		// シェーダーコンパイルオプションを設定
		DWORD dwShaderFlags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined( DEBUG ) || defined( _DEBUG )
		dwShaderFlags |= D3DCOMPILE_DEBUG; // デバッグビルドの場合はデバッグ情報も含める
#endif

		// コンパイル結果およびエラー情報格納用のBlob
		ID3DBlob* pErrorBlob = nullptr;
		ID3DBlob* pBlob = nullptr;

		// HLSLファイルをコンパイル
		hr = D3DCompileFromFile(
			filename,							// ファイル名
			nullptr,							// マクロ定義なし 
			D3D_COMPILE_STANDARD_FILE_INCLUDE,	// #include 対応 
			szEntryPoint,						// エントリーポイント名
			szShaderModel,						// シェーダーモデル
			dwShaderFlags,						// コンパイルフラグ
			0,									// エフェクトフラグ
			&pBlob,								// 成功時のコンパイル結果
			&pErrorBlob);						// コンパイルエラー出力

		// コンパイル失敗時のエラーメッセージを表示
		if (FAILED(hr))
		{
			if (pErrorBlob != nullptr) {
				MessageBoxA(NULL, (char*)pErrorBlob->GetBufferPointer(), "Error", MB_OK);
			}
			SAFE_RELEASE(pErrorBlob);
			SAFE_RELEASE(pBlob);

			return E_FAIL;
		}

		// エラーブロブがあれば解放
		if (pErrorBlob) pErrorBlob->Release();

		// コンパイル成功時のバイナリデータをコピーして呼び出し元に渡す
	
		*pShaderObjectSize = (int)(pBlob)->GetBufferSize();
		unsigned char* byteArray = new unsigned char[*pShaderObjectSize];
		memcpy(byteArray, pBlob->GetBufferPointer(), *pShaderObjectSize);
		*ppShaderObject = byteArray;
		SAFE_RELEASE(pBlob);

	}

	return S_OK;
}

//--------------------------------------------------------------------------------------
// 頂点シェーダーオブジェクトを生成する
//--------------------------------------------------------------------------------------
HRESULT Renderer::CreateVertexShader(ID3D11VertexShader** ppVertexShader, ID3D11InputLayout** ppVertexLayout, D3D11_INPUT_ELEMENT_DESC* pLayout, unsigned int numElements, const char* szFileName)
{
	if (!ppVertexShader || !ppVertexLayout || !szFileName || (numElements && !pLayout))
		return E_INVALIDARG;

	VertexShaderKey key{szFileName, {}};
	key.second.reserve(numElements);
	for (unsigned int i = 0; i < numElements; ++i)
	{
		const auto& element = pLayout[i];
		if (!element.SemanticName) return E_INVALIDARG;
		key.second.push_back({element.SemanticName, element.SemanticIndex, element.Format,
			element.InputSlot, element.AlignedByteOffset, element.InputSlotClass, element.InstanceDataStepRate});
	}

	ShaderBytes code;
	HRESULT hr = ReadShaderBytes(szFileName, "vs_5_0", code);
	if (FAILED(hr)) return hr;

	auto entry = g_VertexShaders.find(key);
	if (entry == g_VertexShaders.end() || entry->second.Bytecode != code)
	{
		VertexShaderResources resources;
		hr = m_pDevice->CreateVertexShader(code.data(), code.size(), nullptr, resources.Shader.GetAddressOf());
		if (FAILED(hr)) return hr;
		hr = m_pDevice->CreateInputLayout(pLayout, numElements, code.data(), code.size(), resources.Layout.GetAddressOf());
		if (FAILED(hr)) return hr;
		resources.Bytecode = std::move(code);
		entry = g_VertexShaders.insert_or_assign(std::move(key), std::move(resources)).first;
	}

	entry->second.Shader.CopyTo(ppVertexShader);
	return entry->second.Layout.CopyTo(ppVertexLayout);
}

//--------------------------------------------------------------------------------------
// ピクセルシェーダーオブジェクトを生成する
//--------------------------------------------------------------------------------------
HRESULT Renderer::CreatePixelShader(ID3D11PixelShader** ppPixelShader, const char* szFileName)
{
	if (!ppPixelShader || !szFileName) return E_INVALIDARG;

	ShaderBytes code;
	HRESULT hr = ReadShaderBytes(szFileName, "ps_5_0", code);
	if (FAILED(hr)) return hr;

	const std::string key(szFileName);
	auto entry = g_PixelShaders.find(key);
	if (entry == g_PixelShaders.end() || entry->second.Bytecode != code)
	{
		PixelShaderResources resources;
		hr = m_pDevice->CreatePixelShader(code.data(), code.size(), nullptr, resources.Shader.GetAddressOf());
		if (FAILED(hr)) return hr;
		resources.Bytecode = std::move(code);
		entry = g_PixelShaders.insert_or_assign(key, std::move(resources)).first;
	}

	return entry->second.Shader.CopyTo(ppPixelShader);
}

//--------------------------------------------------------------------------------------
//インデックスバッファを作成
//--------------------------------------------------------------------------------------
bool Renderer::CreateIndexBuffer(
	unsigned int indexnum,						// インデックス数
	void* indexdata,							// インデックスデータ格納メモリ先頭アドレス
	ID3D11Buffer** pIndexBuffer) {				// インデックスバッファ

	// インデックスバッファ生成
	D3D11_BUFFER_DESC bd;
	D3D11_SUBRESOURCE_DATA InitData;

	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DEFAULT;								// バッファ使用方
	bd.ByteWidth = sizeof(unsigned int) * indexnum;				// バッファの大き
	bd.BindFlags = D3D11_BIND_INDEX_BUFFER;						// インデックスバッファ
	bd.CPUAccessFlags = 0;										// CPUアクセス不要

	ZeroMemory(&InitData, sizeof(InitData));
	InitData.pSysMem = indexdata;

	HRESULT hr = m_pDevice->CreateBuffer(&bd, &InitData, pIndexBuffer);
	if (FAILED(hr)) {
		MessageBox(nullptr, "CreateBuffer(index buffer) error", "Error", MB_OK);
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------
//頂点バッファを作成
//--------------------------------------------------------------------------------------
bool Renderer::CreateVertexBuffer(
	unsigned int stride,				// １頂点当たりバイト数
	unsigned int vertexnum,				// 頂点数
	void* vertexdata,					// 頂点データ格納メモリ先頭アドレス
	ID3D11Buffer** pVertexBuffer) {		// 頂点バッファ

	HRESULT hr;

	// 頂点バッファ生成
	D3D11_BUFFER_DESC bd;
	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DEFAULT;				// バッファ使用方法
	bd.ByteWidth = stride * vertexnum;			// バッファの大きさ
	bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;	// 頂点バッファ
	bd.CPUAccessFlags = 0;						// CPUアクセス不要

	D3D11_SUBRESOURCE_DATA InitData;
	ZeroMemory(&InitData, sizeof(InitData));
	InitData.pSysMem = vertexdata;				// バッファの初期値

	hr = m_pDevice->CreateBuffer(&bd, &InitData, pVertexBuffer);		// バッファ生成
	if (FAILED(hr)) {
		MessageBox(nullptr, "CreateBuffer(vertex buffer) error", "Error", MB_OK);
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------
//頂点バッファを作成(CPU書き込み可能)
//--------------------------------------------------------------------------------------
bool Renderer::CreateVertexBufferWrite(
	unsigned int stride,				// １頂点当たりバイト数
	unsigned int vertexnum,				// 頂点数
	void* vertexdata,					// 頂点データ格納メモリ先頭アドレス
	ID3D11Buffer** pVertexBuffer) {		// 頂点バッファ

	HRESULT hr;

	// 頂点バッファ生成
	D3D11_BUFFER_DESC bd;
	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DYNAMIC;							// バッファ使用方法
	bd.ByteWidth = stride * vertexnum;						// バッファの大きさ
	bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;				// 頂点バッファ
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;				// CPUアクセス可能

	D3D11_SUBRESOURCE_DATA InitData;
	ZeroMemory(&InitData, sizeof(InitData));
	InitData.pSysMem = vertexdata;							// バッファの初期値

	hr = m_pDevice->CreateBuffer(&bd, &InitData, pVertexBuffer);		// バッファ生成
	if (FAILED(hr)) {
		MessageBox(nullptr, "CreateBuffer(vertex buffer) error", "Error", MB_OK);
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------
//コンスタントバッファを作成
//--------------------------------------------------------------------------------------
bool Renderer::CreateConstantBuffer(
	unsigned int bytesize,					// コンスタントバッファサイズ
	ID3D11Buffer** pConstantBuffer) {			// コンスタントバッファ

	// コンスタントバッファ生成
	D3D11_BUFFER_DESC bd;

	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DEFAULT;								// バッファ使用方法
	bd.ByteWidth = bytesize;									// バッファの大き
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;					// コンスタントバッファ
	bd.CPUAccessFlags = 0;										// CPUアクセス不要

	HRESULT hr = m_pDevice->CreateBuffer(&bd, nullptr, pConstantBuffer);
	if (FAILED(hr)) {
		MessageBox(nullptr, "CreateBuffer(constant buffer) error", "Error", MB_OK);
		return false;
	}

	return true;
}

//--------------------------------------------------------------------------------------
//コンスタントバッファを作成(CPU書き込み可能)
//--------------------------------------------------------------------------------------
bool Renderer::CreateConstantBufferWrite(
	unsigned int bytesize,					// コンスタントバッファサイズ
	ID3D11Buffer** pConstantBuffer) {			// コンスタントバッファ

	// コンスタントバッファ生成
	D3D11_BUFFER_DESC bd;

	ZeroMemory(&bd, sizeof(bd));
	bd.Usage = D3D11_USAGE_DYNAMIC;							// バッファ使用方法
	bd.ByteWidth = bytesize;									// バッファの大き
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;					// コンスタントバッファ
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;					// CPUアクセス可能

	HRESULT hr = m_pDevice->CreateBuffer(&bd, nullptr, pConstantBuffer);
	if (FAILED(hr)) {
		MessageBox(nullptr, "CreateBuffer(constant buffer) error", "Error", MB_OK);
		return false;
	}

	return true;
}

void Renderer::SetPointLights(const PointLighting::Constants& lights)
{
    m_pDeviceContext->UpdateSubresource(m_pPointLightBuffer, 0, nullptr, &lights, 0, 0);
    m_pDeviceContext->PSSetConstantBuffers(7, 1, &m_pPointLightBuffer);
}

void Renderer::SetPlayerFillLight(const PlayerFillLight::Constants& light)
{
    m_pDeviceContext->UpdateSubresource(m_pPlayerFillBuffer, 0, nullptr, &light, 0, 0);
    m_pDeviceContext->PSSetConstantBuffers(8, 1, &m_pPlayerFillBuffer);
}
