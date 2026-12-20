// Same GGX/Smith/Schlick response as other models. Blood is a dielectric.
Texture2D g_BloodWallNormal:register(t18);
Texture2D g_BloodFloorNormal:register(t19);
Texture2D g_BloodCeilingNormal:register(t20);
TextureCube g_BloodDiffuseEnvironment:register(t11);
TextureCube g_BloodSpecularEnvironment:register(t12);
Texture2D<float2> g_BloodBrdfLut:register(t17);
cbuffer BloodSurfaceBuffer:register(b10) {
    float4 BloodResponse; // wet/dry roughness, substrate following, meniscus
    float4 BloodStageNormals;
};
float3 BloodUnit(float3 v,float3 fallback) {float l=dot(v,v);return l>1e-16?v*rsqrt(l):fallback;}
float3 BloodMappedNormal(float3 p,float2 uv,float3 n,float3 decoded) {
    const float3 px=ddx(p),py=ddy(p);const float2 ux=ddx(uv),uy=ddy(uv);
    const float3 x=cross(py,n),y=cross(n,px);
    const float3 t=x*ux.x+y*uy.x,b=x*ux.y+y*uy.y;
    const float l=max(dot(t,t),dot(b,b));
    return l>1e-16?BloodUnit((t*decoded.x+b*decoded.y)*rsqrt(l)+n*max(decoded.z,1e-4),n):n;
}
ModelSurface ReadBloodSurface(float3 base,float3 p,float3 geometric,float2 maskUV,float4 receiver) {
    ModelSurface s=(ModelSurface)0;
    const int kind=(int)floor(receiver.z+.0001);
    const float wet=saturate(frac(receiver.z)/.49);
    float3 normal=geometric;
    [branch] if(kind>=0 && kind<3 && BloodStageNormals[kind]>0) {
        float3 encoded=kind==0?g_BloodWallNormal.Sample(g_SamplerState,receiver.xy).xyz:
            kind==1?g_BloodFloorNormal.Sample(g_SamplerState,receiver.xy).xyz:g_BloodCeilingNormal.Sample(g_SamplerState,receiver.xy).xyz;
        float3 decoded=encoded*2-1;
        decoded.xy*=BloodStageNormals[kind]*BloodResponse.z;
        normal=BloodMappedNormal(p,receiver.xy,geometric,decoded);
    }
    const float2 q=float2(frac(maskUV.x),maskUV.y)*2-1;
    const float bulge=BloodResponse.w*wet*saturate(1-dot(q,q));
    s.Normal=BloodMappedNormal(p,maskUV,normal,float3(q*bulge,1));
    s.View=BloodUnit(ModelEyeAndEnabled.xyz-p,geometric);
    s.Diffuse=PbrToLinear(base);s.F0=.04.xxx;
    const float roughness=clamp(lerp(BloodResponse.y,BloodResponse.x,wet),.06,1);
    s.AlphaSquared=roughness*roughness*roughness*roughness;
    return s;
}
float3 BloodEnvironment(ModelSurface s) {
    if(PbrScene.Environment.x<.5)return 0;
    float sn=0,cs=1;sincos(radians(PbrScene.Environment.z),sn,cs);
    float3 reflection=reflect(-s.View,s.Normal);
    reflection=float3(cs*reflection.x+sn*reflection.z,reflection.y,cs*reflection.z-sn*reflection.x);
    const float roughness=pow(s.AlphaSquared,.25);
    const float noV=saturate(dot(s.Normal,s.View));
    const float3 radiance=g_BloodSpecularEnvironment.SampleLevel(g_SamplerState,reflection,roughness*PbrScene.Environment.w).rgb;
    const float2 brdf=g_BloodBrdfLut.SampleLevel(g_SamplerState,float2(max(noV,.01),roughness),0);
    const float3 environmentNormal=float3(cs*s.Normal.x+sn*s.Normal.z,s.Normal.y,cs*s.Normal.z-sn*s.Normal.x);
    const float3 irradiance=g_BloodDiffuseEnvironment.SampleLevel(g_SamplerState,environmentNormal,0).rgb;
    return (irradiance*s.Diffuse*.96*PbrScene.EnvironmentMix.x+radiance*(s.F0*brdf.x+brdf.y)*PbrScene.EnvironmentMix.y)*PbrScene.Environment.y;
}
