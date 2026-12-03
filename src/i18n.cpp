// CameraFilters - UI strings (English / Chinese / Japanese).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstddef>

#include "i18n.h"

namespace cfx {
namespace i18n {

namespace {

const char* kEnglish[] = {
    "Camera Filters",
    "Enable camera filters",
    "Filters are applied to the final frame before Present",
    "Presets",
    "Default (no look)",
    "Cinematic",
    "Natural",
    "Realistic",
    "Vintage",
    "Black & White",
    "Presets set color/sharpen/vignette/grain only; strengths are gentle",
    "Color",
    "Exposure",
    "Temperature",
    "Tint",
    "Brightness",
    "Contrast",
    "Saturation",
    "Gamma",
    "Sharpen",
    "Sharpen amount",
    "Sharpen radius",
    "Unsharp mask applied on the final frame",
    "Vignette",
    "Vignette strength",
    "Vignette radius",
    "Vignette color",
    "Film grain",
    "Grain amount",
    "Animated noise, random per frame",
    "Bloom",
    "Enable bloom",
    "Bloom threshold",
    "Bloom intensity",
    "Bloom radius",
    "Depth of field",
    "Enable DoF",
    "DoF strength",
    "Focus X",
    "Focus Y",
    "Focus radius",
    "Blur scale",
    "Screen-space approximation: blurs everything outside the focus circle (no game depth buffer needed)",
    "LUT (.cube)",
    "LUT file path",
    "Reload LUT",
    "Clear LUT",
    "3D .cube file, e.g. the LUTs used by Reshade",
    "LUT loaded",
    "LUT load failed: ",
    "LUT cleared",
    "Other",
    "Save settings",
    "Settings saved",
    "Reset defaults",
    "Defaults restored",
    "Hooked %d swapchain(s)",
    "No swapchain captured yet (injected when the game creates its D3D11 device)",
    "D3D11 renderer: skip",
    "API",
    "F12: toggle menu",
    "Insert: open OptiScaler menu -> Camera Filters",
};

const char* kChinese[] = {
    "相机滤镜",
    "启用相机滤镜",
    "滤镜作用于最终画面，发生在游戏 Present 之前",
    "预设",
    "默认（不调色）",
    "电影",
    "自然",
    "写实",
    "复古",
    "黑白",
    "预设只覆盖颜色/锐化/暗角/颗粒，强度已调低",
    "颜色",
    "曝光",
    "色温",
    "色调",
    "亮度",
    "对比度",
    "饱和度",
    "伽马",
    "锐化",
    "锐化强度",
    "锐化半径",
    "非锐化掩膜，在最终画面上执行",
    "暗角",
    "暗角强度",
    "暗角半径",
    "暗角颜色",
    "胶片颗粒",
    "颗粒强度",
    "动态噪点，每帧随机",
    "泛光",
    "启用泛光",
    "泛光阈值",
    "泛光强度",
    "泛光半径",
    "景深",
    "启用景深",
    "景深强度",
    "焦点 X",
    "焦点 Y",
    "焦点半径",
    "模糊尺度",
    "屏幕空间近似：模糊焦点圆以外的区域（无需游戏深度缓冲）",
    "LUT 色彩查找表 (.cube)",
    "LUT 文件路径",
    "重新加载 LUT",
    "清除 LUT",
    "3D .cube 文件，例如 Reshade 使用的 LUT 文件",
    "LUT 已加载",
    "LUT 加载失败: ",
    "LUT 已清除",
    "其他",
    "保存设置",
    "设置已保存",
    "恢复默认值",
    "已恢复默认值",
    "已注入 %d 个交换链",
    "尚未捕获交换链（游戏创建设备后自动注入）",
    "仅 D3D11 渲染器",
    "API",
    "F12: 开关菜单",
    "Insert：打开 OptiScaler 菜单 → 相机滤镜",
};

const char* kJapanese[] = {
    "カメラフィルター",
    "カメラフィルターを有効にする",
    "フィルターは Present 前の最終フレームに適用されます",
    "プリセット",
    "デフォルト（未調整）",
    "シネマ",
    "ナチュラル",
    "リアル",
    "ヴィンテージ",
    "モノクロ",
    "プリセットは色・シャープ・周辺減光・粒子のみ。強度は控えめです",
    "色",
    "露出",
    "色温度",
    "色合い",
    "明るさ",
    "コントラスト",
    "彩度",
    "ガンマ",
    "シャープ",
    "シャープ強度",
    "シャープ半径",
    "最終フレームにアンシャープマスクを適用",
    "周辺減光",
    "周辺減光の強さ",
    "周辺減光の半径",
    "周辺減光の色",
    "フィルムグレイン",
    "粒子の強さ",
    "フレームごとにランダムなノイズ",
    "ブルーム",
    "ブルームを有効にする",
    "ブルームしきい値",
    "ブルーム強度",
    "ブルーム半径",
    "被写界深度",
    "被写界深度を有効にする",
    "被写界深度の強さ",
    "フォーカス X",
    "フォーカス Y",
    "フォーカス半径",
    "ぼかしスケール",
    "スクリーンスペース近似：フォーカス円の外側をぼかします（深度バッファ不要）",
    "LUT (.cube)",
    "LUT ファイルパス",
    "LUT を再読み込み",
    "LUT をクリア",
    "3D .cube ファイル（Reshade の LUT など）",
    "LUT を読み込みました",
    "LUT の読み込みに失敗: ",
    "LUT をクリアしました",
    "その他",
    "設定を保存",
    "設定を保存しました",
    "既定値に戻す",
    "既定値に戻しました",
    "スワップチェーンを %d 個フック中",
    "スワップチェーン未取得（ゲームのデバイス作成後に自動注入）",
    "D3D11 レンダラーのみ",
    "API",
    "F12: メニュー表示",
    "Insert：OptiScaler メニュー → カメラフィルター",
};

static_assert(sizeof(kEnglish) / sizeof(kEnglish[0]) == static_cast<size_t>(Key::KeyCount),
              "English string table out of sync");
static_assert(sizeof(kChinese) / sizeof(kChinese[0]) == static_cast<size_t>(Key::KeyCount),
              "Chinese string table out of sync");
static_assert(sizeof(kJapanese) / sizeof(kJapanese[0]) == static_cast<size_t>(Key::KeyCount),
              "Japanese string table out of sync");

Lang g_lang = Lang::Auto;
bool g_cjkAvailable = false;

} // namespace

const char* Tr(Key key)
{
    const size_t idx = static_cast<size_t>(key);
    if (idx >= static_cast<size_t>(Key::KeyCount))
        return "";
    if (!g_cjkAvailable)
        return kEnglish[idx];
    switch (Language()) {
    case Lang::Chinese:
        return kChinese[idx];
    case Lang::Japanese:
        return kJapanese[idx];
    default:
        return kEnglish[idx];
    }
}

const char* Tr3(const char* en, const char* zh, const char* ja)
{
    if (!g_cjkAvailable)
        return en;
    switch (Language()) {
    case Lang::Chinese:
        return zh;
    case Lang::Japanese:
        return ja;
    default:
        return en;
    }
}

Lang Language()
{
    // Resolve Auto even when CJK glyphs are unavailable: callers use this to
    // choose which system font to configure. Tr() still falls back to English
    // whenever g_cjkAvailable is false.
    return g_lang != Lang::Auto ? g_lang : DetectSystemLanguage();
}

void SetLanguage(Lang lang)
{
    g_lang = lang;
}

void SetCjkAvailable(bool available)
{
    g_cjkAvailable = available;
}

bool CjkAvailable()
{
    return g_cjkAvailable;
}

Lang DetectSystemLanguage()
{
    LANGID lid = GetUserDefaultUILanguage();
    switch (PRIMARYLANGID(lid)) {
    case LANG_CHINESE:
        return Lang::Chinese;
    case LANG_JAPANESE:
        return Lang::Japanese;
    default:
        return Lang::English;
    }
}

} // namespace i18n
} // namespace cfx
