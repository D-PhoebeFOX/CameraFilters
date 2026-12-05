// CameraFilters - shader dump / hot reload for the embedded HLSL passes.
//
// D3D11 and D3D12 compile the HLSL at runtime, so they can read an override
// file from CameraFilters_shaders/hlsl/<name>.hlsl and recompile when it
// changes. Vulkan uses precompiled SPIR-V and only supports dumping.
#pragma once

#include <string>

namespace cfx {
namespace shader_tools {

void Initialize();          // dump on startup when enabled
void DumpNow();             // manual dump button
void Poll();                // watch the override folder for hot reload
void RequestReload();       // manual reload button
unsigned ReloadGeneration();
std::string Source(const char* name, const char* fallback);
const char* Directory();    // UTF-8 path, empty when unavailable

} // namespace shader_tools
} // namespace cfx
