// CameraFilters - disk cache for D3DCompile output.
//
// D3DCompile of the full RenoDRT/ICtCp shader takes ~1.3 s on first use, which
// shows up as a one-time FPS hitch when the first preset is selected. Cache the
// DXBC blobs next to the user presets so later launches create the PSO directly.
#pragma once

#include <d3dcommon.h>

namespace cfx {
namespace shader_cache {

// Compiles `src` for `entry`/`profile`, or loads a cached DXBC blob whose key
// covers the source, entry, profile and cache version. Returns false only when
// compilation fails and no cache entry exists.
bool Compile(const char* src, const char* entry, const char* profile, ID3DBlob** out);

} // namespace shader_cache
} // namespace cfx
