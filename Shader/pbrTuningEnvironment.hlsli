TextureCube g_PbrDiffuseEnvironment : register(t11);
TextureCube g_PbrSpecularEnvironment : register(t12);
Texture2D<float2> g_PbrBrdfLut : register(t17);

float3 RotatePbrEnvironment(float3 direction)
{
    float sn, cs;
    sincos(radians(PbrScene.Environment.z), sn, cs);
    return float3(cs * direction.x + sn * direction.z, direction.y, cs * direction.z - sn * direction.x);
}

float3 PbrEnvironmentLighting(TunedPbrSurface s)
{
    if (PbrScene.Environment.x < .5) return 0;
    const float3 n = s.Brdf.Normal;
    const float noV = saturate(dot(n, s.Brdf.View));
    const float3 reflection = RotatePbrEnvironment(reflect(-s.Brdf.View, n));
    const float3 irradiance = g_PbrDiffuseEnvironment.SampleLevel(g_SamplerState, RotatePbrEnvironment(s.BentNormal), 0).rgb;
    const float level = s.Roughness * PbrScene.Environment.w;
    const float3 reflected = g_PbrSpecularEnvironment.SampleLevel(g_SamplerState, reflection, level).rgb;
    const float3 fresnel = lerp(s.Brdf.F0, 1.0, PbrPower5(1.0 - noV));
    const float2 brdf = g_PbrBrdfLut.SampleLevel(g_SamplerState,
        float2(max(noV, .01), max(s.Roughness, .04)), 0);
    const float3 diffuse = irradiance * s.Brdf.Diffuse * (1.0 - fresnel) * PbrScene.EnvironmentMix.x;
    float3 specular = reflected * (s.Brdf.F0 * brdf.x + brdf.y) * PbrScene.EnvironmentMix.y;
    if (Pbr.Coat.x > 0)
    {
        const float3 coat = RotatePbrEnvironment(reflect(-s.Brdf.View, s.CoatNormal));
        const float fresnel = Pbr.Coat.x * lerp(.04, 1.0, PbrPower5(1.0 - saturate(dot(s.CoatNormal, s.Brdf.View))));
        specular = lerp(specular, g_PbrSpecularEnvironment.SampleLevel(g_SamplerState, coat,
            Pbr.Coat.y * PbrScene.Environment.w).rgb * PbrScene.EnvironmentMix.y, fresnel);
    }
    return (diffuse + specular) * s.Ao * PbrScene.Environment.y;
}

float3 PbrLocalLight(TunedPbrSurface s, float3 world, float4 location, float4 color, bool spot)
{
    if (color.w <= 0) return 0;
    const float3 delta = location.xyz - world;
    const float distance = length(delta);
    if (distance >= location.w) return 0;
    const float3 l = delta / max(distance, .001);
    float attenuation = 1.0 - distance / location.w;
    attenuation *= attenuation;
    if (spot)
    {
        const float3 aim = PbrUnit(PbrScene.SpotDirection.xyz, float3(0, -1, 0));
        const float angle = radians(PbrScene.SpotDirection.w);
        attenuation *= smoothstep(cos(angle), cos(angle * .65), dot(-l, aim));
    }
    const float3 response = PbrSource.z > .5 ? EvaluateTunedPbr(s, l) : EvaluateModelLight(s.Brdf, l);
    return color.rgb * color.w * attenuation * response;
}
