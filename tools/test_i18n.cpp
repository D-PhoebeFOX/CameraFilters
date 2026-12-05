// Traditional Chinese conversion + language selection test.
#include <cstdio>
#include <cstring>

#include "i18n.h"

int main()
{
    using namespace cfx::i18n;
    SetCjkAvailable(true);

    SetLanguage(Lang::Chinese);
    const char* zh = Tr3("Filter", "滤镜", "フィルター");
    const bool zhOk = std::strcmp(zh, "滤镜") == 0;

    SetLanguage(Lang::Traditional);
    const char* tw = Tr3("Filter", "滤镜", "フィルター");
    const bool twOk = std::strstr(tw, "濾鏡") != nullptr;

    // A key-table string must also be converted, not just inline Tr3 labels.
    SetLanguage(Lang::Chinese);
    const char* zhKey = Tr(Key::EnableFilters);
    SetLanguage(Lang::Traditional);
    const char* twKey = Tr(Key::EnableFilters);
    const bool keyOk = zhKey && twKey && std::strcmp(zhKey, twKey) != 0 &&
                       std::strstr(twKey, "啟用") != nullptr;

    std::printf("zh=%s tw=%s zhKey=%s twKey=%s\n", zh, tw, zhKey, twKey);
    const bool ok = zhOk && twOk && keyOk;
    std::printf("RESULT: %s\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
