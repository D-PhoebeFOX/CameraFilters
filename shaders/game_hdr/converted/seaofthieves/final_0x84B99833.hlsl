// Converted replacement shader for RenoDX "seaofthieves" final_0x84B99833 (UI
// alpha compositing -> HDR10 PQ). Source:
//   https://github.com/clshortfuse/renodx src/games/seaofthieves/
//   final_0x84B99833.ps_5_0.hlsl  (MIT, Carlos Lopez)
// Converted for CameraFilters: the game's cb0[23] paper-white/gamma constants
// are taken from the GameHdrParams block (ui_nits + gamma_correction), bound
// at root CBV b0 space0. The
// scene tonemapper (tonemapper_0xE41360A3) still needs conversion upstream of
// this pass; see profiles/README.md.

Texture2D<float4> t0 : register(t0);
SamplerState s0_s : register(s0);

cbuffer GameHdrParams : register(b0) {
  float4 p0; // peak_nits, game_nits, ui_nits, highlight_preservation
  float4 p1; // contrast, saturation, exposure, tone_mapper
  float4 p2; // highlights, shadows, blowout, flare
  float4 p3; // gamma_correction, paper_white_nits, lut_strength, ui_scale_blend
  float4 p4; // enabled, frame, reserved, reserved
};

static const float3x3 CFX_BT709_TO_BT2020 = {
    0.6274039f, 0.3292830f, 0.0433131f,
    0.0690973f, 0.9195404f, 0.0113623f,
    0.0163914f, 0.0880132f, 0.8955954f,
};

float3 CFX_PQEncode(float3 color, float scalingNits) {
  const float m1 = 2610.0f / 16384.0f;
  const float m2 = 128.0f * (2523.0f / 4096.0f);
  const float c1 = 3424.0f / 4096.0f;
  const float c2 = 32.0f * (2413.0f / 4096.0f);
  const float c3 = 32.0f * (2392.0f / 4096.0f);
  color = max(color, 0.0f) * (scalingNits / 10000.0f);
  float3 y_m1 = pow(color, m1);
  return pow((c1 + c2 * y_m1) / (1.0f + c3 * y_m1), m2);
}

void main(float2 v0 : TEXCOORD0, float4 v1 : SV_POSITION0,
          out float4 uiOutput : SV_Target0, out float4 o1 : SV_Target1) {
  const float uiPaperWhiteNits = max(p0.z, 48.0f);
  const float gamma = p3.x > 0.5f ? 2.2f : 2.2f;
  const float4 inputColor = t0.SampleLevel(s0_s, v0.xy, 0).rgba;
  const float MIN_ALPHA = 0.01f;
  const float uiAlpha = inputColor.a;

  float3 outputRGB = inputColor.rgb;
  if (uiAlpha > MIN_ALPHA) {
    outputRGB = saturate(outputRGB);
    outputRGB = pow(outputRGB, gamma);
    outputRGB = mul(CFX_BT709_TO_BT2020, outputRGB);
    outputRGB = CFX_PQEncode(outputRGB, uiPaperWhiteNits);
    outputRGB = min(outputRGB, 1.0f);
    uiOutput = float4(outputRGB, uiAlpha);
    o1.rgba = inputColor.rgba;
  } else {
    discard;
    uiOutput = float4(0, 0, 0, 0);
    o1.rgba = float4(0, 0, 0, 0);
  }
}
