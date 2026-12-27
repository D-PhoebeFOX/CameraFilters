// CameraFilters - diagnostic log (CameraFilters.<exe>.log next to the game exe).
#pragma once

namespace cfx {
namespace logg {

// Appends a line to <game exe dir>\CameraFilters.<exe>.log (UTF-8). Thread-safe,
// safe to call very early (DllMain).
void Write(const char* fmt, ...);

// Closes the log (called on unload).
void Shutdown();

} // namespace logg
} // namespace cfx
