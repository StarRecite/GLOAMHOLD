#include "common.hlsl"
// Small bounded world-space ribbons; no texture, bloom or full-screen pass.
float4 main(PS_IN input) : SV_Target { return input.col; }
