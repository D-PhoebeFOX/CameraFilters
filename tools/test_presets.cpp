// Global user-preset store test: save / find / load / delete.
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#include "preset_store.h"
#include "presets.h"

int main()
{
    wchar_t tmpPath[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmpPath);
    const std::filesystem::path root =
        std::filesystem::path(tmpPath) / (L"cfx_preset_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    std::filesystem::create_directories(root, ec);
    SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());

    cfx::Preset p{};
    p.name = cfx::i18n::Key::PresetPick;
    p.exposure = 0.25f;
    p.contrast = 1.2f;
    p.saturation = 1.1f;
    p.highlights = 0.1f;
    p.midtoneContrast = 1.05f;

    bool ok = true;
    std::printf("root=%ls\n", root.c_str());
    std::fflush(stdout);
    if (!cfx::preset_store::Save("Test Look", p)) {
        std::printf("save failed\n");
        ok = false;
    }
    std::printf("save done\n");
    std::fflush(stdout);
    const int idx = cfx::preset_store::Find("test look"); // case-insensitive
    std::printf("find idx=%d\n", idx);
    std::fflush(stdout);
    if (idx < 0) {
        std::printf("find failed\n");
        ok = false;
    } else {
        const auto* e = cfx::preset_store::Get(idx);
        if (!e || e->name != "Test Look" || std::abs(e->values.contrast - 1.2f) > 1e-4f ||
            std::abs(e->values.highlights - 0.1f) > 1e-4f) {
            std::printf("values did not round-trip\n");
            ok = false;
        }
    }
    if (!cfx::preset_store::Delete(idx)) {
        std::printf("delete failed\n");
        ok = false;
    }
    std::printf("delete done\n");
    std::fflush(stdout);
    if (cfx::preset_store::Find("Test Look") >= 0) {
        std::printf("delete did not remove the entry\n");
        ok = false;
    }

    std::printf("store=%s count=%d\n", cfx::preset_store::PathUtf8(), cfx::preset_store::Count());
    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
