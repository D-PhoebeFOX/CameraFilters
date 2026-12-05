// CameraFilters - OptiScaler in-game menu integration.
//
// When OptiScaler loads this ASI from its plugins folder it calls
// OptiPluginInit. We then register a "Camera Filters" tab under the PLUGINS
// group of OptiScaler's own menu (Insert key by default) instead of creating a
// second ImGui context and a second window-proc hook.
//
// The filter itself still needs the Present/swapchain hooks, but the UI and
// input handling are fully owned by OptiScaler, which is what avoids the
// crashes and the "F12 does nothing" behaviour seen with the standalone
// overlay running next to OptiScaler.
#pragma once

#include "optiscaler_plugin.h"

namespace cfx {
namespace opti_menu {

// Registers the tab. Returns false when the running OptiScaler is too old to
// expose the widget API (the caller then keeps the standalone F12 overlay).
bool Register(const OptiPluginApi* api, OptiPlugin* plugin);

// True after Register succeeded. The standalone ImGui menu is disabled in that
// case so only one UI/input owner exists in the process.
bool Active();

// True while the OptiScaler tab was drawn recently. Used to gate expensive
// tuning-only work (the HDR histogram readback) to the time the user can
// actually see it.
bool Visible();

// Advances the preset crossfade. Called from the present hook so it keeps
// running when the menu/tab is closed.
void Tick();

// Cancels an in-flight preset crossfade so a manual slider edit or a reset is
// not overwritten by the remaining animation.
void CancelPresetTransition();

} // namespace opti_menu
} // namespace cfx
