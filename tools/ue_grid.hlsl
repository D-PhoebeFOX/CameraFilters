#include "common.hlsl"
Texture3D<uint4> captured : register(t0);
RWTexture3D<float4> result : register(u0);
[RootSignature("RootConstants(num32BitConstants=24,b13,space=50), DescriptorTable(SRV(t0), UAV(u0))")]
[numthreads(4,4,4)]
void main(uint3 id:SV_DispatchThreadID) {
    float3 c = asfloat(captured.Load(int4(id,0)).xyz);
    renodx::draw::Config config = GetOutputConfig(0u);
    c = renodx::draw::ToneMapPass(max(c,0.f),config);
    c = renodx::draw::RenderIntermediatePass(c,config)/1.05f;
    result[id] = float4(all(isfinite(c)) ? clamp(c,0.f,65504.f) : 0.f,1.f);
}
