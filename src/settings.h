// CameraFilters - standalone INI settings (CameraFilters.ini next to the game exe).
#pragma once

#include <stddef.h>

namespace cfx {
namespace settings {

// Loads [CameraFilters] from <game exe dir>\CameraFilters.ini.
void Load();

// Writes the current values to disk.
void Save();

// Flushes on unload.
void Shutdown();

// Accessors used by the menu and renderers. All plain values, no locking
// (torn reads across threads are acceptable for visual parameters).
float GetFloat(const char* key, float defaultValue);
int GetInt(const char* key, int defaultValue);
bool GetBool(const char* key, bool defaultValue);
void GetString(const char* key, char* out, size_t outSize, const char* defaultValue);
void SetFloat(const char* key, float value);
void SetInt(const char* key, int value);
void SetBool(const char* key, bool value);
void SetString(const char* key, const char* value);

// Full path of the INI file (for the menu to display).
const char* IniPath();

} // namespace settings
} // namespace cfx
