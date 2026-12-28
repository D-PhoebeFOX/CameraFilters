// Display-referred input only. scRGB 1.0 = 80 nits. HDR10 = PQ / BT.2020.
// No scene tonemapper or second HDR expansion. Keep out-of-cube residuals.
Texture2D<float4> source : register(t0);
Texture3D<float4> cube : register(t1);
Texture2D<float> uiMask : register(t2);
Texture2D<float4> scene : register(t3);
SamplerState linearClamp : register(s0);
cbuffer Grade : register(b0) {
    float ev, contrast, saturation, strength;
    float edge, white, size, pq;
    float masked;
};
float4 vs(uint id : SV_VertexID) : SV_POSITION {
    return float4(id==2?3:-1,id==1?3:-1,0,1);
}
static const float m1=2610./16384., m2=2523./32.;
static const float c1=3424./4096.,c2=2413./128.,c3=2392./128.;
float3 decode(float3 rgb) {
    if (!pq) return rgb;
    float3 t=pow(saturate(rgb),1/m2);
    float3 nits=125*pow(max(0,t-c1)/(c2-c3*t),1/m1);
    return mul(float3x3(1.660491,-.587641,-.072850,-.124550,1.132900,-.008350,-.018151,-.100579,1.118730),nits);
}
float3 encode(float3 rgb) {
    if (!pq) return clamp(rgb,-65504,65504);
    float3 bt=mul(float3x3(.627404,.329283,.043313,.069097,.919540,.011363,.016391,.088013,.895596),rgb);
    float3 t=pow(saturate(bt/125),m1);
    return pow((c1+c2*t)/(1+c3*t),m2);
}
float4 ps(float4 pos : SV_POSITION) : SV_Target {
    int2 xy=int2(pos.xy);
    if(masked==1 && uiMask.Load(int3(xy,0))>0) discard;
    float4 raw=source.Load(int3(xy,0));
    if(masked==2 && any(scene.Load(int3(xy,0)).rgb!=raw.rgb)) discard;
    float3 v=decode(raw.rgb);
    if(edge>0){
        uint w,h;source.GetDimensions(w,h);
        float3 avg=0;
        [unroll] for(int i=0;i<4;i++){
            int2 delta=int2(i==0?-1:i==1?1:0,i==2?-1:i==3?1:0);
            avg+=.25*decode(source.Load(int3(clamp(xy+delta,0,int2(w,h)-1),0)).rgb);
        }
        v+=edge*clamp(v-avg,-.12,.12);
    }
    v/=white;
    v=(v*exp2(ev)-.18)*contrast+.18;
    v=lerp(dot(v,float3(.2126,.7152,.0722)).xxx,v,saturation);
    if(strength>0){
        float3 u=saturate(v);
        v+=strength*(cube.SampleLevel(linearClamp,(u*(size-1)+.5)/size,0).rgb-u);
    }
    float3 result=encode(v*white);
    return float4(all(isfinite(result))?result:raw.rgb,raw.a);
}
