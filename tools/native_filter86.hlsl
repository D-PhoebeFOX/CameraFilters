// CameraFilters display-linear controls. The upstream pass owns the output transfer.
float3 CF86Look(float3 c) {
  // Trilinear interpolation of a small warm highlights / cool shadows look.
  float3 u = saturate(c);
  float3 a = lerp(lerp(float3(0,0,0),float3(1,.016,.006),u.x),
                  lerp(float3(.002,.98,.025),float3(1,.97,.04),u.x),u.y);
  float3 b = lerp(lerp(float3(.01,.04,1),float3(1,.018,.94),u.x),
                  lerp(float3(.018,1,1),float3(1,1,1),u.x),u.y);
  return c + (lerp(a,b,u.z)-u);
}
float3 CF86Filter(float3 c, float2 uv, float encoding) {
  float4 p = saturate(float4(shader_injection.cf86_color,shader_injection.cf86_lut,
                             shader_injection.cf86_sharp,shader_injection.cf86_bloom));
  [branch] if (!any(p)) return c;
  const float3 Y = float3(.2126,.7152,.0722);
  float l = dot(c,Y);
  float3 result = lerp(c,l.xxx,p.x);
  [branch] if (p.y>0) result = lerp(result,CF86Look(result),p.y);
  [branch] if (p.z+p.w>0) {
    uint w,h;
    t0.GetDimensions(w,h);
    float2 delta=1.0/float2(w,h);
    float3 avg=0, glow=0;
    [unroll] for (int i=0;i<4;++i) {
      float2 offset = (i<2 ? float2(i==0?1:-1,0) : float2(0,i==2?1:-1))*delta;
      float2 pos = clamp(uv+offset,.5*delta,1-.5*delta);
      float3 n = DecodeColor(t0.SampleLevel(s0,pos,0).rgb,encoding);
      avg += n*.25;
      glow += n*(.25*saturate(dot(n,Y)-1));
    }
    result += clamp(c-avg,-.12,.12)*p.z + glow*(.15*p.w);
  }
  return all(isfinite(result)) ? result : c;
}
