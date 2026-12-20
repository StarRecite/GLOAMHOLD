#include "common.hlsl"

PS_IN main(in VS_IN input)
{
	PS_IN output;
	matrix wvp = mul(mul(World, View), Projection);
	output.pos = mul(input.pos, wvp);
	output.tex = input.tex;
	output.col = input.col;
	return output;
}
