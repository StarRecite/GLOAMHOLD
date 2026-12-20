#include "common.hlsl"
#include "pointLightLimits.hlsli"
#ifdef BLOOD_EFFECT
#include "bloodMask.hlsli"
#include "pbrTuningBuffers.hlsli"
#else
#include "pbrTuningBuffers.hlsli"
#include "pbrTuningScreen.hlsli"
#endif

Texture2D g_Texture : register(t0);
SamplerState g_SamplerState : register(s0);
Texture2D g_ShadowMap : register(t1);
Texture2DArray g_TorchShadowMaps : register(t2);
SamplerComparisonState g_ShadowSampler : register(s1);
#ifdef BLOOD_EFFECT
#include "modelPbr.hlsli"
#include "bloodSurface.hlsli"
#endif
#if !defined(BLOOD_EFFECT) && (!defined(WALL_POINT_LIGHT_CULLING) || defined(WALL_PBR_SURFACE))
#define USE_PBR_SURFACE 1
#include "modelPbr.hlsli"
#include "pbrTuningLighting.hlsli"
#endif

cbuffer ShadowBuffer : register(b6)
{
    matrix LightViewProjection;
    float4 ShadowParameters;
    // x: dominant Point Light index, y: torch shadow amount,
    // z: contact-shadow strength, w: contact-shadow radius.
    float4 PlayerShadowParameters;
    float4 PlayerFootPosition;
    matrix TorchLightViewProjection[3];
    float4 TorchShadowParameters[3];
    float4 TorchShadowRenderingParameters;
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

struct PointLight { float4 PositionRange; float4 ColorIntensity; };
cbuffer PointLightBuffer : register(b7) {
    PointLight PointLights[GLOAMHOLD_MAX_POINT_LIGHTS];
    int PointLightCount; float3 PointPadding;
};
#ifdef WALL_POINT_LIGHT_CULLING
// Keep the original indices so point lights still match their shadow slots.
cbuffer WallPointLightBuffer : register(b10) {
    uint4 WallPointLightIndices[GLOAMHOLD_MAX_POINT_LIGHTS / 4];
    uint WallPointLightCount;
    uint3 WallPointLightPadding;
};
#endif
// Dedicated local fill: never enters the torch flame or shadow-slot loop.
cbuffer PlayerFillBuffer : register(b8) {
    float4 PlayerFillPositionRange;
    float4 PlayerFillColorIntensity;
    float4 PlayerFillParameters;
};
float SampleShadow(float4 lightClipPosition)
{
    float result = 1.0f;
    if (ShadowParameters.w >= 0.5f && lightClipPosition.w > 0.0001f)
    {
        const float3 projected = lightClipPosition.xyz / lightClipPosition.w;
        const float2 uv = float2(projected.x * 0.5f + 0.5f, -projected.y * 0.5f + 0.5f);
        if (projected.z > 0.0f && projected.z < 1.0f && all(uv >= 0.0f) && all(uv <= 1.0f))
        {
            const int radius = clamp((int)ShadowParameters.z, 0, 2);
            float visibility = 0.0f;
            float sampleCount = 0.0f;
#ifdef WALL_POINT_LIGHT_CULLING
            [branch] if (radius == 1)
            {
                [unroll]
                for (int y = -1; y <= 1; ++y)
                {
                    [unroll]
                    for (int x = -1; x <= 1; ++x)
                    {
                        const float2 offset = float2((float)x, (float)y) * ShadowParameters.y;
                        visibility += g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler, uv + offset, projected.z);
                    }
                }
                sampleCount = 9.0f;
            }
            else
            {
#endif
            [unroll]
            for (int y = -2; y <= 2; ++y)
            {
                [unroll]
                for (int x = -2; x <= 2; ++x)
                {
                    if (abs(x) > radius || abs(y) > radius) continue;
                    const float2 offset = float2((float)x, (float)y) * ShadowParameters.y;
                    visibility += g_ShadowMap.SampleCmpLevelZero(g_ShadowSampler, uv + offset, projected.z);
                    sampleCount += 1.0f;
                }
            }
#ifdef WALL_POINT_LIGHT_CULLING
            }
#endif
            const float border = min(min(uv.x, uv.y), min(1.0f - uv.x, 1.0f - uv.y));
            // Hide the finite orthographic footprint without reducing shadows in its interior.
            result = lerp(1.0f, visibility / max(sampleCount, 1.0f), smoothstep(0.0f, 0.04f, border));
        }
    }
    return result;
}

float SampleTorchShadow(int slice, float4 lightClipPosition, float texelSize)
{
    float result = 1.0f;
    if (lightClipPosition.w > 0.0001f)
    {
        const float3 projected = lightClipPosition.xyz / lightClipPosition.w;
        const float2 uv = float2(projected.x * 0.5f + 0.5f, -projected.y * 0.5f + 0.5f);
        if (projected.z > 0.0f && projected.z < 1.0f && all(uv >= 0.0f) && all(uv <= 1.0f))
        {
            float visibility = 0.0f;
            [unroll] for (int y = -1; y <= 1; ++y)
            {
                [unroll] for (int x = -1; x <= 1; ++x)
                {
                    visibility += g_TorchShadowMaps.SampleCmpLevelZero(
                        g_ShadowSampler, float3(uv + float2(x, y) * texelSize, (float)slice), projected.z);
                }
            }
            const float border = min(min(uv.x, uv.y), min(1.0f - uv.x, 1.0f - uv.y));
            const float mapInterior = smoothstep(0.0f, TorchShadowRenderingParameters.y, border);
            result = lerp(1.0f, visibility / 9.0f, mapInterior);
        }
    }
    return result;
}

#ifdef WALL_POINT_LIGHT_CULLING
[earlydepthstencil]
#endif
float4 main(in LIT_PS_IN input
#ifndef BLOOD_EFFECT
    , out float4 surfaceData : SV_Target1
#endif
    ) : SV_Target0
{	
#ifndef BLOOD_EFFECT
    surfaceData = 0;
#endif
    float4 baseColor;
    
#ifdef BLOOD_EFFECT
    baseColor = BloodColor(input.tex);
#elif defined(WALL_POINT_LIGHT_CULLING)
    // The stage draws only textured, non-PBR stone batches with this shader.
    baseColor = g_Texture.Sample(g_SamplerState, input.tex);
#else
    if(Material.TextureEnable)
    {
        //Sample関数→テクスチャから該当のUV位置のピクセル色を取って来る
        baseColor = g_Texture.Sample(g_SamplerState, input.tex);
    }
    else
    {
        baseColor = Material.Diffuse;
    }

#endif
    float4 color = baseColor * input.col;
#ifdef BLOOD_EFFECT
    color = float4(baseColor.rgb * (input.directLight + Light.Ambient.rgb), baseColor.a * input.col.a);
#endif
#ifdef WALL_POINT_LIGHT_CULLING
    float visibility = 1.0f;
    const bool hasContactShadow = PlayerFootPosition.w >= 0.5f && PlayerShadowParameters.z > 0.0f;
    [branch] if (any(input.directLight != 0.0f) || hasContactShadow)
    {
        visibility = SampleShadow(input.shadowPosition);
    }
#else
    const float visibility = SampleShadow(input.shadowPosition);
#endif
    float shadowAmount = (1.0f - visibility) * ShadowParameters.x;
    color.rgb -= baseColor.rgb * input.directLight * shadowAmount;
    color.rgb = max(color.rgb, 0.0f);
    float3 normal = normalize(input.worldNormal);
#ifdef BLOOD_EFFECT
    const bool bloodPbr = PbrScene.Options.x > .5 && floor(input.col.z+.0001) < 5;
    ModelSurface bloodSurface=ReadBloodSurface(baseColor.rgb,input.worldPosition,normal,input.tex,input.col);
    if(bloodPbr) {
        normal=bloodSurface.Normal;
        color.rgb=(bloodSurface.Diffuse+bloodSurface.F0*.45)*Light.Ambient.rgb+BloodEnvironment(bloodSurface)
            +EvaluateModelLight(bloodSurface,BloodUnit(-Light.Direction.xyz,float3(0,1,0)))*Light.Diffuse.rgb*(1-shadowAmount);
    }
#endif
#ifndef BLOOD_EFFECT
    if (PbrScene.Reflections.x > .5)
        surfaceData = float4(PbrEncodeNormal(normal), .85, .04);
#endif
#ifdef USE_PBR_SURFACE
    const uint pbrFlags = (uint)Material.Pbr.x;
    const bool tuned = PbrSource.x > 0.5;
    const bool fixedComparison = tuned && PbrScene.Options.z > 0.5;
    const bool usePbr = tuned || (ModelEyeAndEnabled.w > 0.5f && (pbrFlags & 16u) != 0u);
    ModelSurface model = (ModelSurface)0;
    TunedPbrSurface surface = (TunedPbrSurface)0;
    if (tuned)
    {
        normal = PbrUnit(input.worldNormal, float3(0, 1, 0));
        PbrTangentFrame frame = (PbrTangentFrame)0;
        // This flag is uniform for the draw. Stone and other materials with
        // no tangent-space features do not need any UV derivatives.
        [branch] if (PbrSource.w > .5) frame = PbrFrame(input.worldPosition, input.tex, normal);
        const float4 base = TunedPbrBase(baseColor);
        surface = ReadTunedPbr(base.rgb, normal, input.worldPosition, input.tex, frame);
#ifndef WALL_PBR_SURFACE
        if (Pbr.Modes.y > 0.5 && Pbr.Modes.y < 1.5)
            clip(base.a * Pbr.Occlusion.w - Pbr.Modes.z);
#endif
        if (PbrScene.Options.y > 0.5) return PbrDiagnostic(surface);
        color.a = input.col.a * (Pbr.Modes.y > 1.5 ? base.a * Pbr.Occlusion.w : 1.0);
        if (Pbr.Modes.x > 2.5)
        {
            surfaceData = 0;
            return float4(lerp(PbrToDisplay(surface.Base + surface.Emission), Pbr.PostLighting.rgb, Pbr.PostLighting.w), color.a);
        }
        ReadPbrExtras(surface, frame, input.tex);
        model = surface.Brdf;
        normal = model.Normal;
        if (PbrScene.Reflections.x > .5)
            surfaceData = float4(PbrEncodeNormal(normal), surface.Roughness, dot(model.F0, float3(.2126, .7152, .0722)));
        baseColor.rgb = PbrToDisplay(base.rgb);
        const float3 ambient = fixedComparison ? 0.22.xxx : Light.Ambient.rgb;
        const float3 directional = fixedComparison ? float3(-.43,.84,-.30) : -Light.Direction.xyz;
        const float3 direct = fixedComparison ? 1.2.xxx : Light.Diffuse.rgb;
        const float3 direction = PbrUnit(directional, float3(0,1,0));
        shadowAmount *= fixedComparison ? 0.0 : Pbr.Occlusion.z;
        const float ambientRetention = PbrScene.Environment.x > .5 ? PbrScene.EnvironmentMix.z : 1.0;
        color.rgb = (model.Diffuse + model.F0 * .45) * ambient * surface.Ao * ambientRetention + surface.Emission;
        const float3 response = PbrSource.z > .5 ? EvaluateTunedPbr(surface, direction) : EvaluateModelLight(model, direction);
        color.rgb += response * direct * (1.0 - shadowAmount);
        if (!fixedComparison)
        {
            const float3 environmentLight = PbrEnvironmentLighting(surface);
            color.rgb += environmentLight;
            color.rgb += PbrLocalLight(surface, input.worldPosition, PbrScene.PointPositionRange, PbrScene.PointColor, false);
            color.rgb += PbrLocalLight(surface, input.worldPosition, PbrScene.SpotPositionRange, PbrScene.SpotColor, true);
        }
    }
    else if (usePbr)
    {
        model = ReadModelSurface(pbrFlags, PbrToLinear(baseColor.rgb), normal, input.worldPosition, input.tex);
        normal = model.Normal;
        if (PbrScene.Reflections.x > .5)
            surfaceData = float4(PbrEncodeNormal(normal), pow(model.AlphaSquared, .25),
                dot(model.F0, float3(.2126, .7152, .0722)));
        // The ambient scene color also approximates broad environment reflection
        // for metals, which have little or no diffuse response.
        color.rgb = (model.Diffuse + model.F0 * 0.45f) * Light.Ambient.rgb * ModelAmbientFactor + Material.Emission.rgb;
        const float3 directional = -Light.Direction.xyz;
        const float3 direction = directional * rsqrt(max(dot(directional, directional), 1e-8f));
        color.rgb += EvaluateModelLight(model, direction) * Light.Diffuse.rgb * (1.0f - shadowAmount);
    }
#endif
#ifdef WALL_POINT_LIGHT_CULLING
    [loop] for (uint wallLight = 0; wallLight < min(WallPointLightCount, (uint)GLOAMHOLD_MAX_POINT_LIGHTS); ++wallLight) {
        const int i = (int)WallPointLightIndices[wallLight >> 2][wallLight & 3];
#else
    [loop] for (int i = 0; i < min(PointLightCount, GLOAMHOLD_MAX_POINT_LIGHTS); ++i) {
#endif
#ifdef USE_PBR_SURFACE
        if (fixedComparison) break;
#endif
        float3 delta = PointLights[i].PositionRange.xyz - input.worldPosition;
        float distanceSquared = dot(delta, delta);
        float range = max(PointLights[i].PositionRange.w, 0.1f);
        if (distanceSquared >= range * range) continue;
        float distanceToLight = sqrt(max(distanceSquared, 0.0001f));
        float attenuation = saturate(1.0f - distanceToLight / range);
        attenuation *= attenuation;
#ifdef WALL_POINT_LIGHT_CULLING
        float diffuse = saturate(dot(normal, delta / distanceToLight));
        float torchVisibility = 1.0f;
        [loop] for (int shadowSlot = 0; shadowSlot < 3; ++shadowSlot)
        {
            const float4 shadow = TorchShadowParameters[shadowSlot];
            if (shadow.w < 0.5f || abs(shadow.x - (float)i) > 0.25f) continue;
            const float distanceFade = 1.0f - smoothstep(
                TorchShadowRenderingParameters.x, 1.0f, distanceToLight / range);
            const float4 torchClip = shadowSlot == 0 ? input.torchShadowPosition0 :
                (shadowSlot == 1 ? input.torchShadowPosition1 : input.torchShadowPosition2);
            const float mapVisibility = SampleTorchShadow(shadowSlot, torchClip, shadow.z);
            const float coverage = (1.0f - mapVisibility) *
                min(saturate(shadow.y), 0.80f) * distanceFade;
            torchVisibility *= 1.0f - coverage;
        }
#else
        // Evaluate at the receiving surface, not only at the character used to
        // select the map. Both direct light and its shadow reach zero at Range.
        const float distanceFade = 1.0f - smoothstep(
            TorchShadowRenderingParameters.x, 1.0f, distanceToLight / range);
        float diffuse = saturate(dot(normal, delta / distanceToLight));
		float torchVisibility = 1.0f;
		[unroll] for (int shadowSlot = 0; shadowSlot < 3; ++shadowSlot)
		{
			if (TorchShadowParameters[shadowSlot].w < 0.5f ||
				abs(TorchShadowParameters[shadowSlot].x - (float)i) > 0.25f) continue;
			float4 torchClip = shadowSlot == 0 ? input.torchShadowPosition0 :
				(shadowSlot == 1 ? input.torchShadowPosition1 : input.torchShadowPosition2);
			const float mapVisibility = SampleTorchShadow(shadowSlot, torchClip, TorchShadowParameters[shadowSlot].z);
			const float coverage = (1.0f - mapVisibility) *
                min(saturate(TorchShadowParameters[shadowSlot].y), 0.80f) * distanceFade;
			torchVisibility *= 1.0f - coverage;
		}
#endif
		float3 response = baseColor.rgb * diffuse;
#ifdef BLOOD_EFFECT
        if(bloodPbr)response=EvaluateModelLight(bloodSurface,delta/distanceToLight);
#endif
#ifdef USE_PBR_SURFACE
        if (usePbr)
            response = tuned && PbrSource.z > .5 ? EvaluateTunedPbr(surface, delta / distanceToLight)
                : EvaluateModelLight(model, delta / distanceToLight);
        if (tuned) torchVisibility = lerp(1.0, torchVisibility, Pbr.Occlusion.z);
#endif
		color.rgb += response * PointLights[i].ColorIntensity.rgb *
			PointLights[i].ColorIntensity.w * attenuation * torchVisibility;
#ifndef BLOOD_EFFECT
        // Small emissive flame at the actual fixture; depth-tested with scene geometry.
#ifdef USE_PBR_SURFACE
        if (!usePbr)
#endif
        {
            const float3 flameOffset = delta / float3(0.18f, 0.40f, 0.18f);
#ifdef WALL_POINT_LIGHT_CULLING
            // exp(-128) rounds to zero even with float subnormals.
            const float flameDistanceSquared = dot(flameOffset, flameOffset);
            [branch] if (flameDistanceSquared < 128.0f)
            {
                const float flame = exp(-flameDistanceSquared);
                color.rgb += PointLights[i].ColorIntensity.rgb * flame * 2.0f;
            }
#else
            const float flame = exp(-dot(flameOffset, flameOffset));
            color.rgb += PointLights[i].ColorIntensity.rgb * flame * 2.0f;
#endif
        }
#endif
    }
	// Do not multiply the completed color by the torch mask: Ambient,
#ifdef BLOOD_EFFECT
    if(bloodPbr)color.rgb=PbrToDisplay(color.rgb);
#endif
    // directional illumination and every other torch must keep their own energy.

#ifdef USE_PBR_SURFACE
    // The existing HDR composite expects display-space colors. Convert once
    // before applying the shared readability fill and contact-shadow masks.
#ifndef WALL_PBR_SURFACE
    if (tuned) color.rgb = PbrRefraction(surface, input.worldPosition, input.pos, color.rgb);
#endif
    if (usePbr) color.rgb = PbrToDisplay(color.rgb);
#endif

    if (PlayerFillColorIntensity.w > 0.0f
#ifdef USE_PBR_SURFACE
        && !fixedComparison
#endif
        )
    {
        const float3 delta = PlayerFillPositionRange.xyz - input.worldPosition;
        const float distanceToLight = length(delta);
        const float range = max(PlayerFillPositionRange.w, 0.1f);
        const float falloff = saturate(1.0f - distanceToLight / range);
        // Small diffuse wrap lights the torso from within; no specular flare.
        const float diffuse = lerp(PlayerFillParameters.y, 1.0f,
            saturate(dot(normal, delta / max(distanceToLight, 0.0001f))));
        float3 fill = baseColor.rgb * PlayerFillColorIntensity.rgb *
            PlayerFillColorIntensity.w * falloff * falloff * diffuse;
        const float brightest = max(color.r, max(color.g, color.b));
        const float headroom = max(0.0f, PlayerFillParameters.x - brightest);
        fill *= saturate(headroom / 0.25f);
        const float peakFill = max(fill.r, max(fill.g, fill.b));
        color.rgb += fill * min(1.0f, headroom / max(peakFill, 0.0001f));
    }

    // Reinforce only the floor immediately below the player's feet. The real
    // Shadow Map visibility keeps this soft contact patch attached to the caster,
    // while the normal/height masks prevent it from staining nearby walls.
    if (PlayerFootPosition.w >= 0.5f && PlayerShadowParameters.z > 0.0f
#ifdef USE_PBR_SURFACE
        && !fixedComparison
#endif
        )
    {
        const float3 fromFoot = input.worldPosition - PlayerFootPosition.xyz;
        const float radius = max(PlayerShadowParameters.w, 0.05f);
        const float floorMask = smoothstep(0.55f, 0.85f, normal.y);
        const float heightMask = 1.0f - smoothstep(0.12f, 0.55f, abs(fromFoot.y));
        const float radialMask = exp(-dot(fromFoot.xz, fromFoot.xz) / (radius * radius));
        const float shadowMask = 0.35f + 0.65f * (1.0f - visibility);
        const float contact = saturate(PlayerShadowParameters.z * floorMask * heightMask * radialMask * shadowMask);
        color.rgb *= 1.0f - contact
#ifdef USE_PBR_SURFACE
            * (tuned ? Pbr.Occlusion.z : 1.0)
#endif
            ;
    }

#ifdef USE_PBR_SURFACE
    if (tuned) color.rgb = lerp(color.rgb, Pbr.PostLighting.rgb, Pbr.PostLighting.w);
    if (PbrScene.Options.x > .5f && ModelRimRole > 1.5f && ModelRimRole < 2.5f &&
        PbrScene.EnemyFill.w > 0.0f && !fixedComparison)
    {
        const float3 delta = ModelEyeAndEnabled.xyz - input.worldPosition;
        const float distance = length(delta);
        const float range = max(PbrScene.EnemyFillControl.x, 1.0f);
        const float falloff = saturate((range - distance) / max(range * .5f, 1.0f));
        const float facing = saturate(dot(normal, delta / max(distance, .001f)));
        const float3 fill = baseColor.rgb * PbrScene.EnemyFill.rgb *
            PbrScene.EnemyFill.w * falloff * (.35f + .65f * facing);
        const float brightest = max(color.r, max(color.g, color.b));
        const float headroom = max(0.0f, PbrScene.EnemyFillControl.y - brightest);
        color.rgb += fill * min(1.0f, headroom / max(max(fill.r, max(fill.g, fill.b)), 1e-5f));
    }
    // The role comes from the character/weapon draw call. This remains in the
    // ordinary depth-tested surface pass, so walls still hide the rim.
    if (PbrScene.Options.x > .5f && PbrScene.RimControl.x > .5f &&
        ModelRimRole > .5f && !fixedComparison)
    {
        const float4 rimSettings = ModelRimRole < 1.5f ? PbrScene.RimPlayer :
            (ModelRimRole < 2.5f ? PbrScene.RimEnemy : PbrScene.RimSword);
        const float roleEnabled = ModelRimRole < 1.5f ? PbrScene.RimRoles.x :
            (ModelRimRole < 2.5f ? PbrScene.RimRoles.y : PbrScene.RimRoles.z);
        const float3 towardEye = ModelEyeAndEnabled.xyz - input.worldPosition;
        const float3 viewDirection = towardEye * rsqrt(max(dot(towardEye, towardEye), 1e-8f));
        const float edge = 1.0f - saturate(dot(normal, viewDirection));
        const float widthScale = ModelRimRole < 1.5f ? PbrScene.RimWidthScale.x :
            (ModelRimRole < 2.5f ? PbrScene.RimWidthScale.y : PbrScene.RimWidthScale.z);
        const float width = clamp(PbrScene.RimControl.y * widthScale, .02f, .6f);
        float materialScale = tuned ? Pbr.Rim.x : 1.0f;
        if (tuned && Pbr.Modes.x > .5f && Pbr.Modes.x < 1.5f)
            materialScale *= PbrScene.RimControl.z;
        const float rim = smoothstep(1.0f - width, 1.0f, edge);
        const float3 addition = rimSettings.rgb * rimSettings.w * materialScale * rim * roleEnabled;
        const float brightest = max(color.r, max(color.g, color.b));
        const float headroom = max(0.0f, PbrScene.RimControl.w - brightest);
        color.rgb += addition * min(1.0f, headroom / max(max(addition.r, max(addition.g, addition.b)), 1e-5f));
    }
#endif
    return color;
}

