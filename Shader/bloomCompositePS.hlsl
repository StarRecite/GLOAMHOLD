Texture2D SceneTexture : register(t0); Texture2D BloomTexture : register(t1); SamplerState LinearSampler : register(s0);
cbuffer BloomConstants : register(b6) { float2 TexelSize; float Threshold; float Intensity; float BlurRadius; float BloomEnabled; float BlackWorldBackground; float Padding; float AttackPulse; float ParryPulse; float HitPulse; float RipostePulse; }
#include "pbrTuningPost.hlsli"
Texture2D ScreenEffectDelta : register(t16);
float3 CombatPost(float3 color, float2 uv) {
    const float edge = saturate(dot((uv - .5f) * 1.45f, (uv - .5f) * 1.45f));
    color *= 1.f - edge * (AttackPulse * .24f + ParryPulse * .18f + HitPulse * .15f + RipostePulse * .22f);
    color += AttackPulse * float3(.12f,.045f,.018f) * (1.f-edge*.5f);
    color += ParryPulse * float3(.11f,.17f,.22f) * (1.f-edge*.5f);
    color += HitPulse * float3(.18f,.09f,.035f) * (1.f-edge*.5f);
    color += RipostePulse * float3(.26f,.045f,.025f) * (1.f-edge*.4f);
    return saturate(color);
}
float4 main(float4 pos:SV_POSITION,float2 uv:TEXCOORD0):SV_TARGET {
    // Existing scene textures were authored for the old direct LDR output.
    // A second display-gamma conversion lifted every dark value, even with Bloom disabled.
    // The stage clears uncovered pixels to black. Keep the blurred torch
    // glow within the scene instead of adding it to the space outside.
    float3 scene;
    if (BlackWorldBackground > 0.5f) {
        scene = SceneTexture.Load(int3(int2(pos.xy), 0)).rgb;
        if (all(scene == 0.0f)) return float4(0, 0, 0, 1);
    } else {
        scene = SceneTexture.Sample(LinearSampler, uv).rgb;
    }
    const float3 bloom = BloomEnabled > 0 ? BloomTexture.Sample(LinearSampler,uv).rgb * Intensity * BloomEnabled : 0;
    if (PbrScene.Options.x < .5 || PbrScene.Options.y > .5 || PbrScene.Options.z > .5)
        return float4(CombatPost(saturate(scene + bloom),uv), 1);
    const bool fog = PbrScene.Fog.x > .5;
    const bool screenEffects = PbrScene.Reflections.x > .5;
    const bool grade = PbrScene.Options.w > .5;
    if (!grade && !fog && !screenEffects) return float4(CombatPost(saturate(scene + bloom),uv), 1);

    // World shaders and legacy effects share a display-referred float HDR target.
    // Decode for linear grading and depth effects, then encode once for the backbuffer.
    float3 radiance = PbrToLinear(scene + bloom);
    if (screenEffects) radiance = max(0, radiance + ScreenEffectDelta.SampleLevel(LinearSampler, uv, 0).rgb);
    if (fog)
    {
        const float depth = ReadSceneDepth(uv);
        if (depth < 1)
        {
            const float3 world = PbrWorldPosition(uv, depth);
            const float distance = max(0.0, length(world - PbrEye.xyz) - PbrScene.Fog.z);
            radiance = lerp(PbrScene.FogColor.rgb, radiance, exp(-distance * PbrScene.Fog.y));
        }
    }
    return float4(CombatPost(saturate(PbrToDisplay(grade ? GradeScene(radiance) : radiance)),uv), 1);
}
