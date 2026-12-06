// Offline harness for the OptiScaler plugin entry point.
//
// Loads CameraFilters.asi, calls InitializeASI and OptiPluginInit with a fake
// OptiPluginApi, then invokes the registered draw callback a few times. This
// catches crashes and API misuse in the tab code without needing the game or
// OptiScaler itself.
#include <windows.h>

#include <cstdio>
#include <cstring>

#include "optiscaler_plugin.h"

namespace {

int g_tabCount = 0;
char g_tabName[128] = {};
OptiDrawTabFn g_draw = nullptr;
void* g_userData = nullptr;
int g_widgetCalls = 0;
bool g_sawPreview = false;
int g_hdrFineSliderCalls = 0;
const char* g_currentSection = "";

bool Api_RegisterTab(OptiPlugin*, const char* name, const char* description, OptiDrawTabFn draw, void* userData)
{
    ++g_tabCount;
    snprintf(g_tabName, sizeof(g_tabName), "%s", name ? name : "(null)");
    printf("RegisterTab: name='%s' description='%s' draw=%p\n", name ? name : "(null)",
           description ? description : "(null)", reinterpret_cast<void*>(draw));
    g_draw = draw;
    g_userData = userData;
    return true;
}

void Api_Section(const char* title)
{
    ++g_widgetCalls;
    g_currentSection = title ? title : "";
    if (title && (strcmp(title, "Preview") == 0 || strcmp(title, "预览") == 0 ||
                  strcmp(title, "プレビュー") == 0))
        g_sawPreview = true;
    printf("  [section] %s\n", title ? title : "(null)");
}
void Api_Separator() { ++g_widgetCalls; }
void Api_SameLine() { ++g_widgetCalls; }
void Api_Spacing() { ++g_widgetCalls; }
void Api_Disabled(bool) { ++g_widgetCalls; }
void Api_ItemTooltip(const char*) { ++g_widgetCalls; }
bool Api_ItemDeactivatedAfterEdit() { ++g_widgetCalls; return true; }
void Api_Text(const char*) { ++g_widgetCalls; }
void Api_TextDisabled(const char*) { ++g_widgetCalls; }
void Api_TextColored(float, float, float, float, const char*) { ++g_widgetCalls; }
bool Api_Button(const char* label)
{
    ++g_widgetCalls;
    // Simulate the user opening the full-tab preview page.
    return label && strstr(label, "OpenPreview") != nullptr;
}
bool Api_Checkbox(const char*, bool*) { ++g_widgetCalls; return false; }
bool Api_SliderFloat(const char*, float* value, float, float, const char*)
{
    ++g_widgetCalls;
    if (strcmp(g_currentSection, "HDR (PQ)") == 0)
        ++g_hdrFineSliderCalls;
    if (value)
        *value += 0.01f;
    return true;
}
bool Api_SliderInt(const char*, int32_t*, int32_t, int32_t, const char*) { ++g_widgetCalls; return false; }
bool Api_Combo(const char*, int32_t*, const char* const*, int32_t, const bool*) { ++g_widgetCalls; return false; }
bool Api_InputText(const char*, char*, size_t) { ++g_widgetCalls; return false; }
bool Api_ColorEdit(const char*, float* rgba, bool) { ++g_widgetCalls; if (rgba) rgba[0] = 0.25f; return true; }
bool Api_IsMenuOpen() { return true; }
bool Api_GetBool(OptiPlugin*, const char*, bool d) { return d; }
int32_t Api_GetInt(OptiPlugin*, const char*, int32_t d) { return d; }
float Api_GetFloat(OptiPlugin*, const char*, float d) { return d; }
bool Api_GetString(OptiPlugin*, const char*, char* buffer, size_t size, const char* d)
{
    if (buffer && size)
        snprintf(buffer, size, "%s", d ? d : "");
    return false;
}
void Api_SetBool(OptiPlugin*, const char*, bool) {}
void Api_SetInt(OptiPlugin*, const char*, int32_t) {}
void Api_SetFloat(OptiPlugin*, const char*, float) {}
void Api_SetString(OptiPlugin*, const char*, const char*) {}
void Api_ResetValue(OptiPlugin*, const char*) {}
bool Api_SaveSettings(OptiPlugin*) { return true; }
void Api_Log(OptiPlugin*, OptiLogLevel level, const char* message)
{
    printf("OptiLog[%d]: %s\n", static_cast<int>(level), message ? message : "");
}
bool Api_ReInitUpscalers(OptiPlugin*) { return true; }
bool Api_RegisterProvider(OptiPlugin*, const char*, OptiProviderKind, OptiGetProcFn, void*) { return true; }

OptiPluginApi MakeApi()
{
    OptiPluginApi api = {};
    api.size = sizeof(OptiPluginApi);
    api.version = OPTI_PLUGIN_API_VERSION;
    api.RegisterTab = &Api_RegisterTab;
    api.Section = &Api_Section;
    api.Separator = &Api_Separator;
    api.SameLine = &Api_SameLine;
    api.Spacing = &Api_Spacing;
    api.Disabled = &Api_Disabled;
    api.ItemTooltip = &Api_ItemTooltip;
    api.ItemDeactivatedAfterEdit = &Api_ItemDeactivatedAfterEdit;
    api.Text = &Api_Text;
    api.TextDisabled = &Api_TextDisabled;
    api.TextColored = &Api_TextColored;
    api.Button = &Api_Button;
    api.Checkbox = &Api_Checkbox;
    api.SliderFloat = &Api_SliderFloat;
    api.SliderInt = &Api_SliderInt;
    api.Combo = &Api_Combo;
    api.InputText = &Api_InputText;
    api.ColorEdit = &Api_ColorEdit;
    api.IsMenuOpen = &Api_IsMenuOpen;
    api.GetBool = &Api_GetBool;
    api.GetInt = &Api_GetInt;
    api.GetFloat = &Api_GetFloat;
    api.GetString = &Api_GetString;
    api.SetBool = &Api_SetBool;
    api.SetInt = &Api_SetInt;
    api.SetFloat = &Api_SetFloat;
    api.SetString = &Api_SetString;
    api.ResetValue = &Api_ResetValue;
    api.SaveSettings = &Api_SaveSettings;
    api.Log = &Api_Log;
    api.ReInitUpscalers = &Api_ReInitUpscalers;
    api.RegisterProvider = &Api_RegisterProvider;
    return api;
}

} // namespace

int main(int argc, char** argv)
{
    const wchar_t* dll = L"CameraFilters.asi";
    const bool expectSdrHdrUi = argc > 1 && strcmp(argv[1], "--expect-sdr") == 0;
    if (argc > 1 && !expectSdrHdrUi) {
        static wchar_t path[MAX_PATH];
        MultiByteToWideChar(CP_ACP, 0, argv[1], -1, path, MAX_PATH);
        dll = path;
    }

    HMODULE module = LoadLibraryW(dll);
    printf("LoadLibraryW -> %p (err=%lu)\n", module, GetLastError());
    if (!module)
        return 1;

    auto initialize = reinterpret_cast<void (*)()>(GetProcAddress(module, "InitializeASI"));
    auto pluginInit = reinterpret_cast<bool (*)(const OptiPluginApi*, OptiPlugin*)>(
        GetProcAddress(module, "OptiPluginInit"));
    printf("InitializeASI=%p OptiPluginInit=%p\n", reinterpret_cast<void*>(initialize),
           reinterpret_cast<void*>(pluginInit));
    if (!pluginInit)
        return 2;

    if (initialize)
        initialize();

    OptiPluginApi api = MakeApi();
    const bool accepted = pluginInit(&api, reinterpret_cast<OptiPlugin*>(1));
    printf("OptiPluginInit -> %s, tabs=%d name='%s'\n", accepted ? "true" : "false", g_tabCount, g_tabName);

    if (g_draw) {
        for (int frame = 0; frame < 3; ++frame)
            g_draw(g_userData);
        printf("draw callback ran 3x, %d widget calls\n", g_widgetCalls);
    }

    // The sidebar label is localized at registration time.
    const bool nameOk = strcmp(g_tabName, "Camera Filters") == 0 || strcmp(g_tabName, "相机滤镜") == 0 ||
                        strcmp(g_tabName, "カメラフィルター") == 0;
    const bool hdrUiOk = expectSdrHdrUi ? (g_hdrFineSliderCalls == 0 && !g_sawPreview)
                                        : (g_hdrFineSliderCalls > 0 && g_sawPreview);
    std::printf("HDR UI fine sliders=%d preview=%d expectation=%s -> %s\n", g_hdrFineSliderCalls,
                g_sawPreview ? 1 : 0, expectSdrHdrUi ? "hidden in SDR" : "visible in HDR",
                hdrUiOk ? "PASS" : "FAIL");
    const bool ok = accepted && g_tabCount == 1 && nameOk && g_draw != nullptr && hdrUiOk;
    printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 3;
}
