// Graphics-only bridge. Never write descriptors into an application-owned heap.
// Switching signatures invalidates all arguments, so accept only layouts that
// can be replayed in full. The game's heap stays bound throughout the draw.
std::shared_ptr<TableBinding> MakeTableBinding(ID3D12Device* device,UINT node,
        ID3D12RootSignature* original,const D3D12_ROOT_SIGNATURE_DESC& desc)
{
    if (!desc.NumParameters || desc.NumParameters>32 ||
        (desc.Flags&(D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS |
                     D3D12_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE))) return {};
    UINT index=desc.NumParameters;
    uint32_t tables=0;
    D3D12_ROOT_PARAMETER params[32]{};
    for (UINT i=0;i<desc.NumParameters;++i) {
        params[i]=desc.pParameters[i];
        auto& p=params[i];
        if (p.ParameterType==D3D12_ROOT_PARAMETER_TYPE_CBV) continue;
        if (p.ParameterType!=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE ||
            !p.DescriptorTable.NumDescriptorRanges || !p.DescriptorTable.pDescriptorRanges) return {};
        tables|=1u<<i;
        // Retain game SRV/sampler tables verbatim. Only convert a dedicated parameter CBV.
        for(UINT j=0;j<p.DescriptorTable.NumDescriptorRanges;++j){
            auto kind=p.DescriptorTable.pDescriptorRanges[j].RangeType;
            if(kind==D3D12_DESCRIPTOR_RANGE_TYPE_UAV) return {};
        }
        const auto range=p.DescriptorTable.pDescriptorRanges[0];
        if (p.DescriptorTable.NumDescriptorRanges!=1 ||
            range.RangeType!=D3D12_DESCRIPTOR_RANGE_TYPE_CBV || range.NumDescriptors!=1 ||
            (p.ShaderVisibility!=D3D12_SHADER_VISIBILITY_PIXEL &&
             p.ShaderVisibility!=D3D12_SHADER_VISIBILITY_ALL) ||
            (range.OffsetInDescriptorsFromTableStart!=0 &&
             range.OffsetInDescriptorsFromTableStart!=D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND)) continue;
        if (std::none_of(g_rules.begin(),g_rules.end(),[&](const auto& r) {
            return r.paramsRegister>=0 && UINT(r.paramsRegister)==range.BaseShaderRegister &&
                   UINT(r.paramsSpace)==range.RegisterSpace;
        })) continue;
        if(index!=desc.NumParameters) return {};
        index=i;
        p.ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
        p.Descriptor={range.BaseShaderRegister,range.RegisterSpace};
    }
    if (index==desc.NumParameters) return {};
    const auto cb=params[index].Descriptor;
    static auto serialize=reinterpret_cast<decltype(&D3D12SerializeRootSignature)>(
        GetProcAddress(GetModuleHandleW(L"d3d12.dll"),"D3D12SerializeRootSignature"));
    auto adjusted=desc;
    adjusted.pParameters=params;
    ID3DBlob* blob=nullptr;
    if (!serialize || FAILED(serialize(&adjusted,D3D_ROOT_SIGNATURE_VERSION_1_0,&blob,nullptr)) || !blob) return {};
    auto plan=std::make_shared<TableBinding>();
    auto hr=g_origCreateRootSig(device,node,blob->GetBufferPointer(),blob->GetBufferSize(),
        IID_PPV_ARGS(&plan->replacement));
    blob->Release();
    if (FAILED(hr) || !plan->replacement) return {};
    original->AddRef();
    plan->original=original;
    plan->count=desc.NumParameters;
    plan->index=index;
    plan->tables=tables;
    plan->key=(uint64_t(cb.RegisterSpace)<<32)|cb.ShaderRegister;
    return plan;
}

void STDMETHODCALLTYPE SetHeapsHook(ID3D12GraphicsCommandList* list,UINT count,
                                    ID3D12DescriptorHeap* const* heaps)
{
    g_origHeaps(list,count,heaps);
    if (g_tableHooks) if (auto* st=EnsureListState(list)){
        std::memset(st->tables,0,sizeof(st->tables));
        if(graph56::active)graph56::heap(st->graph,count,heaps);
    }
}

void STDMETHODCALLTYPE SetTableHook(ID3D12GraphicsCommandList* list,UINT index,
                                    D3D12_GPU_DESCRIPTOR_HANDLE handle)
{
    g_origTable(list,index,handle);
    if (g_tableHooks && index<32) if (auto* st=EnsureListState(list)) st->tables[index]=handle;
}

bool CanBindTable(const ListState& st,const TableBinding& plan)
{
    if (!g_tableHooks || st.root!=plan.original || !st.origPso) return false;
    for (UINT i=0;i<plan.count;++i) {
        if(plan.tables & (1u<<i)){
            if(!st.tables[i].ptr) return false;
        } else if(!st.hasCbv[i] || !st.cbv[i]) return false;
    }
    return true;
}

void BindTable(ID3D12GraphicsCommandList* list,const ListState& st,const TableBinding& plan,
               D3D12_GPU_VIRTUAL_ADDRESS addr)
{
    g_origSetRootSig(list,addr?plan.replacement:plan.original);
    g_origSetPso(list,addr?st.repl->replacement:st.origPso);
    for (UINT i=0;i<plan.count;++i) {
        if (i==plan.index && addr) g_origSetRootCbv(list,i,addr);
        else if (plan.tables & (1u<<i)) g_origTable(list,i,st.tables[i]);
        else g_origSetRootCbv(list,i,st.cbv[i]);
    }
}
