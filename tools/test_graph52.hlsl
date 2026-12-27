Texture2D<float4> scene : register(t0);
Texture2D<float4> layer : register(t1);
cbuffer Params : register(b0) { float gain; }
void splitPS(float4 pos : SV_Position, out float4 a : SV_Target0, out float4 b : SV_Target1){
    float3 rgb=scene.Load(int3(pos.xy,0)).rgb;
    a=float4(rgb*gain,1);
    b=float4(rgb.bgr*gain,1);
}
float4 mergePS(float4 pos : SV_Position) : SV_Target{
    int3 uv=int3(pos.xy,0);
    return float4((scene.Load(uv).rgb+layer.Load(uv).rgb)*gain,1);
}
float4 outputPS(float4 pos : SV_Position) : SV_Target{
    return float4(scene.Load(int3(pos.xy,0)).rgb*gain,1);
}
float4 reviewedPS(float4 pos : SV_Position) : SV_Target{
    return float4(scene.Load(int3(pos.xy,0)).rgb*gain*2,1);
}
