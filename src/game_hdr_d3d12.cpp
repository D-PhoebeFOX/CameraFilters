#include "feedback_counts.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi.h>
#include <d3dx12_pipeline_state_stream.h>

#include <MinHook.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "game_hdr.h"
#include "dx11_events.h"
#include "game_hdr_d3d12.h"
#include "logg.h"
#include "resource_upgrade.h"
#include "texture_clone.h"
#include "settings.h"
#include "shader_cache.h"

namespace cfx {
namespace gamehdr {
namespace dx12 {
namespace {

constexpr UINT kParamSlots = 128;
constexpr UINT kParamStride = 256;
constexpr int kMaxRootParams = 64;
constexpr int kMaxCachedLists = 256;

std::atomic<bool> g_pqReady{false};
bool g_compute = false;
bool g_wuwa = false, g_ue = false, g_hooksOk = false;
// Silver Palace / UE Extended experiment switches (CameraFilters.ini, read at
// Initialize). Defaults are set in Initialize; UeUpgrade/UeProxy can be turned
// off to bisect rendering issues with the UE runtime.
bool g_ueReplace = true;
bool g_ueUpgrade = true;
bool g_ueProxy = true;
std::atomic<bool> g_ueArmed{ false };

// UE shader dump diagnostics (beta.8): when a unique compute shader is created
// its bytecode is written (when UeDump=1) to <exe dir>\CameraFilters_uedump\cs_<CRC32>.cso and
// the first Dispatch of that shader is recorded (groups) in dispatch.txt. This
// is how the game's own LUT Builder shaders are captured for rule authoring.
bool g_traceOnly = false;
bool g_ueDump = false; // diagnostics are opt-in (UeDump=1)
constexpr int kUeDumpMaxShaders = 2000;
std::unordered_map<uint32_t, bool> g_csDumped;
std::unordered_map<ID3D12PipelineState*, uint32_t> g_csPsoCrc;
std::unordered_set<uint32_t> g_csDispatched;
int g_csDumpCount = 0;
bool g_loggedLutUav = false, g_loggedLutSrv = false, g_loggedLutRtv = false;
bool g_loggedLutRtvBound = false, g_loggedLutDrawUnknown = false;
ULONGLONG g_ueDumpT0 = 0; // GetTickCount64() at Initialize (dispatch.txt timestamps)
// Pixel-shader side of the LUT Builder capture: UE 5.4 renders the 32^3 LUT
// through an RTV (a pixel shader draws into it) instead of a compute UAV, so
// every unique PS bytecode is appended to ps_all.bin and draws whose bound RTV
// is the upgraded LUT volume are logged with the PS CRC.
constexpr unsigned long long kUeDumpPsMaxBytes = 512ull * 1024 * 1024;
std::unordered_set<uint32_t> g_psDumpedAll;
unsigned long long g_psDumpedBytes = 0;
std::unordered_map<ID3D12PipelineState*, uint32_t> g_psPsoCrc;
std::unordered_set<size_t> g_lutRtvHandles;
// Classify actual draws into the swap-chain proxy, never infer UI from
// a matching texture size alone. Only collect metadata with PerfLog.
std::atomic<bool> g_uiSurvey{false};
std::unordered_map<SIZE_T,ID3D12Resource*> g_proxyRtvs;
// Weak references only. Called under g_mutex before releasing the owner.
void ForgetProxyViews(ID3D12Resource* resource)
{
    for (auto it=g_proxyRtvs.begin(); it!=g_proxyRtvs.end();) {
        if (it->second==resource) it=g_proxyRtvs.erase(it);
        else ++it;
    }
}
struct UiDrawInfo { uint32_t crc; int src,dst; bool reported; DXGI_FORMAT format; };
std::unordered_map<ID3D12PipelineState*,UiDrawInfo> g_compositors;
std::unordered_set<uint32_t> g_lutDrawLogged;
UINT g_rtvInc = 0;
std::string g_loadedId;
std::atomic<bool> g_installed{ false };
std::atomic<bool> g_enabled{ false };
std::atomic<bool> g_resourceHooks{ false };
std::atomic<int> g_activeReplacements{ 0 };
std::atomic<uint64_t> g_currentParamAddr{ 0 };
struct PresentEvents {
    std::atomic<uint64_t> frame{0}, start{0};
    void begin() { frame.store(0); start.store(GetTickCount64()); }
    void end() { start.store(0); }
    float elapsedMs() const {
        const auto t=start.load();
        return t ? static_cast<float>(GetTickCount64()-t) : 0.f;
    }
    uint64_t next() { return frame.fetch_add(1,std::memory_order_relaxed); }
} g_events;
std::atomic<int> g_psoDelta{ 0 };
std::atomic<int> g_drawDelta{ 0 };
std::atomic<int> g_fallbackDelta{ 0 };
std::atomic<int> g_psoCaptured{ 0 };
std::atomic<int> g_hashMatches{ 0 };
std::atomic<int> g_formatRejected{ 0 };
std::atomic<int> g_streamPipelines{ 0 };
std::atomic<int> g_streamParseFailures{ 0 };
std::atomic<int> g_pipelineLibraries{ 0 };
std::atomic<int> g_libraryLoads{ 0 };
char g_lastErr[160] = {};
// Capture diagnostics (v5.0.0-wuwa.2). All of these are guarded by g_mutex.
std::unordered_set<uint32_t> g_seenPsHashes;
std::unordered_set<std::string> g_loggedRejectKeys;
char g_lastSeenFormat[64] = {};
char g_lastRejectedFormat[64] = {};
bool g_firstPsoLogged = false;
bool g_firstHashMatchLogged = false;
bool g_firstComputeLogged = false;
bool g_firstComputeMatchLogged = false;
bool g_firstLibraryLogged = false;
bool g_summaryLoggedOnce = false;
int g_summaryPso = -1;
int g_summaryPs = -1;
int g_summaryHash = -1;
int g_summaryRejected = -1;
int g_summaryStream = -1;
int g_summaryLibrary = -1;
int g_summaryLibraryLoads = -1;
char g_summaryFormat[64] = {};
bool g_probeLibrary = false;
std::atomic<bool> g_awaitUeDraw{true};
bool g_createLibraryHooked = false;
std::atomic<bool> g_loadGraphicsHooked{ false };

std::recursive_mutex g_mutex;
ID3D12Device* g_device = nullptr;
ID3D12Resource* g_paramBuf = nullptr;
uint8_t* g_paramMap = nullptr;
std::unordered_map<IDXGISwapChain*, std::vector<ID3D12Resource*>> g_proxyBuffers;

struct ReplacementRule {
    std::string id;
    std::string stage = "ps"; // ps | cs
    bool isCrc32 = false;
    uint64_t hash = 0;
    std::vector<uint8_t> bytecode;
    int paramsRegister = -1;
    int paramsSpace = 0;
};
std::vector<ReplacementRule> g_rules;

struct TableBinding {
    ID3D12RootSignature* original=nullptr;
    ID3D12RootSignature* replacement=nullptr;
    UINT count=0,index=0;
    uint32_t tables=0;
    uint64_t key=0;
    ~TableBinding() { if (replacement) replacement->Release(); if (original) original->Release(); }
};
struct ReplacementInfo {
    ID3D12PipelineState* replacement = nullptr;
    std::string id;
    int paramsRootIndex = -1;
    bool compute = false;
    ID3D12PipelineState* capturePso = nullptr;
    ID3D12PipelineState* native16 = nullptr;
    ID3D12PipelineState* replayCompute = nullptr; // borrowed
    ID3D12RootSignature* computeRoot = nullptr;
    std::shared_ptr<TableBinding> table;
};
std::unordered_map<ID3D12PipelineState*, ReplacementInfo> g_replacements;

struct RootSigInfo {
    std::shared_ptr<TableBinding> table;
    std::map<uint64_t, int> cbvRootIndex, computeIndex;
};
std::unordered_map<ID3D12RootSignature*, RootSigInfo> g_rootSigs;

#include "dx12_graph.inl"
struct ListState {
    graph56::State graph;
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12RootSignature* root = nullptr;
    ID3D12PipelineState* origPso = nullptr;
    const ReplacementInfo* repl = nullptr;
    ID3D12RootSignature* computeRoot = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS computeCbv[kMaxRootParams] = {};
    D3D12_GPU_DESCRIPTOR_HANDLE tables[32]{};
    bool hasCbv[kMaxRootParams] = {};
    D3D12_GPU_VIRTUAL_ADDRESS cbv[kMaxRootParams] = {};
    D3D12_CPU_DESCRIPTOR_HANDLE replayRtv{};
    bool uiCandidate = false;
    bool surveyDraw = false;
    bool proxyBound = false;
    bool lutRtvBound = false; // OMSetRenderTargets currently binds the 3D LUT RTV
    ListState() { std::memset(hasCbv, 0, sizeof(hasCbv)); std::memset(cbv, 0, sizeof(cbv)); }
};
std::unordered_map<ID3D12GraphicsCommandList*, std::unique_ptr<ListState>> g_lists;

thread_local ListState* tlState = nullptr;

// ---- original function pointers -------------------------------------------
typedef HRESULT(STDMETHODCALLTYPE* CreateGfxPsoFn)(ID3D12Device*, const D3D12_GRAPHICS_PIPELINE_STATE_DESC*,
                                                   REFIID, void**);
typedef HRESULT(STDMETHODCALLTYPE* CreateRootSigFn)(ID3D12Device*, UINT, const void*, SIZE_T, REFIID, void**);
typedef void(STDMETHODCALLTYPE* CreateSrvFn)(ID3D12Device*, ID3D12Resource*, const D3D12_SHADER_RESOURCE_VIEW_DESC*,
                                             D3D12_CPU_DESCRIPTOR_HANDLE);
typedef void(STDMETHODCALLTYPE* CreateUavFn)(ID3D12Device*, ID3D12Resource*, ID3D12Resource*,
                                             const D3D12_UNORDERED_ACCESS_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
typedef void(STDMETHODCALLTYPE* CreateRtvFn)(ID3D12Device*, ID3D12Resource*, const D3D12_RENDER_TARGET_VIEW_DESC*,
                                             D3D12_CPU_DESCRIPTOR_HANDLE);
typedef void(STDMETHODCALLTYPE* DrawInstancedFn)(ID3D12GraphicsCommandList*, UINT, UINT, UINT, UINT);
typedef void(STDMETHODCALLTYPE* DrawIndexedInstancedFn)(ID3D12GraphicsCommandList*, UINT, UINT, UINT, INT, UINT);
typedef void(STDMETHODCALLTYPE* SetPsoFn)(ID3D12GraphicsCommandList*, ID3D12PipelineState*);
typedef void(STDMETHODCALLTYPE* SetRootSigFn)(ID3D12GraphicsCommandList*, ID3D12RootSignature*);
typedef void(STDMETHODCALLTYPE* SetRootCbvFn)(ID3D12GraphicsCommandList*, UINT, D3D12_GPU_VIRTUAL_ADDRESS);
typedef void(STDMETHODCALLTYPE* ClearStateFn)(ID3D12GraphicsCommandList*, ID3D12PipelineState*);
typedef HRESULT(STDMETHODCALLTYPE* ResetListFn)(ID3D12GraphicsCommandList*, ID3D12CommandAllocator*,
                                                ID3D12PipelineState*);
typedef HRESULT(STDMETHODCALLTYPE* CreateComputePsoFn)(ID3D12Device*, const D3D12_COMPUTE_PIPELINE_STATE_DESC*,
                                                       REFIID, void**);
typedef void(STDMETHODCALLTYPE* DispatchFn)(ID3D12GraphicsCommandList*, UINT, UINT, UINT);
typedef void(STDMETHODCALLTYPE* CopyDescriptorsSimpleFn)(ID3D12Device*, UINT, D3D12_CPU_DESCRIPTOR_HANDLE,
                                                         D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_DESCRIPTOR_HEAP_TYPE);

CreateGfxPsoFn g_origCreateGfxPso = nullptr;
CreateComputePsoFn g_origCreateComputePso = nullptr;
DispatchFn g_origDispatch = nullptr;
CopyDescriptorsSimpleFn g_origCopyDescriptorsSimple = nullptr;
CreateRootSigFn g_origCreateRootSig = nullptr;
CreateSrvFn g_origCreateSrv = nullptr;
CreateUavFn g_origCreateUav = nullptr;
CreateRtvFn g_origCreateRtv = nullptr;
DrawInstancedFn g_origDraw = nullptr;
DrawIndexedInstancedFn g_origDrawIndexed = nullptr;
SetPsoFn g_origSetPso = nullptr;
SetRootSigFn g_origSetComputeRoot = nullptr;
SetRootCbvFn g_origSetComputeCbv = nullptr;
SetRootSigFn g_origSetRootSig = nullptr;
using TableFn=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,D3D12_GPU_DESCRIPTOR_HANDLE);
using HeapsFn=void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList*,UINT,ID3D12DescriptorHeap* const*);
TableFn g_origTable=nullptr;
HeapsFn g_origHeaps=nullptr;
bool g_tableHooks=false;
SetRootCbvFn g_origSetRootCbv = nullptr;
ClearStateFn g_origClearState = nullptr;
ResetListFn g_origResetList = nullptr;
typedef HRESULT(STDMETHODCALLTYPE* CreateLibraryFn)(ID3D12Device1*, const void*, SIZE_T, REFIID, void**);
typedef HRESULT(STDMETHODCALLTYPE* LoadGraphicsLibraryFn)(ID3D12PipelineLibrary*, LPCWSTR,
                                                          const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, REFIID, void**);
CreateLibraryFn g_origCreateLibrary = nullptr;
LoadGraphicsLibraryFn g_origLoadGraphicsLibrary = nullptr;

void SetError(const char* msg)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    std::snprintf(g_lastErr, sizeof(g_lastErr), "%s", msg ? msg : "");
}

void NoteFallback(const char* msg)
{
    g_fallbackDelta.fetch_add(1, std::memory_order_relaxed);
    SetError(msg);
}

// ---- list shadow state -----------------------------------------------------
ListState* EnsureListState(ID3D12GraphicsCommandList* list)
{
    if (!list)
        return nullptr;
    if (tlState && tlState->list == list)
        return tlState;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    auto it = g_lists.find(list);
    if (it == g_lists.end()) {
        if (g_lists.size() >= kMaxCachedLists)
            return nullptr; // never invalidate other recording threads’ cached pointers
        auto st = std::make_unique<ListState>();
        st->list = list;
        ListState* raw = st.get();
        g_lists.emplace(list, std::move(st));
        tlState = raw;
        return raw;
    }
    tlState = it->second.get();
    return tlState;
}

void ResetListState(ListState* st)
{
    if (!st)
        return;
    std::memset(st->tables,0,sizeof(st->tables));
    st->graph={};
    st->root = nullptr;
    st->computeRoot = nullptr;
    std::memset(st->computeCbv, 0, sizeof(st->computeCbv));
    st->origPso = nullptr;
    st->repl = nullptr;
    st->replayRtv={};
    st->uiCandidate=st->proxyBound=st->surveyDraw=false;
    st->lutRtvBound = false;
    std::memset(st->hasCbv, 0, sizeof(st->hasCbv));
    std::memset(st->cbv, 0, sizeof(st->cbv));
}

// ---- hashing ---------------------------------------------------------------
uint32_t Crc32Update(uint32_t crc, const uint8_t* p, size_t n)
{
    static uint32_t table[256];
    static const bool ready = [] {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        return true;
    }();
    (void)ready;
    for (size_t i = 0; i < n; ++i)
        crc = table[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    return crc;
}

bool EndsWithCI(const std::string& s, const char* suffix)
{
    const size_t n = std::strlen(suffix);
    if (s.size() < n)
        return false;
    for (size_t i = 0; i < n; ++i) {
        const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(s[s.size() - n + i])));
        const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(suffix[i])));
        if (a != b)
            return false;
    }
    return true;
}

std::string Utf8OfPath(const std::wstring& w)
{
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

bool ReadFileBytes(const std::wstring& path, std::vector<uint8_t>* out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    LARGE_INTEGER size = {};
    if (!GetFileSizeEx(h, &size) || size.QuadPart <= 0 || size.QuadPart > 32 * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out->resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    const BOOL ok = ReadFile(h, out->data(), static_cast<DWORD>(out->size()), &read, nullptr);
    CloseHandle(h);
    if (!ok || read != out->size()) {
        out->clear();
        return false;
    }
    return true;
}

std::wstring Widen(const std::string& s)
{
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

bool ReadProfileBytes(const profile::Profile& p, const std::wstring& path, std::vector<uint8_t>* out)
{
    if (!p.packed) return ReadFileBytes(path,out);
    auto start=Widen(p.dir).size()+1;
    if (start>=path.size()) return false;
    auto name=path.substr(start);
    std::replace(name.begin(),name.end(),L'\\',L'/');
    auto it=p.packed->find(std::string(name.begin(),name.end()));
    if (it==p.packed->end()) return false;
    *out=it->second;
    return true;
}

#include "ue_replay.inl"
#include "ue_ui_layer.inl"

// ---- capture diagnostics / format policy (v5.0.0-wuwa.2) -------------------
void CopyFormatText(char* dst, size_t cap, const char* src)
{
    if (cap)
        std::snprintf(dst, cap, "%s", src ? src : "");
}

void FormatName(DXGI_FORMAT f, char* out, size_t cap)
{
    const char* n = nullptr;
    switch (f) {
    case DXGI_FORMAT_UNKNOWN: n = "UNKNOWN"; break;
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: n = "R8G8B8A8_TYPELESS"; break;
    case DXGI_FORMAT_R8G8B8A8_UNORM: n = "R8G8B8A8_UNORM"; break;
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: n = "R8G8B8A8_UNORM_SRGB"; break;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: n = "B8G8R8A8_TYPELESS"; break;
    case DXGI_FORMAT_B8G8R8A8_UNORM: n = "B8G8R8A8_UNORM"; break;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS: n = "R10G10B10A2_TYPELESS"; break;
    case DXGI_FORMAT_R10G10B10A2_UNORM: n = "R10G10B10A2_UNORM"; break;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS: n = "R16G16B16A16_TYPELESS"; break;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: n = "R16G16B16A16_FLOAT"; break;
    case DXGI_FORMAT_R16G16B16A16_UNORM: n = "R16G16B16A16_UNORM"; break;
    case DXGI_FORMAT_R11G11B10_FLOAT: n = "R11G11B10_FLOAT"; break;
    case DXGI_FORMAT_R32G32B32A32_FLOAT: n = "R32G32B32A32_FLOAT"; break;
    case DXGI_FORMAT_R16G16_FLOAT: n = "R16G16_FLOAT"; break;
    case DXGI_FORMAT_R32_FLOAT: n = "R32_FLOAT"; break;
    case DXGI_FORMAT_R8_UNORM: n = "R8_UNORM"; break;
    case DXGI_FORMAT_D32_FLOAT: n = "D32_FLOAT"; break;
    default: break;
    }
    if (n)
        std::snprintf(out, cap, "%s", n);
    else
        std::snprintf(out, cap, "DXGI_FORMAT_%u", static_cast<unsigned>(f));
}

void DescribeRtvFormats(UINT count, const DXGI_FORMAT* fmts, char* out, size_t cap)
{
    if (!out || cap == 0)
        return;
    if (count == 0 || !fmts) {
        std::snprintf(out, cap, "no RTV");
        return;
    }
    char first[48];
    FormatName(fmts[0], first, sizeof(first));
    if (count == 1)
        std::snprintf(out, cap, "%s", first);
    else
        std::snprintf(out, cap, "%u RTVs (%s, ...)", count, first);
}

// WuWa experiment target policy: only a single HDR10 swap-chain-like target
// may receive PQ code values. R16G16B16A16_FLOAT is the FP16 intermediate/
// swap-chain target RenoDX upgrades to; PQ code values stay in [0,1] and pass
// an FP16 copy unchanged. Anything else (RGBA8, MRT, ...) is rejected and
// reported, never written with PQ data.
bool WuwaTargetCompatible(UINT count, const DXGI_FORMAT* fmts)
{
    if (count != 1 || !fmts)
        return false;
    return fmts[0] == DXGI_FORMAT_R10G10B10A2_UNORM || fmts[0] == DXGI_FORMAT_R16G16B16A16_FLOAT;
}

void NoteFormatRejected(const char* ruleId, const char* fmtDesc)
{
    g_formatRejected.fetch_add(1, std::memory_order_relaxed);
    bool logNow = false;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        CopyFormatText(g_lastRejectedFormat, sizeof(g_lastRejectedFormat), fmtDesc);
        CopyFormatText(g_lastSeenFormat, sizeof(g_lastSeenFormat), fmtDesc);
        const std::string key = std::string(ruleId ? ruleId : "?") + "|" + (fmtDesc ? fmtDesc : "?");
        logNow = g_loggedRejectKeys.insert(key).second;
    }
    if (logNow)
        logg::Write("gamehdr: PS hash match %s rejected: target format %s (WuWa needs a single R10G10B10A2_UNORM or R16G16B16A16_FLOAT RTV; PQ output not written)",
                    ruleId ? ruleId : "?", fmtDesc ? fmtDesc : "?");
}

std::wstring UeDumpDirectory()
{
    wchar_t exePath[MAX_PATH * 4] = {};
    const DWORD n = GetModuleFileNameW(nullptr, exePath, static_cast<DWORD>(std::size(exePath)));
    std::wstring dir;
    if (n > 0 && n < std::size(exePath)) {
        dir.assign(exePath, n);
        const size_t slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
            dir.resize(slash + 1);
    }
    dir += g_traceOnly ? L"CameraFilters_uetrace" : L"CameraFilters_uedump";
    return dir;
}

void AppendDumpText(const wchar_t* fileName, const char* text)
{
    const std::wstring path = UeDumpDirectory() + L"\\" + fileName;
    FILE* f = _wfopen(path.c_str(), L"ab");
    if (!f)
        return;
    fwrite(text, 1, std::strlen(text), f);
    fclose(f);
}

// Writes each unique compute shader bytecode (raw DXBC/DXIL container) to
// CameraFilters_uedump\cs_<CRC32>.cso and appends a line to index.txt.
void DumpComputeShader(const void* code, size_t len, uint32_t crc, const char* source)
{
    if (g_traceOnly || !g_ueDump || !code || len == 0)
        return;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (g_csDumped.find(crc) != g_csDumped.end())
        return;
    const bool canDump = g_csDumpCount < kUeDumpMaxShaders && len <= 2u * 1024u * 1024u;
    g_csDumped[crc] = canDump;
    if (!canDump)
        return;
    const std::wstring dir = UeDumpDirectory();
    CreateDirectoryW(dir.c_str(), nullptr);
    wchar_t name[64];
    swprintf(name, 64, L"cs_%08X.cso", static_cast<unsigned>(crc));
    const std::wstring path = dir + L"\\" + name;
    bool written = false;
    if (FILE* f = _wfopen(path.c_str(), L"wb")) {
        written = fwrite(code, 1, len, f) == len;
        fclose(f);
    }
    char line[192];
    std::snprintf(line, sizeof(line), "crc=%08X size=%zu source=%s file=cs_%08X.cso written=%d\n",
                  static_cast<unsigned>(crc), len, source ? source : "?", static_cast<unsigned>(crc),
                  written ? 1 : 0);
    AppendDumpText(L"index.txt", line);
    if (written)
        ++g_csDumpCount;
}

// Appends each unique pixel shader bytecode to CameraFilters_uedump\ps_all.bin
// (records: uint32 crc, uint32 size, bytes) and ps_index.txt. The LUT Builder
// in UE 5.4 can be a pixel shader drawing into the 3D LUT RTV; the draw-time
// tracking below logs the exact PS CRC that targets the upgraded LUT volume.
void DumpPixelShaderAll(const void* code, size_t len, uint32_t crc, const char* source)
{
    if (g_traceOnly || !g_ueDump || !code || len == 0)
        return;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (g_psDumpedAll.find(crc) != g_psDumpedAll.end())
        return;
    if (g_psDumpedBytes + len > kUeDumpPsMaxBytes) {
        g_psDumpedAll.insert(crc);
        return;
    }
    const std::wstring dir = UeDumpDirectory();
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring path = dir + L"\\ps_all.bin";
    bool written = false;
    if (FILE* f = _wfopen(path.c_str(), L"ab")) {
        const uint32_t crc32 = crc;
        const uint32_t n = static_cast<uint32_t>(len);
        written = fwrite(&crc32, sizeof(crc32), 1, f) == 1 && fwrite(&n, sizeof(n), 1, f) == 1 &&
                  fwrite(code, 1, len, f) == len;
        fclose(f);
    }
    if (!written)
        return;
    g_psDumpedAll.insert(crc);
    g_psDumpedBytes += len;
    char line[192];
    std::snprintf(line, sizeof(line), "crc=%08X size=%zu source=%s\n", static_cast<unsigned>(crc), len,
                  source ? source : "?");
    AppendDumpText(L"ps_index.txt", line);
}

struct SeenPso {
    int ruleIndex = -1;
    uint32_t crc = 0;
    ReplacementRule rule;
};

// Counts every PS-bearing PSO creation, records the unique PS CRC32 and checks
// the rules. Hash matching happens before any target-format filtering.
// `rtvCount` < 0 means unknown; the shader-dump filter only dumps PS that
// render to at most one RTV (post-process / LUT-builder style passes), which
// keeps ps_all.bin small while guaranteeing the single-RTV LUT Builder is kept.
SeenPso ObservePixelShader(const void* code, size_t len, const char* fmtDesc, const char* source, int rtvCount = -1)
{
    SeenPso out;
    if (!code || len == 0)
        return out;
    g_psoCaptured.fetch_add(1, std::memory_order_relaxed);
    const uint32_t crc = HashCrc32(code, len);
    out.crc = crc;
    cfx::feedback::creation(crc);
    if (g_ue && rtvCount <= 1)
        DumpPixelShaderAll(code, len, crc, source);
    const uint64_t fnv = g_wuwa ? 0 : HashFnv1a64(code, len);
    bool firstCapture = false;
    bool firstMatch = false;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_seenPsHashes.insert(crc);
        for (size_t i = 0; i < g_rules.size(); ++i) {
            const auto& r = g_rules[i];
            if (r.stage != "ps") continue;
            if ((r.isCrc32 && static_cast<uint32_t>(r.hash) == crc) || (!r.isCrc32 && r.hash == fnv)) {
                out.ruleIndex = static_cast<int>(i);
                out.rule = r;
                break;
            }
        }
        if (!g_firstPsoLogged) {
            g_firstPsoLogged = true;
            firstCapture = true;
        }
        if (out.ruleIndex >= 0 && !g_firstHashMatchLogged) {
            g_firstHashMatchLogged = true;
            firstMatch = true;
        }
    }
    if (out.ruleIndex >= 0)
        g_hashMatches.fetch_add(1, std::memory_order_relaxed);
    if (firstCapture)
        logg::Write("gamehdr: first DX12 PSO captured (ps=%zu bytes target=%s source=%s)",
                    len, fmtDesc ? fmtDesc : "?", source ? source : "?");
    if (firstMatch)
        logg::Write("gamehdr: first PS hash match %s (target=%s source=%s)",
                    out.rule.id.c_str(), fmtDesc ? fmtDesc : "?", source ? source : "?");
    return out;
}

// Counts compute PSO creations and matches CS rules (UE Extended LUT builders).
SeenPso ObserveShaderCS(const void* code, size_t len, const char* source)
{
    SeenPso out;
    if (!code || len == 0)
        return out;
    g_psoCaptured.fetch_add(1, std::memory_order_relaxed);
    const uint32_t crc = HashCrc32(code, len);
    out.crc = crc;
    DumpComputeShader(code, len, crc, source);
    const uint64_t fnv = HashFnv1a64(code, len);
    bool firstCapture = false;
    bool firstMatch = false;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_seenPsHashes.insert(crc); // legacy diagnostic counts unique PS and CS hashes
        for (size_t i = 0; i < g_rules.size(); ++i) {
            const auto& r = g_rules[i];
            if (r.stage != "cs")
                continue;
            if ((r.isCrc32 && static_cast<uint32_t>(r.hash) == crc) || (!r.isCrc32 && r.hash == fnv)) {
                out.ruleIndex = static_cast<int>(i);
                out.rule = r;
                break;
            }
        }
        if (!g_firstComputeLogged) {
            g_firstComputeLogged = true;
            firstCapture = true;
        }
        if (out.ruleIndex >= 0 && !g_firstComputeMatchLogged) {
            g_firstComputeMatchLogged = true;
            firstMatch = true;
        }
    }
    if (out.ruleIndex >= 0)
        g_hashMatches.fetch_add(1, std::memory_order_relaxed);
    if (firstCapture)
        logg::Write("gamehdr: first DX12 compute PSO captured (cs=%zu bytes source=%s)", len,
                    source ? source : "?");
    if (firstMatch)
        logg::Write("gamehdr: first CS hash match %s (source=%s)", out.rule.id.c_str(), source ? source : "?");
    return out;
}

// Shared by CreateGraphicsPipelineState and LoadGraphicsPipeline: hash first,
// then check the target format, then build the replacement PSO.
void ProcessCandidatePso(ID3D12Device* device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* pDesc,
                         ID3D12PipelineState* origPso, REFIID riid, UINT rtvCount,
                         const DXGI_FORMAT* rtvFormats, const char* source)
{
    if (!g_origCreateGfxPso || !device || !pDesc || !origPso || !pDesc->PS.pShaderBytecode ||
        pDesc->PS.BytecodeLength == 0)
        return;
    char fmt[96];
    DescribeRtvFormats(rtvCount, rtvFormats, fmt, sizeof(fmt));
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        CopyFormatText(g_lastSeenFormat, sizeof(g_lastSeenFormat), fmt);
    }
    const SeenPso seen =
        ObservePixelShader(pDesc->PS.pShaderBytecode, pDesc->PS.BytecodeLength, fmt, source, static_cast<int>(rtvCount));
    if(graph56::active)graph56::shader(origPso,seen.crc,rtvCount,pDesc->BlendState.RenderTarget[0].BlendEnable);
    if (g_ueDump) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_psPsoCrc[origPso] = seen.crc;
    }
    if (seen.ruleIndex < 0)
        return;
    const ReplacementRule& ruleCopy = seen.rule;
    if (ruleCopy.stage != "ps")
        return;
    if (g_wuwa && !WuwaTargetCompatible(rtvCount, rtvFormats)) {
        NoteFormatRejected(ruleCopy.id.c_str(), fmt);
        return;
    }
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (g_replacements.find(origPso) != g_replacements.end())
            return;
    }
    std::shared_ptr<TableBinding> table;
    int paramsRootIndex = -1;
    if (ruleCopy.paramsRegister >= 0) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        auto rsIt = g_rootSigs.find(pDesc->pRootSignature);
        if (rsIt == g_rootSigs.end()) {
            NoteFallback("root signature not captured for replacement shader");
            logg::Write("gamehdr: replacement skipped for %s: unknown root signature", ruleCopy.id.c_str());
            return;
        }
        const uint64_t key = (uint64_t(uint32_t(ruleCopy.paramsSpace)) << 32) | uint32_t(ruleCopy.paramsRegister);
        auto pIt = rsIt->second.cbvRootIndex.find(key);
        if (pIt!=rsIt->second.cbvRootIndex.end()) paramsRootIndex=pIt->second;
        else if (rsIt->second.table && rsIt->second.table->key==key)
            table=rsIt->second.table;
        else {
            NoteFallback("unsupported or missing graphics CBV binding");
            return;
        }
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC nd = *pDesc;
    if (table) nd.pRootSignature=table->replacement;
    nd.CachedPSO = {};
    nd.PS.pShaderBytecode = ruleCopy.bytecode.data();
    nd.PS.BytecodeLength = ruleCopy.bytecode.size();
    void* replPtr = nullptr;
    const HRESULT hr2 = g_origCreateGfxPso(device, &nd, riid, &replPtr);
    if (FAILED(hr2) || !replPtr) {
        NoteFallback("CreateGraphicsPipelineState failed for replacement shader");
        logg::Write("gamehdr: replacement PSO creation failed for %s hr=0x%08lX target=%s",
                    ruleCopy.id.c_str(), static_cast<unsigned long>(hr2), fmt);
        return;
    }
    ID3D12PipelineState* repl = reinterpret_cast<ID3D12PipelineState*>(replPtr);
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        auto ins = g_replacements.emplace(origPso, ReplacementInfo{repl, ruleCopy.id, paramsRootIndex, false});
        if (!ins.second) {
            repl->Release();
            return;
        }
        ins.first->second.table=std::move(table);
        g_activeReplacements.store(static_cast<int>(g_replacements.size()), std::memory_order_release);
    }
    origPso->AddRef(); // all cached keys own one reference until teardown
    if (g_wuwa || g_ue) {
        if (g_wuwa)
            logg::Write("gamehdr: matched DX12 PSO %s (source=%s target=%s%s)", ruleCopy.id.c_str(), source, fmt,
                        (rtvFormats && rtvCount == 1 && rtvFormats[0] == DXGI_FORMAT_R16G16B16A16_FLOAT) ? " fp16=1" : "");
        else
            logg::Write("gamehdr: matched DX12 PSO %s (UE Extended, source=%s target=%s)", ruleCopy.id.c_str(), source, fmt);
    }
    g_psoDelta.fetch_add(1, std::memory_order_relaxed);
}

// ---- hooks -----------------------------------------------------------------

#include "table_binding.inl"

HRESULT STDMETHODCALLTYPE CreateRootSignatureHook(ID3D12Device* device, UINT nodeMask, const void* pBlob,
                                                  SIZE_T blobSize, REFIID riid, void** ppv)
{
    if (!g_origCreateRootSig)
        return E_FAIL;
    const HRESULT hr = g_origCreateRootSig(device, nodeMask, pBlob, blobSize, riid, ppv);
    if (SUCCEEDED(hr) && ppv && *ppv && pBlob && blobSize > 0) {
        static const GUID kIID_ID3D12RootSignatureDeserializer = {
            0x34ab647b, 0x3cc8, 0x46ac, { 0x84, 0x1b, 0xc0, 0x96, 0x56, 0x45, 0xc0, 0x46 }
        };
        typedef HRESULT(WINAPI* PFN_CreateDeserializer)(LPCVOID, SIZE_T, REFIID, void**);
        static PFN_CreateDeserializer createDeser = nullptr;
        if (!createDeser) {
            HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
            if (d3d12)
                createDeser = reinterpret_cast<PFN_CreateDeserializer>(
                    GetProcAddress(d3d12, "D3D12CreateRootSignatureDeserializer"));
        }
        const D3D12_ROOT_SIGNATURE_DESC* desc=nullptr;
        ID3D12RootSignatureDeserializer* legacy=nullptr;
        ID3D12VersionedRootSignatureDeserializer* versioned=nullptr;
        static const GUID iid={0x7F91CE67,0x090C,0x4BB7,{0xB7,0x8E,0xED,0x8F,0xF2,0xE3,0x1D,0xA0}};
        auto fn=reinterpret_cast<PFN_CreateDeserializer>(GetProcAddress(GetModuleHandleW(L"d3d12.dll"),
            "D3D12CreateVersionedRootSignatureDeserializer"));
        if (fn && SUCCEEDED(fn(pBlob,blobSize,iid,reinterpret_cast<void**>(&versioned))) && versioned) {
            const D3D12_VERSIONED_ROOT_SIGNATURE_DESC* converted=nullptr;
            if (SUCCEEDED(versioned->GetRootSignatureDescAtVersion(D3D_ROOT_SIGNATURE_VERSION_1_0,&converted)) && converted)
                desc=&converted->Desc_1_0;
        }
        if (!desc && createDeser && SUCCEEDED(createDeser(pBlob,blobSize,kIID_ID3D12RootSignatureDeserializer,
                reinterpret_cast<void**>(&legacy))) && legacy) desc=legacy->GetRootSignatureDesc();
        RootSigInfo info;
        if (desc && desc->pParameters) {
            for (UINT i=0;i<desc->NumParameters && i<kMaxRootParams;++i) {
                const auto& param=desc->pParameters[i];
                if (param.ParameterType!=D3D12_ROOT_PARAMETER_TYPE_CBV) continue;
                auto key=(uint64_t(param.Descriptor.RegisterSpace)<<32)|param.Descriptor.ShaderRegister;
                if (param.ShaderVisibility==D3D12_SHADER_VISIBILITY_ALL) info.computeIndex[key]=i;
                if (!(desc->Flags&D3D12_ROOT_SIGNATURE_FLAG_DENY_PIXEL_SHADER_ROOT_ACCESS) &&
                    (param.ShaderVisibility==D3D12_SHADER_VISIBILITY_ALL || param.ShaderVisibility==D3D12_SHADER_VISIBILITY_PIXEL))
                    info.cbvRootIndex[key]=i;
            }
        }
        if(graph56::active && desc)graph56::signature(static_cast<ID3D12RootSignature*>(*ppv),*desc);
        if (!g_traceOnly && g_tableHooks && desc && desc->pParameters)
            info.table=MakeTableBinding(device,nodeMask,static_cast<ID3D12RootSignature*>(*ppv),*desc);
        if (legacy) legacy->Release();
        if (versioned) versioned->Release();
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_rootSigs[reinterpret_cast<ID3D12RootSignature*>(*ppv)] = std::move(info);
    }
    return hr;
}

void ProcessCandidateComputePso(ID3D12Device* device, const D3D12_COMPUTE_PIPELINE_STATE_DESC* pDesc,
                                ID3D12PipelineState* origPso, REFIID riid, const char* source)
{
    if (!g_compute || !g_origCreateComputePso || !device || !pDesc || !origPso || !pDesc->CS.pShaderBytecode ||
        pDesc->CS.BytecodeLength == 0)
        return;
    const SeenPso seen = ObserveShaderCS(pDesc->CS.pShaderBytecode, pDesc->CS.BytecodeLength, source);
    if (g_ueDump) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_csPsoCrc[origPso] = seen.crc;
    }
    if (seen.ruleIndex < 0 || seen.rule.stage != "cs")
        return;
    const ReplacementRule ruleCopy = seen.rule;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (g_replacements.find(origPso) != g_replacements.end())
            return;
    }
    int paramsRootIndex = -1;
    if (ruleCopy.paramsRegister >= 0) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        auto rsIt = g_rootSigs.find(pDesc->pRootSignature);
        if (rsIt == g_rootSigs.end()) {
            NoteFallback("root signature not captured for replacement shader");
            logg::Write("gamehdr: replacement skipped for %s: unknown root signature", ruleCopy.id.c_str());
            return;
        }
        const uint64_t key = (uint64_t(uint32_t(ruleCopy.paramsSpace)) << 32) | uint32_t(ruleCopy.paramsRegister);
        auto pIt = rsIt->second.computeIndex.find(key);
        if (pIt == rsIt->second.computeIndex.end()) {
            NoteFallback("parameter cbuffer is not a root CBV in the game root signature");
            logg::Write("gamehdr: replacement skipped for %s: cbuffer b%d space %d is not a root CBV",
                        ruleCopy.id.c_str(), ruleCopy.paramsRegister, ruleCopy.paramsSpace);
            return;
        }
        paramsRootIndex = pIt->second;
    }
    D3D12_COMPUTE_PIPELINE_STATE_DESC nd = *pDesc;
    nd.CachedPSO = {};
    nd.CS.pShaderBytecode = ruleCopy.bytecode.data();
    nd.CS.BytecodeLength = ruleCopy.bytecode.size();
    void* replPtr = nullptr;
    const HRESULT hr2 = g_origCreateComputePso(device, &nd, riid, &replPtr);
    if (FAILED(hr2) || !replPtr) {
        NoteFallback("CreateComputePipelineState failed for replacement shader");
        logg::Write("gamehdr: replacement compute PSO creation failed for %s hr=0x%08lX", ruleCopy.id.c_str(),
                    static_cast<unsigned long>(hr2));
        return;
    }
    ID3D12PipelineState* repl = reinterpret_cast<ID3D12PipelineState*>(replPtr);
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        auto ins = g_replacements.emplace(origPso, ReplacementInfo{repl, ruleCopy.id, paramsRootIndex, true});
        if (ins.second) ins.first->second.computeRoot = pDesc->pRootSignature;
        if (!ins.second) {
            repl->Release();
            return;
        }
        g_activeReplacements.store(static_cast<int>(g_replacements.size()), std::memory_order_release);
    }
    origPso->AddRef();
    g_psoDelta.fetch_add(1, std::memory_order_relaxed);
    logg::Write("gamehdr: matched DX12 compute PSO %s (source=%s)", ruleCopy.id.c_str(), source);
}

HRESULT STDMETHODCALLTYPE CreateGfxPsoHook(ID3D12Device* device, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* pDesc,
                                           REFIID riid, void** ppPipelineState)
{
    if (!g_origCreateGfxPso)
        return E_FAIL;
    if (resource_upgrade::ThreadBypass())
        return g_origCreateGfxPso(device, pDesc, riid, ppPipelineState);
    // UE Extended: PSO render-target formats follow the upgraded resource
    // formats (BGRA8/R10G10B10A2 -> FP16). Patch before creating the PSO so
    // both the original and replacement PSOs match the upgraded RTVs.
    D3D12_GRAPHICS_PIPELINE_STATE_DESC patched;
    const D3D12_GRAPHICS_PIPELINE_STATE_DESC* useDesc = pDesc;
    if (g_ue && pDesc && resource_upgrade::IsActive()) {
        patched = *pDesc;
        const UINT n = patched.NumRenderTargets > 8 ? 8 : patched.NumRenderTargets;
        for (UINT i = 0; i < n; ++i)
            patched.RTVFormats[i] = resource_upgrade::RemapPsoRtvFormat(patched.RTVFormats[i]);
        useDesc = &patched;
    }
    const HRESULT hr = g_origCreateGfxPso(device, useDesc, riid, ppPipelineState);
    if (FAILED(hr) || !ppPipelineState || !*ppPipelineState || !useDesc || !useDesc->PS.pShaderBytecode ||
        useDesc->PS.BytecodeLength == 0)
        return hr;
    if (!g_traceOnly && g_rules.empty())
        return hr;
    ProcessCandidatePso(device, useDesc, reinterpret_cast<ID3D12PipelineState*>(*ppPipelineState), riid,
                        useDesc->NumRenderTargets, useDesc->RTVFormats, "legacy");
    return hr;
}

HRESULT STDMETHODCALLTYPE CreateComputePsoHook(ID3D12Device* device, const D3D12_COMPUTE_PIPELINE_STATE_DESC* pDesc,
                                               REFIID riid, void** ppPipelineState)
{
    if (!g_origCreateComputePso)
        return E_FAIL;
    if (resource_upgrade::ThreadBypass() || !g_compute)
        return g_origCreateComputePso(device, pDesc, riid, ppPipelineState);
    const HRESULT hr = g_origCreateComputePso(device, pDesc, riid, ppPipelineState);
    if (FAILED(hr) || !ppPipelineState || !*ppPipelineState || !pDesc || !pDesc->CS.pShaderBytecode ||
        pDesc->CS.BytecodeLength == 0 || (!g_traceOnly && g_rules.empty()))
        return hr;
    ProcessCandidateComputePso(device, pDesc, reinterpret_cast<ID3D12PipelineState*>(*ppPipelineState), riid,
                               "legacy");
    return hr;
}

void NoteLutVolumeView(const char* kind, ID3D12Resource* resource)
{
    if (!resource || !resource_upgrade::IsUpgradedTexture3D(resource))
        return;
    bool* flag = std::strcmp(kind, "UAV") == 0 ? &g_loggedLutUav
                 : std::strcmp(kind, "SRV") == 0 ? &g_loggedLutSrv
                                                 : &g_loggedLutRtv;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (*flag)
            return;
        *flag = true;
    }
    logg::Write("gamehdr: %s view created on upgraded 3D LUT volume", kind);
}

void STDMETHODCALLTYPE CreateSrvHook(ID3D12Device* device, ID3D12Resource* resource,
                                     const D3D12_SHADER_RESOURCE_VIEW_DESC* desc,
                                     D3D12_CPU_DESCRIPTOR_HANDLE dest)
{
    if (!g_origCreateSrv)
        return;
    if(graph56::active)graph56::view(resource,dest.ptr,desc?desc->Format:DXGI_FORMAT_UNKNOWN);
    NoteLutVolumeView("SRV", resource);
    D3D12_SHADER_RESOURCE_VIEW_DESC tmp = {};
    const D3D12_SHADER_RESOURCE_VIEW_DESC* use = desc;
    if (resource_upgrade::RemapSrvDesc(resource, desc, &tmp, &use,true)) {
        g_origCreateSrv(device, resource, use, dest);
        gamehdr::ReportResourcesUpgraded(0, 1);
        return;
    }
    g_origCreateSrv(device, resource, desc, dest);
}

void STDMETHODCALLTYPE CreateUavHook(ID3D12Device* device, ID3D12Resource* resource, ID3D12Resource* counter,
                                     const D3D12_UNORDERED_ACCESS_VIEW_DESC* desc,
                                     D3D12_CPU_DESCRIPTOR_HANDLE dest)
{
    if (!g_origCreateUav)
        return;
    if(graph56::active)graph56::view(nullptr,dest.ptr,DXGI_FORMAT_UNKNOWN);
    NoteLutVolumeView("UAV", resource);
    D3D12_UNORDERED_ACCESS_VIEW_DESC tmp = {};
    const D3D12_UNORDERED_ACCESS_VIEW_DESC* use = desc;
    if (resource_upgrade::RemapUavDesc(resource, desc, &tmp, &use,true)) {
        g_origCreateUav(device, resource, counter, use, dest);
        gamehdr::ReportResourcesUpgraded(0, 1);
        return;
    }
    g_origCreateUav(device, resource, counter, desc, dest);
}

void STDMETHODCALLTYPE CreateRtvHook(ID3D12Device* device, ID3D12Resource* resource,
                                     const D3D12_RENDER_TARGET_VIEW_DESC* desc,
                                     D3D12_CPU_DESCRIPTOR_HANDLE dest)
{
    if (!g_origCreateRtv)
        return;
    if(graph56::active)graph56::view(resource,dest.ptr,desc?desc->Format:DXGI_FORMAT_UNKNOWN);
    if (g_traceOnly) {
        g_origCreateRtv(device, resource, desc, dest);
        bool candidate = false;
        if (resource && (!desc || desc->ViewDimension == D3D12_RTV_DIMENSION_TEXTURE3D)) {
            D3D12_RESOURCE_DESC v{};
            resource->GetDesc(&v);
            candidate = v.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE3D &&
                        v.Width == v.Height && v.Width == v.DepthOrArraySize &&
                        (v.Width == 16 || v.Width == 32 || v.Width == 64);
        }
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (candidate) g_lutRtvHandles.insert(dest.ptr);
        else g_lutRtvHandles.erase(dest.ptr);
        return;
    }
    const bool lutVolume = resource_upgrade::IsUpgradedTexture3D(resource);
    NoteLutVolumeView("RTV", resource);
    D3D12_RENDER_TARGET_VIEW_DESC tmp = {};
    const D3D12_RENDER_TARGET_VIEW_DESC* use = desc;
    if (resource_upgrade::RemapRtvDesc(resource, desc, &tmp, &use,true)) {
        g_origCreateRtv(device, resource, use, dest);
        gamehdr::ReportResourcesUpgraded(0, 1);
    } else {
        g_origCreateRtv(device, resource, desc, dest);
    }
    if(replay::ready && !resource_upgrade::ThreadBypass()){
        std::lock_guard<std::recursive_mutex> guard(replay::lock);
        replay::handles.erase(dest.ptr);
        auto it=replay::slots.find(resource);
        if(it!=replay::slots.end() && (!desc || (desc->ViewDimension==D3D12_RTV_DIMENSION_TEXTURE3D &&
            !desc->Texture3D.FirstWSlice && desc->Texture3D.WSize>=replay::edge)))
            replay::handles[dest.ptr]=it->second.get();
    }
    if(g_uiSurvey && !resource_upgrade::ThreadBypass()){
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_proxyRtvs.erase(dest.ptr);
        for(const auto& pair:g_proxyBuffers)
            for(auto* proxy:pair.second)if(proxy && proxy==resource)g_proxyRtvs[dest.ptr]=proxy;
    }
    if (g_ueDump) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (lutVolume) g_lutRtvHandles.insert(dest.ptr);
        else g_lutRtvHandles.erase(dest.ptr);
    }
}

// RTV ranges can be scattered on either side. Preserve metadata even when
// a descriptor previously belonging to a LUT is overwritten by a normal RTV.
using CopyRangesFn=void(STDMETHODCALLTYPE*)(ID3D12Device*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,
    const UINT*,UINT,const D3D12_CPU_DESCRIPTOR_HANDLE*,const UINT*,D3D12_DESCRIPTOR_HEAP_TYPE);
CopyRangesFn g_origCopyRanges=nullptr;

void TrackRtvRange(UINT numDescriptors,D3D12_CPU_DESCRIPTOR_HANDLE destRangeStart,
                   D3D12_CPU_DESCRIPTOR_HANDLE srcRangeStart,D3D12_DESCRIPTOR_HEAP_TYPE descriptorHeapsType)
{
    if(replay::ready && descriptorHeapsType==D3D12_DESCRIPTOR_HEAP_TYPE_RTV){
        std::lock_guard<std::recursive_mutex> guard(replay::lock);
        for(UINT i=0;i<numDescriptors;i++){
            auto dst=destRangeStart.ptr+i*g_rtvInc;
            auto it=replay::handles.find(srcRangeStart.ptr+i*g_rtvInc);
            if(it==replay::handles.end()) replay::handles.erase(dst);
            else replay::handles[dst]=it->second;
        }
    }
    if(g_uiSurvey && descriptorHeapsType==D3D12_DESCRIPTOR_HEAP_TYPE_RTV){
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        for(UINT i=0;i<numDescriptors;i++){
            auto dst=destRangeStart.ptr+i*g_rtvInc;
            auto view=g_proxyRtvs.find(srcRangeStart.ptr+i*g_rtvInc);
            if(view!=g_proxyRtvs.end())g_proxyRtvs[dst]=view->second;
            else g_proxyRtvs.erase(dst);
        }
    }
    if (!g_ue || !g_ueDump || descriptorHeapsType != D3D12_DESCRIPTOR_HEAP_TYPE_RTV)
        return;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (g_lutRtvHandles.empty())
        return;
    for (UINT i = 0; i < numDescriptors; ++i) {
        const size_t s = srcRangeStart.ptr + static_cast<size_t>(i) * g_rtvInc;
        const size_t d = destRangeStart.ptr + static_cast<size_t>(i) * g_rtvInc;
        if (!g_lutRtvHandles.count(s)) {
            g_lutRtvHandles.erase(d);
            continue;
        }
        if (!g_lutRtvHandles.count(d)) {
            g_lutRtvHandles.insert(d);
            logg::Write("gamehdr: LUT RTV descriptor copied to 0x%llX", static_cast<unsigned long long>(d));
        }
    }
}

void STDMETHODCALLTYPE CopyDescriptorsSimpleHook(ID3D12Device* device, UINT numDescriptors,
                                                 D3D12_CPU_DESCRIPTOR_HANDLE destRangeStart,
                                                 D3D12_CPU_DESCRIPTOR_HANDLE srcRangeStart,
                                                 D3D12_DESCRIPTOR_HEAP_TYPE descriptorHeapsType)
{
    if (!g_origCopyDescriptorsSimple)
        return;
    g_origCopyDescriptorsSimple(device, numDescriptors, destRangeStart, srcRangeStart, descriptorHeapsType);
    if(graph56::active)graph56::copy(numDescriptors,destRangeStart.ptr,srcRangeStart.ptr,descriptorHeapsType);
    if (descriptorHeapsType==D3D12_DESCRIPTOR_HEAP_TYPE_RTV)
        TrackRtvRange(numDescriptors,destRangeStart,srcRangeStart,descriptorHeapsType);
}

void STDMETHODCALLTYPE CopyRangesHook(ID3D12Device* dev,UINT nd,const D3D12_CPU_DESCRIPTOR_HANDLE* dst,
        const UINT* ds,UINT ns,const D3D12_CPU_DESCRIPTOR_HANDLE* src,const UINT* ss,D3D12_DESCRIPTOR_HEAP_TYPE type)
{
    g_origCopyRanges(dev,nd,dst,ds,ns,src,ss,type);
    if ((type!=D3D12_DESCRIPTOR_HEAP_TYPE_RTV && !(graph56::active && type==D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV)) || !dst || !src || !g_rtvInc) return;
    auto step=type==D3D12_DESCRIPTOR_HEAP_TYPE_RTV?g_rtvInc:graph56::stride;
    UINT d=0,s=0,di=0,si=0;
    while (d<nd && s<ns) {
        const UINT dn=ds?ds[d]:1, sn=ss?ss[s]:1;
        if (di==dn) { ++d; di=0; continue; }
        if (si==sn) { ++s; si=0; continue; }
        const UINT n=std::min(dn-di,sn-si);
        if(graph56::active)graph56::copy(n,dst[d].ptr+SIZE_T(di)*step,src[s].ptr+SIZE_T(si)*step,type);
        if(type==D3D12_DESCRIPTOR_HEAP_TYPE_RTV)TrackRtvRange(n,{dst[d].ptr+SIZE_T(di)*g_rtvInc},{src[s].ptr+SIZE_T(si)*g_rtvInc},type);
        di+=n;
        si+=n;
    }
}

void STDMETHODCALLTYPE SetRootSigHook(ID3D12GraphicsCommandList* list, ID3D12RootSignature* rs)
{
    if (g_origSetRootSig)
        g_origSetRootSig(list, rs);
    if (g_wuwa) return;
    ListState* st = EnsureListState(list);
    if (st && st->root != rs) {
        std::memset(st->tables,0,sizeof(st->tables));
        st->root = rs;
        if(graph56::active)st->graph.layout=graph56::read<graph56::Layout>(rs,graph56::signatureKey);
        // Changing the root signature does not invalidate the PSO.
        std::memset(st->hasCbv, 0, sizeof(st->hasCbv));
        std::memset(st->cbv, 0, sizeof(st->cbv));
    }
}

void STDMETHODCALLTYPE SetPsoHook(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pso)
{
    if (!g_origSetPso)
        return;
    if(resource_upgrade::ThreadBypass()){g_origSetPso(list,pso);return;}
    ListState* st = EnsureListState(list);
    const ReplacementInfo* repl = nullptr;
    if (st && (replay::ready || g_enabled.load(std::memory_order_acquire)) && g_activeReplacements.load(std::memory_order_acquire) > 0 &&
        pso) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        st->uiCandidate=ui_layer::enabled && ui_layer::variants.count(pso);
        if(g_uiSurvey){
            auto cit=g_compositors.find(pso);
            st->surveyDraw=cit!=g_compositors.end()&&!cit->second.reported;
        }
        auto it = g_replacements.find(pso);
        if (it != g_replacements.end())
            repl = &it->second;
    }
    if (st) {
        st->origPso = pso;
        if(graph56::active)st->graph.ps=graph56::read<graph56::Shader>(pso,graph56::shaderKey);
        st->repl = repl;
    }
    g_origSetPso(list, pso);
}

void STDMETHODCALLTYPE SetRootCbvHook(ID3D12GraphicsCommandList* list, UINT rootIndex, D3D12_GPU_VIRTUAL_ADDRESS addr)
{
    if (g_origSetRootCbv)
        g_origSetRootCbv(list, rootIndex, addr);
    if (!g_wuwa && rootIndex < kMaxRootParams) {
        ListState* st = EnsureListState(list);
        if (st) {
            st->hasCbv[rootIndex] = true;
            st->cbv[rootIndex] = addr;
        }
    }
}

void STDMETHODCALLTYPE ClearStateHook(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pso)
{
    if (g_origClearState)
        g_origClearState(list, pso);
    ListState* st = EnsureListState(list);
    ResetListState(st);
    if (pso) SetPsoHook(list, pso);
}

HRESULT STDMETHODCALLTYPE ResetHook(ID3D12GraphicsCommandList* list, ID3D12CommandAllocator* alloc,
                                    ID3D12PipelineState* pso)
{
    HRESULT hr = g_origResetList ? g_origResetList(list, alloc, pso) : E_FAIL;
    ListState* st = EnsureListState(list);
    ResetListState(st);
    if (SUCCEEDED(hr) && pso) SetPsoHook(list, pso);
    return hr;
}

void DrawWithReplacement(ID3D12GraphicsCommandList* list, bool indexed, UINT arg0, UINT arg1, UINT arg2, INT arg3,
                         UINT arg4, UINT arg5)
{
    ListState* st = EnsureListState(list);
    const bool eligible=graph56::active && st && arg0 && arg1 && list->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT;
    if(graph56::active && !eligible)graph56::gap();
    const bool pathOk=eligible &&
        graph56::draw(st->graph,st->tables);
    if(graph56::guarded && (!pathOk || !st || !st->repl)){
        if(indexed)g_origDrawIndexed(list,arg0,arg1,arg2,arg3,arg4);
        else g_origDraw(list,arg0,arg1,arg2,arg4);
        return;
    }
    if(indexed && st && st->uiCandidate && st->replayRtv.ptr && arg1==1 && arg0 && arg0%3==0 &&
       ui_layer::enabled && list->GetType()==D3D12_COMMAND_LIST_TYPE_DIRECT)
        ui_layer::capture(list,*st,arg0,arg2,arg3,arg4);
    if(st && st->surveyDraw && g_uiSurvey){
        st->surveyDraw=false;
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        auto it=g_compositors.find(st->origPso);
        if(it!=g_compositors.end()&&!it->second.reported){
            auto& x=it->second;x.reported=true;
            logg::Write("UE draw crc=%08X blend=%d/%d indexed=%d count=%u format=%d proxy=%d",x.crc,x.src,x.dst,indexed,arg0,int(x.format),st->proxyBound);
        }
    }
    if (replay::ready && st && st->repl && st->repl->capturePso && st->replayRtv.ptr) {
        std::lock_guard<std::recursive_mutex> guard(replay::lock);
        auto it=replay::handles.find(st->replayRtv.ptr);
        if (it!=replay::handles.end()) {
            auto& a=*it->second;
            auto draw=[&](){
                if(indexed)g_origDrawIndexed(list,arg0,arg1,arg2,arg3,arg4);
                else g_origDraw(list,arg0,arg1,arg2,arg4);
            };
            // Only bind the FP16 variant for the tracked 3D volume. Other
            // R10 render targets must keep their original PSO.
            if(st->repl->native16)g_origSetPso(list,st->repl->native16);
            draw();
            if(arg1!=replay::edge){
                if(st->repl->native16)g_origSetPso(list,st->origPso);
                a.valid=a.fresh=a.live=false;
                return;
            }
            replay::Measure measurement(list,false);
            replay::binding=true;
            auto h=replay::cpu(a.rtv);
            list->OMSetRenderTargets(1,&h,FALSE,nullptr);
            g_origSetPso(list,st->repl->capturePso);
            draw();
            g_origSetPso(list,st->origPso);
            list->OMSetRenderTargets(1,&st->replayRtv,FALSE,nullptr);
            replay::binding=false;
            const bool changed=a.compute!=st->repl->replayCompute;
            a.compute=st->repl->replayCompute;
            a.fresh=true;
            if(changed)logg::Write("UE replay inputs captured indexed=%d instances=%u builder=%s",indexed,arg1,st->repl->id.c_str());
            return;
        }
    }
    if (g_ue && g_ueDump && st && st->lutRtvBound && st->origPso) {
        uint32_t crc = 0;
        bool unknown = false;
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            auto it = g_psPsoCrc.find(st->origPso);
            if (it != g_psPsoCrc.end()) {
                if (g_lutDrawLogged.insert(it->second).second)
                    crc = it->second;
            } else if (!g_loggedLutDrawUnknown) {
                g_loggedLutDrawUnknown = true;
                unknown = true;
            }
        }
        if (crc) {
            const unsigned long long t = g_ueDumpT0 ? (GetTickCount64() - g_ueDumpT0) : 0;
            char line[96];
            std::snprintf(line, sizeof(line), "crc=%08X t=%llu\n", static_cast<unsigned>(crc), t);
            AppendDumpText(L"lutdraw.txt", line);
            logg::Write("gamehdr: PS draw into 3D LUT volume crc=%08X t=%llu", static_cast<unsigned>(crc), t);
        } else if (unknown) {
            logg::Write("gamehdr: PS draw into 3D LUT volume with untracked PSO %p", static_cast<void*>(st->origPso));
        }
    }
    if (st && st->repl && st->repl->table) {
        const auto& binding=*st->repl->table;
        const auto addr=g_currentParamAddr.load(std::memory_order_acquire);
        const bool apply=g_enabled.load(std::memory_order_acquire) && addr && CanBindTable(*st,binding);
        if (apply) BindTable(list,*st,binding,addr);
        if (indexed) g_origDrawIndexed(list,arg0,arg1,arg2,arg3,arg4);
        else g_origDraw(list,arg0,arg1,arg2,arg4);
        if (apply) {
            BindTable(list,*st,binding,0);
            g_drawDelta.fetch_add(1,std::memory_order_relaxed);
        }
        return;
    }
    if (!indexed) {
        if (st && g_enabled.load(std::memory_order_acquire) && st->repl && !st->repl->compute) {
            const int rootIdx = st->repl->paramsRootIndex;
            const uint64_t paramAddr = g_currentParamAddr.load(std::memory_order_acquire);
            const bool ready = rootIdx < 0 || (rootIdx < kMaxRootParams && paramAddr && g_origSetRootCbv);
            if (ready) g_origSetPso(list, st->repl->replacement);
            if (ready && rootIdx >= 0) {
                const bool had = st->hasCbv[rootIdx];
                const D3D12_GPU_VIRTUAL_ADDRESS saved = st->cbv[rootIdx];
                g_origSetRootCbv(list, static_cast<UINT>(rootIdx), paramAddr);
                g_origDraw(list, arg0, arg1, arg2, arg4);
                g_origSetRootCbv(list, static_cast<UINT>(rootIdx), had ? saved : 0);
            } else {
                g_origDraw(list, arg0, arg1, arg2, arg4);
            }
            if (ready) {
                g_origSetPso(list, st->origPso);
                g_drawDelta.fetch_add(1, std::memory_order_relaxed);
            }
            return;
        }
        g_origDraw(list, arg0, arg1, arg2, arg4);
    } else {
        if (st && g_enabled.load(std::memory_order_acquire) && st->repl && !st->repl->compute) {
            const int rootIdx = st->repl->paramsRootIndex;
            const uint64_t paramAddr = g_currentParamAddr.load(std::memory_order_acquire);
            const bool ready = rootIdx < 0 || (rootIdx < kMaxRootParams && paramAddr && g_origSetRootCbv);
            if (ready) g_origSetPso(list, st->repl->replacement);
            if (ready && rootIdx >= 0) {
                const bool had = st->hasCbv[rootIdx];
                const D3D12_GPU_VIRTUAL_ADDRESS saved = st->cbv[rootIdx];
                g_origSetRootCbv(list, static_cast<UINT>(rootIdx), paramAddr);
                g_origDrawIndexed(list, arg0, arg1, arg2, arg3, arg4);
                g_origSetRootCbv(list, static_cast<UINT>(rootIdx), had ? saved : 0);
            } else {
                g_origDrawIndexed(list, arg0, arg1, arg2, arg3, arg4);
            }
            if (ready) {
                g_origSetPso(list, st->origPso);
                g_drawDelta.fetch_add(1, std::memory_order_relaxed);
            }
            return;
        }
        g_origDrawIndexed(list, arg0, arg1, arg2, arg3, arg4);
    }
}

void STDMETHODCALLTYPE DrawInstancedHook(ID3D12GraphicsCommandList* list, UINT vertexCount, UINT instanceCount,
                                         UINT startVertex, UINT startInstance)
{
    cfx::feedback::draw(cfx::feedback::dx12);
    if (!g_origDraw)
        return;
    // Keep calling through DrawWithReplacement while diagnostics are on so
    // LUT-builder draws are still observed when no shader replacement is
    // active yet (Silver Palace before new rules exist).
    const bool need = ((replay::ready || g_enabled.load(std::memory_order_acquire)) &&
                       g_activeReplacements.load(std::memory_order_acquire) > 0) ||
                      (g_ue && g_ueDump) || graph56::active;
    if (!need) {
        g_origDraw(list, vertexCount, instanceCount, startVertex, startInstance);
        return;
    }
    DrawWithReplacement(list, false, vertexCount, instanceCount, startVertex, 0, startInstance, 0);
}

void STDMETHODCALLTYPE DrawIndexedInstancedHook(ID3D12GraphicsCommandList* list, UINT indexCount,
                                                UINT instanceCount, UINT startIndex, INT baseVertex,
                                                UINT startInstance)
{
    cfx::feedback::draw(cfx::feedback::dx12);
    if (!g_origDrawIndexed)
        return;
    const bool need = ((replay::ready || g_enabled.load(std::memory_order_acquire)) &&
                       g_activeReplacements.load(std::memory_order_acquire) > 0) ||
                      (g_ue && g_ueDump) || graph56::active;
    if (!need) {
        g_origDrawIndexed(list, indexCount, instanceCount, startIndex, baseVertex, startInstance);
        return;
    }
    DrawWithReplacement(list, true, indexCount, instanceCount, startIndex, baseVertex, startInstance, 0);
}

// Invoked by depth_capture.cpp's OMSetRenderTargets hook (the command list's
// OMSetRenderTargets slot is already hooked there, so it owns the detour).
void OnOMSetRenderTargetsImpl(ID3D12GraphicsCommandList* list, UINT numRtvs,
                              const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs, BOOL singleRange)
{
    if (!g_ue || !g_ueDump)
        return;
    ListState* st = EnsureListState(list);
    if (!st)
        return;
    bool lut = false;
    // NumRTVs == D3D12_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL means the previous
    // bindings stay active and both descriptor arrays are ignored.
    if (rtvs && numRtvs > 0 && numRtvs != 0xFFFFFFFFu) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (!g_lutRtvHandles.empty()) {
            if (singleRange) {
                for (UINT i = 0; i < numRtvs && !lut; ++i)
                    lut = g_lutRtvHandles.count(rtvs[0].ptr + static_cast<size_t>(i) * g_rtvInc) != 0;
            } else {
                for (UINT i = 0; i < numRtvs && !lut; ++i)
                    lut = g_lutRtvHandles.count(rtvs[i].ptr) != 0;
            }
        }
    }
    st->lutRtvBound = lut;
    if (lut) {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        if (!g_loggedLutRtvBound) {
            g_loggedLutRtvBound = true;
            logg::Write("gamehdr: LUT RTV bound via OMSetRenderTargets");
        }
    }
}

void STDMETHODCALLTYPE SetComputeRootHook(ID3D12GraphicsCommandList* list, ID3D12RootSignature* rs)
{
    g_origSetComputeRoot(list, rs);
    if (auto* st = EnsureListState(list); st && st->computeRoot != rs) {
        st->computeRoot = rs;
        std::memset(st->computeCbv, 0, sizeof(st->computeCbv));
    }
}

void STDMETHODCALLTYPE SetComputeCbvHook(ID3D12GraphicsCommandList* list, UINT index, D3D12_GPU_VIRTUAL_ADDRESS addr)
{
    g_origSetComputeCbv(list, index, addr);
    if (index < kMaxRootParams)
        if (auto* st = EnsureListState(list)) st->computeCbv[index] = addr;
}

void STDMETHODCALLTYPE DispatchHook(ID3D12GraphicsCommandList* list, UINT x, UINT y, UINT z)
{
    if (!g_origDispatch)
        return;
    graph56::gap();
    if(resource_upgrade::ThreadBypass()){g_origDispatch(list,x,y,z);return;}
    ListState* st = EnsureListState(list);
    if (g_ue && g_ueDump && st && st->origPso) {
        uint32_t crc = 0;
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            auto it = g_csPsoCrc.find(st->origPso);
            if (it != g_csPsoCrc.end() && g_csDispatched.insert(it->second).second)
                crc = it->second;
        }
        if (crc) {
            const unsigned long long t = g_ueDumpT0 ? (GetTickCount64() - g_ueDumpT0) : 0;
            char line[128];
            std::snprintf(line, sizeof(line), "crc=%08X groups=%u,%u,%u t=%llu\n", static_cast<unsigned>(crc), x, y,
                          z, t);
            AppendDumpText(L"dispatch.txt", line);
            logg::Write("gamehdr: cs dispatch crc=%08X groups=%u,%u,%u t=%llu", static_cast<unsigned>(crc), x, y, z,
                        t);
        }
    }
    if (st && g_enabled.load(std::memory_order_acquire) && st->repl && st->repl->compute && st->origPso) {
        const int idx = st->repl->paramsRootIndex;
        const auto addr = g_currentParamAddr.load(std::memory_order_acquire);
        if (idx >= 0 && (idx >= kMaxRootParams || !addr || !g_origSetComputeCbv ||
                         !st->computeRoot || st->computeRoot != st->repl->computeRoot)) {
            g_origDispatch(list, x, y, z);
            return;
        }
        g_origSetPso(list, st->repl->replacement);
        if (idx >= 0) g_origSetComputeCbv(list, idx, addr);
        g_origDispatch(list, x, y, z);
        if (idx >= 0) g_origSetComputeCbv(list, idx, st->computeCbv[idx]);
        g_origSetPso(list, st->origPso);
        g_drawDelta.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    g_origDispatch(list, x, y, z);
}

bool HookVtable(void* fn, void* hook, void** orig, const char* name)
{
    if (!fn)
        return false;
    LPVOID tramp = nullptr;
    const MH_STATUS created = MH_CreateHook(fn, hook, &tramp);
    if (created != MH_OK) {
        logg::Write("gamehdr: hook FAILED %s (create=%d fn=%p)", name, static_cast<int>(created), fn);
        return false;
    }
    *orig = tramp;
    const MH_STATUS enabled = MH_EnableHook(fn);
    if (enabled != MH_OK) {
        logg::Write("gamehdr: hook FAILED %s (enable=%d)", name, static_cast<int>(enabled));
        return false;
    }
    logg::Write("gamehdr: hook %s (%p)", name, fn);
    return true;
}

using StreamFn = HRESULT(STDMETHODCALLTYPE*)(ID3D12Device2*, const D3D12_PIPELINE_STATE_STREAM_DESC*, REFIID, void**);
StreamFn g_createStream = nullptr;

struct InspectStream final : ID3DX12PipelineParserCallbacks {
    const D3D12_SHADER_BYTECODE* ps = nullptr;
    const D3D12_SHADER_BYTECODE* cs = nullptr;
    const D3D12_CACHED_PIPELINE_STATE* cache = nullptr;
    const D3D12_RT_FORMAT_ARRAY* rtvArray = nullptr;
    UINT rtvCount = 0;
    DXGI_FORMAT rtvFormats[8] = {};
    const D3D12_BLEND_DESC* blends=nullptr;
    D3D12_RENDER_TARGET_BLEND_DESC blend{};
    void BlendStateCb(const D3D12_BLEND_DESC& d) override {blends=&d;blend=d.RenderTarget[0];}
    void PSCb(const D3D12_SHADER_BYTECODE& v) override { ps = &v; }
    void CSCb(const D3D12_SHADER_BYTECODE& v) override { cs = &v; }
    void CachedPSOCb(const D3D12_CACHED_PIPELINE_STATE& v) override { cache = &v; }
    void RTVFormatsCb(const D3D12_RT_FORMAT_ARRAY& v) override {
        rtvArray = &v;
        rtvCount = v.NumRenderTargets > 8 ? 8 : v.NumRenderTargets;
        for (UINT i = 0; i < rtvCount; ++i)
            rtvFormats[i] = v.RTFormats[i];
    }
};

HRESULT STDMETHODCALLTYPE ProcessStream(ID3D12Device2* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                           REFIID iid, void** out, bool loaded)
{
    if (resource_upgrade::ThreadBypass())
        return loaded ? S_OK : g_createStream(dev, desc, iid, out);
    if (g_ue && !g_wuwa && desc && (g_traceOnly || !g_rules.empty())) {
        // UE Extended path: inspect first so RTV formats can be upgraded before
        // the original PSO is created. PS (LUT builder) and CS rules are both
        // replaced by patching only the shader bytecode and cached-PSO blob.
        InspectStream view;
        const bool parsed = SUCCEEDED(D3DX12ParsePipelineStream(*desc, &view));
        if (!parsed)
            g_streamParseFailures.fetch_add(1, std::memory_order_relaxed);
        const auto* bytes = static_cast<const unsigned char*>(desc->pPipelineStateSubobjectStream);
        if (!parsed || !bytes || !desc->SizeInBytes)
            return loaded ? S_OK : g_createStream(dev, desc, iid, out);
        std::vector<unsigned char> base;
        const auto patchInto = [&](std::vector<unsigned char>& buf, const void* field, const auto& value) {
            const auto offset = reinterpret_cast<uintptr_t>(field) - reinterpret_cast<uintptr_t>(bytes);
            if (offset > buf.size() || buf.size() - offset < sizeof(value))
                return false;
            memcpy(buf.data() + offset, &value, sizeof(value));
            return true;
        };
        if (!loaded && parsed && resource_upgrade::IsActive() && view.rtvArray) {
            D3D12_RT_FORMAT_ARRAY arr = *view.rtvArray;
            const UINT n = arr.NumRenderTargets > 8 ? 8 : arr.NumRenderTargets;
            bool changed = false;
            for (UINT i = 0; i < n; ++i) {
                const DXGI_FORMAT nf = resource_upgrade::RemapPsoRtvFormat(arr.RTFormats[i]);
                if (nf != arr.RTFormats[i]) {
                    arr.RTFormats[i] = nf;
                    changed = true;
                }
            }
            if (changed) base.assign(bytes, bytes + desc->SizeInBytes);
            if (changed && !patchInto(base, view.rtvArray, arr)) {
                NoteFallback("UE stream RTV format patch failed");
                return loaded ? S_OK : g_createStream(dev, desc, iid, out);
            }
        }
        D3D12_PIPELINE_STATE_STREAM_DESC baseDesc{base.size(), base.data()};
        const HRESULT hr = loaded ? S_OK : g_createStream(dev, base.empty() ? desc : &baseDesc, iid, out);
        if (FAILED(hr) || !out || !*out)
            return hr;
        g_streamPipelines.fetch_add(1, std::memory_order_relaxed);
        if (!parsed)
            return hr;
        auto* orig = static_cast<ID3D12PipelineState*>(*out);
        if (view.ps && view.ps->pShaderBytecode && view.ps->BytecodeLength) {
            char fmt[96];
            DescribeRtvFormats(view.rtvCount, view.rtvFormats, fmt, sizeof(fmt));
            {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                CopyFormatText(g_lastSeenFormat, sizeof(g_lastSeenFormat), fmt);
            }
            const SeenPso seen = ObservePixelShader(view.ps->pShaderBytecode, view.ps->BytecodeLength, fmt, "stream",
                                                    static_cast<int>(view.rtvCount));
            if(graph56::active)graph56::shader(orig,seen.crc,view.rtvCount,view.blend.BlendEnable);
            if (g_ueDump) {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                g_psPsoCrc[orig] = seen.crc;
            }
            if(replay::ready && replay::graphicCrc && view.rtvArray && view.rtvCount==1 && view.blends &&
               view.rtvFormats[0]==DXGI_FORMAT_R10G10B10A2_UNORM &&
               (seen.crc==replay::graphicCrc || seen.crc==replay::textCrc) &&
               view.blend.BlendEnable && view.blend.SrcBlend==D3D12_BLEND_SRC_ALPHA &&
               view.blend.DestBlend==D3D12_BLEND_INV_SRC_ALPHA && view.blend.BlendOp==D3D12_BLEND_OP_ADD){
                auto fmts=*view.rtvArray;
                fmts.RTFormats[0]=DXGI_FORMAT_R8G8_UNORM;
                auto blends=*view.blends;
                auto& b=blends.RenderTarget[0];
                b.SrcBlend=D3D12_BLEND_ZERO;
                b.RenderTargetWriteMask=seen.crc==replay::graphicCrc?D3D12_COLOR_WRITE_ENABLE_RED:D3D12_COLOR_WRITE_ENABLE_GREEN;
                std::vector<unsigned char> buf(bytes,bytes+desc->SizeInBytes);
                if(patchInto(buf,view.rtvArray,fmts)&&patchInto(buf,view.blends,blends)&&
                   (!view.cache||patchInto(buf,view.cache,D3D12_CACHED_PIPELINE_STATE{}))){
                    D3D12_PIPELINE_STATE_STREAM_DESC d{buf.size(),buf.data()};
                    void* result=nullptr;
                    HRESULT h=g_createStream(dev,&d,iid,&result);
                    if(SUCCEEDED(h)&&result){
                        std::lock_guard<std::recursive_mutex> lk(g_mutex);
                        auto* mask=static_cast<ID3D12PipelineState*>(result);
                        if(ui_layer::variants.emplace(orig,ui_layer::Variant{mask,b.RenderTargetWriteMask}).second)
                            orig->AddRef();
                        else mask->Release();
                    }
                    logg::Write("UE coverage PSO crc=%08X hr=%08lx",seen.crc,h);
                }
            }
            if(g_uiSurvey && view.rtvCount==1){
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                g_compositors.erase(orig);
                if((view.rtvFormats[0]==DXGI_FORMAT_R10G10B10A2_UNORM || view.blend.BlendEnable) && g_compositors.size()<4096)
                    g_compositors[orig]={seen.crc,view.blend.BlendEnable?int(view.blend.SrcBlend):0,
                        view.blend.BlendEnable?int(view.blend.DestBlend):0,false,view.rtvFormats[0]};
            }
            if (seen.ruleIndex < 0 || seen.rule.stage != "ps")
                return hr;
            const ReplacementRule& rule = seen.rule;
            std::vector<unsigned char> rep = std::move(base);
            if (rep.empty()) rep.assign(bytes, bytes + desc->SizeInBytes);
            if (!patchInto(rep, view.ps, D3D12_SHADER_BYTECODE{rule.bytecode.data(), rule.bytecode.size()}) ||
                (view.cache && !patchInto(rep, view.cache, D3D12_CACHED_PIPELINE_STATE{})))
                return hr;
            D3D12_PIPELINE_STATE_STREAM_DESC next{rep.size(), rep.data()};
            void* replacement = nullptr;
            if (FAILED(g_createStream(dev, &next, iid, &replacement)) || !replacement) {
                NoteFallback("UE DX12 stream PS replacement failed");
                return hr;
            }
            {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                auto* ps = static_cast<ID3D12PipelineState*>(replacement);
                if (!g_replacements.emplace(orig, ReplacementInfo{ps, rule.id, -1, false}).second) {
                    ps->Release();
                    return hr;
                }
                if (replay::ready && (seen.crc==replay::lutCrc || replay::gridCaptures.count(seen.crc) || replay::variants.count(seen.crc)) && view.rtvArray && view.rtvCount==1) {
                    const auto grid = replay::gridCaptures.find(seen.crc);
                    const bool useGrid = grid != replay::gridCaptures.end();
                    const auto& bytes = useGrid ? grid->second : replay::capture;
                    g_replacements.at(orig).replayCompute=(useGrid || seen.crc==replay::lutCrc) ?
                        replay::pipeline : replay::variants.at(seen.crc);
                    auto fmtCapture=*view.rtvArray;
                    bool compatible=fmtCapture.RTFormats[0]==DXGI_FORMAT_R16G16B16A16_FLOAT;
                    if(!compatible){
                        fmtCapture.RTFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;
                        void* native=nullptr;
                        if(patchInto(rep,view.rtvArray,fmtCapture) && patchInto(rep,view.ps,*view.ps) &&
                           SUCCEEDED(g_createStream(dev,&next,iid,&native)) && native){
                            g_replacements.at(orig).native16=static_cast<ID3D12PipelineState*>(native);
                            compatible=true;
                            logg::Write("UE replay native FP16 pipeline ready");
                        }
                    }
                    fmtCapture.RTFormats[0]=DXGI_FORMAT_R32G32B32A32_UINT;
                    if(compatible && patchInto(rep,view.rtvArray,fmtCapture) &&
                       patchInto(rep,view.ps,D3D12_SHADER_BYTECODE{bytes.data(),bytes.size()})){
                        void* side=nullptr;
                        HRESULT h=g_createStream(dev,&next,iid,&side);
                        if(SUCCEEDED(h)&&side)g_replacements.at(orig).capturePso=static_cast<ID3D12PipelineState*>(side);
                        logg::Write("UE replay capture pipeline hr=%08lx",h);
                    }
                }
                orig->AddRef();
                g_activeReplacements.store(static_cast<int>(g_replacements.size()));
            }
            g_psoDelta.fetch_add(1, std::memory_order_relaxed);
            logg::Write("gamehdr: matched DX12 stream %s (UE Extended, target=%s)", rule.id.c_str(), fmt);
            return hr;
        }
        if (view.cs && view.cs->pShaderBytecode && view.cs->BytecodeLength) {
            const SeenPso seen = ObserveShaderCS(view.cs->pShaderBytecode, view.cs->BytecodeLength, "stream");
            if (g_ueDump) {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                g_csPsoCrc[orig] = seen.crc;
            }
            if (seen.ruleIndex < 0 || seen.rule.stage != "cs")
                return hr;
            const ReplacementRule& rule = seen.rule;
            std::vector<unsigned char> rep = std::move(base);
            if (rep.empty()) rep.assign(bytes, bytes + desc->SizeInBytes);
            if (!patchInto(rep, view.cs, D3D12_SHADER_BYTECODE{rule.bytecode.data(), rule.bytecode.size()}) ||
                (view.cache && !patchInto(rep, view.cache, D3D12_CACHED_PIPELINE_STATE{})))
                return hr;
            D3D12_PIPELINE_STATE_STREAM_DESC next{rep.size(), rep.data()};
            void* replacement = nullptr;
            if (FAILED(g_createStream(dev, &next, iid, &replacement)) || !replacement) {
                NoteFallback("UE DX12 stream CS replacement failed");
                return hr;
            }
            {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                auto* cs = static_cast<ID3D12PipelineState*>(replacement);
                if (!g_replacements.emplace(orig, ReplacementInfo{cs, rule.id, -1, true}).second) {
                    cs->Release();
                    return hr;
                }
                orig->AddRef();
                g_activeReplacements.store(static_cast<int>(g_replacements.size()));
            }
            g_psoDelta.fetch_add(1, std::memory_order_relaxed);
            logg::Write("gamehdr: matched DX12 stream CS %s (UE Extended)", rule.id.c_str());
            return hr;
        }
        return hr;
    }
    if (loaded) return S_OK;
    const HRESULT hr = g_createStream(dev, desc, iid, out);
    if (FAILED(hr) || !out || !*out || !desc || !g_wuwa || g_rules.empty())
        return hr;
    g_streamPipelines.fetch_add(1, std::memory_order_relaxed);
    InspectStream view;
    if (FAILED(D3DX12ParsePipelineStream(*desc, &view))) {
        g_streamParseFailures.fetch_add(1, std::memory_order_relaxed);
        return hr;
    }
    if (!view.ps || !view.ps->pShaderBytecode || !view.ps->BytecodeLength)
        return hr;
    char fmt[96];
    DescribeRtvFormats(view.rtvCount, view.rtvFormats, fmt, sizeof(fmt));
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        CopyFormatText(g_lastSeenFormat, sizeof(g_lastSeenFormat), fmt);
    }
    // Hash first; only then check the target format (v5.0.0-wuwa.2).
    const SeenPso seen = ObservePixelShader(view.ps->pShaderBytecode, view.ps->BytecodeLength, fmt, "stream");
    if (seen.ruleIndex < 0)
        return hr;
    const ReplacementRule& rule = seen.rule;
    if (!rule.isCrc32 || rule.paramsRegister >= 0)
        return hr;
    if (!WuwaTargetCompatible(view.rtvCount, view.rtvFormats)) {
        NoteFormatRejected(rule.id.c_str(), fmt);
        return hr;
    }
    auto* orig = static_cast<ID3D12PipelineState*>(*out);
    const auto* bytes = static_cast<const unsigned char*>(desc->pPipelineStateSubobjectStream);
    std::vector<unsigned char> copy(bytes, bytes + desc->SizeInBytes);
    const auto patch = [&](const auto* field, const auto& value) {
        const auto offset = reinterpret_cast<uintptr_t>(field) - reinterpret_cast<uintptr_t>(bytes);
        if (offset > copy.size() || copy.size() - offset < sizeof(value)) return false;
        memcpy(copy.data() + offset, &value, sizeof(value));
        return true;
    };
    if (!patch(view.ps, D3D12_SHADER_BYTECODE{rule.bytecode.data(), rule.bytecode.size()}) ||
        (view.cache && !patch(view.cache, D3D12_CACHED_PIPELINE_STATE{})))
        return hr;
    D3D12_PIPELINE_STATE_STREAM_DESC next{copy.size(), copy.data()};
    void* replacement = nullptr;
    if (FAILED(g_createStream(dev, &next, iid, &replacement)) || !replacement) {
        NoteFallback("DX12 stream replacement failed");
        return hr;
    }
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        auto* ps = static_cast<ID3D12PipelineState*>(replacement);
        if (!g_replacements.emplace(orig, ReplacementInfo{ps, rule.id, -1, false}).second) {
            ps->Release();
            return hr;
        }
        orig->AddRef();
        g_activeReplacements.store(static_cast<int>(g_replacements.size()));
    }
    g_psoDelta.fetch_add(1, std::memory_order_relaxed);
    logg::Write("gamehdr: matched DX12 stream %s (target=%s%s)", rule.id.c_str(), fmt,
                (view.rtvCount == 1 && view.rtvFormats[0] == DXGI_FORMAT_R16G16B16A16_FLOAT) ? " fp16=1" : "");
    return hr;
}


HRESULT STDMETHODCALLTYPE CreateStreamHook(ID3D12Device2* dev, const D3D12_PIPELINE_STATE_STREAM_DESC* desc,
                                           REFIID iid, void** out)
{
    return ProcessStream(dev,desc,iid,out,false);
}

using LoadStreamFn=HRESULT(STDMETHODCALLTYPE*)(ID3D12PipelineLibrary1*,LPCWSTR,
    const D3D12_PIPELINE_STATE_STREAM_DESC*,REFIID,void**);
LoadStreamFn originalLoadStream=nullptr;
HRESULT STDMETHODCALLTYPE LoadStreamHook(ID3D12PipelineLibrary1* library,LPCWSTR name,
    const D3D12_PIPELINE_STATE_STREAM_DESC* desc,REFIID iid,void** out)
{
    const HRESULT hr=originalLoadStream(library,name,desc,iid,out);
    if(FAILED(hr)||!out||!*out||!desc||!g_ue||!g_probeLibrary||!g_createStream)return hr;
    static const GUID iid2={0x30baa41e,0xb15b,0x475c,{0xa0,0xbb,0x1a,0xf5,0xc5,0xb6,0x43,0x28}};
    ID3D12Device2* dev=nullptr;
    if(SUCCEEDED(library->GetDevice(iid2,reinterpret_cast<void**>(&dev))) && dev){
        if(static_cast<ID3D12Device*>(dev)==g_device){
            g_libraryLoads.fetch_add(1,std::memory_order_relaxed);
            ProcessStream(dev,desc,iid,out,true);
        }
        dev->Release();
    }
    return hr;
}
void ProbeStreamLibrary(ID3D12PipelineLibrary* lib)
{
    if(!lib||!g_probeLibrary||originalLoadStream||!g_createStream)return;
    static const GUID iid={0x80eabf42,0x2568,0x4e5e,{0xbd,0x82,0xc3,0x7f,0x86,0x96,0x1d,0xc3}};
    ID3D12PipelineLibrary1* stream=nullptr;
    if(SUCCEEDED(lib->QueryInterface(iid,reinterpret_cast<void**>(&stream))) && stream){
        HookVtable((*reinterpret_cast<void***>(stream))[13],reinterpret_cast<void*>(&LoadStreamHook),
            reinterpret_cast<void**>(&originalLoadStream),"ID3D12PipelineLibrary1::LoadPipeline");
        stream->Release();
    }
}
HRESULT STDMETHODCALLTYPE LoadGraphicsLibraryHook(ID3D12PipelineLibrary* library, LPCWSTR name,
                                                  const D3D12_GRAPHICS_PIPELINE_STATE_DESC* pDesc, REFIID riid,
                                                  void** ppPipelineState)
{
    if (!g_origLoadGraphicsLibrary)
        return E_FAIL;
    const HRESULT hr = g_origLoadGraphicsLibrary(library, name, pDesc, riid, ppPipelineState);
    if (FAILED(hr) || !ppPipelineState || !*ppPipelineState)
        return hr;
    g_libraryLoads.fetch_add(1, std::memory_order_relaxed);
    if ((!g_wuwa && !g_ue) || (!g_traceOnly && g_rules.empty()) || !pDesc || !pDesc->PS.pShaderBytecode ||
        pDesc->PS.BytecodeLength == 0)
        return hr;
    ID3D12Device* device = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        device = g_device;
        if (device)
            device->AddRef();
    }
    if (device) {
        ProcessCandidatePso(device, pDesc, reinterpret_cast<ID3D12PipelineState*>(*ppPipelineState), riid,
                            pDesc->NumRenderTargets, pDesc->RTVFormats, "library");
        device->Release();
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE CreateLibraryHook(ID3D12Device1* device, const void* blob, SIZE_T blobSize, REFIID riid,
                                            void** ppPipelineLibrary)
{
    if (!g_origCreateLibrary)
        return E_FAIL;
    const HRESULT hr = g_origCreateLibrary(device, blob, blobSize, riid, ppPipelineLibrary);
    if (SUCCEEDED(hr) && ppPipelineLibrary && *ppPipelineLibrary) {
        ProbeStreamLibrary(static_cast<ID3D12PipelineLibrary*>(*ppPipelineLibrary));
        g_pipelineLibraries.fetch_add(1, std::memory_order_relaxed);
        bool logFirst = false;
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            if (!g_firstLibraryLogged) {
                g_firstLibraryLogged = true;
                logFirst = true;
            }
        }
        if (logFirst)
            logg::Write("gamehdr: CreatePipelineLibrary observed (blob=%zu bytes); library-loaded PSOs are inspected",
                        static_cast<size_t>(blobSize));
        if (!g_loadGraphicsHooked.load(std::memory_order_acquire)) {
            ID3D12PipelineLibrary* lib = static_cast<ID3D12PipelineLibrary*>(*ppPipelineLibrary);
            void** lvt = lib ? *reinterpret_cast<void***>(lib) : nullptr;
            if (lvt) {
                if (HookVtable(lvt[9], reinterpret_cast<void*>(&LoadGraphicsLibraryHook),
                               reinterpret_cast<void**>(&g_origLoadGraphicsLibrary),
                               "ID3D12PipelineLibrary::LoadGraphicsPipeline")) {
                    g_loadGraphicsHooked.store(true, std::memory_order_release);
                }
            }
        }
    }
    return hr;
}

bool InstallHooks(ID3D12Device* device, bool wantShader, bool wantResource)
{
    void** vt = *reinterpret_cast<void***>(device);
    if (!vt)
        return false;
    bool ok = false;
    if (wantShader) {
        if (HookVtable(vt[10], reinterpret_cast<void*>(&CreateGfxPsoHook), reinterpret_cast<void**>(&g_origCreateGfxPso),
                       "ID3D12Device::CreateGraphicsPipelineState")) {
            ok = true;
            if (HookVtable(vt[16], reinterpret_cast<void*>(&CreateRootSignatureHook),
                           reinterpret_cast<void**>(&g_origCreateRootSig), "ID3D12Device::CreateRootSignature")) {
            }
        }
    }
    if (g_compute && wantShader) {
        if (HookVtable(vt[11], reinterpret_cast<void*>(&CreateComputePsoHook),
                       reinterpret_cast<void**>(&g_origCreateComputePso),
                       "ID3D12Device::CreateComputePipelineState")) {
            ok = true;
        }
    }
    if ((g_wuwa || g_ue) && wantShader) {
        static const GUID iid2 = {0x30baa41e,0xb15b,0x475c,{0xa0,0xbb,0x1a,0xf5,0xc5,0xb6,0x43,0x28}};
        ID3D12Device2* d2 = nullptr;
        if (SUCCEEDED(device->QueryInterface(iid2, reinterpret_cast<void**>(&d2))) && d2) {
            HookVtable((*reinterpret_cast<void***>(d2))[47], reinterpret_cast<void*>(&CreateStreamHook),
                       reinterpret_cast<void**>(&g_createStream), "ID3D12Device2::CreatePipelineState");
            d2->Release();
        }
    }
    if (wantShader && !g_createLibraryHooked) {
        // UE can load PSOs from a D3D12 pipeline library/PSO cache; inspect those
        // too (and report whether the library appeared before our hook).
        static const GUID iid1 = {0x77acce80,0x638e,0x4e65,{0x88,0x95,0xc1,0xf2,0x33,0x86,0x86,0x3e}};
        ID3D12Device1* d1 = nullptr;
        if (SUCCEEDED(device->QueryInterface(iid1, reinterpret_cast<void**>(&d1))) && d1) {
            // Obtain the loader entry even if the game created its cache before
            // the swap chain. This empty probe never counts as a game library.
            if (g_probeLibrary && !g_loadGraphicsHooked.load()) {
                static const GUID iidLib={0xc64226a8,0x9201,0x46af,{0xb4,0xcc,0x53,0xfb,0x9f,0xf7,0x41,0x4f}};
                ID3D12PipelineLibrary* probe=nullptr;
                HRESULT hr=d1->CreatePipelineLibrary(nullptr,0,iidLib,reinterpret_cast<void**>(&probe));
                if(SUCCEEDED(hr) && probe) {
                    auto vtLib=*reinterpret_cast<void***>(probe);
                    g_loadGraphicsHooked.store(HookVtable(vtLib[9],reinterpret_cast<void*>(&LoadGraphicsLibraryHook),
                        reinterpret_cast<void**>(&g_origLoadGraphicsLibrary),"UE cached LoadGraphicsPipeline"));
                    ProbeStreamLibrary(probe);
                    probe->Release();
                }
                logg::Write("UE library probe hr=%08lx loader=%d",static_cast<unsigned long>(hr),int(g_loadGraphicsHooked.load()));
            }
            void** d1vt = *reinterpret_cast<void***>(d1);
            if (d1vt &&
                HookVtable(d1vt[44], reinterpret_cast<void*>(&CreateLibraryHook),
                           reinterpret_cast<void**>(&g_origCreateLibrary), "ID3D12Device1::CreatePipelineLibrary")) {
                g_createLibraryHooked = true;
            }
            d1->Release();
        }
    }
    if (wantResource) {
        HookVtable(vt[18], reinterpret_cast<void*>(&CreateSrvHook), reinterpret_cast<void**>(&g_origCreateSrv),
                   "ID3D12Device::CreateShaderResourceView");
        HookVtable(vt[19], reinterpret_cast<void*>(&CreateUavHook), reinterpret_cast<void**>(&g_origCreateUav),
                   "ID3D12Device::CreateUnorderedAccessView");
        HookVtable(vt[20], reinterpret_cast<void*>(&CreateRtvHook), reinterpret_cast<void**>(&g_origCreateRtv),
                   "ID3D12Device::CreateRenderTargetView");
        if (g_ue || graph56::active) {
            HookVtable(vt[23],reinterpret_cast<void*>(&CopyRangesHook),
                       reinterpret_cast<void**>(&g_origCopyRanges),"ID3D12Device::CopyDescriptors");
            HookVtable(vt[24], reinterpret_cast<void*>(&CopyDescriptorsSimpleHook),
                       reinterpret_cast<void**>(&g_origCopyDescriptorsSimple),
                       "ID3D12Device::CopyDescriptorsSimple");
        }
    }
    if (wantShader) {
        ID3D12CommandAllocator* alloc = nullptr;
        ID3D12GraphicsCommandList* list = nullptr;
        if (SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc))) && alloc &&
            SUCCEEDED(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, nullptr,
                                                IID_PPV_ARGS(&list))) &&
            list) {
            void** lvt = *reinterpret_cast<void***>(list);
            bool listOk = true;
            if(graph56::active){
                bool observed=HookVtable(vt[17],reinterpret_cast<void*>(&graph56::cbv),
                    reinterpret_cast<void**>(&graph56::originalCbv),"Graph CBV");
                observed &= HookVtable(lvt[16],reinterpret_cast<void*>(&graph56::texture),
                    reinterpret_cast<void**>(&graph56::originalTexture),"Graph texture copy");
#define WATCH_GRAPH(slot,method) {using W=graph56::Break<decltype(&ID3D12GraphicsCommandList::method)>; \
                observed &= HookVtable(lvt[slot],reinterpret_cast<void*>(&W::call),&W::original,"Graph " #method);}
                WATCH_GRAPH(17,CopyResource)
                WATCH_GRAPH(19,ResolveSubresource)
                WATCH_GRAPH(27,ExecuteBundle)
                WATCH_GRAPH(48,ClearRenderTargetView)
                WATCH_GRAPH(49,ClearUnorderedAccessViewUint)
                WATCH_GRAPH(50,ClearUnorderedAccessViewFloat)
                WATCH_GRAPH(51,DiscardResource)
                WATCH_GRAPH(59,ExecuteIndirect)
#undef WATCH_GRAPH
                if(!observed)graph56::stop();
            }
            listOk &= HookVtable(lvt[12], reinterpret_cast<void*>(&DrawInstancedHook),
                                 reinterpret_cast<void**>(&g_origDraw), "GraphicsCommandList::DrawInstanced");
            listOk &= HookVtable(lvt[13], reinterpret_cast<void*>(&DrawIndexedInstancedHook),
                                 reinterpret_cast<void**>(&g_origDrawIndexed),
                                 "GraphicsCommandList::DrawIndexedInstanced");
            listOk &= HookVtable(lvt[10], reinterpret_cast<void*>(&ResetHook), reinterpret_cast<void**>(&g_origResetList),
                                 "GraphicsCommandList::Reset");
            listOk &= HookVtable(lvt[11], reinterpret_cast<void*>(&ClearStateHook),
                                 reinterpret_cast<void**>(&g_origClearState), "GraphicsCommandList::ClearState");
            listOk &= HookVtable(lvt[25], reinterpret_cast<void*>(&SetPsoHook), reinterpret_cast<void**>(&g_origSetPso),
                                 "GraphicsCommandList::SetPipelineState");
            listOk &= HookVtable(lvt[30], reinterpret_cast<void*>(&SetRootSigHook),
                                 reinterpret_cast<void**>(&g_origSetRootSig),
                                 "GraphicsCommandList::SetGraphicsRootSignature");
            g_tableHooks=false;
            if (graph56::active || (!g_ue && !g_wuwa && std::any_of(g_rules.begin(),g_rules.end(),
                    [](const auto& r){return r.paramsRegister>=0;}))) {
                g_tableHooks=HookVtable(lvt[28],reinterpret_cast<void*>(&SetHeapsHook),
                    reinterpret_cast<void**>(&g_origHeaps),"SetDescriptorHeaps") &&
                    HookVtable(lvt[32],reinterpret_cast<void*>(&SetTableHook),
                    reinterpret_cast<void**>(&g_origTable),"SetGraphicsRootDescriptorTable");
            }
            listOk &= HookVtable(lvt[38], reinterpret_cast<void*>(&SetRootCbvHook),
                                 reinterpret_cast<void**>(&g_origSetRootCbv),
                                 "GraphicsCommandList::SetGraphicsRootConstantBufferView");
            if (g_compute) {
                if (!g_ue) {
                    listOk &= HookVtable(lvt[29], reinterpret_cast<void*>(&SetComputeRootHook),
                        reinterpret_cast<void**>(&g_origSetComputeRoot), "SetComputeRootSignature");
                    listOk &= HookVtable(lvt[37], reinterpret_cast<void*>(&SetComputeCbvHook),
                        reinterpret_cast<void**>(&g_origSetComputeCbv), "SetComputeRootConstantBufferView");
                }
                listOk &= HookVtable(lvt[14], reinterpret_cast<void*>(&DispatchHook),
                                     reinterpret_cast<void**>(&g_origDispatch), "GraphicsCommandList::Dispatch");
            }
            list->Close();
            list->Release();
            ok = ok && listOk;
        }
        if (!list) ok = false;
        if (alloc)
            alloc->Release();
    }
    return ok;
}

bool LoadRules(const profile::Profile& p)
{
    std::vector<ReplacementRule> rules;
    for (const auto& sr : p.shaders) {
        const bool stageAllowed = sr.stage == "ps" || (g_compute && sr.stage == "cs");
        if (!sr.enabled || sr.status != "converted" || !stageAllowed || sr.replacementFile.empty())
            continue;
        bool isCrc = false;
        uint64_t hashValue = 0;
        if (!ParseRuleHash(sr.hash, &isCrc, &hashValue)) {
            logg::Write("gamehdr: shader rule %s has an invalid hash '%s'", sr.id.c_str(), sr.hash.c_str());
            continue;
        }
        std::wstring wdir = Widen(p.dir);
        for (auto& c : wdir)
            if (c == L'/')
                c = L'\\';
        if (!wdir.empty() && wdir.back() != L'\\')
            wdir.push_back(L'\\');
        std::wstring wrel = Widen(sr.replacementFile);
        for (auto& c : wrel)
            if (c == L'/')
                c = L'\\';
        const std::wstring full = wdir + wrel;
        std::vector<uint8_t> bytes;
        if (EndsWithCI(sr.replacementFile, ".cso") || EndsWithCI(sr.replacementFile, ".dxbc") ||
            EndsWithCI(sr.replacementFile, ".bin")) {
            if (!ReadProfileBytes(p,full, &bytes)) {
                logg::Write("gamehdr: cannot read replacement shader %s", sr.replacementFile.c_str());
                continue;
            }
        } else {
            // Source HLSL: compile ps_5_0 through the shader cache.
            std::vector<uint8_t> srcBytes;
            if (!ReadProfileBytes(p,full, &srcBytes)) {
                logg::Write("gamehdr: cannot read replacement HLSL %s", sr.replacementFile.c_str());
                continue;
            }
            std::string src(reinterpret_cast<const char*>(srcBytes.data()), srcBytes.size());
            ID3DBlob* blob = nullptr;
            if (!shader_cache::Compile(src.c_str(), sr.replacementEntry.c_str(), sr.stage == "cs" ? "cs_5_1" : "ps_5_1", &blob) || !blob) {
                logg::Write("gamehdr: compile failed for replacement shader %s (%s)", sr.id.c_str(),
                            sr.replacementFile.c_str());
                continue;
            }
            const auto* data = static_cast<const uint8_t*>(blob->GetBufferPointer());
            bytes.assign(data, data + blob->GetBufferSize());
            blob->Release();
        }
        if (bytes.size() < 32) {
            logg::Write("gamehdr: replacement shader %s is too small", sr.id.c_str());
            continue;
        }
        ReplacementRule r;
        r.id = sr.id;
        r.stage = sr.stage;
        r.isCrc32 = isCrc;
        r.hash = hashValue;
        r.bytecode = std::move(bytes);
        r.paramsRegister = sr.paramsRegister;
        r.paramsSpace = sr.paramsSpace;
        rules.push_back(std::move(r));
    }
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_rules = std::move(rules);
    return !g_rules.empty();
}

float ProfileValue(const profile::Profile& p, const std::map<std::string, double>& values, const char* key,
                   float fallback)
{
    if (const profile::SettingDef* d = profile::FindSetting(p, key)) {
        auto it = values.find(d->key);
        double v = it != values.end() ? it->second : d->defaultValue;
        v = std::max(d->minValue, std::min(d->maxValue, v));
        return static_cast<float>(v * d->parseScale);
    }
    auto it = values.find(key);
    return it != values.end() ? static_cast<float>(it->second) : fallback;
}

HdrCaptureStats CaptureSnapshot()
{
    HdrCaptureStats s;
    s.psoCaptured = g_psoCaptured.load(std::memory_order_relaxed);
    s.hashMatches = g_hashMatches.load(std::memory_order_relaxed);
    s.formatRejected = g_formatRejected.load(std::memory_order_relaxed);
    s.streamPipelines = g_streamPipelines.load(std::memory_order_relaxed);
    s.streamParseFailures = g_streamParseFailures.load(std::memory_order_relaxed);
    s.pipelineLibraries = g_pipelineLibraries.load(std::memory_order_relaxed);
    s.libraryLoads = g_libraryLoads.load(std::memory_order_relaxed);
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    s.pixelShaders = static_cast<int>(g_seenPsHashes.size());
    CopyFormatText(s.lastFormat, sizeof(s.lastFormat),
                   g_lastRejectedFormat[0] ? g_lastRejectedFormat : g_lastSeenFormat);
    return s;
}

void MaybeLogCaptureSummary(uint64_t frame)
{
    if (frame != 0 && (frame % 300) != 0)
        return;
    const HdrCaptureStats cap = CaptureSnapshot();
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        const bool changed = !g_summaryLoggedOnce || cap.psoCaptured != g_summaryPso ||
                             cap.pixelShaders != g_summaryPs || cap.hashMatches != g_summaryHash ||
                             cap.formatRejected != g_summaryRejected || cap.streamPipelines != g_summaryStream ||
                             cap.pipelineLibraries != g_summaryLibrary ||
                             cap.libraryLoads != g_summaryLibraryLoads ||
                             std::strcmp(cap.lastFormat, g_summaryFormat) != 0;
        if (!changed)
            return;
        g_summaryLoggedOnce = true;
        g_summaryPso = cap.psoCaptured;
        g_summaryPs = cap.pixelShaders;
        g_summaryHash = cap.hashMatches;
        g_summaryRejected = cap.formatRejected;
        g_summaryStream = cap.streamPipelines;
        g_summaryLibrary = cap.pipelineLibraries;
        g_summaryLibraryLoads = cap.libraryLoads;
        CopyFormatText(g_summaryFormat, sizeof(g_summaryFormat), cap.lastFormat);
    }
    const gamehdr::HdrDiagnostics d = gamehdr::Diagnostics();
    logg::Write("gamehdr: capture pso=%d ps=%d hashMatches=%d formatRejected=%d replaced=%d draws=%d "
                "stream=%d(parseFail=%d) library=%d(loads=%d) status=\"%s\" lastFormat=%s",
                cap.psoCaptured, cap.pixelShaders, cap.hashMatches, cap.formatRejected, d.psoReplaced,
                d.drawsRedirected, cap.streamPipelines, cap.streamParseFailures, cap.pipelineLibraries,
                cap.libraryLoads, d.captureStatus, cap.lastFormat[0] ? cap.lastFormat : "-");
}

} // namespace

uint64_t HashFnv1a64(const void* data, size_t size)
{
    uint64_t h = 14695981039346656037ull;
    const auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint32_t HashCrc32(const void* data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    crc = Crc32Update(crc, static_cast<const uint8_t*>(data), size);
    return crc ^ 0xFFFFFFFFu;
}

bool ParseRuleHash(const std::string& spec, bool* isCrc32, uint64_t* value)
{
    std::string s;
    for (char c : spec) {
        if (!std::isspace(static_cast<unsigned char>(c)))
            s.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    bool crc = false;
    if (s.rfind("fnv1a64:", 0) == 0) {
        s = s.substr(8);
    } else if (s.rfind("crc32:", 0) == 0) {
        s = s.substr(6);
        crc = true;
    } else if (s.rfind("0x", 0) == 0) {
        s = s.substr(2);
        crc = s.size() <= 8;
    } else {
        crc = s.size() <= 8;
    }
    if (s.empty() || s.size() > 16)
        return false;
    uint64_t v = 0;
    for (char c : s) {
        v <<= 4;
        if (c >= '0' && c <= '9')
            v |= static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f')
            v |= static_cast<uint64_t>(c - 'a' + 10);
        else
            return false;
    }
    if (isCrc32)
        *isCrc32 = crc;
    if (value)
        *value = v;
    return true;
}

GameHdrParams BuildParams(const profile::Profile& p, const std::map<std::string, double>& values, float frame)
{
    GameHdrParams g;
    if (p.presentRandom) {
        // Stable per-frame film-grain sample; no process-wide RNG state.
        uint32_t seed = static_cast<uint32_t>(frame) + 0x9e3779b9u;
        seed ^= seed >> 16; seed *= 0x7feb352du;
        seed ^= seed >> 15; seed *= 0x846ca68bu;
        seed ^= seed >> 16;
        g.reserved1 = float(seed >> 8) * (1.0f / 16777216.0f);
    }
    // Frame samples occupy pre-reserved slots and never replace user bindings.
    if(p.frameSamples>0 && p.frameSamples<=3)
        for(int i=0;i<p.frameSamples;++i)g.reserved[40+i]=events11::sample(static_cast<uint32_t>(frame),i+1);
    g.peak_nits = std::max(48.0f, ProfileValue(p, values, "toneMapPeakNits", 1000.0f));
    g.game_nits = std::max(48.0f, ProfileValue(p, values, "toneMapGameNits", 203.0f));
    g.ui_nits = std::max(48.0f, ProfileValue(p, values, "toneMapUINits", g.game_nits));
    g.highlight_preservation = std::max(0.0f, std::min(1.0f, ProfileValue(p, values, "toneMapHueCorrection", 1.0f)));
    g.contrast = ProfileValue(p, values, "colorGradeContrast", 1.0f);
    g.saturation = ProfileValue(p, values, "colorGradeSaturation", 1.0f);
    g.exposure = std::max(0.01f, ProfileValue(p, values, "colorGradeExposure", 1.0f));
    g.tone_mapper = ProfileValue(p, values, "toneMapType", 3.0f);
    g.highlights = ProfileValue(p, values, "colorGradeHighlights", 1.0f);
    g.shadows = ProfileValue(p, values, "colorGradeShadows", 1.0f);
    g.blowout = ProfileValue(p, values, "colorGradeBlowout", 0.0f);
    g.flare = ProfileValue(p, values, "colorGradeFlare", 0.0f);
    g.gamma_correction = ProfileValue(p, values, "toneMapGammaCorrection", 0.0f);
    g.paper_white_nits = g.game_nits;
    g.lut_strength = ProfileValue(p, values, "colorGradeLUTStrength", 1.0f);
    g.ui_scale_blend = 1.0f;
    g.enabled = 1.0f;
    g.frame = frame;
    g.reserved0 = g_events.elapsedMs();
    for (const auto& d : p.settings) {
        if (d.paramSlot < 0 || d.paramSlot >= 44) continue;
        auto it = values.find(d.key);
        double v = it == values.end() ? d.defaultValue : it->second;
        v = std::max(d.minValue, std::min(d.maxValue, v));
        g.reserved[d.paramSlot] = static_cast<float>(v * d.parseScale);
    }
    return g;
}

bool Initialize(ID3D12Device* device, const Settings& s)
{
    if (!device)
        return false;
    if (g_installed.load())
        return true;
    const profile::Profile* active = gamehdr::ActiveProfile();
    // Explicit opt-in for unmatched DX12 games. No shader replacement, proxy,
    // format upgrades or bytecode capture. Only log draw and dispatch CRCs.
    const bool traceGraph=!active && settings::GetInt("GameHdrGraphTrace",0)==1;
    if (!active && (traceGraph || settings::GetInt("UeTraceLut",0)==1) &&
        (s.hdrWorkMode==0 || s.hdrWorkMode==2) && gamehdr::ActiveProfileConflictFree()) {
        g_compute = g_ue = g_ueDump = g_traceOnly = true;
        g_ueReplace = g_ueUpgrade = g_ueProxy = false;
        g_ueDumpT0 = GetTickCount64();
        CreateDirectoryW(UeDumpDirectory().c_str(),nullptr);
        if(traceGraph){g_ueDump=false;graph56::begin(device,UeDumpDirectory());}
        g_device = device;
        g_device->AddRef();
        g_rtvInc = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        g_hooksOk = InstallHooks(device,true,true);
        if(traceGraph && (!g_hooksOk || !g_tableHooks || !g_origCopyRanges || !g_origCopyDescriptorsSimple ||
           !g_origCreateRootSig || !g_origCreateSrv || !g_origCreateRtv || !g_origCreateUav))graph56::stop();
        g_installed.store(true);
        logg::Write("UE trace only: hooks=%d, no replacements",int(g_hooksOk));
        return g_hooksOk;
    }
    if (!active)
        return false;
    const profile::Profile p = *active;
    if (p.api != "any" && p.api != "d3d12")
        return false;
    g_wuwa = p.id == "wutheringwaves";
    g_ue = p.UsesUeLut();
    g_compute = g_ue || !p.dx12GuardHashes.empty();
    if (!g_wuwa)
        for (const auto& rule : p.shaders)
            if (rule.enabled && rule.stage == "cs") g_compute = true;
    g_probeLibrary = g_ue && p.probePipelineLibrary;
    g_ueProxy = !g_ue && !g_wuwa && p.verified && p.sameFormatProxy && !p.requiresReShadeCallbacks;
    if (g_ue) {
        g_ueReplace = settings::GetInt("UeReplace", 1) != 0;
        g_ueUpgrade = p.textureUpgrades && settings::GetInt("UeUpgrade", p.replayOptIn ? 0 : 1) != 0;
        g_ueProxy = p.swapchainUpgrade && settings::GetInt("UeProxy", 1) != 0;
        g_uiSurvey=settings::GetInt("UeUiSurvey",0)!=0;
        g_ueDump = settings::GetInt("UeDump", 0) != 0;
        g_ueDumpT0 = GetTickCount64();
    }
    // WuWa (experimental, unverified) installs the passive DX12 runtime in
    // Auto (0) and Game (2) modes even while the mode/filter is still off, so
    // switching to Game HDR in the menu arms on the next frame without a game
    // restart and capture diagnostics are available from the first frame.
    // Universal (1) and Native (3) stay completely hook-free fallbacks.
    // Silver Palace (UE Extended) needs its runtime at startup because the
    // proxy backbuffer / FP16 resource upgrades / LUT-builder PSO replacement
    // must exist before UE creates its render targets and PSOs. Auto resolves
    // to Game HDR for this profile, so Auto (0) and Game (2) both arm it;
    // Universal (1) and Native (3) stay hook-free fallbacks.
    const bool wuwaAutoOrGame = g_wuwa && (s.hdrWorkMode == 0 || s.hdrWorkMode == 2);
    const bool ueAutoOrGame = g_ue && (s.hdrWorkMode == 0 || s.hdrWorkMode == 2);
    if (!p.verified && !((wuwaAutoOrGame || ueAutoOrGame || p.LocalShaderQA(s.hdrWorkMode)) && gamehdr::ActiveProfileConflictFree())) {
        if (g_wuwa || g_ue)
            logg::Write("gamehdr: DX12 runtime not started (mode=%d enabled=%d verified=%d conflict=%d)",
                        s.hdrWorkMode, s.enabled ? 1 : 0, p.verified ? 1 : 0,
                        gamehdr::ActiveProfileConflictFree() ? 0 : 1);
        return false;
    }
    if (!g_ue && std::any_of(p.resourceRules.begin(),p.resourceRules.end(),
            [](const auto& rule){ return rule.unresolved; })) {
        logg::Write("gamehdr: unresolved resource requirements for %s, keeping native pipelines",p.id.c_str());
        return false;
    }
    g_loadedId = p.id;
    const bool wantShader = p.gameHdr && profile::HasUsableShader(p);
    const bool wantResource = g_ue ? !p.resourceRules.empty() : (p.verified && !p.resourceRules.empty());
    if (!wantShader && !wantResource)
        return false;

    g_device = device;
    g_device->AddRef();
    g_rtvInc = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

    bool shaderOk = false;
    if (wantShader)
        shaderOk = LoadRules(p);

    // Parameter upload ring buffer.
    if (shaderOk && !g_wuwa && !g_ue) {
        D3D12_HEAP_PROPERTIES hp = {};
        hp.Type = D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC bd = {};
        bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bd.Width = static_cast<UINT64>(kParamSlots) * kParamStride;
        bd.Height = 1;
        bd.DepthOrArraySize = 1;
        bd.MipLevels = 1;
        bd.SampleDesc.Count = 1;
        bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                   nullptr, IID_PPV_ARGS(&g_paramBuf))) ||
            !g_paramBuf) {
            logg::Write("gamehdr: parameter upload buffer creation failed");
            shaderOk = false;
        } else {
            D3D12_RANGE range = { 0, 0 };
            if (FAILED(g_paramBuf->Map(0, &range, reinterpret_cast<void**>(&g_paramMap))) || !g_paramMap) {
                logg::Write("gamehdr: parameter upload buffer map failed");
                shaderOk = false;
            }
        }
    }

    if (!shaderOk && (g_ue || !wantResource)) {
        if (g_paramBuf) {
            g_paramBuf->Release();
            g_paramBuf = nullptr;
        }
        g_device->Release();
        g_device = nullptr;
        return false;
    }

    if(g_ue && shaderOk && wantResource)replay::init(device,p);
    if(g_ue && p.replayLut && !replay::ready)g_ueUpgrade=false;
    if(!p.dx12GuardHashes.empty()){
        if(g_ue || g_wuwa || !shaderOk || !graph56::configure(p)){
            logg::Write("Invalid DX12 output guard, preserving game shaders");
            Shutdown();
            return false;
        }
        graph56::begin(device,L"");
    }
    const bool hooksOk = InstallHooks(device, shaderOk, wantResource || graph56::guarded);
    if(graph56::guarded && (!hooksOk || !g_tableHooks || !g_origCopyRanges || !g_origCopyDescriptorsSimple ||
       !g_origCreateRootSig || !g_origCreateSrv || !g_origCreateRtv || !g_origCreateUav))graph56::stop();
    g_hooksOk = hooksOk;
    if (!hooksOk) {
        logg::Write("gamehdr: DX12 hook installation failed; staying in settings-only fallback");
    }
    g_resourceHooks.store(wantResource && hooksOk);
    if (!g_ue && g_ueProxy)
        g_ueArmed.store(shaderOk && hooksOk && s.enabled && (s.hdrWorkMode==0 || s.hdrWorkMode==2)
                        && gamehdr::ActiveProfileConflictFree());
    g_installed.store(true);
    {
        int usable = 0;
        for (const auto& sr : p.shaders) {
            if (!sr.enabled || sr.status != "converted" || sr.replacementFile.empty())
                continue;
            if (sr.stage == "ps" || (g_compute && sr.stage == "cs"))
                ++usable;
        }
        gamehdr::ReportShaderRuleStats(static_cast<int>(p.shaders.size()), usable);
    }
    logg::Write("gamehdr: DX12 runtime initialized (shaderRules=%d compiled=%zu resourceRules=%zu verified=%d%s)",
                static_cast<int>(p.shaders.size()), g_rules.size(), p.resourceRules.size(), p.verified ? 1 : 0,
                g_ue ? " ue_extended=1" : (g_wuwa ? " wuwa=1" : ""));
    if (g_ue)
        logg::Write("gamehdr: UE Extended options replace=%d upgrade=%d proxy=%d dump=%d", g_ueReplace ? 1 : 0,
                    g_ueUpgrade ? 1 : 0, g_ueProxy ? 1 : 0, g_ueDump ? 1 : 0);
    // Apply the initial mode/rules right away (resources may be created before
    // the first Present).
    g_events.begin();
    OnFrame(s, gamehdr::ProfileValues());
    return true;
}

void Shutdown()
{
    g_enabled.store(false);
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    ui_layer::release();
    replay::release();
    for (auto& kv : g_replacements) {
        if(kv.second.native16)kv.second.native16->Release();
        if(kv.second.capturePso)kv.second.capturePso->Release();
        kv.first->Release();
        if (kv.second.replacement)
            kv.second.replacement->Release();
    }
    g_replacements.clear();
    g_rules.clear();
    g_tableHooks=false;
    graph56::stop();graph56::guarded=false;
    g_rootSigs.clear();
    g_lists.clear();
    g_activeReplacements.store(0);
    for (auto& kv : g_proxyBuffers) {
        for (ID3D12Resource* r : kv.second) {
            if (r) {
                resource_upgrade::ForgetResource(r);
                r->Release();
            }
        }
    }
    g_proxyBuffers.clear();
    g_events.end();
    g_csPsoCrc.clear();
    g_csDispatched.clear();
    g_csDumped.clear();
    g_csDumpCount = 0;
    g_loggedLutUav = g_loggedLutSrv = g_loggedLutRtv = false;
    g_loggedLutRtvBound = g_loggedLutDrawUnknown = false;
    g_psDumpedAll.clear();
    g_psDumpedBytes = 0;
    g_psPsoCrc.clear();
    g_lutRtvHandles.clear();g_uiSurvey=false;g_compositors.clear();g_proxyRtvs.clear();
    g_lutDrawLogged.clear();
    g_rtvInc = 0;
    g_ueArmed.store(false);
    g_compute = g_ue = g_ueDump = g_traceOnly = false;
    if (g_paramBuf) {
        if (g_paramMap)
            g_paramBuf->Unmap(0, nullptr);
        g_paramBuf->Release();
        g_paramBuf = nullptr;
        g_paramMap = nullptr;
    }
    if (g_device) {
        g_device->Release();
        g_device = nullptr;
    }
    g_psoDelta.store(0);
    g_drawDelta.store(0);
    g_fallbackDelta.store(0);
    g_psoCaptured.store(0);
    g_hashMatches.store(0);
    g_formatRejected.store(0);
    g_streamPipelines.store(0);
    g_streamParseFailures.store(0);
    g_pipelineLibraries.store(0);
    g_libraryLoads.store(0);
    g_seenPsHashes.clear();
    g_loggedRejectKeys.clear();
    g_lastSeenFormat[0] = '\0';
    g_lastRejectedFormat[0] = '\0';
    g_firstPsoLogged = false;
    g_firstHashMatchLogged = false;
    g_firstComputeLogged = false;
    g_firstComputeMatchLogged = false;
    g_firstLibraryLogged = false;
    g_summaryLoggedOnce = false;
    g_summaryPso = g_summaryPs = g_summaryHash = g_summaryRejected = g_summaryStream = g_summaryLibrary = -1;
    g_summaryLibraryLoads = -1;
    g_summaryFormat[0] = '\0';
    g_installed.store(false);
    g_currentParamAddr.store(0);
}

void SetPqReady(bool ready) { g_pqReady.store(ready); }

bool HooksInstalled()
{
    return g_installed.load();
}

bool ReplacementEnabled()
{
    return g_enabled.load();
}

bool ResourceUpgradeActive()
{
    return resource_upgrade::IsActive();
}

bool GraphTracing(){return graph56::active.load() && !graph56::guarded;}
void FlushGraph(ID3D12Resource* output,int color){graph56::flush(output,color);}

bool OutputReady(const profile::Profile& p,int outputEncoding)
{
    if(p.frameSamples<0 || p.frameSamples>3) return false;
    if(!p.hdrOutputPreset && !p.frameSamples) return true;
    // Upstream HDR preset 1 applies to PQ and scRGB. SDR has separate
    // white levels and must retain original draws until explicitly supported.
    bool outputReady = !p.hdrOutputPreset || outputEncoding==0 || outputEncoding==1;
    for (const auto& d : p.settings) {
        if ((p.hdrOutputPreset && d.paramSlot==43) ||
            (d.paramSlot>=40 && d.paramSlot<40+p.frameSamples)) outputReady=false;
    }
    return outputReady;
}

void OnFrame(const Settings& s, const std::map<std::string, double>& profileValues, int outputEncoding)
{
    if (!g_installed.load())
        return;
    if(graph56::guarded)graph56::gap();
    const uint64_t frame = g_events.next();
    gamehdr::ReportCaptureStats(CaptureSnapshot());
    const profile::Profile* active = gamehdr::ActiveProfile();
    profile::Profile p;
    bool haveProfile = false;
    if (g_ue) {
        // The UE runtime stays armed while the profile is in Auto/Game mode.
        // FP16 upgrades require replacement enabled. The swap-chain proxy
        // (UeProxy) follows the armed state.
        const bool armed = g_hooksOk && gamehdr::UeRequested(s.hdrWorkMode) && !g_rules.empty();
        g_ueArmed.store(armed, std::memory_order_release);
        // Turning the CameraFilters master switch off must actually disable
        // the UE shader replacement and resource upgrades too (the proxy
        // transport stays alive so the present pass can blit the game's
        // original frame to the real swap-chain back buffer).
        const bool filterOn = armed && s.enabled && active && active->id == g_loadedId && active->UsesUeLut() && gamehdr::ActiveProfileConflictFree();
        const bool enabled = filterOn && g_ueReplace;
        replay::timing=s.gpuTiming;
        replay::configure(profileValues,enabled);

        if (g_enabled.exchange(enabled) != enabled) {
            g_awaitUeDraw.store(true);
            logg::Write("gamehdr: UE Extended replacement %s", enabled ? "armed" : "disabled");
        }
        resource_upgrade::UpdateRules(enabled && g_ueUpgrade ? &active->resourceRules : nullptr);
        const int dp = g_psoDelta.exchange(0, std::memory_order_relaxed);
        const int dd = g_drawDelta.exchange(0, std::memory_order_relaxed);
        const int df = g_fallbackDelta.exchange(0, std::memory_order_relaxed);
        char err[160] = {};
        if (df) {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            std::snprintf(err, sizeof(err), "%s", g_lastErr);
        }
        gamehdr::ReportRuntimeStats(dp, dd, df, df ? err : nullptr);
        gamehdr::ReportUeReplacementState(enabled);
        // Emit a summary at transitions and at most once per 10 s thereafter.
        static thread_local ULONGLONG nextReport=0;
        static thread_local uint64_t draws=0;
        static thread_local bool previous=false;
        const auto now=GetTickCount64();
        if(enabled && dd>0 && g_awaitUeDraw.exchange(false))
            logg::Write("UE first draw since enable profile=%s",g_loadedId.c_str());
        draws+=dd;
        if (previous!=enabled || (enabled && now>=nextReport)) {
            logg::Write("UE interval profile=%s enabled=%d lutDraws=%llu proxy=%d replay=%d upgrade=%d",
                g_loadedId.c_str(),int(enabled),(unsigned long long)draws,int(g_ueProxy),int(replay::ready),int(enabled && g_ueUpgrade));
            draws=0; previous=enabled; nextReport=now+10000;
        }
        MaybeLogCaptureSummary(frame);
        return;
    }
    if (g_wuwa) {
        const bool enabled = g_hooksOk && s.enabled && g_pqReady.load() &&
                             gamehdr::WuwaRequested(s.hdrWorkMode) && !g_rules.empty();
        if (g_enabled.exchange(enabled) != enabled)
            logg::Write("gamehdr: WuWa PQ replacement %s", enabled ? "armed" : "disabled");
        const int dp = g_psoDelta.exchange(0, std::memory_order_relaxed);
        const int dd = g_drawDelta.exchange(0, std::memory_order_relaxed);
        const int df = g_fallbackDelta.exchange(0, std::memory_order_relaxed);
        char err[160] = {};
        if (df) {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            std::snprintf(err, sizeof(err), "%s", g_lastErr);
        }
        gamehdr::ReportRuntimeStats(dp, dd, df, df ? err : nullptr);
        MaybeLogCaptureSummary(frame);
        return;
    }
    if (active) {
        p = *active;
        haveProfile = true;
    }
    const HdrWorkMode mode = gamehdr::ResolveWorkMode(s.hdrWorkMode);
    bool conflictFree = gamehdr::ActiveProfileConflictFree();
    const bool outputReady=OutputReady(p,outputEncoding);
    bool allowed = outputReady && g_hooksOk && s.enabled && haveProfile && p.id == g_loadedId && conflictFree &&
                   mode == HdrWorkMode::Game && p.gameHdr &&
                   (p.verified || p.LocalShaderQA(s.hdrWorkMode)) &&
                   (p.api == "any" || p.api == "d3d12") && profile::HasUsableShader(p);
    const bool shaderAllowed = allowed && g_origCreateGfxPso != nullptr && !g_rules.empty();
    g_enabled.store(shaderAllowed);
    if (g_ueProxy) g_ueArmed.store(shaderAllowed, std::memory_order_release);

    // Resource upgrade rules: only for verified Game HDR profiles on DX12.
    resource_upgrade::UpdateRules(allowed && p.verified ? &p.resourceRules : nullptr);

    if (haveProfile && g_paramMap) {
        const uint32_t slot = static_cast<uint32_t>(frame % kParamSlots);
        GameHdrParams gp = BuildParams(p, profileValues, static_cast<float>(frame & 0xffffffu));
        if (p.hdrOutputPreset && outputReady) gp.reserved[43]=1.f;
        memcpy(g_paramMap + static_cast<size_t>(slot) * kParamStride, &gp, sizeof(gp));
        const uint64_t base = g_paramBuf ? g_paramBuf->GetGPUVirtualAddress() : 0;
        g_currentParamAddr.store(base + static_cast<uint64_t>(slot) * kParamStride, std::memory_order_release);
    }

    const int dp = g_psoDelta.exchange(0, std::memory_order_relaxed);
    const int dd = g_drawDelta.exchange(0, std::memory_order_relaxed);
    const int df = g_fallbackDelta.exchange(0, std::memory_order_relaxed);
    {
        char err[160] = {};
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            if (df)
                std::snprintf(err, sizeof(err), "%s", g_lastErr);
        }
        gamehdr::ReportRuntimeStats(dp, dd, df, err);
    }
    MaybeLogCaptureSummary(frame);
}

namespace {
thread_local bool tlsGetBufferBypass = false;
}

// Exported entry point for depth_capture.cpp's OMSetRenderTargets hook (the
// implementation lives in the anonymous namespace above).
void OnOMSetRenderTargets(ID3D12GraphicsCommandList* list, UINT numRtvs, const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs,
                          BOOL singleRange,const D3D12_CPU_DESCRIPTOR_HANDLE* dsv)
{
    if(replay::binding)return;
    if(graph56::active && numRtvs!=UINT(-1)) if(auto* st=EnsureListState(list))
        graph56::targets(st->graph,(graph56::guarded && dsv)?0:numRtvs,rtvs,singleRange);
    if(replay::ready && !resource_upgrade::ThreadBypass() && numRtvs!=0xffffffffu){
        if(auto* st=EnsureListState(list))
            st->replayRtv=(numRtvs==1&&rtvs&&!dsv)?rtvs[0]:D3D12_CPU_DESCRIPTOR_HANDLE{};
    }
    if(g_uiSurvey && numRtvs!=0xffffffffu && !resource_upgrade::ThreadBypass()){
        if(auto* st=EnsureListState(list)){
            st->proxyBound=false;
            if(numRtvs==1&&rtvs){
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                st->proxyBound=g_proxyRtvs.count(rtvs[0].ptr)>0;
            }
        }
    }
    OnOMSetRenderTargetsImpl(list, numRtvs, rtvs, singleRange);
}

void WatchUeVolume(ID3D12Device* dev,ID3D12Resource* res,const D3D12_RESOURCE_DESC& desc){
    replay::watch(dev,res,desc);
}
void ObserveUeTransitions(UINT count,const D3D12_RESOURCE_BARRIER* barriers){
    if(!replay::ready || resource_upgrade::ThreadBypass())return;
    for(UINT i=0;i<count;i++){
        const auto& b=barriers[i];
        if(b.Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION)continue;
        bool match=false;
        for(auto& entry:replay::tracked){
            auto* r=entry.load(std::memory_order_relaxed);
            if(!r)break;
            if(r==b.Transition.pResource){match=true;break;}
        }
        if(!match)continue;
        std::lock_guard<std::recursive_mutex> guard(replay::lock);
        auto it=replay::slots.find(b.Transition.pResource);
        if(it==replay::slots.end())continue;
        auto& a=*it->second;
        a.known=b.Flags==D3D12_RESOURCE_BARRIER_FLAG_NONE &&
            (b.Transition.Subresource==0||b.Transition.Subresource==D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES);
        a.state=b.Transition.StateAfter;
        if(a.state==D3D12_RESOURCE_STATE_RENDER_TARGET){a.valid=false;a.live=false;a.fresh=false;}
    }
}
UINT CaptureCount(bool* work){
    *work=false;
    if(!replay::ready)return 0;
    std::lock_guard<std::recursive_mutex> guard(replay::lock);
    *work=replay::didWork;
    return replay::written;
}
double ReadCaptureMs(UINT end,double scale,double& uiMs){
    if(!end||!replay::ready)return 0;
    std::lock_guard<std::recursive_mutex> guard(replay::lock);
    if(!replay::readback || end>replay::written || end<=replay::consumed)return 0;
    D3D12_RANGE range={0,replay::maxSamples*16ull};
    void* ptr=nullptr;
    if(FAILED(replay::readback->Map(0,&range,&ptr)))return 0;
    const auto* t=static_cast<const UINT64*>(ptr);
    double ms=0;
    for(;replay::consumed<end;++replay::consumed){
        const auto i=(replay::consumed%replay::maxSamples)*2;
        if(!t[i]||t[i+1]<t[i])break;
        if(replay::isUi[i/2])uiMs+=(t[i+1]-t[i])*scale;
        else ms+=(t[i+1]-t[i])*scale;
    }
    D3D12_RANGE empty={};
    replay::readback->Unmap(0,&empty);
    return ms;
}
ID3D12Resource* ConsumeCoverage(ID3D12Device* dev,UINT w,UINT h,bool wanted){
    if(!replay::ready || !replay::graphicCrc)return nullptr;
    if(!wanted && !ui_layer::enabled)return nullptr;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    auto channels=ui_layer::channels;
    ui_layer::channels=0;
    ui_layer::enabled=wanted && g_enabled.load() && ui_layer::prepare(dev,w,h);
    // Interpolated presents may have no new UI draw. Avoid switching
    // between real coverage and the edge detector on consecutive frames.
    const bool use=ui_layer::history.advance(ui_layer::enabled,channels!=0,GetTickCount64());
    return use ? ui_layer::mask : nullptr;
}
bool UeRestorePending(){
    if(!replay::ready)return false;
    std::lock_guard<std::recursive_mutex> guard(replay::lock);
    for(const auto& p:replay::slots)if(p.second->live)return true;
    return false;
}
bool UpdateUeLut(ID3D12GraphicsCommandList* list,float peak,bool enabled){
    const bool live=replay::record(list,peak,enabled);
    gamehdr::ReportUeReplay(live);
    return live;
}

void SetGetBufferBypass(bool bypass)
{
    tlsGetBufferBypass = bypass;
}

bool GetBufferBypass()
{
    return tlsGetBufferBypass;
}

bool ProxyActive()
{
    if (!g_installed.load() || !g_ueProxy)
        return false;
    if (g_ueArmed.load(std::memory_order_acquire))
        return true;
    // Once the game holds proxy back buffers for a swap chain, keep
    // returning them even after the work mode is switched to Universal or
    // Native. Otherwise UE keeps its cached proxy pointers while fresh
    // GetBuffer calls would return the real back buffers, leaving the
    // present pass reading a stale proxy (frozen picture / cursor trails).
    // A ResizeBuffers/ReleaseSwapChainProxy frees them and clears this.
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    for (const auto& kv : g_proxyBuffers)
        for (ID3D12Resource* r : kv.second)
            if (r)
                return true;
    return false;
}

ID3D12Resource* TryProxyGetBuffer(IDXGISwapChain* swapChain, UINT index, ID3D12Resource* real,
                                  ID3D12Device* device)
{
    if (tlsGetBufferBypass || !real || !ProxyActive())
        return nullptr;
    D3D12_RESOURCE_DESC d = {};
    real->GetDesc(&d);
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.Width == 0 || d.Height == 0)
        return nullptr;
    if (d.DepthOrArraySize != 1 || d.MipLevels != 1 || d.SampleDesc.Count != 1 ||
        (d.Flags & (D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)))
        return nullptr;
    // A copy-only game buffer can still be sampled by the present pass.
    return AcquireProxyBackBuffer(swapChain, index, static_cast<UINT>(d.Width), static_cast<UINT>(d.Height), d.Format,
                                  device, d.Flags);
}

ID3D12Resource* RetainProxyBuffer(IDXGISwapChain* chain, UINT index, ID3D12Resource* real, ID3D12Device* device)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    auto* proxy=TryProxyGetBuffer(chain,index,real,device);
    if (proxy) proxy->AddRef();
    return proxy;
}

bool HasSwapChainProxy(IDXGISwapChain* swapChain)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    auto it = g_proxyBuffers.find(swapChain);
    if (it == g_proxyBuffers.end())
        return false;
    for (ID3D12Resource* r : it->second)
        if (r)
            return true;
    return false;
}

ID3D12Resource* AcquireProxyBackBuffer(IDXGISwapChain* swapChain, UINT index, UINT width, UINT height,
                                       DXGI_FORMAT realFormat, ID3D12Device* device, D3D12_RESOURCE_FLAGS flags)
{
    if (!swapChain || width == 0 || height == 0 || index >= 16)
        return nullptr;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    ID3D12Device* dev = device ? device : g_device;
    if (!g_installed.load() || !g_ueProxy || !dev)
        return nullptr;
    // Existing proxy buffers stay valid across work-mode switches; a brand
    // new swap chain only gets a proxy while the UE runtime is armed.
    bool hasBuffers = false;
    const auto existing = g_proxyBuffers.find(swapChain);
    if (existing != g_proxyBuffers.end()) {
        for (ID3D12Resource* r : existing->second)
            if (r) {
                hasBuffers = true;
                break;
            }
    }
    if (!g_ueArmed.load(std::memory_order_acquire) && !hasBuffers)
        return nullptr;
    // The proxy always keeps the real back-buffer format (including its
    // global-alpha / HDR10 layout) so the game's views, PSOs and copy commands
    // stay valid without any format surgery. The FP16 upgrade rules only touch
    // the 32^3 LUT volume, never 2D render-target families. CameraFilters'
    // present pass reads the proxy and writes HDR10 PQ into the real swap-chain
    // back buffer.
    const DXGI_FORMAT proxyFormat =
        realFormat != DXGI_FORMAT_UNKNOWN ? realFormat : DXGI_FORMAT_R10G10B10A2_UNORM;
    auto& buffers = g_proxyBuffers[swapChain];
    if (buffers.size() <= index)
        buffers.resize(static_cast<size_t>(index) + 1, nullptr);
    ID3D12Resource*& res = buffers[index];
    if (res) {
        D3D12_RESOURCE_DESC d = {};
        res->GetDesc(&d);
        if (d.Width == width && d.Height == height && d.Format == proxyFormat && d.Flags == flags)
            return res;
        ForgetProxyViews(res);
        resource_upgrade::ForgetResource(res);
        res->Release();
        res = nullptr;
    }
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = width;
    d.Height = height;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = proxyFormat;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    d.Flags = flags;
    const HRESULT hr = texture_clone::Create(dev,d,&res);
    if (FAILED(hr) || !res) {
        res = nullptr;
        logg::Write("gamehdr: DX12 proxy backbuffer creation failed (%ux%u %s hr=0x%08lX)", width, height,
                    resource_upgrade::NameFromFormat(proxyFormat), static_cast<unsigned long>(hr));
        return nullptr;
    }
    logg::Write("gamehdr: DX12 proxy backbuffer[%u] %ux%u %s%s", index, width, height,
                resource_upgrade::NameFromFormat(proxyFormat), device ? " (swapchain device)" : "");
    return res;
}

ID3D12Resource* GetProxyBackBuffer(IDXGISwapChain* swapChain, UINT index)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    auto it = g_proxyBuffers.find(swapChain);
    if (it == g_proxyBuffers.end() || index >= it->second.size())
        return nullptr;
    ID3D12Resource* r = it->second[index];
    if (r)
        r->AddRef();
    return r;
}

void ReleaseSwapChainProxy(IDXGISwapChain* swapChain)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    auto it = g_proxyBuffers.find(swapChain);
    if (it == g_proxyBuffers.end())
        return;
    for (ID3D12Resource* r : it->second) {
        if (r) {
            ForgetProxyViews(r);
            resource_upgrade::ForgetResource(r);
            r->Release();
        }
    }
    g_proxyBuffers.erase(it);
}

} // namespace dx12

} // namespace gamehdr
} // namespace cfx
