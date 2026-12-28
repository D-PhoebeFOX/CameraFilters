#pragma once
// 5.2 isolated DX11 prototype. Own one Pass per approved output, render thread only.
#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "display52vs.h"
#include "display52ps.h"
namespace cfx::display52 {
using Microsoft::WRL::ComPtr;
struct Grade {
    float ev=0, contrast=1, saturation=1, strength=0;
    float edge=0, white=203.f/80.f, size=0, pq=0;
    float masked=0,padding[3]={};
    bool neutral() const {return !ev && contrast==1 && saturation==1 && !strength && !edge;}
    bool valid() const {
        return ev>=-3 && ev<=3 && contrast>=0 && contrast<=2 && saturation>=0 && saturation<=2 &&
               strength>=0 && strength<=1 && edge>=0 && edge<=1 && white>=1 && white<=12.5f;
    }
};
enum class Result { Bypass, Unsupported, Invalid, Failed, Applied };
struct Pass {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> dc;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Texture2D> copy;
    ComPtr<ID3D11ShaderResourceView> input,cube;
    unsigned size=0;
    D3D11_TEXTURE2D_DESC desc{};
    bool init(ID3D11Device* d){
        *this=Pass{};
        if(!d || d->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0)return false;
        D3D11_BUFFER_DESC b={sizeof(Grade),D3D11_USAGE_DEFAULT,D3D11_BIND_CONSTANT_BUFFER};
        D3D11_SAMPLER_DESC s={};
        s.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        s.ComparisonFunc=D3D11_COMPARISON_NEVER;s.MaxAnisotropy=1;
        if(FAILED(d->CreateDeferredContext(0,&dc)) ||
           FAILED(d->CreateVertexShader(cf52vs,sizeof(cf52vs),nullptr,&vs)) ||
           FAILED(d->CreatePixelShader(cf52ps,sizeof(cf52ps),nullptr,&ps)) ||
           FAILED(d->CreateBuffer(&b,nullptr,&cb)) ||
           FAILED(d->CreateSamplerState(&s,&sampler)))return false;
        dev=d;
        return true;
    }
    bool upload(const std::vector<float>& rgb,unsigned n){
        if(!dev || n<2 || n>128 || rgb.size()!=3*n*n*n)return false;
        std::vector<float> rgba(4*n*n*n,1);
        for(size_t i=0;i<rgb.size();i++){
            if(!std::isfinite(rgb[i]))return false;
            rgba[4*(i/3)+i%3]=rgb[i];
        }
        D3D11_TEXTURE3D_DESC t={n,n,n,1,DXGI_FORMAT_R32G32B32A32_FLOAT,D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE};
        D3D11_SUBRESOURCE_DATA data={rgba.data(),16*n,16*n*n};
        ComPtr<ID3D11Texture3D> tex;
        ComPtr<ID3D11ShaderResourceView> next;
        if(FAILED(dev->CreateTexture3D(&t,&data,&tex))||FAILED(dev->CreateShaderResourceView(tex.Get(),nullptr,&next)))return false;
        cube=next;size=n;return true;
    }
    Result draw(ID3D11Texture2D* bb,unsigned space,Grade g,float bottomPercent=0,ID3D11Texture2D* mask=nullptr,bool scene=false){
        if(g.neutral())return Result::Bypass;
        if(!(bottomPercent>=0&&bottomPercent<=40)||!g.valid() || (g.strength && !cube))return Result::Invalid;
        if(!dev||!bb)return Result::Failed;
        ComPtr<ID3D11Device> owner;bb->GetDevice(&owner);
        D3D11_TEXTURE2D_DESC t{};bb->GetDesc(&t);
        bool pq=space==DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 && t.Format==DXGI_FORMAT_R10G10B10A2_UNORM;
        bool linear=space==DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 && t.Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
        if(owner.Get()!=dev.Get()||(!linear&&!pq)||t.SampleDesc.Count!=1||t.ArraySize!=1||t.MipLevels!=1||
            !(t.BindFlags&D3D11_BIND_RENDER_TARGET))return Result::Unsupported;
        ComPtr<ID3D11ShaderResourceView> ui;
        if(mask){
            D3D11_TEXTURE2D_DESC m{};mask->GetDesc(&m);
            ComPtr<ID3D11Device> source;mask->GetDevice(&source);
            if(source.Get()!=dev.Get()||m.Width!=t.Width||m.Height!=t.Height||m.Format!=(scene?t.Format:DXGI_FORMAT_R8_UNORM)||
               m.ArraySize!=1||m.SampleDesc.Count!=1||m.MipLevels!=1||!(m.BindFlags&D3D11_BIND_SHADER_RESOURCE))
                return Result::Unsupported;
            if(FAILED(dev->CreateShaderResourceView(mask,nullptr,&ui)))return Result::Failed;
        }
        g.masked=mask?(scene?2.f:1.f):0.f;
        if(!input||desc.Width!=t.Width||desc.Height!=t.Height||desc.Format!=t.Format){
            t.Usage=D3D11_USAGE_DEFAULT;t.BindFlags=D3D11_BIND_SHADER_RESOURCE;t.CPUAccessFlags=t.MiscFlags=0;
            ComPtr<ID3D11Texture2D> tex;
            ComPtr<ID3D11ShaderResourceView> view;
            if(FAILED(dev->CreateTexture2D(&t,nullptr,&tex))||FAILED(dev->CreateShaderResourceView(tex.Get(),nullptr,&view)))return Result::Failed;
            copy=tex;input=view;desc=t;
        }
        // Never cache the back buffer or its RTV across ResizeBuffers.
        ComPtr<ID3D11RenderTargetView> out;
        if(FAILED(dev->CreateRenderTargetView(bb,nullptr,&out)))return Result::Failed;
        g.pq=pq?1.f:0.f;g.size=float(size);
        // SV_Position remains in source pixels. Leave the user-selected band untouched.
        float rows=std::floor(t.Height*bottomPercent*.01f);
        D3D11_VIEWPORT vp={0,0,float(t.Width),float(t.Height)-rows,0,1};
        dc->CopyResource(copy.Get(),bb);
        dc->UpdateSubresource(cb.Get(),0,nullptr,&g,0,0);
        dc->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        dc->VSSetShader(vs.Get(),nullptr,0);dc->PSSetShader(ps.Get(),nullptr,0);
        dc->PSSetConstantBuffers(0,1,cb.GetAddressOf());
        ID3D11ShaderResourceView* views[]={input.Get(),cube.Get(),scene?nullptr:ui.Get(),scene?ui.Get():nullptr};
        dc->PSSetShaderResources(0,4,views);dc->PSSetSamplers(0,1,sampler.GetAddressOf());
        dc->RSSetViewports(1,&vp);dc->OMSetRenderTargets(1,out.GetAddressOf(),nullptr);
        dc->Draw(3,0);
        ComPtr<ID3D11CommandList> list;
        if(FAILED(dc->FinishCommandList(FALSE,&list)))return Result::Failed;
        ComPtr<ID3D11DeviceContext> ctx;dev->GetImmediateContext(&ctx);
        ctx->ExecuteCommandList(list.Get(),TRUE);
        return Result::Applied;
    }
};
}
