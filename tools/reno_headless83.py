"""Build a dedicated, non-interactive ReShade runtime for the native RenoDX lab."""
from pathlib import Path
import shutil, subprocess as sp
from reno_native81 import ROOT, UP

SOURCE = UP / 'external/reshade'
REV = '4a50d1eddace85734871d91792ff214f13f66c01'
STAGE = ROOT / 'build_tmp/b83/reshade'
DLL = STAGE / 'bin/x64/Release/ReShade64.dll'


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Unexpected source: ' + old[:64])
    return text.replace(old, new)


def patch(stock=False):
    if sp.check_output(['git','rev-parse','HEAD'], cwd=SOURCE, text=True).strip() != REV:
        raise ValueError('Review ReShade revision before changing the runtime')
    sp.run(['git','diff','--quiet','HEAD','--','source'],cwd=SOURCE,check=True)
    shutil.copytree(SOURCE, STAGE, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns('.git','bin','intermediate','.vs'))
    if stock:return
    src = STAGE / 'source'
    p = src / 'runtime.cpp'
    s = replace(p.read_text(encoding='utf8'), 'check_for_update();',
                'log::message(log::level::info, "CameraFilters: add-on only, no ReShade overlay or FX");')
    start = s.index('void reshade::runtime::on_present()')
    first = s.index('api::command_list *const cmd_list',start)
    end = s.index('#if RESHADE_ADDON\n\tinvoke_addon_event<addon_event::reshade_present>',first)
    if not all(x in s[first:end] for x in ['draw_gui();','draw_gui_vr();','update_effects();','apply_state(cmd_list, _app_state);']):
        raise ValueError('Unexpected present layout')
    # Do not execute the optional FX/overlay pass. Retain frame timing, add-on
    # present notifications, input advancement and persistent settings flush.
    s = s[:first] + """std::unique_lock<std::recursive_mutex> input_lock;
    if (_input != nullptr)
        input_lock = _input->lock();
    _frame_count++;
    const auto now = std::chrono::high_resolution_clock::now();
    _last_frame_duration = now - _last_present_time;
    _last_present_time = now;
    _current_time = std::chrono::system_clock::now();
    _should_save_screenshot = false;
    _block_input_next_frame = false;

""" + s[end:]
    s = replace(s, 'config_get("GENERAL", "NoReloadOnInit", _no_reload_on_init);',
                '_no_reload_on_init = true;')
    p.write_text(s,encoding='utf8')
    p = src / 'runtime_gui.cpp'
    s = p.read_text(encoding='utf8')
    a = s.index('bool reshade::runtime::open_overlay(')
    b = s.index('{', a)
    c = s.index('\n}', b)
    p.write_text(s[:b]+'{\n\treturn !open;'+s[c:],encoding='utf8')
    p = src / 'addon_manager.cpp'
    s = p.read_text(encoding='utf8')
    s = replace(s, 'extern void register_addon_depth();', '#include "' + (ROOT/'tools/native_feedback50.hpp').as_posix() + '"\nextern void register_addon_depth();')
    s = replace(s, '\taddon_all_loaded = true;', 'cf_feedback::install();\n\taddon_all_loaded = true;')
    for tag in ['register_addon_depth();','unregister_addon_depth();']:
        pos = s.index('\n',s.index('\n\t\t\t'+tag if tag.startswith('register') else '\n\t'+tag))
        i = s.rindex('#if 1\n',0,pos+1)
        s = s[:i]+'#if 0\n'+s[i+6:]
    p.write_text(s,encoding='utf8')
    p = src / 'addon.cpp'
    s = replace(p.read_text(encoding='utf8'),'int level, const char *message)\n{',
                """int level, const char *message)
{
    if (level > 3) return;
    constexpr char missing[] = "utils::draw::SwapchainProxyPass::Render(failed: no clone,";
    if (level == 2 && message && std::strncmp(message, missing, sizeof(missing)-1) == 0)
    {
        static std::atomic<unsigned> occurrences{0};
        const auto n = occurrences.fetch_add(1, std::memory_order_relaxed) + 1;
        if (n > 3 && (n & (n - 1)) != 0) return;
    }""")
    s = replace(s, '#include <cstring>', '#include <atomic>\n#include <cstring>')
    p.write_text(s,encoding='utf8')


if __name__ == '__main__':
    import sys
    warp='--warp-test' in sys.argv
    if warp:
        STAGE=ROOT/'build_tmp/b86/warp/reshade'
    stock='--stock' in sys.argv
    if stock:
        if not warp:raise ValueError('reference build requires --warp-test')
        STAGE=ROOT/'build_tmp/b86/reference/reshade'
    patch(stock)
    if warp:
        p=STAGE/'source/d3d11/d3d11.cpp'
        s=p.read_text(encoding='utf8')
        i=s.index('if (DriverType == D3D_DRIVER_TYPE_WARP')
        j=s.index('ID3D11DeviceContext *device_context = nullptr;',i)
        p.write_text(s[:i]+'if (DriverType == D3D_DRIVER_TYPE_WARP)\n\t{\n\t\t'+s[j:],encoding='utf8')

    sp.run(['msbuild','ReShade.vcxproj','/p:Configuration=Release','/p:Platform=x64',
            '/p:PlatformToolset=v143','/p:WindowsTargetPlatformVersion=10.0.26100.0',
            '/p:SolutionDir='+str(STAGE)+'\\','/m:1','/v:minimal'],cwd=STAGE,check=True)

    if warp:sys.exit(0)
    sp.run(['cl','/nologo','/std:c++17','/EHsc','/MT','/LD','/DNOMINMAX',
            '/I'+str(STAGE/'include'), str(ROOT/'tools/overlay_probe83.cpp'),
            '/Foprobe.obj','/link','/OUT:probe.addon64'],cwd=STAGE.parent,check=True)
