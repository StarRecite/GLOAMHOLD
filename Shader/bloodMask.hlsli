// Authored procedural masks, no downloaded/external texture. Four irregular
// surface marks, compact flying drops and soft death mist; straight alpha.
float BloodHash(float n) { return frac(sin(n*91.73f+13.1f)*43758.5453f); }
float4 BloodColor(float2 uv) {
    float cell=floor(uv.x),seed=fmod(cell,4.0f)+1;
    float2 p=float2(frac(uv.x),uv.y)*2-1;
    float a=atan2(p.y,p.x),r=length(p);
    float edge=.48f+.065f*sin(a*5+seed*1.7f)+.045f*sin(a*9-seed);
    float mask=1-smoothstep(edge-.06f,edge+.02f,r);
    float3 tint=float3(.36f,.012f,.024f)*(0.86f+seed*.045f);
    if(cell>=8) {
        const float turbulence=.070f*sin(p.x*22+p.y*17+seed)+.045f*sin(p.y*35-p.x*12-seed);
        const float billow=r+turbulence+.12f*sin(a*5+seed)*r;
        mask=1-smoothstep(.09f,.95f,billow);
        mask*=mask;
        tint=float3(.57f,.018f,.037f);
    } else if(cell<4) {
        [unroll] for(int i=0;i<7;++i) {
            float angle=BloodHash(i+seed*11)*6.2831853f;
            float2 c=float2(cos(angle),sin(angle))*(.56f+.2f*BloodHash(i+seed*17));
            float size=.025f+.055f*BloodHash(i+seed*31);
            mask=max(mask,1-smoothstep(size*.5f,size,length(p-c)));
        }
        mask*=.78f+.22f*saturate(sin(p.x*21+seed)*sin(p.y*24-seed)*.5f+.5f);
    } else {
        // A solid small core, asymmetric tip; no circular smoke falloff.
        float2 q=p*float2(1,1.25f+.2f*p.x);
        mask=1-smoothstep(.55f,.67f,length(q));
    }
    clip(mask-.015f);
    return float4(tint,mask);
}
