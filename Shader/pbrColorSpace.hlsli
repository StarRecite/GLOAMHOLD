#ifndef PBR_COLOR_SPACE
#define PBR_COLOR_SPACE
float3 PbrToLinear(float3 color)
{
    color = max(color, 0.0f);
    return lerp(color / 12.92f, pow((color + 0.055f) / 1.055f, 2.4f), step(0.04045f, color));
}

float3 PbrToDisplay(float3 color)
{
    color = max(color, 0.0f);
    return lerp(color * 12.92f, 1.055f * pow(color, 1.0f / 2.4f) - 0.055f, step(0.0031308f, color));
}
#endif
