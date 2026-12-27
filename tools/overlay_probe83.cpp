#include <reshade.hpp>
#include <atomic>
using namespace reshade;
static std::atomic<unsigned> frames{}, overlays{}, opens{};
static void frame(api::effect_runtime *runtime) {
    if (++frames == 5 && runtime->open_overlay(true, api::input_source::keyboard))
        ++opens;
}
static void overlay(api::effect_runtime *) { ++overlays; }
extern "C" __declspec(dllexport) unsigned CheckFrame(unsigned i) {
    return i == 0 ? frames.load() : i == 1 ? overlays.load() : opens.load();
}
BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (!register_addon(self)) return FALSE;
        register_event<addon_event::reshade_present>(frame);
        register_event<addon_event::reshade_overlay>(overlay);
    } else if (reason == DLL_PROCESS_DETACH) {
        unregister_addon(self);
    }
    return TRUE;
}
