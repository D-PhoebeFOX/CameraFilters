#ifndef FIXTURE_SHARED_H_
#define FIXTURE_SHARED_H_
struct ShaderInjectData {
  float tone_map_type;
  float peak_nits;
  float contrast;
};
#ifndef __cplusplus
cbuffer cb13 : register(b13, space50) {
  ShaderInjectData injectedData : packoffset(c0);
}
#endif
#endif
