// UTF-8 BOM INI migration test.
#include <windows.h>

#include <cstdio>

#include "settings.h"

int main()
{
    const char bytes[] = "\xEF\xBB\xBF[CameraFilters]\nTestKey=42\n";
    FILE* f = nullptr;
    if (fopen_s(&f, "CameraFilters.ini", "wb") != 0 || !f) {
        std::printf("could not write INI\n");
        std::printf("RESULT: FAIL\n");
        return 1;
    }
    fwrite(bytes, 1, sizeof(bytes) - 1, f);
    fclose(f);

    cfx::settings::Load();
    const int value = cfx::settings::GetInt("TestKey", 0);
    std::printf("TestKey=%d expected 42\n", value);
    const bool ok = value == 42;
    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
