// Shader dump / hot-reload detection test.
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "filter.h"
#include "settings.h"
#include "shader_tools.h"

namespace cfx {
Settings g_settings;
}

int main()
{
    cfx::settings::Load();
    cfx::shader_tools::DumpNow();

    const std::filesystem::path dir = std::filesystem::current_path() / L"CameraFilters_shaders" / L"hlsl";
    const auto finalPath = dir / L"final.hlsl";
    bool ok = std::filesystem::exists(finalPath);
    if (!ok) {
        std::printf("final.hlsl missing\n");
        std::printf("RESULT: FAIL\n");
        return 1;
    }

    std::ifstream in(finalPath);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text.find("PSMain") == std::string::npos) {
        std::printf("final.hlsl does not contain PSMain\n");
        ok = false;
    }

    cfx::g_settings.shaderHotReload = true;
    std::ofstream out(finalPath, std::ios::app);
    out << "\n// hot reload probe\n";
    out.close();
    Sleep(700);
    const unsigned before = cfx::shader_tools::ReloadGeneration();
    cfx::shader_tools::Poll();
    const unsigned after = cfx::shader_tools::ReloadGeneration();
    if (after == before) {
        std::printf("hot reload did not detect the changed file (%u)\n", after);
        ok = false;
    }

    std::printf("dir=%s generation=%u\n", cfx::shader_tools::Directory(), after);
    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
