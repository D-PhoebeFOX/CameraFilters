#include <algorithm>
#include <atomic>
#include <new>
#include <cctype>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

#include "resource_upgrade.h"
#include <tuple>

namespace cfx {
namespace resource_upgrade {
namespace {

std::mutex g_mutex;
RuleSet g_active;
const void* outputChain=nullptr;
std::vector<UINT64> ordinals;
struct UpgradedRes {
    DXGI_FORMAT oldFormat;
    DXGI_FORMAT newFormat;
    bool is3d = false;
    UINT slices = 1, samples = 1;
};
std::unordered_map<size_t, UpgradedRes> g_upgraded;
thread_local bool tlsBypass = false;

std::string Upper(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

DXGI_FORMAT NameToFormatRaw(const std::string& raw)
{
    std::string n = Upper(raw);
    // Accept "DXGI_FORMAT_..." and "reshade::api::format::..." tails.
    const size_t colon = n.find_last_of(':');
    if (colon != std::string::npos)
        n = n.substr(colon + 1);
    if (n.rfind("DXGI_FORMAT_", 0) == 0)
        n = n.substr(12);
    if (n.empty())
        return DXGI_FORMAT_UNKNOWN;
    if (n == "R8G8B8A8_TYPELESS") return DXGI_FORMAT_R8G8B8A8_TYPELESS;
    if (n == "R8G8B8A8_UNORM") return DXGI_FORMAT_R8G8B8A8_UNORM;
    if (n == "R8G8B8A8_UNORM_SRGB") return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if (n == "R8G8B8A8_UINT") return DXGI_FORMAT_R8G8B8A8_UINT;
    if (n == "R8G8B8A8_SNORM") return DXGI_FORMAT_R8G8B8A8_SNORM;
    if (n == "B8G8R8A8_TYPELESS") return DXGI_FORMAT_B8G8R8A8_TYPELESS;
    if (n == "B8G8R8A8_UNORM") return DXGI_FORMAT_B8G8R8A8_UNORM;
    if (n == "B8G8R8A8_UNORM_SRGB") return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if (n == "R16G16B16A16_TYPELESS") return DXGI_FORMAT_R16G16B16A16_TYPELESS;
    if (n == "R16G16B16A16_FLOAT") return DXGI_FORMAT_R16G16B16A16_FLOAT;
    if (n == "R16G16B16A16_UNORM") return DXGI_FORMAT_R16G16B16A16_UNORM;
    if (n == "R16G16B16A16_SNORM") return DXGI_FORMAT_R16G16B16A16_SNORM;
    if (n == "R11G11B10_FLOAT") return DXGI_FORMAT_R11G11B10_FLOAT;
    if (n == "R10G10B10A2_TYPELESS") return DXGI_FORMAT_R10G10B10A2_TYPELESS;
    if (n == "R10G10B10A2_UNORM") return DXGI_FORMAT_R10G10B10A2_UNORM;
    if (n == "R10G10B10A2_UINT") return DXGI_FORMAT_R10G10B10A2_UINT;
    if (n == "R32G32B32A32_TYPELESS") return DXGI_FORMAT_R32G32B32A32_TYPELESS;
    if (n == "R32G32B32A32_FLOAT") return DXGI_FORMAT_R32G32B32A32_FLOAT;
    if (n == "R16G16_FLOAT") return DXGI_FORMAT_R16G16_FLOAT;
    if (n == "R16G16_TYPELESS") return DXGI_FORMAT_R16G16_TYPELESS;
    if (n == "R32_FLOAT") return DXGI_FORMAT_R32_FLOAT;
    if (n == "R32_TYPELESS") return DXGI_FORMAT_R32_TYPELESS;
    if (n == "R16_FLOAT") return DXGI_FORMAT_R16_FLOAT;
    if (n == "R16_TYPELESS") return DXGI_FORMAT_R16_TYPELESS;
    if (n == "R8_UNORM") return DXGI_FORMAT_R8_UNORM;
    if (n == "R8_TYPELESS") return DXGI_FORMAT_R8_TYPELESS;
    return DXGI_FORMAT_UNKNOWN;
}

DXGI_FORMAT DefaultTypedForFamily(int family, DXGI_FORMAT resFormat)
{
    switch (family) {
    case 1: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case 2: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case 3: return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case 4: return DXGI_FORMAT_R11G11B10_FLOAT;
    case 5: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case 6: return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case 7: return DXGI_FORMAT_R16G16_FLOAT;
    case 8: return DXGI_FORMAT_R32_FLOAT;
    case 9: return DXGI_FORMAT_R16_FLOAT;
    case 10: return DXGI_FORMAT_R8_UNORM;
    default: return resFormat;
    }
}

} // namespace

DXGI_FORMAT FormatFromName(const std::string& name)
{
    return NameToFormatRaw(name);
}

const char* NameFromFormat(DXGI_FORMAT fmt)
{
    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: return "R8G8B8A8_TYPELESS";
    case DXGI_FORMAT_R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return "R8G8B8A8_UNORM_SRGB";
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: return "B8G8R8A8_TYPELESS";
    case DXGI_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return "B8G8R8A8_UNORM_SRGB";
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: return "R16G16B16A16_TYPELESS";
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return "R16G16B16A16_FLOAT";
    case DXGI_FORMAT_R16G16B16A16_UNORM: return "R16G16B16A16_UNORM";
    case DXGI_FORMAT_R16G16B16A16_SNORM: return "R16G16B16A16_SNORM";
    case DXGI_FORMAT_R11G11B10_FLOAT: return "R11G11B10_FLOAT";
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: return "R10G10B10A2_TYPELESS";
    case DXGI_FORMAT_R10G10B10A2_UNORM: return "R10G10B10A2_UNORM";
    case DXGI_FORMAT_R32G32B32A32_FLOAT: return "R32G32B32A32_FLOAT";
    case DXGI_FORMAT_R16G16_FLOAT: return "R16G16_FLOAT";
    case DXGI_FORMAT_R32_FLOAT: return "R32_FLOAT";
    case DXGI_FORMAT_R16_FLOAT: return "R16_FLOAT";
    case DXGI_FORMAT_R8_UNORM: return "R8_UNORM";
    default: return "UNKNOWN";
    }
}

int FormatFamily(DXGI_FORMAT fmt)
{
    switch (fmt) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_R8G8B8A8_UINT:
    case DXGI_FORMAT_R8G8B8A8_SNORM:
        return 1;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return 2;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
    case DXGI_FORMAT_R16G16B16A16_UNORM:
    case DXGI_FORMAT_R16G16B16A16_SNORM:
        return 3;
    case DXGI_FORMAT_R11G11B10_FLOAT:
        return 4;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R10G10B10A2_UINT:
        return 5;
    case DXGI_FORMAT_R32G32B32A32_TYPELESS:
    case DXGI_FORMAT_R32G32B32A32_FLOAT:
        return 6;
    case DXGI_FORMAT_R16G16_TYPELESS:
    case DXGI_FORMAT_R16G16_FLOAT:
        return 7;
    case DXGI_FORMAT_R32_TYPELESS:
    case DXGI_FORMAT_R32_FLOAT:
        return 8;
    case DXGI_FORMAT_R16_TYPELESS:
    case DXGI_FORMAT_R16_FLOAT:
        return 9;
    case DXGI_FORMAT_R8_TYPELESS:
    case DXGI_FORMAT_R8_UNORM:
        return 10;
    default:
        return 0;
    }
}

DXGI_FORMAT RemapViewFormat(DXGI_FORMAT oldRequestedFormat, DXGI_FORMAT oldResourceFormat,
                            DXGI_FORMAT newResourceFormat)
{
    const int newFam = FormatFamily(newResourceFormat);
    const bool requestedWasTypeless = oldRequestedFormat == DXGI_FORMAT_UNKNOWN ||
                                      oldRequestedFormat == oldResourceFormat ||
                                      oldRequestedFormat == DXGI_FORMAT_R8G8B8A8_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_B8G8R8A8_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_R16G16B16A16_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_R10G10B10A2_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_R32G32B32A32_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_R16G16_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_R32_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_R16_TYPELESS ||
                                      oldRequestedFormat == DXGI_FORMAT_R8_TYPELESS;
    if (!requestedWasTypeless && FormatFamily(oldRequestedFormat) == newFam)
        return oldRequestedFormat;
    // The new resource format is already typed: use it.
    if (newResourceFormat != DXGI_FORMAT_R16G16B16A16_TYPELESS &&
        newResourceFormat != DXGI_FORMAT_R8G8B8A8_TYPELESS &&
        newResourceFormat != DXGI_FORMAT_B8G8R8A8_TYPELESS &&
        newResourceFormat != DXGI_FORMAT_R10G10B10A2_TYPELESS &&
        newResourceFormat != DXGI_FORMAT_R32G32B32A32_TYPELESS)
        return newResourceFormat;
    // Typeless target: pick the standard typed format for the new family.
    if (newFam == 3) {
        // Old sRGB/UNORM RGBA8 -> float RGBA16F is the common RenoDX upgrade;
        // old float families stay float.
        if (FormatFamily(oldResourceFormat) == 1 || FormatFamily(oldResourceFormat) == 2)
            return DXGI_FORMAT_R16G16B16A16_FLOAT;
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    }
    return DefaultTypedForFamily(newFam, newResourceFormat);
}

void ObserveOutput(const void* chain,UINT w,UINT h)
{
    if (!chain || !w || !h) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    if (outputChain && outputChain!=chain) return;
    if (outputChain==chain && w==g_active.outputWidth && h==g_active.outputHeight) return;
    outputChain=chain;
    g_active.outputWidth=w;
    g_active.outputHeight=h;
    ordinals.clear();
}
void ResizeOutput(const void* chain,UINT width,UINT height)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!chain || chain!=outputChain) return;
    g_active.outputWidth=width;
    g_active.outputHeight=height;
    ordinals.clear();
}
void ForgetOutput(const void* chain)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (chain!=outputChain) return;
    outputChain=nullptr;
    g_active.outputWidth=g_active.outputHeight=0;
    ordinals.clear();
}

static bool DynamicMatch(const RuleSet& set,const profile::ResourceUpgradeRule& r,
                         const D3D12_RESOURCE_DESC& d)
{
    if (r.sizeMode=="fixed") return true;
    if ((!r.clone2d && !r.exclude) || r.dimension!=2 || d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D ||
        !set.outputWidth || !set.outputHeight || !d.Width || !d.Height ||
        d.Width>16384 || d.Height>16384 || d.Width*d.Height>16777216 ||
        !(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) ||
        (d.Flags&(D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE|D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) ||
        d.DepthOrArraySize!=1 || d.MipLevels!=1 || d.SampleDesc.Count!=1) return false;
    UINT64 w=set.outputWidth,h=set.outputHeight;
    if (r.sizeMode=="backbuffer") return d.Width==w && d.Height==h;
    if (r.sizeMode=="scale" && r.scalePercent>0 && r.scalePercent<=200)
        return d.Width==(w*r.scalePercent+50)/100 && d.Height==(h*r.scalePercent+50)/100;
    if (r.sizeMode!="aspect" && r.sizeMode!="16:9") return false;
    // Limit dynamic resolution to 50..100 percent and one pixel of rounding.
    if (d.Width>w || d.Height>h || d.Width*2<w || UINT64(d.Height)*2<h) return false;
    if (r.sizeMode=="16:9") { w=16;h=9; }
    auto a=d.Width*h,b=d.Height*w;
    return (a>b?a-b:b-a)<=std::max(w,h);
}

const profile::ResourceUpgradeRule* MatchRule(const RuleSet& set, const D3D12_RESOURCE_DESC& desc)
{
    if (!set.enabled ||
        (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE3D))
        return nullptr;
    const int descFam = FormatFamily(desc.Format);
    const profile::ResourceUpgradeRule* found=nullptr;
    for (const auto& r : set.rules) {
        if ((found && !r.exclude) || r.unresolved || r.creationIndex< -1 ||
            !DynamicMatch(set,r,desc)) continue;
        if (r.dimension == 2 && desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D)
            continue;
        if (r.dimension == 3 && desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE3D)
            continue;
        const DXGI_FORMAT oldF = FormatFromName(r.oldFormat);
        const DXGI_FORMAT newF = FormatFromName(r.newFormat);
        if (oldF == DXGI_FORMAT_UNKNOWN || newF == DXGI_FORMAT_UNKNOWN)
            continue;
        const int ruleOldFam = FormatFamily(oldF);
        const bool exact = desc.Format == oldF;
        // RenoDX typeless rules also match the typed members of the family.
        const bool familyMatch = ruleOldFam != 0 && ruleOldFam == descFam &&
                                 (oldF == DXGI_FORMAT_R8G8B8A8_TYPELESS || oldF == DXGI_FORMAT_R16G16B16A16_TYPELESS ||
                                  oldF == DXGI_FORMAT_B8G8R8A8_TYPELESS || oldF == DXGI_FORMAT_R10G10B10A2_TYPELESS ||
                                  oldF == DXGI_FORMAT_R32G32B32A32_TYPELESS || oldF == DXGI_FORMAT_R16G16_TYPELESS ||
                                  oldF == DXGI_FORMAT_R32_TYPELESS || oldF == DXGI_FORMAT_R16_TYPELESS ||
                                  oldF == DXGI_FORMAT_R8_TYPELESS);
        if (!exact && !familyMatch)
            continue;
        if (FormatFamily(newF) == descFam && newF == desc.Format)
            continue; // no-op rule
        if (r.depth && (desc.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE3D ||
                        desc.DepthOrArraySize != r.depth))
            continue;
        if (r.width != 0 && desc.Width != r.width)
            continue;
        if (r.height != 0 && desc.Height != r.height)
            continue;
        if (!r.anyUsage) {
            if (r.matchRenderTarget && !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))
                continue;
            if (r.matchUnorderedAccess && !(desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))
                continue;
            // Shader-resource-only rule: require SRV allowed (not deny).
            if (r.matchShaderResource && (desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))
                continue;
            if (!r.matchRenderTarget && !r.matchUnorderedAccess && !r.matchShaderResource) {
                // explicit empty usage set behaves like "any"
            }
        }
        if (r.exclude) return nullptr;
        found=&r;
    }
    return found;
}

bool TransformResourceDesc(const RuleSet& set, const D3D12_RESOURCE_DESC* desc,
                           const D3D12_CLEAR_VALUE* clearValue, D3D12_RESOURCE_DESC* outDesc,
                           D3D12_CLEAR_VALUE* outClear, bool* hasClear, DXGI_FORMAT* oldOut,
                           DXGI_FORMAT* newOut)
{
    if (hasClear)
        *hasClear = false;
    if (!desc || !outDesc)
        return false;
    const profile::ResourceUpgradeRule* rule = MatchRule(set, *desc);
    if (!rule)
        return false;
    const DXGI_FORMAT newF = FormatFromName(rule->newFormat);
    if (newF == DXGI_FORMAT_UNKNOWN)
        return false;
    *outDesc = *desc;
    outDesc->Format = newF;
    if (oldOut)
        *oldOut = desc->Format;
    if (newOut)
        *newOut = newF;
    if (clearValue && outClear) {
        *outClear = *clearValue;
        outClear->Format = RemapViewFormat(clearValue->Format, desc->Format, newF);
        if (hasClear)
            *hasClear = true;
    }
    return true;
}

void SetActiveRules(const RuleSet& set)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    g_active = set;
    ordinals.clear();
}

void UpdateRules(const std::vector<profile::ResourceUpgradeRule>* rules)
{
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!rules || rules->empty()) {
        g_active.enabled = false;
        g_active.rules.clear();
        ordinals.clear();
        return;
    }
    const auto fields = [](const profile::ResourceUpgradeRule& r) {
        return std::tie(r.oldFormat, r.newFormat, r.width, r.height, r.matchRenderTarget,
                        r.matchShaderResource, r.matchUnorderedAccess, r.anyUsage,
                        r.ignoreSize,r.sizeMode,r.scalePercent,r.creationIndex,r.exclude,r.unresolved,r.clone2d,r.dimension, r.depth);
    };
    if (g_active.rules.size() != rules->size() ||
        !std::equal(rules->begin(), rules->end(), g_active.rules.begin(),
                    [&](const auto& a, const auto& b){return fields(a) == fields(b);}))
        { g_active.rules = *rules; ordinals.clear(); }
    g_active.enabled = true;
}

RuleSet GetActiveRules()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_active;
}

bool IsActive()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    return g_active.enabled && !g_active.rules.empty();
}

void SetThreadBypass(bool bypass)
{
    tlsBypass = bypass;
}

bool ThreadBypass()
{
    return tlsBypass;
}

static std::atomic<bool> pairedViews{false};
static std::atomic<UINT64> liveBytes{0};
UINT64 CloneBytes() { return liveBytes.load(); }
Reservation::~Reservation() { if (bytes) liveBytes.fetch_sub(bytes); }
bool Reservation::reserve(UINT64 amount) {
    if (bytes || !amount || amount>CloneBudget) return false;
    auto used=liveBytes.load();
    while (used<=CloneBudget-amount) {
        if (liveBytes.compare_exchange_weak(used,used+amount)) {
            bytes=amount;
            return true;
        }
    }
    return false;
}
class AllocationLease final: public IUnknown {
    std::atomic<ULONG> refs{1};
public:
    Reservation owner;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        if (!out) return E_POINTER;
        *out=nullptr;
        if (!IsEqualIID(id,__uuidof(IUnknown))) return E_NOINTERFACE;
        *out=static_cast<IUnknown*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        auto n=--refs;
        if (!n) delete this;
        return n;
    }
};
bool Reservation::publish(ID3D12Resource* target) {
    static const GUID key={0x60282808,0x86b0,0x41dd,{0xb2,0x92,0x8a,0x68,0xf6,0xb8,0x77,0x52}};
    if (!target || !bytes) return false;
    auto* lease=new(std::nothrow) AllocationLease;
    if (!lease) return false;
    lease->owner.bytes=bytes;
    bytes=0;
    const auto hr=target->SetPrivateDataInterface(key,lease);
    lease->Release();
    return SUCCEEDED(hr);
}
static const GUID originalKey={0xd25548aa,0x29d1,0x4286,{0x90,0xe7,0xf1,0xbc,0x22,0x97,0x54,0xda}};
bool AttachOriginal(ID3D12Resource* clone,ID3D12Resource* original)
{
    if (!clone || !original || clone==original ||
        FAILED(clone->SetPrivateDataInterface(originalKey,original))) return false;
    ForgetResource(clone);
    pairedViews.store(true);
    return true;
}
ID3D12Resource* RetainOriginal(ID3D12Resource* clone)
{
    ID3D12Resource* original=nullptr;
    UINT size=sizeof(original);
    if (!clone || FAILED(clone->GetPrivateData(originalKey,&size,&original))) return nullptr;
    return original;
}

bool TransformCreate(const D3D12_RESOURCE_DESC* desc, const D3D12_CLEAR_VALUE* clearValue,
                     D3D12_RESOURCE_DESC* outDesc, D3D12_CLEAR_VALUE* outClear, bool* hasClear, bool* clone)
{
    if (clone) *clone=false;
    if (tlsBypass)
        return false;
    if (hasClear)
        *hasClear = false;
    std::lock_guard<std::mutex> lk(g_mutex);
    const auto& rules=g_active;
    if (!rules.enabled || rules.rules.empty()) return false;
    const auto* rule=desc?MatchRule(rules,*desc):nullptr;
    if (!rule) return false;
    if (rule->clone2d) {
        // No placed heaps, wildcard dimensions, depth, MSAA or shared layouts.
        if (!clone || rule->dimension!=2 || (rule->sizeMode=="fixed" && (!rule->width || !rule->height || rule->ignoreSize)) ||
            desc->SampleDesc.Count!=1 || desc->DepthOrArraySize!=1 || desc->MipLevels!=1 ||
            desc->Layout!=D3D12_TEXTURE_LAYOUT_UNKNOWN ||
            (desc->Flags & (D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL|D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER)) ||
            !(desc->Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET|D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)) ||
            FormatFromName(rule->newFormat)!=DXGI_FORMAT_R16G16B16A16_FLOAT) return false;
        if (rule->creationIndex>=0) {
            ordinals.resize(rules.rules.size());
            auto& next=ordinals[rule-rules.rules.data()];
            if (next++!=UINT64(rule->creationIndex)) return false;
        }
        *clone=true;
    }
    return TransformResourceDesc(rules, desc, clearValue, outDesc, outClear, hasClear, nullptr, nullptr);
}

void RegisterResource(ID3D12Resource* res, DXGI_FORMAT oldFormat, DXGI_FORMAT newFormat, bool is3d, UINT slices, UINT samples)
{
    if (!res)
        return;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_upgraded.size() > 4096)
        g_upgraded.clear();
    g_upgraded[reinterpret_cast<size_t>(res)] = { oldFormat, newFormat, is3d, slices, samples };
}

void ForgetResource(ID3D12Resource* res)
{
    if (!res)
        return;
    std::lock_guard<std::mutex> lk(g_mutex);
    g_upgraded.erase(reinterpret_cast<size_t>(res));
}

bool IsUpgradedTexture3D(ID3D12Resource* res)
{
    if (tlsBypass || !res)
        return false;
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_upgraded.find(reinterpret_cast<size_t>(res));
    return it != g_upgraded.end() && it->second.is3d;
}

void ClearRegistry()
{
    std::lock_guard<std::mutex> lk(g_mutex);
    g_upgraded.clear();
}

namespace {
bool LookupUpgraded(ID3D12Resource* res, UpgradedRes* out,bool live)
{
    if (live && pairedViews.load(std::memory_order_relaxed)) {
        if (auto* original=RetainOriginal(res)) {
            D3D12_RESOURCE_DESC d{};
            original->GetDesc(&d);
            original->Release();
            *out={d.Format,DXGI_FORMAT_R16G16B16A16_FLOAT,false,1,1};
            return true;
        }
    }
    if (!res)
        return false;
    std::lock_guard<std::mutex> lk(g_mutex);
    auto it = g_upgraded.find(reinterpret_cast<size_t>(res));
    if (it == g_upgraded.end())
        return false;
    *out = it->second;
    return true;
}
} // namespace

bool RemapSrvDesc(ID3D12Resource* res, const D3D12_SHADER_RESOURCE_VIEW_DESC* in,
                  D3D12_SHADER_RESOURCE_VIEW_DESC* tmp, const D3D12_SHADER_RESOURCE_VIEW_DESC** out, bool live)
{
    if (tlsBypass)
        return false;
    UpgradedRes u;
    if (!LookupUpgraded(res, &u,live) || !tmp || !out)
        return false;
    const DXGI_FORMAT requested = in ? in->Format : DXGI_FORMAT_UNKNOWN;
    const DXGI_FORMAT remapped = RemapViewFormat(requested, u.oldFormat, u.newFormat);
    if (remapped == requested && in != nullptr)
        return false;
    if (in) {
        *tmp = *in;
    } else {
        std::memset(tmp, 0, sizeof(*tmp));
        tmp->Format = remapped;
        tmp->Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (u.is3d) {
            tmp->ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            tmp->Texture3D.MostDetailedMip = 0;
            tmp->Texture3D.MipLevels = static_cast<UINT>(-1);
        } else if (u.samples > 1) {
            tmp->ViewDimension = u.slices > 1 ? D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY : D3D12_SRV_DIMENSION_TEXTURE2DMS;
            if (u.slices > 1) tmp->Texture2DMSArray.ArraySize = u.slices;
        } else if (u.slices > 1) {
            tmp->ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            tmp->Texture2DArray.ArraySize = u.slices;
            tmp->Texture2DArray.MipLevels = UINT(-1);
        } else {
            tmp->ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            tmp->Texture2D.MostDetailedMip = 0;
            tmp->Texture2D.MipLevels = static_cast<UINT>(-1);
        }
    }
    tmp->Format = remapped;
    *out = tmp;
    return true;
}

bool RemapRtvDesc(ID3D12Resource* res, const D3D12_RENDER_TARGET_VIEW_DESC* in,
                  D3D12_RENDER_TARGET_VIEW_DESC* tmp, const D3D12_RENDER_TARGET_VIEW_DESC** out, bool live)
{
    if (tlsBypass)
        return false;
    UpgradedRes u;
    if (!LookupUpgraded(res, &u,live) || !tmp || !out)
        return false;
    const DXGI_FORMAT requested = in ? in->Format : DXGI_FORMAT_UNKNOWN;
    const DXGI_FORMAT remapped = RemapViewFormat(requested, u.oldFormat, u.newFormat);
    if (remapped == requested && in != nullptr)
        return false;
    if (in) {
        *tmp = *in;
    } else {
        std::memset(tmp, 0, sizeof(*tmp));
        if (u.is3d) {
            tmp->ViewDimension = D3D12_RTV_DIMENSION_TEXTURE3D;
            tmp->Texture3D.MipSlice = 0;
            tmp->Texture3D.FirstWSlice = 0;
            tmp->Texture3D.WSize = static_cast<UINT>(-1);
        } else if (u.samples > 1) {
            tmp->ViewDimension = u.slices > 1 ? D3D12_RTV_DIMENSION_TEXTURE2DMSARRAY : D3D12_RTV_DIMENSION_TEXTURE2DMS;
            if (u.slices > 1) tmp->Texture2DMSArray.ArraySize = u.slices;
        } else if (u.slices > 1) {
            tmp->ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
            tmp->Texture2DArray.ArraySize = u.slices;
        } else {
            tmp->ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        }
    }
    tmp->Format = remapped;
    *out = tmp;
    return true;
}

bool RemapUavDesc(ID3D12Resource* res, const D3D12_UNORDERED_ACCESS_VIEW_DESC* in,
                  D3D12_UNORDERED_ACCESS_VIEW_DESC* tmp, const D3D12_UNORDERED_ACCESS_VIEW_DESC** out, bool live)
{
    if (tlsBypass)
        return false;
    UpgradedRes u;
    if (!LookupUpgraded(res, &u,live) || !tmp || !out)
        return false;
    const DXGI_FORMAT requested = in ? in->Format : DXGI_FORMAT_UNKNOWN;
    const DXGI_FORMAT remapped = RemapViewFormat(requested, u.oldFormat, u.newFormat);
    if (remapped == requested && in != nullptr)
        return false;
    if (in) {
        *tmp = *in;
    } else {
        std::memset(tmp, 0, sizeof(*tmp));
        if (u.is3d) {
            tmp->ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            tmp->Texture3D.MipSlice = 0;
            tmp->Texture3D.FirstWSlice = 0;
            tmp->Texture3D.WSize = static_cast<UINT>(-1);
        } else if (u.samples > 1) {
            return false;
        } else if (u.slices > 1) {
            tmp->ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            tmp->Texture2DArray.ArraySize = u.slices;
        } else {
            tmp->ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        }
    }
    tmp->Format = remapped;
    *out = tmp;
    return true;
}

DXGI_FORMAT RemapPsoRtvFormat(DXGI_FORMAT fmt)
{
    if (tlsBypass)
        return fmt;
    if (fmt == DXGI_FORMAT_UNKNOWN)
        return fmt;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (!g_active.enabled)
        return fmt;
    const int fam = FormatFamily(fmt);
    for (const auto& r : g_active.rules) {
        // 3D rules upgrade data volumes (the 32^3 LUT), never 2D RTV families:
        // rewriting PSO RTV formats for them would break every 2D target that
        // shares the format.
        if (r.dimension == 3 || r.clone2d || r.exclude || r.unresolved || r.sizeMode!="fixed")
            continue;
        const DXGI_FORMAT oldF = FormatFromName(r.oldFormat);
        const DXGI_FORMAT newF = FormatFromName(r.newFormat);
        if (oldF == DXGI_FORMAT_UNKNOWN || newF == DXGI_FORMAT_UNKNOWN || newF == fmt)
            continue;
        bool typelessOld = oldF == DXGI_FORMAT_R8G8B8A8_TYPELESS || oldF == DXGI_FORMAT_B8G8R8A8_TYPELESS ||
                           oldF == DXGI_FORMAT_R16G16B16A16_TYPELESS || oldF == DXGI_FORMAT_R10G10B10A2_TYPELESS ||
                           oldF == DXGI_FORMAT_R32G32B32A32_TYPELESS || oldF == DXGI_FORMAT_R16G16_TYPELESS ||
                           oldF == DXGI_FORMAT_R32_TYPELESS || oldF == DXGI_FORMAT_R16_TYPELESS ||
                           oldF == DXGI_FORMAT_R8_TYPELESS;
        if (fmt == oldF || (typelessOld && FormatFamily(oldF) == fam))
            return newF;
    }
    return fmt;
}

} // namespace resource_upgrade
} // namespace cfx
