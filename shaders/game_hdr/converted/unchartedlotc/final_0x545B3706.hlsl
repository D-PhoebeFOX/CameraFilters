// Converted replacement shader for RenoDX "unchartedlotc" final_0x545B3706.
// Source: https://github.com/clshortfuse/renodx src/games/unchartedlotc/
//         final_0x545B3706.ps_6_0.hlsl
// Original authors: Musa Haji, Carlos Lopez (MIT). Converted to a standalone
// CameraFilters ps_5_1 replacement: the game's paper-white constant is read
// from the CameraFilters GameHdrParams block (game_nits, bound at root CBV
// b0 space0) instead of the game's brightness slider, so Game Brightness in
// the CameraFilters panel drives it.

Texture2D<float4> g_applyHdrCodingSrcTmpBuffer : register(t0, space0);
SamplerState g_applyHdrCodingSamplerState : register(s0, space0);

cbuffer GameHdrParams : register(b0, space0) {
  float4 p0; // peak_nits, game_nits, ui_nits, highlight_preservation
  float4 p1; // contrast, saturation, exposure, tone_mapper
  float4 p2; // highlights, shadows, blowout, flare
  float4 p3; // gamma_correction, paper_white_nits, lut_strength, ui_scale_blend
  float4 p4; // enabled, frame, reserved, reserved
};

struct PSInput {
  float4 SV_Position : SV_POSITION;
  float2 TEXCOORD : TEXCOORD;
};

static const float3x3 CFX_BT709_TO_BT2020 = {
    0.6274039f, 0.3292830f, 0.0433131f,
    0.0690973f, 0.9195404f, 0.0113623f,
    0.0163914f, 0.0880132f, 0.8955954f,
};

float3 CFX_SignPow(float3 c, float e) {
  return sign(c) * pow(abs(c), e);
}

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

float4 main(PSInput IN) : SV_Target {
  float3 inputColor = g_applyHdrCodingSrcTmpBuffer.Sample(g_applyHdrCodingSamplerState, IN.TEXCOORD).xyz;

  // Linearize with 2.2 gamma (same as upstream gamma::DecodeSafe(input, 2.2)).
  float3 linearColor = CFX_SignPow(inputColor, 2.2f);

  // Game Brightness ("Game Brightness (nits)" in the CameraFilters Game HDR
  // panel). Mirror upstream's brightness-level mapping around the default.
  float paperWhite = p0.y;
  if (paperWhite == 220.0f) {
    paperWhite = 203.0f;
  } else if (paperWhite == 260.0f) {
    paperWhite = 250.0f;
  }

  float3 bt2020Color = mul(CFX_BT709_TO_BT2020, linearColor);
  float3 pqEncodedColor = CFX_PQEncode(bt2020Color, paperWhite);
  return float4(pqEncodedColor, 1.0f);
}
