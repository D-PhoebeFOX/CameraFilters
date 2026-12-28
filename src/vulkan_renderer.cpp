// CameraFilters - Vulkan renderer.
//
// All Vulkan entry points are loaded dynamically (no import library), so the
// plugin loads fine on machines without vulkan-1.dll. The filter pass is
// recorded into our command buffer and submitted on the game's graphics queue
// inside the vkQueuePresentKHR hook: the submit waits on the original present
// wait semaphores, signals our own semaphore, and the rewritten present info
// then waits on that semaphore - so ordering with the game's work is preserved.
#define VK_NO_PROTOTYPES
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_vulkan.h"

#include "filter.h"
#include "game_hdr.h"
#include "histogram.h"
#include "hooks.h"
#include "render.h"
#include "display_info.h"
#include "luminance_readback.h"
#include "perf_stats.h"
#include "shaders_hlsl.h"
#include "logg.h"
#include "settings.h"
#include "opti_menu.h"
#include "stack_guard.h"

// Embedded SPIR-V (built by tools/build_vk_shaders.bat, linked with ld -b
// binary). Keep these at global scope: GCC 15 mangles an extern "C" symbol
// declared inside an anonymous namespace, which broke the MSYS2 CI build.
extern "C" {
extern const unsigned char _binary_vs_vert_spv_start[];
extern const unsigned char _binary_vs_vert_spv_end[];
extern const unsigned char _binary_final_frag_spv_start[];
extern const unsigned char _binary_final_frag_spv_end[];
extern const unsigned char _binary_bright_frag_spv_start[];
extern const unsigned char _binary_bright_frag_spv_end[];
extern const unsigned char _binary_blurh_frag_spv_start[];
extern const unsigned char _binary_blurh_frag_spv_end[];
extern const unsigned char _binary_blurv_frag_spv_start[];
extern const unsigned char _binary_blurv_frag_spv_end[];
extern const unsigned char _binary_composite_frag_spv_start[];
extern const unsigned char _binary_composite_frag_spv_end[];
extern const unsigned char _binary_luma_frag_spv_start[];
extern const unsigned char _binary_luma_frag_spv_end[];
}

namespace cfx {
namespace render {

namespace {

std::recursive_mutex g_mutex;

// Crash guard, same policy as the D3D11/D3D12 renderers.
bool g_guardArmed = false;
bool g_guardStable = false;
unsigned g_guardFrames = 0;

// ImGui function loader callback (defined at the bottom of this namespace).
PFN_vkVoidFunction ImGuiLoaderCb(const char* name, void* userData);

struct VkFn {
    PFN_vkGetInstanceProcAddr GetInstanceProcAddr = nullptr;
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr = nullptr;
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkCreateSemaphore CreateSemaphore = nullptr;
    PFN_vkDestroySemaphore DestroySemaphore = nullptr;
    PFN_vkCreateFence CreateFence = nullptr;
    PFN_vkDestroyFence DestroyFence = nullptr;
    PFN_vkWaitForFences WaitForFences = nullptr;
    PFN_vkResetFences ResetFences = nullptr;
    PFN_vkDeviceWaitIdle DeviceWaitIdle = nullptr;
    PFN_vkCreateCommandPool CreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool DestroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers = nullptr;
    PFN_vkFreeCommandBuffers FreeCommandBuffers = nullptr;
    PFN_vkBeginCommandBuffer BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer EndCommandBuffer = nullptr;
    PFN_vkResetCommandBuffer ResetCommandBuffer = nullptr;
    PFN_vkCreateImage CreateImage = nullptr;
    PFN_vkDestroyImage DestroyImage = nullptr;
    PFN_vkAllocateMemory AllocateMemory = nullptr;
    PFN_vkFreeMemory FreeMemory = nullptr;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements = nullptr;
    PFN_vkBindImageMemory BindImageMemory = nullptr;
    PFN_vkCreateImageView CreateImageView = nullptr;
    PFN_vkDestroyImageView DestroyImageView = nullptr;
    PFN_vkCreateRenderPass CreateRenderPass = nullptr;
    PFN_vkDestroyRenderPass DestroyRenderPass = nullptr;
    PFN_vkCreateFramebuffer CreateFramebuffer = nullptr;
    PFN_vkDestroyFramebuffer DestroyFramebuffer = nullptr;
    PFN_vkCreateShaderModule CreateShaderModule = nullptr;
    PFN_vkDestroyShaderModule DestroyShaderModule = nullptr;
    PFN_vkCreatePipelineLayout CreatePipelineLayout = nullptr;
    PFN_vkDestroyPipelineLayout DestroyPipelineLayout = nullptr;
    PFN_vkCreateGraphicsPipelines CreateGraphicsPipelines = nullptr;
    PFN_vkDestroyPipeline DestroyPipeline = nullptr;
    PFN_vkCreateDescriptorSetLayout CreateDescriptorSetLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout DestroyDescriptorSetLayout = nullptr;
    PFN_vkCreateDescriptorPool CreateDescriptorPool = nullptr;
    PFN_vkDestroyDescriptorPool DestroyDescriptorPool = nullptr;
    PFN_vkAllocateDescriptorSets AllocateDescriptorSets = nullptr;
    PFN_vkUpdateDescriptorSets UpdateDescriptorSets = nullptr;
    PFN_vkCreateSampler CreateSampler = nullptr;
    PFN_vkDestroySampler DestroySampler = nullptr;
    PFN_vkCreateBuffer CreateBuffer = nullptr;
    PFN_vkDestroyBuffer DestroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements = nullptr;
    PFN_vkBindBufferMemory BindBufferMemory = nullptr;
    PFN_vkMapMemory MapMemory = nullptr;
    PFN_vkUnmapMemory UnmapMemory = nullptr;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
    PFN_vkCmdBeginRenderPass CmdBeginRenderPass = nullptr;
    PFN_vkCmdEndRenderPass CmdEndRenderPass = nullptr;
    PFN_vkCmdBindPipeline CmdBindPipeline = nullptr;
    PFN_vkCmdBindDescriptorSets CmdBindDescriptorSets = nullptr;
    PFN_vkCmdSetViewport CmdSetViewport = nullptr;
    PFN_vkCmdSetScissor CmdSetScissor = nullptr;
    PFN_vkCmdDraw CmdDraw = nullptr;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage = nullptr;
    PFN_vkCmdCopyImageToBuffer CmdCopyImageToBuffer = nullptr;
    PFN_vkQueueSubmit QueueSubmit = nullptr;
    PFN_vkGetSwapchainImagesKHR GetSwapchainImagesKHR = nullptr;
};

luminance_readback::Format ReadbackFormatFromVk(VkFormat fmt)
{
    if (fmt == VK_FORMAT_R16G16B16A16_SFLOAT)
        return luminance_readback::Format::RGBA16F;
    if (fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32)
        return luminance_readback::Format::R10G10B10A2;
    if (fmt == VK_FORMAT_A2R10G10B10_UNORM_PACK32)
        return luminance_readback::Format::B10G10R10A2;
    if (fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB)
        return luminance_readback::Format::BGRA8;
    return luminance_readback::Format::RGBA8;
}

void DisableUnimplementedVulkanEffects(Settings& s)
{
    s.depthEnabled = false;
    s.depthFog = 0.0f;
    s.depthSkyTint = 0.0f;
    s.depthDofEnabled = false;
    if (s.debugView == 3)
        s.debugView = 0;
    s.hudDebug = s.debugView == 1;
    s.chromaAmount = 0.0f;
    s.lensDistortion = 0.0f;
    s.hdrSun = 0.0f;
    s.anamorphic = 0.0f;
    s.halation = 0.0f;
    s.ditherAmount = 0.0f;
    s.gamutExpand = 0.0f;
}

Settings VulkanSettings(Settings s)
{
    // This backend is still a two-pass LUT/grade/bloom/screen-DoF path. Do not
    // silently advertise controls that the GLSL shaders do not implement.
    DisableUnimplementedVulkanEffects(s);
    return s;
}

class VkRenderer {
public:
    ~VkRenderer() { Destroy(); }
    bool Init(VkInstance instance, VkPhysicalDevice phys, VkDevice device, uint32_t family, VkQueue queue);
    VkResult Present(VkQueue queue, const VkPresentInfoKHR* info, PFN_vkQueuePresentKHR original);
    void Destroy();
    PFN_vkVoidFunction ResolveFunction(const char* name)
    {
        PFN_vkVoidFunction fn = vk.GetInstanceProcAddr(instance_, name);
        if (!fn)
            fn = vk.GetDeviceProcAddr(device_, name);
        if (!fn) {
            HMODULE loader = GetModuleHandleW(L"vulkan-1.dll");
            if (loader)
                fn = reinterpret_cast<PFN_vkVoidFunction>(GetProcAddress(loader, name));
        }
        return fn;
    }

private:
    static constexpr uint32_t kSlots = 3;

    struct FrameSlot {
        VkSemaphore sem = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool submitted = false;
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        VkDescriptorSet setPass1 = VK_NULL_HANDLE;
        VkDescriptorSet setPass2 = VK_NULL_HANDLE;
        VkDescriptorSet setPass3 = VK_NULL_HANDLE;
        VkDescriptorSet setPass4 = VK_NULL_HANDLE;
        VkDescriptorSet setPass5 = VK_NULL_HANDLE;
        VkDescriptorSet setLuma = VK_NULL_HANDLE;
    };

    bool LoadFunctions();
    bool CreateStaticObjects();
    bool CreatePipelinesForFormat(VkFormat scFmt, VkFormat internalFmt);
    void DestroyPipelines();
    bool CreateTargets(VkQueue submitQueue, bool bloomNeeded, int bloomDownscale);
    void DestroyTargets();
    void RebuildSwapchain();
    void WaitAllSlots();
    void EnsureImGui(VkQueue submitQueue);
    void ShutdownImGui();
    void MaybeRefreshLut(VkQueue queue);
    void RecordPasses(VkCommandBuffer cb, const FrameSlot& slot, uint32_t imageIndex, bool filterPass, bool bloomOn, bool menuOpen);
    void FullScreenPass(VkCommandBuffer cb, VkRenderPass rp, VkFramebuffer fb, VkPipeline pso, VkDescriptorSet set,
                        VkExtent2D extent);
    void Transition(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags srcAccess,
                    VkAccessFlags dstAccess, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage);
    uint32_t FindMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props);
    bool CreateImage(VkFormat fmt, VkExtent2D ext, VkImageUsageFlags usage, VkImage* img, VkDeviceMemory* mem);
    bool CreateImage3D(VkFormat fmt, uint32_t size, VkImageUsageFlags usage, VkImage* img, VkDeviceMemory* mem);
    VkShaderModule CreateModule(const unsigned char* start, const unsigned char* end);
    VkRenderPass MakeOffscreenRenderPass(VkFormat fmt);
    VkRenderPass MakeLumaRenderPass();
    VkRenderPass MakeFinalRenderPass(VkFormat fmt);
    VkPipeline MakePipeline(VkRenderPass rp, VkShaderModule vs, VkShaderModule fs);
    bool UploadImageData(VkQueue queue, VkImage img, const void* data, VkDeviceSize size, uint32_t w, uint32_t h,
                         uint32_t d, VkImageLayout finalLayout);
    void WriteSet(VkDescriptorSet set, VkDeviceSize uboOffset, VkImageView tColor, VkImageView tLut,
                  VkImageView tBloom);
    void RefreshStaticDescriptorSets();
    bool UpdateUbo(uint32_t slotIndex, VkColorSpaceKHR colorSpace, const Settings& frameSettings);

    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice phys_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    uint32_t family_ = UINT32_MAX;
    VkQueue queue_ = VK_NULL_HANDLE;
    VkFn vk;
    bool ready_ = false;

    FrameSlot slots_[kSlots] = {};
    uint32_t slotIdx_ = 0;

    // Dedicated one-shot upload objects (never share fences/cb with frame slots).
    VkCommandPool uploadPool_ = VK_NULL_HANDLE;
    VkCommandBuffer uploadCb_ = VK_NULL_HANDLE;
    VkFence uploadFence_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    VkSampler sampler_ = VK_NULL_HANDLE;

    VkPipelineLayout pipeLayout_ = VK_NULL_HANDLE;
    VkPipeline psoFinal_ = VK_NULL_HANDLE;
    VkPipeline psoBright_ = VK_NULL_HANDLE;
    VkPipeline psoBlurH_ = VK_NULL_HANDLE;
    VkPipeline psoBlurV_ = VK_NULL_HANDLE;
    VkPipeline psoComposite_ = VK_NULL_HANDLE;
    VkPipeline psoLuma_ = VK_NULL_HANDLE;
    VkRenderPass rpOffscreen_ = VK_NULL_HANDLE;
    VkRenderPass rpFinal_ = VK_NULL_HANDLE;
    VkRenderPass rpLuma_ = VK_NULL_HANDLE;

    VkImage rt1Img_ = VK_NULL_HANDLE;
    VkDeviceMemory rt1Mem_ = VK_NULL_HANDLE;
    VkImageView rt1View_ = VK_NULL_HANDLE;
    VkImage bloom0Img_ = VK_NULL_HANDLE;
    VkDeviceMemory bloom0Mem_ = VK_NULL_HANDLE;
    VkImageView bloom0View_ = VK_NULL_HANDLE;
    VkImage bloom1Img_ = VK_NULL_HANDLE;
    VkDeviceMemory bloom1Mem_ = VK_NULL_HANDLE;
    VkImageView bloom1View_ = VK_NULL_HANDLE;
    UINT bloomW_ = 1;
    UINT bloomH_ = 1;
    int bloomDownscale_ = 2;

    // 64x64 R32F GPU luminance reduction target (histogram / auto exposure).
    VkImage lumaImg_ = VK_NULL_HANDLE;
    VkDeviceMemory lumaMem_ = VK_NULL_HANDLE;
    VkImageView lumaView_ = VK_NULL_HANDLE;
    VkFramebuffer fbLuma_ = VK_NULL_HANDLE;

    // Dummy textures with matching view dimensions: 3D for tLut, 2D for tBloom.
    VkImage white3dImg_ = VK_NULL_HANDLE;
    VkDeviceMemory white3dMem_ = VK_NULL_HANDLE;
    VkImageView white3dView_ = VK_NULL_HANDLE;
    VkImage black2dImg_ = VK_NULL_HANDLE;
    VkDeviceMemory black2dMem_ = VK_NULL_HANDLE;
    VkImageView black2dView_ = VK_NULL_HANDLE;

    VkImage lutImg_ = VK_NULL_HANDLE;
    VkDeviceMemory lutMem_ = VK_NULL_HANDLE;
    VkImageView lutView_ = VK_NULL_HANDLE;
    int lutSize_ = 0;
    uint64_t lutGen_ = 0;

    VkBuffer ubo_ = VK_NULL_HANDLE;
    VkDeviceMemory uboMem_ = VK_NULL_HANDLE;
    uint8_t* uboMap_ = nullptr;
    VkDeviceSize uboStride_ = 256;

    VkFramebuffer fbFull_ = VK_NULL_HANDLE;
    VkFramebuffer fbBloom0_ = VK_NULL_HANDLE;
    VkFramebuffer fbBloom1_ = VK_NULL_HANDLE;
    bool bloomTargetsAllocated_ = false;
    VkSwapchainKHR sc_ = VK_NULL_HANDLE;
    VkFormat scFormat_ = VK_FORMAT_UNDEFINED;
    VkFormat internalFormat_ = VK_FORMAT_UNDEFINED;
    VkBuffer histBuf_ = VK_NULL_HANDLE;
    VkDeviceMemory histMem_ = VK_NULL_HANDLE;
    void* histMap_ = nullptr;
    VkDeviceSize histSize_ = 0;
    bool histPending_ = false;
    bool histCopyQueued_ = false;
    bool histForExposure_ = false;
    bool exposureActive_ = false;
    bool discardExposure_ = false;
    uint32_t histSlot_ = 0;
    unsigned histSampleSerial_ = 0;
    bool histPq_ = false;
    bool histScRgb_ = false;
    bool histSrgb_ = false;
    bool histInputPq_ = false;
    bool histInputScRgb_ = false;
    bool histInputSrgb_ = false;
    bool histOutputPq_ = false;
    bool histVisible_ = false;
    unsigned histCounter_ = 0;
    unsigned long long lastLumSampleMs_ = 0;
    VkColorSpaceKHR scColorSpace_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkExtent2D scExtent_ = {};
    std::vector<VkImage> scImages_;
    std::vector<VkImageView> scViews_;
    std::vector<VkFramebuffer> fbFinal_;
    std::vector<VkSemaphore> scRenderFinished_;

    bool imguiInited_ = false;
    unsigned frame_ = 0;
};

// Singleton
VkRenderer* g_renderer = nullptr;

uint32_t VkRenderer::FindMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props)
{
    VkPhysicalDeviceMemoryProperties mp = {};
    vk.GetPhysicalDeviceMemoryProperties(phys_, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return UINT32_MAX;
}

bool VkRenderer::CreateImage(VkFormat fmt, VkExtent2D ext, VkImageUsageFlags usage, VkImage* img, VkDeviceMemory* mem)
{
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = { ext.width, ext.height, 1 };
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; // Vulkan spec requires UNDEFINED or PREINITIALIZED
    if (vk.CreateImage(device_, &ci, nullptr, img) != VK_SUCCESS)
        return false;
    VkMemoryRequirements mr = {};
    vk.GetImageMemoryRequirements(device_, *img, &mr);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vk.AllocateMemory(device_, &ai, nullptr, mem) != VK_SUCCESS ||
        vk.BindImageMemory(device_, *img, *mem, 0) != VK_SUCCESS)
        return false;
    return true;
}

bool VkRenderer::CreateImage3D(VkFormat fmt, uint32_t size, VkImageUsageFlags usage, VkImage* img, VkDeviceMemory* mem)
{
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ci.imageType = VK_IMAGE_TYPE_3D;
    ci.format = fmt;
    ci.extent = { size, size, size };
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vk.CreateImage(device_, &ci, nullptr, img) != VK_SUCCESS)
        return false;
    VkMemoryRequirements mr = {};
    vk.GetImageMemoryRequirements(device_, *img, &mr);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vk.AllocateMemory(device_, &ai, nullptr, mem) != VK_SUCCESS ||
        vk.BindImageMemory(device_, *img, *mem, 0) != VK_SUCCESS)
        return false;
    return true;
}

bool VkRenderer::LoadFunctions()
{
    HMODULE loader = GetModuleHandleW(L"vulkan-1.dll");
    if (!loader)
        loader = LoadLibraryW(L"vulkan-1.dll");
    if (!loader)
        return false;
    vk.GetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
    vk.GetDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(loader, "vkGetDeviceProcAddr"));
    if (!vk.GetInstanceProcAddr || !vk.GetDeviceProcAddr)
        return false;
#define G(pfn) vk.pfn = reinterpret_cast<PFN_vk##pfn>(vk.GetInstanceProcAddr(instance_, "vk" #pfn))
#define D(pfn) vk.pfn = reinterpret_cast<PFN_vk##pfn>(vk.GetDeviceProcAddr(device_, "vk" #pfn))
    G(GetPhysicalDeviceProperties);
    G(GetPhysicalDeviceMemoryProperties);
    D(CreateSemaphore);
    D(DestroySemaphore);
    D(CreateFence);
    D(DestroyFence);
    D(WaitForFences);
    D(ResetFences);
    D(DeviceWaitIdle);
    D(CreateCommandPool);
    D(DestroyCommandPool);
    D(AllocateCommandBuffers);
    D(FreeCommandBuffers);
    D(BeginCommandBuffer);
    D(EndCommandBuffer);
    D(ResetCommandBuffer);
    D(CreateImage);
    D(DestroyImage);
    D(AllocateMemory);
    D(FreeMemory);
    D(GetImageMemoryRequirements);
    D(BindImageMemory);
    D(CreateImageView);
    D(DestroyImageView);
    D(CreateRenderPass);
    D(DestroyRenderPass);
    D(CreateFramebuffer);
    D(DestroyFramebuffer);
    D(CreateShaderModule);
    D(DestroyShaderModule);
    D(CreatePipelineLayout);
    D(DestroyPipelineLayout);
    D(CreateGraphicsPipelines);
    D(DestroyPipeline);
    D(CreateDescriptorSetLayout);
    D(DestroyDescriptorSetLayout);
    D(CreateDescriptorPool);
    D(DestroyDescriptorPool);
    D(AllocateDescriptorSets);
    D(UpdateDescriptorSets);
    D(CreateSampler);
    D(DestroySampler);
    D(CreateBuffer);
    D(DestroyBuffer);
    D(GetBufferMemoryRequirements);
    D(BindBufferMemory);
    D(MapMemory);
    D(UnmapMemory);
    D(CmdPipelineBarrier);
    D(CmdBeginRenderPass);
    D(CmdEndRenderPass);
    D(CmdBindPipeline);
    D(CmdBindDescriptorSets);
    D(CmdSetViewport);
    D(CmdSetScissor);
    D(CmdDraw);
    D(CmdCopyBufferToImage);
    D(CmdCopyImageToBuffer);
    D(QueueSubmit);
    D(GetSwapchainImagesKHR);
#undef G
#undef D
    return vk.GetPhysicalDeviceMemoryProperties && vk.CreateSemaphore && vk.CreateFence && vk.WaitForFences &&
           vk.CreateCommandPool && vk.AllocateCommandBuffers && vk.QueueSubmit && vk.GetSwapchainImagesKHR;
}

VkShaderModule VkRenderer::CreateModule(const unsigned char* start, const unsigned char* end)
{
    std::vector<uint32_t> words((end - start + 3) / 4);
    memcpy(words.data(), start, static_cast<size_t>(end - start));
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    ci.codeSize = static_cast<size_t>(end - start);
    ci.pCode = words.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    stack_guard::Run([&]() {
        vk.CreateShaderModule(device_, &ci, nullptr, &mod);
    });
    return mod;
}

// Offscreen render pass: transitions UNDEFINED -> COLOR_ATTACHMENT_OPTIMAL -> SHADER_READ_ONLY_OPTIMAL
// with explicit subpass dependencies so every pass starts cleanly regardless of prior layout.
VkRenderPass VkRenderer::MakeOffscreenRenderPass(VkFormat fmt)
{
    VkAttachmentDescription att = {};
    att.format = fmt;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference ref = {};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;

    VkSubpassDependency deps[2] = {};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[1].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rp.attachmentCount = 1;
    rp.pAttachments = &att;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;
    rp.dependencyCount = 2;
    rp.pDependencies = deps;

    VkRenderPass out = VK_NULL_HANDLE;
    vk.CreateRenderPass(device_, &rp, nullptr, &out);
    return out;
}

// Luminance-reduction render pass: R32F target, left in TRANSFER_SRC_OPTIMAL
// so the 64x64 image can be copied into the small host-visible buffer.
VkRenderPass VkRenderer::MakeLumaRenderPass()
{
    VkAttachmentDescription att = {};
    att.format = VK_FORMAT_R32_SFLOAT;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

    VkAttachmentReference ref = {};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;

    VkSubpassDependency deps[2] = {};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

    VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rp.attachmentCount = 1;
    rp.pAttachments = &att;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;
    rp.dependencyCount = 2;
    rp.pDependencies = deps;
    VkRenderPass out = VK_NULL_HANDLE;
    vk.CreateRenderPass(device_, &rp, nullptr, &out);
    return out;
}

// Final swapchain render pass: uses LOAD_OP_LOAD so drawing only the menu
// (when filters are off) preserves the game's rendered back buffer.
VkRenderPass VkRenderer::MakeFinalRenderPass(VkFormat fmt)
{
    VkAttachmentDescription att = {};
    att.format = fmt;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference ref = {};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription sub = {};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;

    VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rp.attachmentCount = 1;
    rp.pAttachments = &att;
    rp.subpassCount = 1;
    rp.pSubpasses = &sub;

    VkRenderPass out = VK_NULL_HANDLE;
    vk.CreateRenderPass(device_, &rp, nullptr, &out);
    return out;
}

VkPipeline VkRenderer::MakePipeline(VkRenderPass rp, VkShaderModule vs, VkShaderModule fs)
{
    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba = {};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT |
                         VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkDynamicState dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynSt = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dynSt.dynamicStateCount = 2;
    dynSt.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo gp = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dynSt;
    gp.layout = pipeLayout_;
    gp.renderPass = rp;
    gp.subpass = 0;

    VkPipeline out = VK_NULL_HANDLE;
    stack_guard::Run([&]() {
        vk.CreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gp, nullptr, &out);
    });
    return out;
}

void VkRenderer::DestroyPipelines()
{
    if (psoFinal_)
        vk.DestroyPipeline(device_, psoFinal_, nullptr);
    if (psoBright_)
        vk.DestroyPipeline(device_, psoBright_, nullptr);
    if (psoBlurH_)
        vk.DestroyPipeline(device_, psoBlurH_, nullptr);
    if (psoBlurV_)
        vk.DestroyPipeline(device_, psoBlurV_, nullptr);
    if (psoComposite_)
        vk.DestroyPipeline(device_, psoComposite_, nullptr);
    if (psoLuma_)
        vk.DestroyPipeline(device_, psoLuma_, nullptr);
    psoFinal_ = psoBright_ = psoBlurH_ = psoBlurV_ = psoComposite_ = psoLuma_ = VK_NULL_HANDLE;

    if (rpOffscreen_)
        vk.DestroyRenderPass(device_, rpOffscreen_, nullptr);
    if (rpFinal_)
        vk.DestroyRenderPass(device_, rpFinal_, nullptr);
    if (rpLuma_)
        vk.DestroyRenderPass(device_, rpLuma_, nullptr);
    rpOffscreen_ = rpFinal_ = rpLuma_ = VK_NULL_HANDLE;
}

bool VkRenderer::CreatePipelinesForFormat(VkFormat scFmt, VkFormat internalFmt)
{
    DestroyPipelines();
    internalFormat_ = internalFmt;

    VkShaderModule vs = CreateModule(_binary_vs_vert_spv_start, _binary_vs_vert_spv_end);
    VkShaderModule fsFinal = CreateModule(_binary_final_frag_spv_start, _binary_final_frag_spv_end);
    VkShaderModule fsBright = CreateModule(_binary_bright_frag_spv_start, _binary_bright_frag_spv_end);
    VkShaderModule fsBlurH = CreateModule(_binary_blurh_frag_spv_start, _binary_blurh_frag_spv_end);
    VkShaderModule fsBlurV = CreateModule(_binary_blurv_frag_spv_start, _binary_blurv_frag_spv_end);
    VkShaderModule fsComposite = CreateModule(_binary_composite_frag_spv_start, _binary_composite_frag_spv_end);
    VkShaderModule fsLuma = CreateModule(_binary_luma_frag_spv_start, _binary_luma_frag_spv_end);

    rpOffscreen_ = MakeOffscreenRenderPass(internalFmt);
    rpFinal_ = MakeFinalRenderPass(scFmt);
    rpLuma_ = MakeLumaRenderPass();
    if (rpOffscreen_ && rpFinal_ && rpLuma_ && vs && fsFinal && fsBright && fsBlurH && fsBlurV && fsComposite && fsLuma) {
        psoFinal_ = MakePipeline(rpOffscreen_, vs, fsFinal);
        psoBright_ = MakePipeline(rpOffscreen_, vs, fsBright);
        psoBlurH_ = MakePipeline(rpOffscreen_, vs, fsBlurH);
        psoBlurV_ = MakePipeline(rpOffscreen_, vs, fsBlurV);
        psoComposite_ = MakePipeline(rpFinal_, vs, fsComposite);
        psoLuma_ = MakePipeline(rpLuma_, vs, fsLuma);
    }
    if (fsLuma)
        vk.DestroyShaderModule(device_, fsLuma, nullptr);

    if (fsFinal)
        vk.DestroyShaderModule(device_, fsFinal, nullptr);
    if (fsBright)
        vk.DestroyShaderModule(device_, fsBright, nullptr);
    if (fsBlurH)
        vk.DestroyShaderModule(device_, fsBlurH, nullptr);
    if (fsBlurV)
        vk.DestroyShaderModule(device_, fsBlurV, nullptr);
    if (fsComposite)
        vk.DestroyShaderModule(device_, fsComposite, nullptr);
    if (vs)
        vk.DestroyShaderModule(device_, vs, nullptr);

    return psoFinal_ && psoBright_ && psoBlurH_ && psoBlurV_ && psoComposite_ && psoLuma_ && rpLuma_;
}

void VkRenderer::Transition(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to,
                            VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage,
                            VkPipelineStageFlags dstStage)
{
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    vk.CmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void VkRenderer::WriteSet(VkDescriptorSet set, VkDeviceSize uboOffset, VkImageView tColor, VkImageView tLut,
                          VkImageView tBloom)
{
    VkDescriptorBufferInfo uboInfo = { ubo_, uboOffset, sizeof(shaders::CB) };
    VkDescriptorImageInfo ci = { sampler_, tColor, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo li = { sampler_, tLut, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo bi = { sampler_, tBloom, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkWriteDescriptorSet w[4] = {};
    w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    w[0].pBufferInfo = &uboInfo;
    for (int i = 1; i <= 3; ++i) {
        w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[i].dstSet = set;
        w[i].dstBinding = i;
        w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[i].pImageInfo = i == 1 ? &ci : (i == 2 ? &li : &bi);
    }
    vk.UpdateDescriptorSets(device_, 4, w, 0, nullptr);
}

void VkRenderer::RefreshStaticDescriptorSets()
{
    if (!rt1View_)
        return;
    VkImageView lut = lutView_ ? lutView_ : white3dView_;
    VkImageView bloom0 = bloom0View_ ? bloom0View_ : black2dView_;
    VkImageView bloom1 = bloom1View_ ? bloom1View_ : black2dView_;
    for (uint32_t s = 0; s < kSlots; ++s) {
        const VkDeviceSize fullOff = static_cast<VkDeviceSize>(s * 3) * uboStride_;
        const VkDeviceSize halfOff = static_cast<VkDeviceSize>(s * 3 + 1) * uboStride_;
        const VkDeviceSize lumaOff = static_cast<VkDeviceSize>(s * 3 + 2) * uboStride_;
        WriteSet(slots_[s].setPass2, fullOff, rt1View_, lut, black2dView_);
        WriteSet(slots_[s].setPass3, halfOff, bloom0, lut, black2dView_);
        WriteSet(slots_[s].setPass4, halfOff, bloom1, lut, black2dView_);
        WriteSet(slots_[s].setPass5, fullOff, rt1View_, lut, bloom0);
        WriteSet(slots_[s].setLuma, lumaOff, rt1View_, lut, black2dView_);
    }
}

void VkRenderer::WaitAllSlots()
{
    VkFence fences[kSlots] = {};
    uint32_t n = 0;
    for (uint32_t i = 0; i < kSlots; ++i) {
        if (slots_[i].fence != VK_NULL_HANDLE && slots_[i].submitted) {
            fences[n++] = slots_[i].fence;
            slots_[i].submitted = false;
        }
    }
    if (n > 0)
        vk.WaitForFences(device_, n, fences, VK_TRUE, UINT64_MAX);
}

bool VkRenderer::UploadImageData(VkQueue queue, VkImage img, const void* data, VkDeviceSize size, uint32_t w, uint32_t h,
                                 uint32_t d, VkImageLayout finalLayout)
{
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory stagingMem = VK_NULL_HANDLE;
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if (vk.CreateBuffer(device_, &bi, nullptr, &staging) != VK_SUCCESS)
        return false;
    VkMemoryRequirements mr = {};
    vk.GetBufferMemoryRequirements(device_, staging, &mr);
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = mr.size;
    ai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                               VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (ai.memoryTypeIndex == UINT32_MAX || vk.AllocateMemory(device_, &ai, nullptr, &stagingMem) != VK_SUCCESS ||
        vk.BindBufferMemory(device_, staging, stagingMem, 0) != VK_SUCCESS) {
        vk.DestroyBuffer(device_, staging, nullptr);
        if (stagingMem)
            vk.FreeMemory(device_, stagingMem, nullptr);
        return false;
    }
    void* p = nullptr;
    vk.MapMemory(device_, stagingMem, 0, size, 0, &p);
    memcpy(p, data, static_cast<size_t>(size));
    vk.UnmapMemory(device_, stagingMem);

    vk.ResetFences(device_, 1, &uploadFence_);
    vk.ResetCommandBuffer(uploadCb_, 0);

    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.BeginCommandBuffer(uploadCb_, &cbi);

    Transition(uploadCb_, img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
               VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkBufferImageCopy region = {};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.imageExtent = { w, h, d };
    vk.CmdCopyBufferToImage(uploadCb_, staging, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    Transition(uploadCb_, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, finalLayout, VK_ACCESS_TRANSFER_WRITE_BIT,
               VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    vk.EndCommandBuffer(uploadCb_);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &uploadCb_;
    const VkResult sub = vk.QueueSubmit(queue, 1, &si, uploadFence_);
    if (sub == VK_SUCCESS)
        vk.WaitForFences(device_, 1, &uploadFence_, VK_TRUE, UINT64_MAX);

    vk.DestroyBuffer(device_, staging, nullptr);
    vk.FreeMemory(device_, stagingMem, nullptr);
    return sub == VK_SUCCESS;
}

bool VkRenderer::CreateStaticObjects()
{
    // Compute UBO slice stride aligned to hardware minUniformBufferOffsetAlignment.
    VkDeviceSize minAlign = 256;
    if (vk.GetPhysicalDeviceProperties) {
        VkPhysicalDeviceProperties props = {};
        vk.GetPhysicalDeviceProperties(phys_, &props);
        if (props.limits.minUniformBufferOffsetAlignment > minAlign)
            minAlign = props.limits.minUniformBufferOffsetAlignment;
    }
    uboStride_ = (sizeof(shaders::CB) + minAlign - 1) & ~(minAlign - 1);

    // Dedicated one-shot upload objects.
    VkFenceCreateInfo uploadFenceCi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    if (vk.CreateFence(device_, &uploadFenceCi, nullptr, &uploadFence_) != VK_SUCCESS)
        return false;
    VkCommandPoolCreateInfo upci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
    upci.queueFamilyIndex = family_;
    upci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vk.CreateCommandPool(device_, &upci, nullptr, &uploadPool_) != VK_SUCCESS)
        return false;
    VkCommandBufferAllocateInfo ucai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
    ucai.commandPool = uploadPool_;
    ucai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ucai.commandBufferCount = 1;
    if (vk.AllocateCommandBuffers(device_, &ucai, &uploadCb_) != VK_SUCCESS)
        return false;

    // Descriptor layout: UBO + 3 combined image samplers
    VkDescriptorSetLayoutBinding bindings[4] = {};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    for (uint32_t i = 1; i <= 3; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo slci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    slci.bindingCount = 4;
    slci.pBindings = bindings;
    if (vk.CreateDescriptorSetLayout(device_, &slci, nullptr, &setLayout_) != VK_SUCCESS)
        return false;

    VkPipelineLayoutCreateInfo plci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    plci.setLayoutCount = 1;
    plci.pSetLayouts = &setLayout_;
    if (vk.CreatePipelineLayout(device_, &plci, nullptr, &pipeLayout_) != VK_SUCCESS)
        return false;

    const uint32_t totalSets = kSlots * 6;
    VkDescriptorPoolSize sizes[2] = {};
    sizes[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    sizes[0].descriptorCount = totalSets;
    sizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    sizes[1].descriptorCount = totalSets * 3;
    VkDescriptorPoolCreateInfo dpci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dpci.maxSets = totalSets;
    dpci.poolSizeCount = 2;
    dpci.pPoolSizes = sizes;
    if (vk.CreateDescriptorPool(device_, &dpci, nullptr, &descPool_) != VK_SUCCESS)
        return false;

    // Per-frame slots (fences created SIGNALED so Frame 1 never deadlocks!).
    VkSemaphoreCreateInfo semCi = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo frameFenceCi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    frameFenceCi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    VkDescriptorSetLayout layouts[6] = { setLayout_, setLayout_, setLayout_, setLayout_, setLayout_, setLayout_ };

    for (uint32_t i = 0; i < kSlots; ++i) {
        if (vk.CreateSemaphore(device_, &semCi, nullptr, &slots_[i].sem) != VK_SUCCESS ||
            vk.CreateFence(device_, &frameFenceCi, nullptr, &slots_[i].fence) != VK_SUCCESS)
            return false;
        VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pci.queueFamilyIndex = family_;
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        if (vk.CreateCommandPool(device_, &pci, nullptr, &slots_[i].pool) != VK_SUCCESS)
            return false;
        VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = slots_[i].pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        if (vk.AllocateCommandBuffers(device_, &cai, &slots_[i].cb) != VK_SUCCESS)
            return false;
        VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        dai.descriptorPool = descPool_;
        dai.descriptorSetCount = 6;
        dai.pSetLayouts = layouts;
        VkDescriptorSet sets[6] = {};
        if (vk.AllocateDescriptorSets(device_, &dai, sets) != VK_SUCCESS)
            return false;
        slots_[i].setPass1 = sets[0];
        slots_[i].setPass2 = sets[1];
        slots_[i].setPass3 = sets[2];
        slots_[i].setPass4 = sets[3];
        slots_[i].setPass5 = sets[4];
        slots_[i].setLuma = sets[5];
    }

    VkSamplerCreateInfo sci = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sci.maxLod = VK_LOD_CLAMP_NONE;
    if (vk.CreateSampler(device_, &sci, nullptr, &sampler_) != VK_SUCCESS)
        return false;

    // Ring-buffered UBO: kSlots * 3 (full-res, bloom, luma) slices.
    const VkDeviceSize uboTotalBytes = static_cast<VkDeviceSize>(kSlots * 3) * uboStride_;
    VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bci.size = uboTotalBytes;
    bci.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (vk.CreateBuffer(device_, &bci, nullptr, &ubo_) != VK_SUCCESS)
        return false;
    VkMemoryRequirements mr = {};
    vk.GetBufferMemoryRequirements(device_, ubo_, &mr);
    VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX || vk.AllocateMemory(device_, &mai, nullptr, &uboMem_) != VK_SUCCESS ||
        vk.BindBufferMemory(device_, ubo_, uboMem_, 0) != VK_SUCCESS)
        return false;
    if (vk.MapMemory(device_, uboMem_, 0, uboTotalBytes, 0, reinterpret_cast<void**>(&uboMap_)) != VK_SUCCESS)
        return false;

    // 1x1x1 3D dummy for tLut
    if (!CreateImage3D(VK_FORMAT_R32G32B32A32_SFLOAT, 1,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &white3dImg_, &white3dMem_))
        return false;
    VkImageViewCreateInfo iv3 = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    iv3.image = white3dImg_;
    iv3.viewType = VK_IMAGE_VIEW_TYPE_3D;
    iv3.format = VK_FORMAT_R32G32B32A32_SFLOAT;
    iv3.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (vk.CreateImageView(device_, &iv3, nullptr, &white3dView_) != VK_SUCCESS)
        return false;
    float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    if (!UploadImageData(queue_, white3dImg_, white, sizeof(white), 1, 1, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
        return false;

    // 1x1 2D dummy for tBloom (never bind a 3D view to a sampler2D binding!).
    if (!CreateImage(VK_FORMAT_R8G8B8A8_UNORM, { 1, 1 },
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &black2dImg_, &black2dMem_))
        return false;
    VkImageViewCreateInfo iv2 = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    iv2.image = black2dImg_;
    iv2.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv2.format = VK_FORMAT_R8G8B8A8_UNORM;
    iv2.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (vk.CreateImageView(device_, &iv2, nullptr, &black2dView_) != VK_SUCCESS)
        return false;
    uint32_t blackPx = 0xFF000000u;
    if (!UploadImageData(queue_, black2dImg_, &blackPx, sizeof(blackPx), 1, 1, 1,
                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
        return false;

    return true;
}

bool VkRenderer::CreateTargets(VkQueue submitQueue, bool bloomNeeded, int bloomDownscale)
{
    DestroyTargets();

    VkExtent2D ext = scExtent_;
    UINT bw = 1, bh = 1;
    shaders::ComputeBloomExtent(ext.width, ext.height, bloomDownscale, bw, bh);
    VkExtent2D half = { bw, bh };
    bloomW_ = bw;
    bloomH_ = bh;
    bloomDownscale_ = bloomDownscale;

    const VkFormat targetFmt = internalFormat_ != VK_FORMAT_UNDEFINED ? internalFormat_ : scFormat_;
    if (!CreateImage(targetFmt, ext, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     &rt1Img_, &rt1Mem_))
        return false;
    if (bloomNeeded) {
        if (!CreateImage(targetFmt, half, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                         &bloom0Img_, &bloom0Mem_))
            return false;
        if (!CreateImage(targetFmt, half, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                         &bloom1Img_, &bloom1Mem_))
            return false;
    }

    VkImageViewCreateInfo iv = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv.format = targetFmt;
    iv.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    iv.image = rt1Img_;
    vk.CreateImageView(device_, &iv, nullptr, &rt1View_);
    if (bloomNeeded) {
        iv.image = bloom0Img_;
        vk.CreateImageView(device_, &iv, nullptr, &bloom0View_);
        iv.image = bloom1Img_;
        vk.CreateImageView(device_, &iv, nullptr, &bloom1View_);
    }

    VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fbci.renderPass = rpOffscreen_;
    fbci.attachmentCount = 1;
    fbci.pAttachments = &rt1View_;
    fbci.width = ext.width;
    fbci.height = ext.height;
    fbci.layers = 1;
    vk.CreateFramebuffer(device_, &fbci, nullptr, &fbFull_);
    if (bloomNeeded) {
        fbci.pAttachments = &bloom0View_;
        fbci.width = half.width;
        fbci.height = half.height;
        vk.CreateFramebuffer(device_, &fbci, nullptr, &fbBloom0_);
        fbci.pAttachments = &bloom1View_;
        vk.CreateFramebuffer(device_, &fbci, nullptr, &fbBloom1_);
    }

    // Transition bloom0Img_ once into SHADER_READ_ONLY_OPTIMAL so Pass 5's
    // descriptor is always in a valid layout even when bloom is disabled.
    vk.ResetFences(device_, 1, &uploadFence_);
    vk.ResetCommandBuffer(uploadCb_, 0);
    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.BeginCommandBuffer(uploadCb_, &cbi);
    if (bloomNeeded)
        Transition(uploadCb_, bloom0Img_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
                   VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                   VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    vk.EndCommandBuffer(uploadCb_);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &uploadCb_;
    if (vk.QueueSubmit(submitQueue, 1, &si, uploadFence_) == VK_SUCCESS)
        vk.WaitForFences(device_, 1, &uploadFence_, VK_TRUE, UINT64_MAX);
    bloomTargetsAllocated_ = bloomNeeded;

    // 64x64 R32F GPU luminance reduction target + 16 KiB readback buffer.
    {
        VkExtent2D lext = { static_cast<uint32_t>(luminance_readback::kLumaGrid),
                            static_cast<uint32_t>(luminance_readback::kLumaGrid) };
        if (!CreateImage(VK_FORMAT_R32_SFLOAT, lext,
                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &lumaImg_, &lumaMem_))
            return false;
        VkImageViewCreateInfo liv = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        liv.image = lumaImg_;
        liv.viewType = VK_IMAGE_VIEW_TYPE_2D;
        liv.format = VK_FORMAT_R32_SFLOAT;
        liv.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vk.CreateImageView(device_, &liv, nullptr, &lumaView_) != VK_SUCCESS)
            return false;
        VkFramebufferCreateInfo lfb = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        lfb.renderPass = rpLuma_;
        lfb.attachmentCount = 1;
        lfb.pAttachments = &lumaView_;
        lfb.width = lext.width;
        lfb.height = lext.height;
        lfb.layers = 1;
        if (vk.CreateFramebuffer(device_, &lfb, nullptr, &fbLuma_) != VK_SUCCESS)
            return false;
    }
    histSize_ = static_cast<VkDeviceSize>(luminance_readback::kLumaGrid) * luminance_readback::kLumaGrid * sizeof(float);
    VkBufferCreateInfo bci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bci.size = histSize_;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vk.CreateBuffer(device_, &bci, nullptr, &histBuf_) == VK_SUCCESS) {
        VkMemoryRequirements mr = {};
        vk.GetBufferMemoryRequirements(device_, histBuf_, &mr);
        VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        mai.allocationSize = mr.size;
        mai.memoryTypeIndex =
            FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (mai.memoryTypeIndex != UINT32_MAX && vk.AllocateMemory(device_, &mai, nullptr, &histMem_) == VK_SUCCESS &&
            vk.BindBufferMemory(device_, histBuf_, histMem_, 0) == VK_SUCCESS) {
            vk.MapMemory(device_, histMem_, 0, histSize_, 0, &histMap_);
        }
    }

    RefreshStaticDescriptorSets();
    return true;
}

void VkRenderer::DestroyTargets()
{
    if (fbLuma_)
        vk.DestroyFramebuffer(device_, fbLuma_, nullptr);
    fbLuma_ = VK_NULL_HANDLE;
    if (lumaView_)
        vk.DestroyImageView(device_, lumaView_, nullptr);
    lumaView_ = VK_NULL_HANDLE;
    if (lumaImg_)
        vk.DestroyImage(device_, lumaImg_, nullptr);
    lumaImg_ = VK_NULL_HANDLE;
    if (lumaMem_)
        vk.FreeMemory(device_, lumaMem_, nullptr);
    lumaMem_ = VK_NULL_HANDLE;
    if (histMap_) {
        vk.UnmapMemory(device_, histMem_);
        histMap_ = nullptr;
    }
    if (histBuf_)
        vk.DestroyBuffer(device_, histBuf_, nullptr);
    histBuf_ = VK_NULL_HANDLE;
    if (histMem_)
        vk.FreeMemory(device_, histMem_, nullptr);
    histMem_ = VK_NULL_HANDLE;
    histSize_ = 0;
    histPending_ = false;
    histCopyQueued_ = false;
    bloomTargetsAllocated_ = false;
    if (fbBloom1_)
        vk.DestroyFramebuffer(device_, fbBloom1_, nullptr);
    fbBloom1_ = VK_NULL_HANDLE;
    if (fbBloom0_)
        vk.DestroyFramebuffer(device_, fbBloom0_, nullptr);
    fbBloom0_ = VK_NULL_HANDLE;
    if (fbFull_)
        vk.DestroyFramebuffer(device_, fbFull_, nullptr);
    fbFull_ = VK_NULL_HANDLE;
    if (bloom1View_)
        vk.DestroyImageView(device_, bloom1View_, nullptr);
    bloom1View_ = VK_NULL_HANDLE;
    if (bloom0View_)
        vk.DestroyImageView(device_, bloom0View_, nullptr);
    bloom0View_ = VK_NULL_HANDLE;
    if (rt1View_)
        vk.DestroyImageView(device_, rt1View_, nullptr);
    rt1View_ = VK_NULL_HANDLE;
    if (bloom1Img_)
        vk.DestroyImage(device_, bloom1Img_, nullptr);
    bloom1Img_ = VK_NULL_HANDLE;
    if (bloom1Mem_)
        vk.FreeMemory(device_, bloom1Mem_, nullptr);
    bloom1Mem_ = VK_NULL_HANDLE;
    if (bloom0Img_)
        vk.DestroyImage(device_, bloom0Img_, nullptr);
    bloom0Img_ = VK_NULL_HANDLE;
    if (bloom0Mem_)
        vk.FreeMemory(device_, bloom0Mem_, nullptr);
    bloom0Mem_ = VK_NULL_HANDLE;
    if (rt1Img_)
        vk.DestroyImage(device_, rt1Img_, nullptr);
    rt1Img_ = VK_NULL_HANDLE;
    if (rt1Mem_)
        vk.FreeMemory(device_, rt1Mem_, nullptr);
    rt1Mem_ = VK_NULL_HANDLE;
}

void VkRenderer::RebuildSwapchain()
{
    for (auto sem : scRenderFinished_)
        vk.DestroySemaphore(device_, sem, nullptr);
    scRenderFinished_.clear();
    for (auto fb : fbFinal_)
        vk.DestroyFramebuffer(device_, fb, nullptr);
    fbFinal_.clear();
    for (auto v : scViews_)
        vk.DestroyImageView(device_, v, nullptr);
    scViews_.clear();
    scImages_.clear();

    if (sc_ == VK_NULL_HANDLE)
        return;

    uint32_t count = 0;
    vk.GetSwapchainImagesKHR(device_, sc_, &count, nullptr);
    if (count == 0)
        return;
    scImages_.resize(count);
    vk.GetSwapchainImagesKHR(device_, sc_, &count, scImages_.data());
    scImages_.resize(count);

    VkImageViewCreateInfo iv = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
    iv.format = scFormat_;
    iv.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkFramebufferCreateInfo fbci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fbci.renderPass = rpFinal_;
    fbci.attachmentCount = 1;
    fbci.width = scExtent_.width;
    fbci.height = scExtent_.height;
    fbci.layers = 1;
    for (uint32_t i = 0; i < count; ++i) {
        iv.image = scImages_[i];
        VkImageView view = VK_NULL_HANDLE;
        vk.CreateImageView(device_, &iv, nullptr, &view);
        scViews_.push_back(view);
        fbci.pAttachments = &view;
        VkFramebuffer fb = VK_NULL_HANDLE;
        vk.CreateFramebuffer(device_, &fbci, nullptr, &fb);
        fbFinal_.push_back(fb);
        VkSemaphoreCreateInfo sci = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        VkSemaphore sem = VK_NULL_HANDLE;
        vk.CreateSemaphore(device_, &sci, nullptr, &sem);
        scRenderFinished_.push_back(sem);
    }
}

void VkRenderer::MaybeRefreshLut(VkQueue queue)
{
    if (filter::detail::LutGeneration() == lutGen_)
        return;
    std::vector<float> data;
    int size = 0;
    uint64_t gen = 0;
    filter::detail::GetLutSnapshot(data, size, gen);

    // Wait for all in-flight frame slots before destroying the previous LUT or
    // rewriting descriptor sets they reference.
    WaitAllSlots();

    if (lutView_) {
        vk.DestroyImageView(device_, lutView_, nullptr);
        lutView_ = VK_NULL_HANDLE;
    }
    if (lutImg_) {
        vk.DestroyImage(device_, lutImg_, nullptr);
        lutImg_ = VK_NULL_HANDLE;
    }
    if (lutMem_) {
        vk.FreeMemory(device_, lutMem_, nullptr);
        lutMem_ = VK_NULL_HANDLE;
    }
    lutSize_ = 0;

    if (size >= 2 && !data.empty()) {
        std::vector<float> rgba(static_cast<size_t>(size) * size * size * 4);
        for (size_t i = 0; i < rgba.size() / 4; ++i) {
            rgba[i * 4 + 0] = data[i * 3 + 0];
            rgba[i * 4 + 1] = data[i * 3 + 1];
            rgba[i * 4 + 2] = data[i * 3 + 2];
            rgba[i * 4 + 3] = 1.0f;
        }
        if (CreateImage3D(VK_FORMAT_R32G32B32A32_SFLOAT, static_cast<uint32_t>(size),
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &lutImg_, &lutMem_)) {
            VkImageViewCreateInfo iv = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
            iv.image = lutImg_;
            iv.viewType = VK_IMAGE_VIEW_TYPE_3D;
            iv.format = VK_FORMAT_R32G32B32A32_SFLOAT;
            iv.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vk.CreateImageView(device_, &iv, nullptr, &lutView_);
            if (UploadImageData(queue, lutImg_, rgba.data(), rgba.size() * sizeof(float), static_cast<uint32_t>(size),
                                static_cast<uint32_t>(size), static_cast<uint32_t>(size),
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL))
                lutSize_ = size;
        }
    }
    lutGen_ = gen;
    RefreshStaticDescriptorSets();
}

bool VkRenderer::UpdateUbo(uint32_t slotIndex, VkColorSpaceKHR colorSpace, const Settings& frameSettings)
{
    shaders::CBFormatFlags fmtFlags;
    // Vulkan always reports a colour space for the swap chain, so it is never
    // an unknown container.
    fmtFlags.colorSpaceKnown = true;
    const bool is10Bit = (scFormat_ == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
                          scFormat_ == VK_FORMAT_A2R10G10B10_UNORM_PACK32);
    if (is10Bit) {
        fmtFlags.isTenBit = true;
        fmtFlags.isPq = (colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT);
    } else if (scFormat_ == VK_FORMAT_R16G16B16A16_SFLOAT) {
        fmtFlags.isScRgb = true;
    } else if (scFormat_ == VK_FORMAT_B8G8R8A8_UNORM || scFormat_ == VK_FORMAT_R8G8B8A8_UNORM) {
        fmtFlags.isSrgbUnorm = true;
    }
    // The final shader can tone map/encode in one pass; the composite pass
    // then only copies rt1 to the swapchain (see composite.frag).
    fmtFlags.allowMerged = true;
    const auto& dinfo = display_info::Get();
    fmtFlags.displayHdr = dinfo.valid && dinfo.hdrEnabled;
    // Vulkan cannot change the swap-chain colour space in place. Encode into
    // whatever the swap chain was created with; PQ only when it is already PQ.
    fmtFlags.outputPq = is10Bit && fmtFlags.isPq;
    gamehdr::UpdatePath(fmtFlags, frameSettings.hdrMode);
    histInputPq_ = fmtFlags.isPq;
    histInputScRgb_ = fmtFlags.isScRgb;
    histInputSrgb_ = fmtFlags.isSrgbUnorm;
    histOutputPq_ = shaders::IsPqOutput(frameSettings, fmtFlags);
    fmtFlags.bakedGrade = filter::BakedGradeActive() && lutSize_ >= 2;
    hooks::SetHdrContainerState(fmtFlags.colorSpaceKnown, fmtFlags.isPq, histOutputPq_, is10Bit,
                                fmtFlags.displayHdr, fmtFlags.isScRgb);

    const float autoPeak = (dinfo.valid && dinfo.hdrEnabled && dinfo.maxLuminance > 0.0f) ? dinfo.maxLuminance : 1000.0f;
    const float peak = g_settings.hdrPeakNits > 0.0f ? g_settings.hdrPeakNits : autoPeak;
    shaders::CB cbFull = {};
    shaders::FillCB(cbFull, frameSettings, frame_++, scExtent_.width, scExtent_.height, lutSize_, peak,
                    fmtFlags, true);
    const bool bloomOn = (cbFull.flags & shaders::FLAG_BLOOM) != 0;

    const VkDeviceSize fullOff = static_cast<VkDeviceSize>(slotIndex * 3) * uboStride_;
    memcpy(uboMap_ + fullOff, &cbFull, sizeof(cbFull));

    if (bloomOn) {
        uint32_t hw = 1, hh = 1;
        shaders::ComputeBloomExtent(scExtent_.width, scExtent_.height, frameSettings.bloomDownscale, hw, hh);
        bloomW_ = hw;
        bloomH_ = hh;
        shaders::CB cbHalf = cbFull;
        cbHalf.tsX = 1.0f / static_cast<float>(hw);
        cbHalf.tsY = 1.0f / static_cast<float>(hh);
        const VkDeviceSize halfOff = static_cast<VkDeviceSize>(slotIndex * 3 + 1) * uboStride_;
        memcpy(uboMap_ + halfOff, &cbHalf, sizeof(cbHalf));
    }
    // Luminance-reduction constants (input or output container flags).
    {
        shaders::CB cbLuma = {};
        const bool pq = histForExposure_ ? histInputPq_ : histOutputPq_;
        const bool scrgb = histInputScRgb_;
        if (pq)
            cbLuma.flags |= shaders::FLAG_PQ;
        else if (scrgb)
            cbLuma.flags |= shaders::FLAG_SCRGB;
        else
            cbLuma.flags |= shaders::FLAG_SRGB;
        cbLuma.tsX = scExtent_.width > 0 ? 1.0f / static_cast<float>(scExtent_.width) : 0.0f;
        cbLuma.tsY = scExtent_.height > 0 ? 1.0f / static_cast<float>(scExtent_.height) : 0.0f;
        cbLuma.hdrPaperWhite = frameSettings.hdrPaperWhite;
        const VkDeviceSize lumaOff = static_cast<VkDeviceSize>(slotIndex * 3 + 2) * uboStride_;
        memcpy(uboMap_ + lumaOff, &cbLuma, sizeof(cbLuma));
    }
    return bloomOn;
}

void VkRenderer::FullScreenPass(VkCommandBuffer cb, VkRenderPass rp, VkFramebuffer fb, VkPipeline pso,
                                VkDescriptorSet set, VkExtent2D extent)
{
    VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = rp;
    rpbi.framebuffer = fb;
    rpbi.renderArea = { { 0, 0 }, extent };
    vk.CmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pso);
    vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &set, 0, nullptr);
    VkViewport vp = { 0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f };
    vk.CmdSetViewport(cb, 0, 1, &vp);
    VkRect2D sc = { { 0, 0 }, extent };
    vk.CmdSetScissor(cb, 0, 1, &sc);
    vk.CmdDraw(cb, 3, 1, 0, 0);
    vk.CmdEndRenderPass(cb);
}

void VkRenderer::RecordPasses(VkCommandBuffer cb, const FrameSlot& slot, uint32_t imageIndex, bool filterPass,
                              bool bloomOn, bool menuOpen)
{
    VkImage scImg = scImages_[imageIndex];
    VkExtent2D half = { bloomW_, bloomH_ };
    const bool wantLuma = histCopyQueued_ && histBuf_ && histMap_ && lumaView_ && lumaImg_ && fbLuma_;
    auto drawLuma = [&]() {
        VkExtent2D lext = { static_cast<uint32_t>(luminance_readback::kLumaGrid),
                            static_cast<uint32_t>(luminance_readback::kLumaGrid) };
        FullScreenPass(cb, rpLuma_, fbLuma_, psoLuma_, slot.setLuma, lext);
        VkBufferImageCopy region = {};
        region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.imageExtent = { lext.width, lext.height, 1 };
        vk.CmdCopyImageToBuffer(cb, lumaImg_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, histBuf_, 1, &region);
    };

    // Swapchain image: PRESENT -> SHADER_READ
    Transition(cb, scImg, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0,
               VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    if (!filterPass) {
        // Histogram-only / menu-only path: no filter passes at all.
        if (wantLuma)
            drawLuma();
        if (menuOpen) {
            Transition(cb, scImg, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
            rpbi.renderPass = rpFinal_;
            rpbi.framebuffer = fbFinal_[imageIndex];
            rpbi.renderArea = { { 0, 0 }, scExtent_ };
            vk.CmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
            ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cb);
            vk.CmdEndRenderPass(cb);
            Transition(cb, scImg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                       VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        } else {
            Transition(cb, scImg, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                       VK_ACCESS_SHADER_READ_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                       VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        }
        return;
    }

    // Auto-exposure samples the raw input frame before filtering.
    if (wantLuma && histForExposure_)
        drawLuma();

    // Pass 1: grade -> rt1 (rpOffscreen_ leaves rt1 SHADER_READ_ONLY).
    FullScreenPass(cb, rpOffscreen_, fbFull_, psoFinal_, slot.setPass1, scExtent_);

    if (bloomOn) {
        FullScreenPass(cb, rpOffscreen_, fbBloom0_, psoBright_, slot.setPass2, half);
        FullScreenPass(cb, rpOffscreen_, fbBloom1_, psoBlurH_, slot.setPass3, half);
        FullScreenPass(cb, rpOffscreen_, fbBloom0_, psoBlurV_, slot.setPass4, half);
    }

    // Final: composite (+ menu) into the swapchain image.
    Transition(cb, scImg, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
    VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = rpFinal_;
    rpbi.framebuffer = fbFinal_[imageIndex];
    rpbi.renderArea = { { 0, 0 }, scExtent_ };
    vk.CmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, psoComposite_);
    vk.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeLayout_, 0, 1, &slot.setPass5, 0, nullptr);
    VkViewport vp = { 0.0f, 0.0f, static_cast<float>(scExtent_.width), static_cast<float>(scExtent_.height), 0.0f, 1.0f };
    vk.CmdSetViewport(cb, 0, 1, &vp);
    VkRect2D sc = { { 0, 0 }, scExtent_ };
    vk.CmdSetScissor(cb, 0, 1, &sc);
    vk.CmdDraw(cb, 3, 1, 0, 0);
    if (menuOpen)
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cb);
    vk.CmdEndRenderPass(cb);

    if (wantLuma && !histForExposure_) {
        // Output histogram: sample the finished swapchain image.
        Transition(cb, scImg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        drawLuma();
        Transition(cb, scImg, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_ACCESS_SHADER_READ_BIT, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                   VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    } else {
        Transition(cb, scImg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }
}

PFN_vkVoidFunction ImGuiLoaderCb(const char* name, void* userData)
{
    VkRenderer* r = static_cast<VkRenderer*>(userData);
    return r ? r->ResolveFunction(name) : nullptr;
}

void VkRenderer::ShutdownImGui()
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (!imguiInited_)
        return;
    WaitAllSlots();
    ImGuiContext* prevCtx = ImGui::GetCurrentContext();
    menu::MakeCurrent();
    ImGui_ImplVulkan_Shutdown();
    ImGui::SetCurrentContext(prevCtx);
    imguiInited_ = false;
    menu::ReleaseRendererBackend(this);
}

void VkRenderer::EnsureImGui(VkQueue submitQueue)
{
    if (imguiInited_)
        return;
    menu::MakeCurrent();
    menu::ClaimRendererBackend(this, [](void* p) {
        if (p)
            static_cast<VkRenderer*>(p)->ShutdownImGui();
    });
    ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_0, ImGuiLoaderCb, this);
    ImGui_ImplVulkan_InitInfo info = {};
    info.ApiVersion = VK_API_VERSION_1_0;
    info.Instance = instance_;
    info.PhysicalDevice = phys_;
    info.Device = device_;
    info.QueueFamily = family_;
    info.Queue = submitQueue;
    info.DescriptorPoolSize = 32;
    info.MinImageCount = std::max(2u, static_cast<uint32_t>(scImages_.size()));
    info.ImageCount = std::max(static_cast<uint32_t>(scImages_.size()), kSlots);
    info.PipelineInfoMain.RenderPass = rpFinal_;
    info.PipelineInfoMain.Subpass = 0;
    info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    if (ImGui_ImplVulkan_Init(&info)) {
        imguiInited_ = true;
        menu::SetActiveBackend(RenderApi::Vulkan);
        logg::Write("ImGui backend initialized (Vulkan)");
    } else {
        menu::ReleaseRendererBackend(this);
        logg::Write("ImGui_ImplVulkan_Init FAILED");
    }
}

bool VkRenderer::Init(VkInstance instance, VkPhysicalDevice phys, VkDevice device, uint32_t family, VkQueue queue)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (ready_)
        return true;
    gamehdr::SetBackendApi(static_cast<int>(RenderApi::Vulkan));
    filter::SetGpuTimingSupported(false);
    filter::SetGpuTimingMs(0.0f);
    instance_ = instance;
    phys_ = phys;
    device_ = device;
    family_ = family;
    queue_ = queue;

    if (!LoadFunctions())
        return false;
    if (!CreateStaticObjects())
        return false;

    const hooks::VulkanCapture* cap = hooks::Vulkan();
    scFormat_ = cap->swapchainFormat != VK_FORMAT_UNDEFINED ? cap->swapchainFormat : VK_FORMAT_B8G8R8A8_UNORM;
    scColorSpace_ = cap->swapchainColorSpace;
    scExtent_ = cap->swapchainExtent.width ? cap->swapchainExtent : VkExtent2D{ 1920, 1080 };
    sc_ = cap->swapchain;

    if (!CreatePipelinesForFormat(scFormat_, g_settings.internalFp16 ? VK_FORMAT_R16G16B16A16_SFLOAT : scFormat_))
        return false;

    if (sc_ != VK_NULL_HANDLE)
        RebuildSwapchain();
    const Settings initSettings = VulkanSettings(shaders::EffectiveSettings(g_settings));
    if (!CreateTargets(queue_, initSettings.bloomEnabled && initSettings.bloomIntensity > 0.001f,
                       initSettings.bloomDownscale))
        return false;

    ready_ = true;
    return true;
}

VkResult VkRenderer::Present(VkQueue queue, const VkPresentInfoKHR* info, PFN_vkQueuePresentKHR original)
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (!ready_ || !info || info->swapchainCount != 1 || !info->pSwapchains || !info->pImageIndices)
        return original(queue, info);

    // Command pools belong to family_; if the game presents on a queue from a
    // different family, bypass instead of submitting mismatched command buffers.
    uint32_t presentFamily = UINT32_MAX;
    if (hooks::QueryVulkanQueueFamily(queue, &presentFamily) && presentFamily != family_)
        return original(queue, info);

    const bool menuOpen = menu::IsOpen();
    const Settings vkBaseSettings = VulkanSettings(g_settings);
    const int vkHdrMode = (vkBaseSettings.hdrMode >= 0 && vkBaseSettings.hdrMode <= 3) ? vkBaseSettings.hdrMode : 0;
    const bool autoExposureOn = vkBaseSettings.autoExposure && vkBaseSettings.autoExposureStrength > 0.001f;
    const bool outputHistogramRequested =
        vkBaseSettings.hdrHistogram && (vkHdrMode == 1 || vkHdrMode == 2) &&
        (menuOpen || opti_menu::Visible() || vkBaseSettings.forceFilter);
    histVisible_ = autoExposureOn || outputHistogramRequested;
    const Settings vkEffSettings = VulkanSettings(shaders::EffectiveSettings(vkBaseSettings));
    if (autoExposureOn != exposureActive_) {
        exposureActive_ = autoExposureOn;
        filter::ResetAutoExposure();
        discardExposure_ = histPending_ && histForExposure_;
        lastLumSampleMs_ = 0;
    }
    const bool enabledNow = vkBaseSettings.enabled && !filter::CompareActive();
    const bool filterNeeded = enabledNow && shaders::NeedsFilter(vkEffSettings);
    const bool histWanted = enabledNow && histVisible_;
    const bool wantFilter = filterNeeded;
    const bool wantWork = filterNeeded || histWanted;
    if (!wantWork && g_guardArmed) {
        g_guardArmed = false;
        g_guardStable = false;
        g_guardFrames = 0;
        settings::SetInt("FilterGuard", 0);
    }
    if (!wantWork && !menuOpen)
        return original(queue, info); // zero-overhead passthrough

    const hooks::VulkanCapture* cap = hooks::Vulkan();
    if (cap->swapchain != VK_NULL_HANDLE && info->pSwapchains[0] == cap->swapchain) {
        const bool formatChanged = (cap->swapchainFormat != scFormat_);
        const bool scChanged =
            (cap->swapchain != sc_ || cap->swapchainExtent.width != scExtent_.width ||
             cap->swapchainExtent.height != scExtent_.height || formatChanged);
        if (scChanged) {
            // Wait for device idle (not just filter fences) so the presentation
            // engine is done waiting on the old swapchain's semaphores before we
            // retire its state.
            if (vk.DeviceWaitIdle)
                vk.DeviceWaitIdle(device_);
            WaitAllSlots();
            sc_ = cap->swapchain;
            scFormat_ = cap->swapchainFormat;
            scColorSpace_ = cap->swapchainColorSpace;
            scExtent_ = cap->swapchainExtent;
            if (formatChanged) {
                ShutdownImGui();
                const Settings resizeSettings = VulkanSettings(shaders::EffectiveSettings(g_settings));
                if (!CreatePipelinesForFormat(scFormat_,
                                              resizeSettings.internalFp16 ? VK_FORMAT_R16G16B16A16_SFLOAT : scFormat_)) {
                    sc_ = VK_NULL_HANDLE;
                    scFormat_ = VK_FORMAT_UNDEFINED;
                    return original(queue, info);
                }
            }
            RebuildSwapchain();
            const Settings resizeSettings = VulkanSettings(shaders::EffectiveSettings(g_settings));
            if (!CreateTargets(queue, resizeSettings.bloomEnabled && resizeSettings.bloomIntensity > 0.001f,
                               resizeSettings.bloomDownscale)) {
                sc_ = VK_NULL_HANDLE;
                return original(queue, info);
            }
        } else {
            scColorSpace_ = cap->swapchainColorSpace;
        }
    }

    if (sc_ == VK_NULL_HANDLE || scImages_.empty() || info->pSwapchains[0] != sc_)
        return original(queue, info);

    uint32_t imageIndex = info->pImageIndices[0];
    if (imageIndex >= scImages_.size())
        return original(queue, info);

    // Poll the prior readback without waiting. The fence is also used by the
    // frame-slot ring, so it remains valid until that slot is reused.
    if (histPending_ && histSlot_ < kSlots &&
        vk.WaitForFences(device_, 1, &slots_[histSlot_].fence, VK_TRUE, 0) == VK_SUCCESS &&
        histMap_ && histSize_ >= static_cast<VkDeviceSize>(luminance_readback::kLumaGrid) *
                                      luminance_readback::kLumaGrid * sizeof(float)) {
        luminance_readback::SubmitLumaGrid(static_cast<const float*>(histMap_),
                                           luminance_readback::kLumaGrid * luminance_readback::kLumaGrid,
                                           histForExposure_);
        float medianLog2 = 0.0f;
        if (autoExposureOn && histForExposure_ && !discardExposure_ && histogram::PercentileLog2Input(0.50f, &medianLog2))
            filter::SubmitAutoExposure(medianLog2, g_settings.autoExposureTarget,
                                       g_settings.autoExposureStrength);
        histPending_ = false;
    }

    {
        const unsigned long long nowMs = GetTickCount64();
        histCopyQueued_ = enabledNow && histVisible_ && !histPending_ &&
                          filter::LuminanceSampleDue(nowMs, lastLumSampleMs_,
                                                     filter::LuminanceSampleIntervalMs(autoExposureOn));
        if (histCopyQueued_) {
            discardExposure_ = false;
            histForExposure_ = autoExposureOn && (!outputHistogramRequested || ((histSampleSerial_++ & 1u) == 0u));
        }
    }
    Settings frameSettings = vkBaseSettings;
    if (wantWork)
        frameSettings = vkEffSettings;
    const bool needBloomTargets =
        wantFilter && frameSettings.bloomEnabled && frameSettings.bloomIntensity > 0.001f;
    if (wantFilter && needBloomTargets &&
        (!bloomTargetsAllocated_ || bloomDownscale_ != frameSettings.bloomDownscale)) {
        WaitAllSlots();
        if (histPending_ && histSlot_ < kSlots && histMap_ && histSize_ >=
                static_cast<VkDeviceSize>(luminance_readback::kLumaGrid) * luminance_readback::kLumaGrid * sizeof(float)) {
            luminance_readback::SubmitLumaGrid(static_cast<const float*>(histMap_),
                                               luminance_readback::kLumaGrid * luminance_readback::kLumaGrid,
                                               histForExposure_);
            float medianLog2 = 0.0f;
            if (autoExposureOn && histForExposure_ && !discardExposure_ && histogram::PercentileLog2Input(0.50f, &medianLog2))
                filter::SubmitAutoExposure(medianLog2, g_settings.autoExposureTarget,
                                           g_settings.autoExposureStrength);
            histPending_ = false;
        }
        histCopyQueued_ = false;
        if (!CreateTargets(queue, true, frameSettings.bloomDownscale)) {
            return original(queue, info);
        }
    }

    ImGuiContext* prevCtx = nullptr;
    if (menuOpen) {
        prevCtx = ImGui::GetCurrentContext();
        menu::MakeCurrent();
        EnsureImGui(queue);
    }
    const bool drawMenu = menuOpen && imguiInited_;
    if (!wantWork && !drawMenu) {
        if (prevCtx || menuOpen)
            ImGui::SetCurrentContext(prevCtx);
        return original(queue, info);
    }

    const uint32_t curSlot = slotIdx_++ % kSlots;
    FrameSlot& slot = slots_[curSlot];

    // Wait only if this ring slot has a prior in-flight submission.
    if (slot.submitted) {
        vk.WaitForFences(device_, 1, &slot.fence, VK_TRUE, UINT64_MAX);
        slot.submitted = false;
    }
    vk.ResetCommandBuffer(slot.cb, 0);

    bool bloomOn = false;
    if (wantWork) {
        if (wantFilter && !g_guardArmed) {
            settings::SetInt("FilterGuard", 1);
            g_guardArmed = true;
        }
        // Update the internal baked-grade LUT before the LUT poll so the
        // texture slot and FillCB agree on which table is bound.
        {
            const bool is10Bit = (scFormat_ == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ||
                                  scFormat_ == VK_FORMAT_A2R10G10B10_UNORM_PACK32);
            const bool inPq = is10Bit && scColorSpace_ == VK_COLOR_SPACE_HDR10_ST2084_EXT;
            const bool inScRgb = scFormat_ == VK_FORMAT_R16G16B16A16_SFLOAT;
            const bool inSrgb = scFormat_ == VK_FORMAT_B8G8R8A8_UNORM || scFormat_ == VK_FORMAT_R8G8B8A8_UNORM;
            const bool outPq = is10Bit && inPq;
            const bool linSpace = outPq || inScRgb || (inSrgb && frameSettings.srgbInput);
            const bool hdrContent = inScRgb || (outPq && inPq && vkHdrMode != 3);
            filter::UpdateInternalLut(frameSettings, linSpace, hdrContent);
        }
        MaybeRefreshLut(queue);
        bloomOn = UpdateUbo(curSlot, scColorSpace_, frameSettings);
        if (!wantFilter)
            bloomOn = false;

        // Pass 1 / luma sample the current swapchain image.
        VkImageView lut = lutView_ ? lutView_ : white3dView_;
        const VkDeviceSize fullOff = static_cast<VkDeviceSize>(curSlot * 3) * uboStride_;
        const VkDeviceSize lumaOff = static_cast<VkDeviceSize>(curSlot * 3 + 2) * uboStride_;
        WriteSet(slot.setPass1, fullOff, scViews_[imageIndex], lut, black2dView_);
        WriteSet(slot.setLuma, lumaOff, scViews_[imageIndex], lut, black2dView_);
    }

    if (drawMenu)
        menu::NewFrame();

    VkCommandBufferBeginInfo cbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.BeginCommandBuffer(slot.cb, &cbi);

    if (wantWork) {
        RecordPasses(slot.cb, slot, imageIndex, wantFilter, bloomOn, drawMenu);
    } else if (drawMenu) {
        VkImage scImg = scImages_[imageIndex];
        Transition(slot.cb, scImg, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
        VkRenderPassBeginInfo rpbi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rpbi.renderPass = rpFinal_;
        rpbi.framebuffer = fbFinal_[imageIndex];
        rpbi.renderArea = { { 0, 0 }, scExtent_ };
        vk.CmdBeginRenderPass(slot.cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), slot.cb);
        vk.CmdEndRenderPass(slot.cb);
        Transition(slot.cb, scImg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    }

    if (prevCtx || menuOpen)
        ImGui::SetCurrentContext(prevCtx);

    vk.EndCommandBuffer(slot.cb);

    VkPipelineStageFlags fixedWaitStages[8] = {};
    std::vector<VkPipelineStageFlags> overflowWaitStages;
    const VkPipelineStageFlags* waitStages = nullptr;
    if (info->waitSemaphoreCount > 0) {
        if (info->waitSemaphoreCount <= 8) {
            for (uint32_t i = 0; i < info->waitSemaphoreCount; ++i)
                fixedWaitStages[i] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            waitStages = fixedWaitStages;
        } else {
            overflowWaitStages.assign(info->waitSemaphoreCount, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            waitStages = overflowWaitStages.data();
        }
    }
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.waitSemaphoreCount = info->waitSemaphoreCount;
    si.pWaitSemaphores = info->pWaitSemaphores;
    si.pWaitDstStageMask = waitStages;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &slot.cb;
    VkSemaphore renderSem = (imageIndex < scRenderFinished_.size() && scRenderFinished_[imageIndex] != VK_NULL_HANDLE)
                                ? scRenderFinished_[imageIndex]
                                : slot.sem;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &renderSem;
    vk.ResetFences(device_, 1, &slot.fence);
    if (vk.QueueSubmit(queue, 1, &si, slot.fence) != VK_SUCCESS)
    {
        histCopyQueued_ = false;
        return original(queue, info);
    }
    slot.submitted = true;
    if (histCopyQueued_) {
        histSlot_ = curSlot;
        histPending_ = true;
        histCopyQueued_ = false;
    }
    if (wantFilter)
        filter::NotifyFilteredFrame();

    // Publish monitor statistics.
    {
        const int passCount = wantFilter ? (1 + (bloomOn ? 3 : 0) + 1) : 0;
        perf::SetFrame(static_cast<int>(RenderApi::Vulkan), static_cast<int>(scExtent_.width),
                       static_cast<int>(scExtent_.height),
                       wantFilter ? "Two-pass (Vulkan)" : (histCopyQueued_ ? "Histogram only" : "Menu only"),
                       "Full", passCount, 0, wantFilter, !wantFilter && histCopyQueued_, false, false);
        const bool fp16Int = internalFormat_ == VK_FORMAT_R16G16B16A16_SFLOAT;
        uint64_t vram = static_cast<uint64_t>(scExtent_.width) * scExtent_.height * (fp16Int ? 8 : 4);
        if (bloomTargetsAllocated_)
            vram += static_cast<uint64_t>(bloomW_) * bloomH_ * (fp16Int ? 8 : 4) * 2;
        vram += 64 * 64 * 4 * 2 + 256 * 1024;
        if (lutView_)
            vram += static_cast<uint64_t>(lutSize_) * lutSize_ * lutSize_ * 16;
        perf::SetVramBytes(vram);
        perf::SetFrameGen(g_settings.fgMode, hooks::FrameGenerationActive());
        perf::SetBudget(g_settings.gpuBudgetMode != 0 && filter::GpuTimingSupported(), g_settings.gpuBudgetMode,
                        frameSettings.effectiveBudgetStep);
        perf::SetHistogramMode("GPU 64x64 luma, 16 KiB async", true);
    }

    if (wantFilter && !g_guardStable && ++g_guardFrames >= 60) {
        g_guardStable = true;
        settings::SetInt("FilterGuard", 0);
        logg::Write("Vulkan filter stable after %u frames; crash guard cleared", g_guardFrames);
    }

    VkPresentInfoKHR pi = *info;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &renderSem;
    return original(queue, &pi);
}

void VkRenderer::Destroy()
{
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    if (!device_ || !vk.DestroyImage)
        return;
    if (ready_ && vk.DeviceWaitIdle)
        vk.DeviceWaitIdle(device_);
    WaitAllSlots();
    ShutdownImGui();
    for (auto sem : scRenderFinished_)
        vk.DestroySemaphore(device_, sem, nullptr);
    scRenderFinished_.clear();
    for (auto fb : fbFinal_)
        vk.DestroyFramebuffer(device_, fb, nullptr);
    fbFinal_.clear();
    for (auto v : scViews_)
        vk.DestroyImageView(device_, v, nullptr);
    scViews_.clear();
    scImages_.clear();
    DestroyTargets();
    if (lutView_)
        vk.DestroyImageView(device_, lutView_, nullptr);
    if (lutImg_)
        vk.DestroyImage(device_, lutImg_, nullptr);
    if (lutMem_)
        vk.FreeMemory(device_, lutMem_, nullptr);
    lutView_ = VK_NULL_HANDLE;
    lutImg_ = VK_NULL_HANDLE;
    lutMem_ = VK_NULL_HANDLE;
    if (black2dView_)
        vk.DestroyImageView(device_, black2dView_, nullptr);
    if (black2dImg_)
        vk.DestroyImage(device_, black2dImg_, nullptr);
    if (black2dMem_)
        vk.FreeMemory(device_, black2dMem_, nullptr);
    black2dView_ = VK_NULL_HANDLE;
    black2dImg_ = VK_NULL_HANDLE;
    black2dMem_ = VK_NULL_HANDLE;
    if (white3dView_)
        vk.DestroyImageView(device_, white3dView_, nullptr);
    if (white3dImg_)
        vk.DestroyImage(device_, white3dImg_, nullptr);
    if (white3dMem_)
        vk.FreeMemory(device_, white3dMem_, nullptr);
    white3dView_ = VK_NULL_HANDLE;
    white3dImg_ = VK_NULL_HANDLE;
    white3dMem_ = VK_NULL_HANDLE;
    if (uboMap_) {
        vk.UnmapMemory(device_, uboMem_);
        uboMap_ = nullptr;
    }
    if (ubo_)
        vk.DestroyBuffer(device_, ubo_, nullptr);
    if (uboMem_)
        vk.FreeMemory(device_, uboMem_, nullptr);
    ubo_ = VK_NULL_HANDLE;
    uboMem_ = VK_NULL_HANDLE;
    if (sampler_)
        vk.DestroySampler(device_, sampler_, nullptr);
    sampler_ = VK_NULL_HANDLE;
    if (descPool_)
        vk.DestroyDescriptorPool(device_, descPool_, nullptr);
    descPool_ = VK_NULL_HANDLE;
    if (setLayout_)
        vk.DestroyDescriptorSetLayout(device_, setLayout_, nullptr);
    setLayout_ = VK_NULL_HANDLE;
    DestroyPipelines();
    if (pipeLayout_)
        vk.DestroyPipelineLayout(device_, pipeLayout_, nullptr);
    pipeLayout_ = VK_NULL_HANDLE;
    for (uint32_t i = 0; i < kSlots; ++i) {
        if (slots_[i].cb)
            vk.FreeCommandBuffers(device_, slots_[i].pool, 1, &slots_[i].cb);
        if (slots_[i].pool)
            vk.DestroyCommandPool(device_, slots_[i].pool, nullptr);
        if (slots_[i].fence)
            vk.DestroyFence(device_, slots_[i].fence, nullptr);
        if (slots_[i].sem)
            vk.DestroySemaphore(device_, slots_[i].sem, nullptr);
        slots_[i] = {};
    }
    if (uploadCb_)
        vk.FreeCommandBuffers(device_, uploadPool_, 1, &uploadCb_);
    if (uploadPool_)
        vk.DestroyCommandPool(device_, uploadPool_, nullptr);
    if (uploadFence_)
        vk.DestroyFence(device_, uploadFence_, nullptr);
    uploadCb_ = VK_NULL_HANDLE;
    uploadPool_ = VK_NULL_HANDLE;
    uploadFence_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    ready_ = false;
}

} // namespace

// ---------------------------------------------------------------------------
// Public entry points (render.h)
// ---------------------------------------------------------------------------
void InitVulkan(VkInstance instance, VkPhysicalDevice physicalDevice, VkDevice device, uint32_t graphicsQueueFamily,
                VkQueue graphicsQueue, void* window)
{
    if (window)
        menu::Init(window);
    if (g_renderer)
        return;
    VkRenderer* r = new VkRenderer();
    if (r->Init(instance, physicalDevice, device, graphicsQueueFamily, graphicsQueue))
        g_renderer = r;
    else
        delete r;
}

VkResult PresentVulkan(VkQueue queue, const VkPresentInfoKHR* pPresentInfo, PFN_vkQueuePresentKHR original)
{
    if (!g_renderer || !pPresentInfo)
        return original(queue, pPresentInfo);
    return g_renderer->Present(queue, pPresentInfo, original);
}

void DestroyVulkan()
{
    VkRenderer* r = g_renderer;
    g_renderer = nullptr;
    if (!r)
        return;
    r->Destroy();
    delete r;
}

} // namespace render
} // namespace cfx
