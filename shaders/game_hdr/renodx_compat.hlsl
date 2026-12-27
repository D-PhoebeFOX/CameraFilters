// CameraFilters - minimal RenoDX HLSL compatibility subset.
//
// Derived from RenoDX (https://github.com/clshortfuse/renodx, MIT,
// Copyright (c) 2025 Carlos Lopez Jr.) so converted game shaders can keep the
// familiar renodx::color::* calls on a plain ps_5_0 D3DCompile toolchain.
// This is a subset, not the complete RenoDX shader library.
#ifndef CFX_RENODX_COMPAT_HLSL
#define CFX_RENODX_COMPAT_HLSL

float SignPow(float x, float e) { return sign(x) * pow(abs(x), e); }
float3 SignPow(float3 x, float3 e) { return sign(x) * pow(abs(x), e); }
float3 SignPow(float3 x, float e) { return sign(x) * pow(abs(x), e); }

namespace renodx {
namespace math {
using ::SignPow;
} // namespace math

namespace color {

namespace gamma {
float3 Decode(float3 c, float gamma = 2.2f) { return pow(max(c, 0.0f), gamma); }
float3 DecodeSafe(float3 c, float gamma = 2.2f) { return SignPow(c, gamma); }
float3 Encode(float3 c, float gamma = 2.2f) { return pow(max(c, 0.0f), 1.0f / gamma); }
float3 EncodeSafe(float3 c, float gamma = 2.2f) { return SignPow(c, 1.0f / gamma); }
} // namespace gamma

namespace bt2020 {
namespace from {
float3 BT709(float3 c) {
  return float3(
      dot(c, float3(0.6274039f, 0.3292830f, 0.0433131f)),
      dot(c, float3(0.0690973f, 0.9195404f, 0.0113623f)),
      dot(c, float3(0.0163914f, 0.0880132f, 0.8955954f)));
}
} // namespace from
} // namespace bt2020

namespace bt709 {
namespace from {
float3 BT2020(float3 c) {
  return float3(
      dot(c, float3(1.6604910f, -0.5876411f, -0.0728499f)),
      dot(c, float3(-0.1245505f, 1.1328999f, -0.0083494f)),
      dot(c, float3(-0.0181508f, -0.1005789f, 1.1187297f)));
}
} // namespace from
} // namespace bt709

namespace pq {
static const float M1 = 2610.0f / 16384.0f;
static const float M2 = 128.0f * (2523.0f / 4096.0f);
static const float C1 = 3424.0f / 4096.0f;
static const float C2 = 32.0f * (2413.0f / 4096.0f);
static const float C3 = 32.0f * (2392.0f / 4096.0f);

float3 Encode(float3 color, float scaling = 10000.0f) {
  color = max(color, 0.0f) * (scaling / 10000.0f);
  float3 y_m1 = pow(color, M1);
  return pow((C1 + C2 * y_m1) / (1.0f + C3 * y_m1), M2);
}
float3 Decode(float3 color, float scaling = 10000.0f) {
  float3 e_m12 = pow(max(color, 0.0f), 1.0f / M2);
  float3 out_color = pow(max(0.0f, e_m12 - C1) / (C2 - C3 * e_m12), 1.0f / M1);
  return out_color * (10000.0f / scaling);
}
} // namespace pq

} // namespace color
} // namespace renodx

#endif // CFX_RENODX_COMPAT_HLSL
