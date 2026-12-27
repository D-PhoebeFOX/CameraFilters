#pragma once
#include <d3d11_1.h>

namespace cfx::dx11_adapter {
// Opt-in direct draws only. The adapter resolves the source shader and target
// before calling. A rejected replacement still submits the original draw once.
template<class Submit>
inline BOOL submit(ID3D11DeviceContext* ctx,ID3D11PixelShader* expected,
          ID3D11PixelShader* replacement,ID3D11Buffer* params,UINT slot,
          DXGI_FORMAT format,Submit issue) {
    if (!ctx) return FALSE;
    auto fallback=[&](){issue();return FALSE;};
    if (!expected || !replacement || (params && slot>=D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT) || (!params && slot!=UINT(-1)) ||
        ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return fallback();
    ID3D11PixelShader* current=nullptr;
    UINT instances=0;
    ctx->PSGetShader(&current,nullptr,&instances);
    const bool match=current==expected && instances==0;
    if(current) current->Release();
    if(!match) return fallback();
    ID3D11RenderTargetView* rtv=nullptr;
    ctx->OMGetRenderTargets(1,&rtv,nullptr);
    if(!rtv) return fallback();
    D3D11_RENDER_TARGET_VIEW_DESC rd{};
    rtv->GetDesc(&rd);
    rtv->Release();
    D3D11_BUFFER_DESC bd{};
    if(params) params->GetDesc(&bd);
    if(rd.Format!=format || (params && (bd.ByteWidth!=256 || !(bd.BindFlags&D3D11_BIND_CONSTANT_BUFFER)))) return fallback();
    ID3D11Device *device=nullptr,*other=nullptr,*bufferDevice=nullptr;
    ctx->GetDevice(&device);
    replacement->GetDevice(&other);
    if(params) params->GetDevice(&bufferDevice);
    const bool compatible=device==other && (!params || device==bufferDevice);
    device->Release(); other->Release(); if(bufferDevice) bufferDevice->Release();
    if(!compatible) return fallback();
    ID3D11Buffer* saved=nullptr;
    ID3D11DeviceContext1* extended=nullptr;
    UINT offset=0,length=0;
    if(params && SUCCEEDED(ctx->QueryInterface(IID_PPV_ARGS(&extended))))
        extended->PSGetConstantBuffers1(slot,1,&saved,&offset,&length);
    else if(params) ctx->PSGetConstantBuffers(slot,1,&saved);
    if(params) ctx->PSSetConstantBuffers(slot,1,&params);
    ctx->PSSetShader(replacement,nullptr,0);
    issue();
    ctx->PSSetShader(expected,nullptr,0);
    if(extended && saved) extended->PSSetConstantBuffers1(slot,1,&saved,&offset,&length);
    else if(params) ctx->PSSetConstantBuffers(slot,1,&saved);
    if(extended) extended->Release();
    if(saved) saved->Release();
    return TRUE;
}
inline BOOL draw(ID3D11DeviceContext* ctx,ID3D11PixelShader* expected,
          ID3D11PixelShader* replacement,ID3D11Buffer* params,UINT slot,
          DXGI_FORMAT format,UINT count,UINT first) {
    if(!params){if(ctx) ctx->Draw(count,first);return FALSE;}
    return submit(ctx,expected,replacement,params,slot,format,[&]{ctx->Draw(count,first);});
}
}
