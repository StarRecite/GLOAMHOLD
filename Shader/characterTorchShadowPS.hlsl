#include "common.hlsl"

float4 main(in PS_IN input) : SV_Target
{
	const float x = abs(input.tex.x * 2.0f - 1.0f);
	const float y = saturate(input.tex.y);
	const float sideSoftness = 1.0f - smoothstep(0.48f, 1.0f, x);
	const float rootSoftness = smoothstep(0.0f, 0.07f, y);
	const float tipSoftness = 1.0f - smoothstep(0.62f, 1.0f, y);
	const float core = lerp(0.92f, 0.58f, y);
	const float alpha = input.col.a * sideSoftness * rootSoftness * tipSoftness * core;
	return float4(input.col.rgb, alpha);
}
