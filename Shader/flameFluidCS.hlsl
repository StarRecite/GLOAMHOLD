// One shared 2D flame field. State = velocity.xy, density, temperature.
// Every pass reads SRVs and writes a different UAV; the host swaps ping-pong textures.
Texture2D<float4> StateSrc : register(t0);
Texture2D<float> ScalarSrc : register(t1);
Texture2D<float> AuxSrc : register(t2);
RWTexture2D<float4> StateOut : register(u0);
RWTexture2D<float> ScalarOut : register(u1);
cbuffer FluidParameters : register(b0)
{
    float4 GridPassDtTime; // grid size, pass, seconds, accumulated seconds
    float4 Source;         // density/sec, temperature/sec, unused, unused
    float4 Force;          // buoyancy, initial upward speed, vorticity, unused
    float4 Decay;          // density/sec, temperature/sec, unused, unused
};
int N() { return (int)GridPassDtTime.x; }
int2 Bound(int2 p) { return clamp(p, int2(0, 0), int2(N() - 1, N() - 1)); }
float4 State(int2 p) { return StateSrc.Load(int3(Bound(p), 0)); }
float Scalar(int2 p) { return ScalarSrc.Load(int3(Bound(p), 0)); }
float Aux(int2 p) { return AuxSrc.Load(int3(Bound(p), 0)); }
float4 Interpolate(float2 p)
{
    p = clamp(p, .5, N() - 1.5);
    int2 a = int2(floor(p));
    float2 f = frac(p);
    return lerp(lerp(State(a), State(a + int2(1, 0)), f.x),
                lerp(State(a + int2(0, 1)), State(a + int2(1, 1)), f.x), f.y);
}
float Curl(int2 p)
{
    return .5 * (State(p + int2(1, 0)).y - State(p - int2(1, 0)).y
               - State(p + int2(0, 1)).x + State(p - int2(0, 1)).x);
}
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)N() || id.y >= (uint)N()) return;
    int2 p = int2(id.xy);
    float2 uv = (float2(p) + .5) / N();
    float dt = GridPassDtTime.z;
    int phase = (int)GridPassDtTime.y;
    if (phase == 0) // source, buoyancy, vorticity, explicit low diffusion
    {
        float4 s = State(p);
        float sourceMask = exp(-dot((uv - float2(.5, .08)) * float2(7, 18),
                                    (uv - float2(.5, .08)) * float2(7, 18)) * 2);
        s.z = min(2, s.z + Source.x * dt * sourceMask);
        s.w = min(2, s.w + Source.y * dt * sourceMask);
        s.y += (Force.y * sourceMask + Force.x * s.w) * dt;
        float2 gradient = float2(abs(Scalar(p + int2(1, 0))) - abs(Scalar(p - int2(1, 0))),
                                 abs(Scalar(p + int2(0, 1))) - abs(Scalar(p - int2(0, 1))));
        float2 normal = gradient / max(length(gradient), .001);
        float curl = Scalar(p);
        s.xy += Force.z * float2(normal.y, -normal.x) * curl * dt;
        s.xy += .002 * dt * (State(p + int2(1, 0)).xy + State(p - int2(1, 0)).xy
                             + State(p + int2(0, 1)).xy + State(p - int2(0, 1)).xy - 4 * s.xy);
        if (p.x == 0 || p.x == N() - 1) s.x = 0;
        if (p.y == 0 || p.y == N() - 1) s.y = 0;
        StateOut[p] = s;
    }
    else if (phase == 1) // semi-Lagrangian advection, per-second decay
    {
        float2 velocity = State(p).xy;
        float4 s = Interpolate(float2(p) - dt * velocity * N());
        s.z *= exp(-Decay.x * dt);
        s.w *= exp(-Decay.y * dt);
        s.zw = max(s.zw, 0);
        if (p.x == 0 || p.x == N() - 1) s.x = 0;
        if (p.y == 0 || p.y == N() - 1) s.y = 0;
        StateOut[p] = s;
    }
    else if (phase == 2) ScalarOut[p] = Curl(p);
    else if (phase == 3) // divergence
        ScalarOut[p] = .5 * (State(p + int2(1, 0)).x - State(p - int2(1, 0)).x
                             + State(p + int2(0, 1)).y - State(p - int2(0, 1)).y);
    else if (phase == 4) // Jacobi: every iteration reads previous pressure texture
        ScalarOut[p] = (Scalar(p + int2(1, 0)) + Scalar(p - int2(1, 0))
                      + Scalar(p + int2(0, 1)) + Scalar(p - int2(0, 1)) - Aux(p)) * .25;
    else if (phase == 5)
    {
        float4 s = State(p);
        s.xy -= .5 * float2(Scalar(p + int2(1, 0)) - Scalar(p - int2(1, 0)),
                            Scalar(p + int2(0, 1)) - Scalar(p - int2(0, 1)));
        if (p.x == 0 || p.x == N() - 1) s.x = 0;
        if (p.y == 0 || p.y == N() - 1) s.y = 0;
        StateOut[p] = s;
    }
}
