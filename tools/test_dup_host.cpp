// Verifies the single-instance guard: two copies of the ASI in one process.
// The first copy must accept the plugin API, the second must decline.
#include <windows.h>

#include <cstdio>

#include "optiscaler_plugin.h"

namespace {

int g_tabs = 0;
bool g_registered = false;

bool Api_RegisterTab(OptiPlugin*, const char* name, const char*, OptiDrawTabFn, void*)
{
    ++g_tabs;
    g_registered = true;
    printf("  RegisterTab('%s')\n", name ? name : "(null)");
    return true;
}
void Api_Section(const char*) {}
void Api_SameLine() {}
void Api_ItemTooltip(const char*) {}
bool Api_ItemDeactivatedAfterEdit() { return false; }
void Api_TextDisabled(const char*) {}
bool Api_Button(const char*) { return false; }
bool Api_Checkbox(const char*, bool*) { return false; }
bool Api_SliderFloat(const char*, float*, float, float, const char*) { return false; }
bool Api_Combo(const char*, int32_t*, const char* const*, int32_t, const bool*) { return false; }
bool Api_InputText(const char*, char*, size_t) { return false; }
bool Api_ColorEdit(const char*, float*, bool) { return false; }
void Api_Log(OptiPlugin*, OptiLogLevel, const char* message)
{
    printf("  Log: %s\n", message ? message : "");
}

OptiPluginApi MakeApi()
{
    OptiPluginApi api = {};
    api.size = sizeof(OptiPluginApi);
    api.version = OPTI_PLUGIN_API_VERSION;
    api.RegisterTab = &Api_RegisterTab;
    api.Section = &Api_Section;
    api.SameLine = &Api_SameLine;
    api.ItemTooltip = &Api_ItemTooltip;
    api.ItemDeactivatedAfterEdit = &Api_ItemDeactivatedAfterEdit;
    api.TextDisabled = &Api_TextDisabled;
    api.Button = &Api_Button;
    api.Checkbox = &Api_Checkbox;
    api.SliderFloat = &Api_SliderFloat;
    api.Combo = &Api_Combo;
    api.InputText = &Api_InputText;
    api.ColorEdit = &Api_ColorEdit;
    api.Log = &Api_Log;
    return api;
}

bool CallInit(const wchar_t* path)
{
    HMODULE module = LoadLibraryW(path);
    printf("LoadLibraryW(%ls) -> %p (err=%lu)\n", path, module, GetLastError());
    if (!module)
        return false;
    auto init = reinterpret_cast<bool (*)(const OptiPluginApi*, OptiPlugin*)>(
        GetProcAddress(module, "OptiPluginInit"));
    if (!init)
        return false;
    OptiPluginApi api = MakeApi();
    return init(&api, reinterpret_cast<OptiPlugin*>(1));
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        printf("usage: test_dup_host <asi1> <asi2>\n");
        return 1;
    }

    wchar_t a[MAX_PATH] = {};
    wchar_t b[MAX_PATH] = {};
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, a, MAX_PATH);
    MultiByteToWideChar(CP_ACP, 0, argv[2], -1, b, MAX_PATH);

    const bool first = CallInit(a);
    const bool second = CallInit(b);
    const bool ok = first && !second && g_tabs == 1;
    printf("first=%d second=%d tabs=%d\nRESULT: %s\n", first ? 1 : 0, second ? 1 : 0, g_tabs,
           ok ? "PASS" : "FAIL");
    return ok ? 0 : 3;
}
