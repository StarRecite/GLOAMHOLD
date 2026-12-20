#pragma once
#include "PointLighting.h"
#include "PlayerFillLight.h"
#define _CRT_SECURE_NO_WARNINGS
#include	<d3d11.h>
#include	<DirectXMath.h>
#include	<SimpleMath.h>
#include	<io.h>
#include	<string>
#include	<vector>
#include	<d3dcompiler.h>
#include	<locale.h>

//外部ライブラリ
#pragma comment(lib,"directxtk.lib")
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")

// Direct3D解放の簡略化マクロ
#define SAFE_RELEASE(p) { if( NULL != p ) { p->Release(); p = NULL; } }

// ３Ｄ頂点データ
struct VERTEX_3D
{
	DirectX::SimpleMath::Vector3 position;
	DirectX::SimpleMath::Vector3 normal;
	DirectX::SimpleMath::Color color;
	DirectX::SimpleMath::Vector2 uv;
};

// ブレンドステート
enum EBlendState {
	BS_NONE = 0,							// 半透明合成無し
	BS_ALPHABLEND,							// 半透明合成
	BS_ADDITIVE,							// 加算合成
	BS_SUBTRACTION,							// 減算合成
	MAX_BLENDSTATE
};

//平行光源
struct LIGHT
{
	BOOL Enable;//光を使うか否かのフラグ
	BOOL Dummy[3];
	DirectX::SimpleMath::Vector4 Direction;	//平行光源の方向
	DirectX::SimpleMath::Color Diffuse;		//平行光源の強さと色
	DirectX::SimpleMath::Color Ambient;	//環境光の強さと色

	
};

//サブセット
struct SUBSET {
	std::string MtrlName;				//マテリアル名
	unsigned int IndexNum = 0;			//インデックス数
	unsigned int VertexNum = 0;			//頂点数
	unsigned int IndexBase = 0;			//開始インデックス
	unsigned int VertexBase = 0;		//頂点ベース
	unsigned int MaterialIdx = 0;		//マテリアルの番号

};

//マテリアル
struct MATERIAL
{
	DirectX::SimpleMath::Color Ambient;	//環境反射
	DirectX::SimpleMath::Color Diffuse;		//拡散反射
	DirectX::SimpleMath::Color Specular;	//鏡面反射
	DirectX::SimpleMath::Color Emission;	//発光
	float Shininess;			//光沢の滑らかさ
	BOOL TextureEnable;		//テクスチャを使うか否かのフラグ
	BOOL Dummy[2];
	// x: model surface flags, y: perceptual roughness, z: metalness.
	DirectX::SimpleMath::Vector4 Pbr{};

};

struct SHADOW_CONSTANTS;
enum class ModelPbrTarget;

//-----------------------------------------------------------------------------
//Rendererクラス
//-----------------------------------------------------------------------------
class Renderer
{
private:

	static D3D_FEATURE_LEVEL       m_FeatureLevel;

	static ID3D11Device* m_pDevice;
	static ID3D11DeviceContext* m_pDeviceContext;
	static IDXGISwapChain* m_pSwapChain;
	static ID3D11RenderTargetView* m_pBackBufferView;
	static ID3D11RenderTargetView* m_pRenderTargetView;
	static ID3D11Texture2D* m_pHdrTexture;
	static ID3D11ShaderResourceView* m_pHdrShaderResourceView;
	static ID3D11Texture2D* m_pBloomTexture[2];
	static ID3D11RenderTargetView* m_pBloomRenderTargetView[2];
	static ID3D11ShaderResourceView* m_pBloomShaderResourceView[2];
	static ID3D11VertexShader* m_pFullscreenVertexShader;
	static ID3D11PixelShader* m_pFadePixelShader;
	static ID3D11BlendState* m_pFadeBlendState;
	static ID3D11PixelShader* m_pBloomExtractPixelShader;
	static ID3D11PixelShader* m_pBloomBlurPixelShader;
	static ID3D11PixelShader* m_pBloomCompositePixelShader;
	static ID3D11Buffer* m_pBloomBuffer;
	static ID3D11SamplerState* m_pBloomSamplerState;
	static ID3D11DepthStencilView* m_pDepthStencilView;
	static ID3D11DepthStencilView* m_pReadOnlyDepthView;
	static ID3D11ShaderResourceView* m_pScreenDepthView;
	static ID3D11RasterizerState* m_pRasterizerState;
	static ID3D11Texture2D* m_pShadowTexture;
	static ID3D11DepthStencilView* m_pShadowDepthStencilView;
	static ID3D11ShaderResourceView* m_pShadowShaderResourceView;
	static ID3D11SamplerState* m_pShadowSamplerState;
	static ID3D11RasterizerState* m_pShadowRasterizerState;
	static ID3D11Buffer* m_pShadowBuffer;
	static ID3D11VertexShader* m_pShadowVertexShader;
	static ID3D11InputLayout* m_pShadowVertexLayout;
	static D3D11_VIEWPORT m_MainViewport;
	static bool m_IsShadowPass;
	static int m_ShadowMapSize;
	static int m_ShadowDepthBias;
	static float m_ShadowSlopeBias;
	static int m_ShadowDrawCalls;
	static int m_ShadowCasterCount;
	static float m_ShadowPassMilliseconds;
	static bool m_WorldPostProcessEnabled;
	static bool m_CombatPostActive;
	static float m_AttackPostRemaining, m_AttackPostDuration, m_AttackPostStrength;
	static float m_ParryPostRemaining, m_ParryPostDuration, m_ParryPostStrength;
	static float m_HitPostRemaining, m_HitPostDuration, m_HitPostStrength;
	static float m_RipostePostRemaining, m_RipostePostDuration, m_RipostePostStrength;
	static bool m_DebugLayerEnabled;
	static DirectX::SimpleMath::Matrix m_LightViewProjection;
	static DirectX::SimpleMath::Matrix m_DirectionalLightViewProjection;
	static constexpr int MaxTorchShadowMaps = 3;
	static constexpr int TorchShadowMapSize = 512;
	static ID3D11Texture2D* m_pTorchShadowTexture;
	static ID3D11DepthStencilView* m_pTorchShadowDepthStencilView[MaxTorchShadowMaps];
	static ID3D11ShaderResourceView* m_pTorchShadowShaderResourceView;
	static DirectX::SimpleMath::Matrix m_TorchLightViewProjection[MaxTorchShadowMaps];
	static DirectX::SimpleMath::Vector4 m_TorchShadowParameters[MaxTorchShadowMaps];
	static int m_TorchShadowCount;
	static SHADOW_CONSTANTS m_ShadowConstants;

	static ID3D11Buffer* m_pWorldBuffer;
	static ID3D11Buffer* m_pViewBuffer;
	static ID3D11Buffer* m_pModelLightingBuffer;
	static ID3D11Buffer* m_pProjectionBuffer;

	static ID3D11Buffer* m_pPointLightBuffer;
	static ID3D11Buffer* m_pPlayerFillBuffer;
	static ID3D11Buffer* m_pLightBuffer;
	static ID3D11Buffer* m_pMaterialBuffer;
	static ID3D11Buffer* m_pTextureBuffer;

	static ID3D11DepthStencilState* m_pDepthStateEnable;
	static ID3D11DepthStencilState* m_pDepthStateDisable;

	static ID3D11BlendState* m_pBlendState[MAX_BLENDSTATE]; // ブレンド ステート;
	static ID3D11BlendState* m_pBlendStateATC;

	static DirectX::SimpleMath::Color m_ClearColor;
	static bool m_BlackWorldBackground;

	static HRESULT CreateRenderAndDepthResources();
	static HRESULT CreateBloomPipeline();
	static void ApplyBloom();
	static HRESULT CreateShadowPipeline();
	static HRESULT EnsureShadowMap(int mapSize);
	static HRESULT EnsureTorchShadowMaps();
	static void UploadShadowConstants();
	static HRESULT EnsureShadowRasterizer(int depthBias, float slopeScaledBias);
	static void UpdateShadowConstants(float strength, bool pcfEnabled, int pcfRadius, bool enabled,
		int dominantPointLightIndex = -1, float pointLightShadowAmount = 0.0f,
		const DirectX::SimpleMath::Vector3& playerFootPosition = DirectX::SimpleMath::Vector3::Zero,
		float contactShadowStrength = 0.0f, float contactShadowRadius = 1.0f);

public:

	static HRESULT Init();
	static void Uninit();
	static void SetPointLights(const PointLighting::Constants& lights);
	static void SetPlayerFillLight(const PlayerFillLight::Constants& light);
	static void SetWorldPostProcessEnabled(bool enabled) { m_WorldPostProcessEnabled = enabled; }
	static void SetCombatPostActive(bool enabled);
	static void TriggerAttackPost(float strength, float durationSec);
	static void TriggerParryPost(float strength, float durationSec);
	static void TriggerHitPost(float strength, float durationSec, bool riposte);
	static void DrawStart(bool blackWorldBackground);
	static bool DrawEnd(float fadeAlpha = 0.0f);
	static void DrawSceneFade(float alpha);
	static void DrawPbrTransparency();
	static void CompositeWorldBeforeUi();
	static bool BeginShadowPass(
		const DirectX::SimpleMath::Vector3& focusPosition,
		const DirectX::SimpleMath::Vector3& lightDirection,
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
		const DirectX::SimpleMath::Vector3& playerFootPosition,
		float contactShadowStrength,
		float contactShadowRadius);
	static void EndShadowPass();
	static void ResetTorchCharacterShadows();
	static bool BeginTorchCharacterShadowPass(int slot, int lightIndex,
		const DirectX::SimpleMath::Vector3& lightPosition,
		const DirectX::SimpleMath::Vector3& targetPosition,
		float farPlane, float opacity, int casterCount,
		int depthBias, float slopeScaledBias);
	static void EndTorchCharacterShadowPass();
	static void FinalizeTorchCharacterShadows(float distanceFadeStart, float borderFade);
	static void DisableShadow();
	static bool IsShadowPass() { return m_IsShadowPass; }
	static void SetShadowDepthShader();
	static void NotifyDrawCall();
	static ID3D11ShaderResourceView* GetShadowShaderResourceView() { return m_pShadowShaderResourceView; }
	static int GetShadowMapSize() { return m_ShadowMapSize; }
	static int GetShadowDrawCalls() { return m_ShadowDrawCalls; }
	static int GetShadowCasterCount() { return m_ShadowCasterCount; }
	static int GetTorchShadowCount() { return m_TorchShadowCount; }
	static float GetShadowPassMilliseconds() { return m_ShadowPassMilliseconds; }
	static bool IsDebugLayerEnabled() { return m_DebugLayerEnabled; }
	static const DirectX::SimpleMath::Matrix& GetLightViewProjection() { return m_LightViewProjection; }

	static HRESULT ResizeWindow(int width, int height);

	static void SetDepthEnable(bool Enable);

	static void SetATCEnable(bool Enable);

	static void SetWorldViewProjection2D();
	static void SetWorldMatrix(DirectX::SimpleMath::Matrix* WorldMatrix);
	static void SetViewMatrix(DirectX::SimpleMath::Matrix* ViewMatrix);
	static void SetModelPbrTarget(ModelPbrTarget target);
	static void SetProjectionMatrix(DirectX::SimpleMath::Matrix* ProjectionMatrix);

	static ID3D11Device* GetDevice(void) { return m_pDevice; }
	static ID3D11DeviceContext* GetDeviceContext(void) { return m_pDeviceContext; }
	static IDXGISwapChain* GetSwapChain(void) { return m_pSwapChain; }

	static HRESULT CompileShader(const char* szFileName, LPCSTR szEntryPoint, LPCSTR szShaderModel, void** ppShaderObject, int* pShaderObjectSize);
	static HRESULT CreateVertexShader(ID3D11VertexShader** ppVertexShader, ID3D11InputLayout** ppVertexLayout, D3D11_INPUT_ELEMENT_DESC* pLayout, unsigned int numElements, const char* szFileName);
	static HRESULT CreatePixelShader(ID3D11PixelShader** PixelShader, const char* FileName);

	static bool CreateIndexBuffer(unsigned int indexnum, void* indexdata, ID3D11Buffer** pIndexBuffer);
	static bool CreateVertexBuffer(unsigned int stride, unsigned int vertexnum, void* vertexdata, ID3D11Buffer** pVertexBuffer);
	static bool CreateVertexBufferWrite(unsigned int stride, unsigned int vertexnum, void* vertexdata, ID3D11Buffer** pVertexBuffer);

	static bool CreateConstantBuffer(unsigned int bytesize, ID3D11Buffer** pConstantBuffer);
	static bool CreateConstantBufferWrite(unsigned int bytesize, ID3D11Buffer** pConstantBuffer);

	static void SetLight(LIGHT light);
	static void SetClearColor(DirectX::SimpleMath::Color color);
	static void SetMaterial(MATERIAL Material);
	static void SetUV(float u,float v,float uw,float vh);

	//=============================================================================
	// ブレンド ステート設定
	//=============================================================================
	static void SetBlendState(int nBlendState)
	{
		if (nBlendState >= 0 && nBlendState < MAX_BLENDSTATE) {
			float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			m_pDeviceContext->OMSetBlendState(m_pBlendState[nBlendState], blendFactor, 0xffffffff);
		}
	}
};

struct SHADOW_CONSTANTS
{
	DirectX::SimpleMath::Matrix LightViewProjection;
	DirectX::SimpleMath::Vector4 Parameters;
	DirectX::SimpleMath::Vector4 PlayerShadowParameters;
	DirectX::SimpleMath::Vector4 PlayerFootPosition;
	DirectX::SimpleMath::Matrix TorchLightViewProjection[3];
	DirectX::SimpleMath::Vector4 TorchShadowParameters[3];
	// x: receiver distance-fade start / light range, y: projection-border fade width.
	DirectX::SimpleMath::Vector4 TorchShadowRenderingParameters;
};
