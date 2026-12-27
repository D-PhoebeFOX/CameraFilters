#pragma once
#include <d3d12.h>
#include "resource_upgrade.h"

// Caller owns both textures through the queue fence. No allocation or CPU wait.
namespace cfx::texture_clone {
// Reusable committed clone, independent from the game's placed heap.
inline HRESULT Create(ID3D12Device* device,const D3D12_RESOURCE_DESC& desc,ID3D12Resource** out)
{
    if (!out) return E_POINTER;
    *out=nullptr;
    if (!device || desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        !desc.Width || !desc.Height || !desc.DepthOrArraySize || !desc.MipLevels ||
        desc.SampleDesc.Count!=1 || desc.SampleDesc.Quality || desc.Format==DXGI_FORMAT_UNKNOWN ||
        desc.Layout!=D3D12_TEXTURE_LAYOUT_UNKNOWN ||
        (desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL|D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER)))
        return E_INVALIDARG;
    D3D12_HEAP_PROPERTIES heap={};
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    auto copy=desc;
    copy.Alignment=0;
    const bool bypass=resource_upgrade::ThreadBypass();
    resource_upgrade::SetThreadBypass(true);
    HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&copy,
        D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(out));
    resource_upgrade::SetThreadBypass(bypass);
    return hr;
}

inline bool Record(ID3D12GraphicsCommandList* list, ID3D12Resource* src, ID3D12Resource* dst,
                   D3D12_RESOURCE_STATES srcBefore, D3D12_RESOURCE_STATES dstBefore,
                   D3D12_RESOURCE_STATES srcAfter, D3D12_RESOURCE_STATES dstAfter)
{
    if (!list || !src || !dst || src==dst) return false;
    D3D12_RESOURCE_DESC a={}, b={};
    src->GetDesc(&a);
    dst->GetDesc(&b);
    if (a.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || b.Dimension!=a.Dimension ||
        a.Width!=b.Width || a.Height!=b.Height || a.Format!=b.Format ||
        a.MipLevels!=b.MipLevels || a.DepthOrArraySize!=b.DepthOrArraySize ||
        a.SampleDesc.Count!=1 || b.SampleDesc.Count!=1 || a.SampleDesc.Quality!=b.SampleDesc.Quality) return false;
    D3D12_RESOURCE_BARRIER barriers[2]={};
    UINT n=0;
    auto transition=[&](ID3D12Resource* resource,D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to){
        if (from==to) return;
        barriers[n++].Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
    };
    transition(src,srcBefore,D3D12_RESOURCE_STATE_COPY_SOURCE);
    transition(dst,dstBefore,D3D12_RESOURCE_STATE_COPY_DEST);
    if (n) list->ResourceBarrier(n,barriers);
    list->CopyResource(dst,src);
    n=0;
    transition(src,D3D12_RESOURCE_STATE_COPY_SOURCE,srcAfter);
    transition(dst,D3D12_RESOURCE_STATE_COPY_DEST,dstAfter);
    if (n) list->ResourceBarrier(n,barriers);
    return true;
}
}
