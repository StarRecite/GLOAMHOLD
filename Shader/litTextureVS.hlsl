#include "common.hlsl"

cbuffer ShadowBuffer : register(b6)
{
    matrix LightViewProjection;
    float4 ShadowParameters;
    float4 PlayerShadowParameters;
    float4 PlayerFootPosition;
    matrix TorchLightViewProjection[3];
    float4 TorchShadowParameters[3];
}

struct LIT_PS_IN
{
    float4 pos : SV_POSITION;
    float4 col : COLOR0;
    float2 tex : TEXCOORD0;
    float4 shadowPosition : TEXCOORD1;
    float3 directLight : TEXCOORD2;
    float3 worldPosition : TEXCOORD3;
    float3 worldNormal : TEXCOORD4;
    float4 torchShadowPosition0 : TEXCOORD5;
    float4 torchShadowPosition1 : TEXCOORD6;
    float4 torchShadowPosition2 : TEXCOORD7;
};

LIT_PS_IN main(in VS_IN input)
{
    LIT_PS_IN output = (LIT_PS_IN)0;

	//positoin=============================
	// ワールド、ビュー、プロジェクション行列を掛け合わせて座標変換を行う
	matrix wvp;
	wvp = mul(World, View);
	wvp = mul(wvp, Projection);
    output.pos = mul(input.pos, wvp);
	
	//color=============================
	// 法線ベクトルの変換と正規化を行う
// 入力された法線をワールド空間に変換し、正規化する
    float4 normal = float4(input.nrm.xyz, 0.0); // 入力法線をfloat4に変換（w=0）
    float4 worldNormal = mul(normal, World); // 法線をワールド空間に変換
    worldNormal = normalize(worldNormal); // 法線ベクトルを正規化

// 光源方向と法線ベクトルの内積を計算して拡散光を求める
    float d = -dot(Light.Direction.xyz, worldNormal.xyz); // 光の方向と法線の内積を計算

    d = saturate(d); // dの値を0?1にクランプ
    output.directLight = input.col.xyz * d * Light.Diffuse.xyz;
    output.col.xyz = output.directLight; // 拡散光の影響を乗算
    output.col.xyz += input.col.xyz * Light.Ambient.xyz; // アンビエント光を加算
    output.col.xyz += Material.Emission.xyz;
    output.col.a = input.col.a*Material.Diffuse.a; // アルファ値はそのまま使用
	
	//texture=============================
	// テクスチャ座標はそのまま使用
    output.tex = input.tex;
    const float4 worldPosition = mul(input.pos, World);
    output.shadowPosition = mul(worldPosition, LightViewProjection);
    output.worldPosition = worldPosition.xyz;
    output.worldNormal = worldNormal.xyz;
	output.torchShadowPosition0 = mul(worldPosition, TorchLightViewProjection[0]);
	output.torchShadowPosition1 = mul(worldPosition, TorchLightViewProjection[1]);
	output.torchShadowPosition2 = mul(worldPosition, TorchLightViewProjection[2]);
	
    return output;
}

