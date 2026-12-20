float PbrPower5(float x)
{
    const float x2 = x * x;
    return x2 * x2 * x;
}

float3 ThinFilmFresnel(float3 substrate, float cosIncident)
{
    // Three representative wavelengths in nm. Interface reflectance and path
    // difference drive a bounded RGB thin-film approximation.
    const float ior = Pbr.Film.y;
    const float r = (ior - 1.0) / (ior + 1.0);
    const float filmF0 = r * r;
    const float cosFilm = sqrt(saturate(1.0 - (1.0 - cosIncident * cosIncident) / (ior * ior)));
    const float interfaceReflectance = lerp(filmF0, 1.0, PbrPower5(1.0 - cosIncident));
    const float3 back = saturate(substrate) * (1 - interfaceReflectance);
    const float3 phase = 12.566371 * ior * Pbr.Film.z * cosFilm / float3(650, 510, 475);
    return saturate(interfaceReflectance + back + 2.0 * sqrt(interfaceReflectance * back) * cos(phase));
}

void ReadPbrExtras(inout TunedPbrSurface s, PbrTangentFrame frame, float2 uv)
{
    s.CoatNormal = s.GeometricNormal;
    if (Pbr.Coat.x > 0 && frame.Valid > 0 && Pbr.Coat.z > 0 && HasPbrMap(128u, Pbr.OtherMaps.z))
        s.CoatNormal = ApplyPbrNormal(frame, s.GeometricNormal, g_PbrCoatNormalMap.Sample(g_SamplerState, uv).xyz, Pbr.Coat.z);

    if (abs(Pbr.Coat.w) > .001 && frame.Valid > 0)
    {
        const float3 n = s.Brdf.Normal;
        const float3 t = PbrUnit(frame.T - n * dot(n, frame.T), float3(0, 0, 0));
        const float3 b = cross(n, t) * (dot(cross(n, t), frame.B) >= 0 ? 1.0 : -1.0);
        float sn, cs;
        sincos(radians(Pbr.Lobes.x), sn, cs);
        s.Tangent = cs * t + sn * b;
        s.Bitangent = -sn * t + cs * b;
    }
    s.BentNormal = s.Brdf.Normal;
    if (PbrScene.Environment.x > .5 && frame.Valid > 0 && HasPbrMap(256u, Pbr.OtherMaps.w))
        s.BentNormal = ApplyPbrNormal(frame, s.GeometricNormal, g_PbrBentNormalMap.Sample(g_SamplerState, uv).xyz, 1.0);

    float dielectric = .16 * Pbr.Shape.z * Pbr.Shape.z;
    if (Pbr.Modes.x < .5 && Pbr.Modes.y > 1.5 && Pbr.Transmission.x > 0)
    {
        const float ratio = (Pbr.Transmission.y - 1.0) / (Pbr.Transmission.y + 1.0);
        dielectric = ratio * ratio;
    }
    float3 specular = dielectric * Pbr.SpecTint.rgb * Pbr.SpecTint.w;
    if (HasPbrMap(16u, Pbr.BaseColor.w))
        specular *= lerp(.625, 4.0, g_ModelSpecularMap.Sample(g_SamplerState, uv).rgb);
    s.Brdf.F0 = lerp(saturate(specular), s.Base, s.Metallic);
}

float PbrGgxVisibility(float alphaSquared, float noV, float noL)
{
    const float smith = noL * sqrt(lerp(alphaSquared, 1.0, noV * noV)) +
        noV * sqrt(lerp(alphaSquared, 1.0, noL * noL));
    return .5 / max(smith, 1e-5);
}

float PbrGgxLobe(float alphaSquared, float noV, float noL, float noH)
{
    const float d = lerp(1.0, alphaSquared, noH * noH);
    return alphaSquared * PbrGgxVisibility(alphaSquared, noV, noL) / max(d * d, 1e-7);
}

float PbrAnisotropicLobe(TunedPbrSurface s, float3 l, float3 h, float noV, float noL, float noH)
{
    const float roughness = max(.045, s.Roughness);
    const float alpha = roughness * roughness;
    const float aspect = sqrt(1.0 - .85 * abs(Pbr.Coat.w));
    const float2 axes = max(float2(alpha / aspect, alpha * aspect), .002);
    const float2 widths = Pbr.Coat.w >= 0 ? axes : axes.yx;
    const float2 th = float2(dot(s.Tangent, h), dot(s.Bitangent, h)) / widths;
    const float norm = dot(th, th) + noH * noH;
    const float2 vl = float2(dot(s.Tangent, s.Brdf.View), dot(s.Bitangent, s.Brdf.View)) * widths;
    const float2 ll = float2(dot(s.Tangent, l), dot(s.Bitangent, l)) * widths;
    const float masking = noL * length(float3(vl, noV)) + noV * length(float3(ll, noL));
    return .5 / max(widths.x * widths.y * norm * norm * masking, 1e-7);
}

float3 EvaluateTunedPbr(TunedPbrSurface s, float3 l)
{
    const float3 n = s.Brdf.Normal;
    const float signedNoL = dot(n, l);
    const float noL = saturate(signedNoL);
    const float noV = max(saturate(dot(n, s.Brdf.View)), .001);
    const float3 h = PbrUnit(s.Brdf.View + l, n);
    const float noH = saturate(dot(n, h));
    const float voH = saturate(dot(s.Brdf.View, h));
    float3 fresnel = lerp(s.Brdf.F0, 1.0, PbrPower5(1.0 - voH));
    if (Pbr.Film.x > 0 && Pbr.Film.z > 0)
        fresnel = lerp(fresnel, ThinFilmFresnel(s.Brdf.F0, voH), Pbr.Film.x);

    float lobe = PbrGgxLobe(s.Brdf.AlphaSquared, noV, noL, noH);
    if (dot(s.Tangent, s.Tangent) > .5) lobe = PbrAnisotropicLobe(s, l, h, noV, noL, noH);
    if (Pbr.Lobes.z > 0)
        lobe = lerp(lobe, PbrGgxLobe(pow(max(.045, Pbr.Lobes.y), 4), noV, noL, noH), Pbr.Lobes.z);

    float3 diffuse = (1 - fresnel) * s.Brdf.Diffuse;
    if (Pbr.Lobes.w > 0)
        diffuse *= 1.0 + Pbr.Lobes.w * pow(saturate(dot(l, s.Brdf.View)), 10);
    const bool cloth = Pbr.Modes.x > .5 && Pbr.Modes.x < 1.5;
    const bool subsurface = Pbr.Modes.x >= 1.5 && Pbr.Modes.x < 2.5;
    float3 color = (diffuse + lobe * fresnel * (cloth ? .35 : 1.0)) * noL;
    if (cloth || any(Pbr.Sheen.rgb > 0))
    {
        const float3 sheen = any(Pbr.Sheen.rgb > 0) ? Pbr.Sheen.rgb : s.Base * .2;
        const float invAlpha = rcp(max(Pbr.Sheen.w * Pbr.Sheen.w, .04));
        const float charlie = (2 + invAlpha) * pow(max(1.0 - noH * noH, 1e-4), invAlpha * .5) * .5;
        const float visibility = rcp(max(4.0 * (noL + noV - noL * noV), .25));
        color += sheen * charlie * visibility * noL;
    }
    if (Pbr.DiffuseTransmission.w > 0)
        color += s.Brdf.Diffuse * Pbr.DiffuseTransmission.rgb *
            Pbr.DiffuseTransmission.w * saturate(-signedNoL);
    if (subsurface)
    {
        const float wrap = saturate((signedNoL + .5) / 1.5) - noL;
        const float scatter = pow(saturate(dot(s.Brdf.View, -l + n * .25)), Pbr.Subsurface.w);
        color += s.Brdf.Diffuse * Pbr.Subsurface.rgb *
            (max(wrap, 0.0) + scatter * (1.0 - Pbr.Modes.w) * .7);
    }
    if (Pbr.Coat.x > 0)
    {
        const float3 coatN = s.CoatNormal;
        const float coatNoL = saturate(dot(coatN, l));
        const float coatNoV = max(saturate(dot(coatN, s.Brdf.View)), .001);
        const float fc = Pbr.Coat.x * lerp(.04, 1.0, PbrPower5(1.0 - voH));
        color = color * (1.0 - fc) + fc * coatNoL *
            PbrGgxLobe(pow(max(.045, Pbr.Coat.y), 4), coatNoV, coatNoL, saturate(dot(coatN, h)));
    }
    return color;
}

#include "pbrTuningScreen.hlsli"
Texture2D g_PbrOpaqueBackground : register(t13);
Texture2D<float> g_PbrSceneDepth : register(t14);

float3 PbrRefractedSample(float3 position, float3 direction, float travel, float4 pixel)
{
    const float2 uv = PbrScreenUv(position + direction * travel);
    int2 samplePixel = int2(pixel.xy);
    if (all(uv >= 0) && all(uv < 1))
    {
        const int2 candidate = PbrPixel(uv);
        // Keep opaque foreground silhouettes out of a recessed surface.
        if (g_PbrSceneDepth.Load(int3(candidate, 0)) + .00015 >= pixel.z)
            samplePixel = candidate;
    }
    return PbrToLinear(g_PbrOpaqueBackground.Load(int3(samplePixel, 0)).rgb);
}

float3 PbrRefraction(TunedPbrSurface s, float3 position, float4 pixel, float3 lit)
{
    if (PbrScreenOptions.x < .5 || Pbr.Modes.x > .5 || Pbr.Modes.y < 1.5 || Pbr.Transmission.x <= 0)
        return lit;
    const float ior = Pbr.Transmission.y;
    const float thickness = Pbr.Transmission.z;
    const float3 viewToSurface = -s.Brdf.View;
    const float3 n = faceforward(s.Brdf.Normal, viewToSurface, s.GeometricNormal);
    const float3 direction = refract(viewToSurface, n, rcp(ior));
    float3 transmitted = PbrRefractedSample(position, direction, thickness, pixel);
    if (Pbr.Absorption.w > 0)
    {
        const float delta = (ior - 1) * Pbr.Absorption.w * .15;
        const float3 red = refract(viewToSurface, n, rcp(max(1.0, ior - delta)));
        const float3 blue = refract(viewToSurface, n, rcp(ior + delta));
        transmitted.r = PbrRefractedSample(position, red, thickness, pixel).r;
        transmitted.b = PbrRefractedSample(position, blue, thickness, pixel).b;
    }
    const float travel = (thickness + Pbr.Transmission.w) / max(abs(dot(n, direction)), .25);
    const float3 absorption = exp(-Pbr.Absorption.rgb * travel);
    const float fresnel = lerp(s.Brdf.F0.r, 1.0, PbrPower5(1.0 - abs(dot(n, s.Brdf.View))));
    const float transmission = saturate(Pbr.Transmission.x * (1.0 - s.Metallic) * (1.0 - fresnel));
    return lerp(lit, transmitted * absorption + s.Emission, transmission);
}
