"""Build isolated 5.2 DX11 timing probe. No modification of the release runtime."""
import subprocess as sp
import reno_headless83 as base

def build():
    stage=base.ROOT/'build_tmp/v52/reshade'
    base.STAGE=stage
    base.patch()
    p=stage/'source/dxgi/dxgi_swapchain.cpp'
    s=p.read_text(encoding='utf8')
    s=base.replace(s,'void DXGISwapChain::on_present(',r'''
// Test-only bridge. The caller must keep its callback alive until all presents finish.
using cf52_dx12_fn = void (*)(IDXGISwapChain *, unsigned, ID3D12CommandQueue *);
static std::atomic<cf52_dx12_fn> cf52_dx12{nullptr};
extern "C" __declspec(dllexport) void CF52SetDX12(cf52_dx12_fn pass) {
    cf52_dx12.store(pass);
}
using cf52_fn = void (*)(IDXGISwapChain *, unsigned);
static std::atomic<cf52_fn> cf52_pass{nullptr};
extern "C" __declspec(dllexport) void CF52SetPass(cf52_fn pass) {
    cf52_pass.store(pass);
}
void DXGISwapChain::on_present(''')
    start=s.index('case reshade::api::device_api::d3d11:',s.index('void DXGISwapChain::on_present('))
    pos=s.index('reshade::present_effect_runtime(_impl);',start)
    s=s[:pos]+'''if (auto pass = cf52_pass.load(); pass && (!params || (!params->DirtyRectsCount && !params->pScrollRect))) {
            DXGI_COLOR_SPACE_TYPE cs = DXGI_COLOR_SPACE_CUSTOM;
            UINT size = sizeof(cs);
            if (SUCCEEDED(_orig->GetPrivateData(SKID_SwapChainColorSpace, &size, &cs)) && size == sizeof(cs))
                pass(_orig, static_cast<unsigned>(cs));
        }
        '''+s[pos:]
    start=s.index('case reshade::api::device_api::d3d12:',pos)
    pos=s.index('break;',start)
    s=s[:pos]+'''if (auto pass = cf52_dx12.load(); pass && (!params || (!params->DirtyRectsCount && !params->pScrollRect))) {
            DXGI_COLOR_SPACE_TYPE cs = DXGI_COLOR_SPACE_CUSTOM;
            UINT size = sizeof(cs);
            if (SUCCEEDED(_orig->GetPrivateData(SKID_SwapChainColorSpace, &size, &cs)) && size == sizeof(cs))
            {
                const bool was_inside = g_in_dxgi_runtime;
                g_in_dxgi_runtime = true;
                pass(_orig, static_cast<unsigned>(cs), static_cast<D3D12CommandQueue *>(_direct3d_command_queue)->_orig);
                g_in_dxgi_runtime = was_inside;
            }
        }
        '''+s[pos:]
    pos=s.index('void DXGISwapChain::on_reset(')
    s=s[:pos]+"""
using cf52_reset_fn=void (*)(IDXGISwapChain*);
static std::atomic<cf52_reset_fn> cf52_reset{nullptr};
extern "C" __declspec(dllexport) void CF52SetReset(cf52_reset_fn reset){cf52_reset.store(reset);}
"""+s[pos:]
    pos=s.index('{',s.index('void DXGISwapChain::on_reset('))+1
    s=s[:pos]+"\n    if(auto reset=cf52_reset.load())reset(_orig);\n"+s[pos:]
    p.write_text('#include <atomic>\n'+s,encoding='utf8')
    # Preserve the original shader identity before RenoDX can substitute bytecode.
    device=stage/'source/d3d11/d3d11_device.cpp'
    ctx=stage/'source/d3d11/d3d11_device_context.cpp'
    s=device.read_text(encoding='utf8')
    pos=s.index('{',s.index('D3D11Device::CreatePixelShader('))+1
    s=s[:pos]+"""
    using Identify = bool (*)(const void*, SIZE_T);
    using Capture = void (*)(ID3D11DeviceContext*, ID3D11PixelShader*);
    extern std::atomic<Identify> cfIdentify;
    auto identify=cfIdentify.load();
    const bool ui=identify && ppPixelShader && identify(pShaderBytecode,BytecodeLength);
    """+s[pos:]
    pos=s.index('ID3D11PixelShader *const pipeline = *ppPixelShader;',pos)
    s=s[:pos]+"""
        if(ui){
            const GUID key={0x5823c5f1,0x9421,0x4227,{0xa5,0x41,0x27,0xdc,0x50,0xb6,0x40,0x53}};
            const UINT marker=1;
            (*ppPixelShader)->SetPrivateData(key,sizeof(marker),&marker);
        }
        """+s[pos:]
    device.write_text('#include <atomic>\n'+s,encoding='utf8')
    s=ctx.read_text(encoding='utf8')
    pos=s.index('void    STDMETHODCALLTYPE D3D11DeviceContext::PSSetShader(')
    s=s[:pos]+"""
using CFIdentify = bool (*)(const void*, SIZE_T);
using CFCapture = void (*)(ID3D11DeviceContext*, ID3D11PixelShader*);
std::atomic<CFIdentify> cfIdentify{nullptr};
static std::atomic<CFCapture> cfCapture{nullptr};
extern "C" __declspec(dllexport) void CF52Ui(CFIdentify identify, CFCapture capture){
    cfIdentify.store(identify);
    cfCapture.store(capture);
}
"""+s[pos:]
    pos=s.index('_orig->PSSetShader(',pos)
    s=s[:pos]+"""if(auto fn=cfCapture.load(); fn && pPixelShader)fn(_orig,pPixelShader);
    """+s[pos:]
    ctx.write_text('#include <atomic>\n'+s,encoding='utf8')
    sp.run(['msbuild','ReShade.vcxproj','/p:Configuration=Release','/p:Platform=x64',
            '/p:PlatformToolset=v143','/p:WindowsTargetPlatformVersion=10.0.26100.0',
            '/p:SolutionDir='+str(stage)+'\\','/m:2','/v:minimal'],cwd=stage,check=True)
if __name__=='__main__':build()
