#include "common.hlsl"
struct VS_OUT { float4 pos : SV_POSITION; float4 col : COLOR0; float2 uv : TEXCOORD0; nointerpolation float spark : TEXCOORD1; };
// This unlit mesh uses normal.x only as a body (0) / spark (1) tag.
VS_OUT main(VS_IN input) { VS_OUT o; o.pos = mul(mul(mul(input.pos, World), View), Projection); o.col = input.col; o.uv = input.tex; o.spark=input.nrm.x; return o; }
