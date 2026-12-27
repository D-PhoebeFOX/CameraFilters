# RenoDX Import Report

Upstream commit: `bfdb52d3c75a943690ab8eb9e6716bc2ed509492`

Generated: 2026-12-21 19:52 UTC

| Game | id | Tier | Shaders | Settings | Resource upgrades | Shader conversion | Settings conversion | Resource compatibility | Custom callbacks | Status |
|---|---|---|---:|---:|---:|---|---|---|---|---|
| Uncharted: Legacy of Thieves Collection | unchartedlotc | S | 1 (1 converted) | 4 | 0 | PASS | PASS | PASS | N/A | Pending QA (in-game validation) |
| seaofthieves | seaofthieves | S | 2 (1 converted) | 4 | 0 | PARTIAL | PASS | PASS | N/A | Pending QA (in-game validation) |
| 1000xResist | 1000xresist | B | 11 (0 converted) | 19 | 4 | PENDING | PASS | PASS | REVIEW | Pending QA (in-game validation) |
| Absolum | absolum | B | 1 (0 converted) | 31 | 0 | PENDING | PASS | PASS | REVIEW | Pending QA (in-game validation) |
| Tempopo | tempopo | A | 2 (0 converted) | 16 | 3 | PENDING | PASS | PASS | N/A | Pending QA (in-game validation) |

Notes:
- `shader_conversion` is PASS only when every upstream shader has a converted replacement HLSL under
  `shaders/game_hdr/converted/<game>/`. Other games still work in **settings-only Game HDR** mode
  (their RenoDX settings are mapped onto CameraFilters' present pass) until converted and verified.
- `verified` is false for imported profiles: shader injection and resource upgrades stay disabled until
  a profile is validated in the real game and `verified` is set to true.
- Resource rules are converted from `swap_chain_upgrade_targets`; only valid DXGI format pairs are emitted.
