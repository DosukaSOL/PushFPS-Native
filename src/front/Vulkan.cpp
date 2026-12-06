// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
//
// As vulkan-1.dll: the game gets a swapchain of PushFPS Native's own. Its images are ordinary Vulkan
// images on the game's device; vkQueuePresentKHR copies the finished one into PushFPS Native's shared
// texture on the game's own queue and the frame is shown on PushFPS Native's swapchain on the window;
// Vulkan itself presents nothing. The copy goes straight into the shared texture where the driver can
// import Direct3D 11 textures and fences (VK_KHR_external_memory_win32 and _semaphore_win32: NVIDIA,
// AMD, Intel), else through the processor. A device or swapchain PushFPS Native cannot handle (an
// extension that changes presentation, an unusual format) gets the driver's own, untouched.
//
// Every submission to a queue the game makes passes a lock of PushFPS Native's: vkAcquireNextImageKHR
// signals the game's semaphore with a submission of its own, possibly from another thread.
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "../core/Log.h"
#include "../engine/Engine.h"
#include "../hooks/Hooks.h"
#include "../proxy/ExportList.h"
#include "../proxy/Proxy.h"
#include "Common.h"
#include "Deliver.h"

namespace pfn::vk {
namespace {

namespace ix = proxy::index;

void* dispatchKey(const void* handle) { return handle ? *reinterpret_cast<void* const*>(handle) : nullptr; }

struct Instance {
    VkInstance handle = VK_NULL_HANDLE;
    uint32_t apiVersion = VK_API_VERSION_1_0;
    PFN_vkGetInstanceProcAddr gipa = nullptr;
    PFN_vkDestroyInstance destroy = nullptr;
    PFN_vkGetPhysicalDeviceProperties props = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 props2 = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties memory = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties families = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties extensions = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties2 imageFormat2 = nullptr;
    PFN_vkGetPhysicalDeviceExternalSemaphoreProperties semaphoreProps = nullptr;
    PFN_vkCreateDevice createDevice = nullptr;
    PFN_vkCreateWin32SurfaceKHR createSurface = nullptr;
    PFN_vkDestroySurfaceKHR destroySurface = nullptr;
};

struct Device;
struct Queue {
    VkQueue handle = VK_NULL_HANDLE;
    uint32_t family = 0;
    Device* device = nullptr;
    std::mutex lock;          // every submission to this queue, the game's and PushFPS Native's
};

#define PFN_VKD(name) PFN_vk##name name = nullptr
struct Device {
    VkDevice handle = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    Instance* instance = nullptr;
    bool touched = false;        // PushFPS Native makes this device's swapchains
    bool interop = false;        // the shared textures and fences can be imported
    VkPhysicalDeviceMemoryProperties memoryProps{};
    LUID luid{};
    bool luidValid = false;
    std::vector<std::unique_ptr<Queue>> queues;
    PFN_vkGetDeviceProcAddr gdpa = nullptr;
    PFN_VKD(DestroyDevice); PFN_VKD(GetDeviceQueue); PFN_VKD(GetDeviceQueue2);
    PFN_VKD(QueueSubmit); PFN_VKD(QueueSubmit2); PFN_VKD(QueueSubmit2KHR); PFN_VKD(QueueBindSparse); PFN_VKD(QueueWaitIdle); PFN_VKD(DeviceWaitIdle);
    PFN_VKD(CreateSwapchainKHR); PFN_VKD(DestroySwapchainKHR); PFN_VKD(GetSwapchainImagesKHR); PFN_VKD(AcquireNextImageKHR);
    PFN_VKD(AcquireNextImage2KHR); PFN_VKD(QueuePresentKHR); PFN_VKD(GetSwapchainStatusKHR); PFN_VKD(CreateSharedSwapchainsKHR);
    PFN_VKD(WaitForPresentKHR); PFN_VKD(ReleaseSwapchainImagesEXT); PFN_VKD(SetHdrMetadataEXT);
    PFN_VKD(CreateImage); PFN_VKD(DestroyImage); PFN_VKD(GetImageMemoryRequirements); PFN_VKD(AllocateMemory); PFN_VKD(FreeMemory);
    PFN_VKD(BindImageMemory); PFN_VKD(CreateBuffer); PFN_VKD(DestroyBuffer); PFN_VKD(GetBufferMemoryRequirements); PFN_VKD(BindBufferMemory);
    PFN_VKD(MapMemory); PFN_VKD(UnmapMemory); PFN_VKD(InvalidateMappedMemoryRanges);
    PFN_VKD(CreateCommandPool); PFN_VKD(DestroyCommandPool); PFN_VKD(AllocateCommandBuffers); PFN_VKD(ResetCommandBuffer);
    PFN_VKD(BeginCommandBuffer); PFN_VKD(EndCommandBuffer); PFN_VKD(CmdPipelineBarrier); PFN_VKD(CmdCopyImage); PFN_VKD(CmdCopyImageToBuffer);
    PFN_VKD(CreateFence); PFN_VKD(DestroyFence); PFN_VKD(WaitForFences); PFN_VKD(ResetFences); PFN_VKD(GetFenceStatus);
    PFN_VKD(CreateSemaphore); PFN_VKD(DestroySemaphore); PFN_VKD(ImportSemaphoreWin32HandleKHR); PFN_VKD(GetMemoryWin32HandlePropertiesKHR);
};
#undef PFN_VKD

struct Swapchain {
    Device* device = nullptr;
    HWND hwnd = nullptr;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    UINT sync = 1;
    DXGI_FORMAT storage = DXGI_FORMAT_UNKNOWN;
    UINT bytesPerPixel = 4;
    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkFence copied = VK_NULL_HANDLE;      // signalled when its last copy is done
        bool inFlight = false;
        bool acquired = false;
        Queue* lastQueue = nullptr;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        uint32_t cmdFamily = ~0u;
    };
    std::vector<Image> images;
    uint32_t next = 0;
    std::unique_ptr<Engine> engine;           // after the images: torn down first
    Deliverer deliverer;
    bool interop = false;
    VkImage slotImage[Engine::kSlots] = {};
    VkDeviceMemory slotMemory[Engine::kSlots] = {};
    unsigned slotsGeneration = ~0u;
    VkSemaphore ready = VK_NULL_HANDLE, freeSem = VK_NULL_HANDLE;
    VkBuffer readback = VK_NULL_HANDLE;
    VkDeviceMemory readbackMemory = VK_NULL_HANDLE;
    void* mapped = nullptr;
    bool coherent = true;
    std::unordered_map<uint32_t, VkCommandPool> pools;
    VkSemaphore passOn = VK_NULL_HANDLE;      // a present with other swapchains too: theirs waits for this
};

std::mutex g_mutex;
std::vector<std::unique_ptr<Instance>> g_instances;
std::unordered_map<VkSurfaceKHR, HWND> g_surfaces;
std::vector<std::unique_ptr<Device>> g_devices;
std::unordered_map<VkQueue, Queue*> g_queues;
std::vector<Swapchain*> g_swapchains;

Instance* instanceOf(const void* dispatchable) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& i : g_instances)
        if (dispatchKey(i->handle) == dispatchKey(dispatchable)) return i.get();
    return g_instances.size() == 1 ? g_instances.front().get() : nullptr;
}
Instance* instanceByHandle(VkInstance h) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& i : g_instances)
        if (i->handle == h) return i.get();
    return nullptr;
}
Device* deviceOf(VkDevice h) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (auto& d : g_devices)
        if (d->handle == h) return d.get();
    return nullptr;
}
Queue* queueOf(VkQueue h) {
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_queues.find(h);
    return it == g_queues.end() ? nullptr : it->second;
}
uint64_t bitsOf(VkSwapchainKHR h) {
#if defined(_WIN64)
    return uint64_t(reinterpret_cast<uintptr_t>(h));
#else
    return uint64_t(h);
#endif
}
Swapchain* ours(VkSwapchainKHR h) {
    if (h == VK_NULL_HANDLE) return nullptr;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (Swapchain* s : g_swapchains)
        if (uint64_t(reinterpret_cast<uintptr_t>(s)) == bitsOf(h)) return s;
    return nullptr;
}
VkSwapchainKHR handleOf(Swapchain* s) {
#if defined(_WIN64)
    return reinterpret_cast<VkSwapchainKHR>(s);
#else
    return VkSwapchainKHR(uint64_t(reinterpret_cast<uintptr_t>(s)));
#endif
}

PFN_vkGetInstanceProcAddr realGipa() { return reinterpret_cast<PFN_vkGetInstanceProcAddr>(proxy::realProc(ix::vkGetInstanceProcAddr)); }

DXGI_FORMAT storageFor(VkFormat f, UINT& bpp) {
    bpp = 4;
    switch (f) {
    case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB: return DXGI_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: return DXGI_FORMAT_R10G10B10A2_UNORM;
    case VK_FORMAT_R16G16B16A16_SFLOAT: bpp = 8; return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}
VkFormat slotFormatFor(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_UNORM: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

uint32_t memoryType(const Device& d, uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags fallback = 0) {
    for (uint32_t i = 0; i < d.memoryProps.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (d.memoryProps.memoryTypes[i].propertyFlags & want) == want) return i;
    if (fallback)
        for (uint32_t i = 0; i < d.memoryProps.memoryTypeCount; ++i)
            if ((bits & (1u << i)) && (d.memoryProps.memoryTypes[i].propertyFlags & fallback) == fallback) return i;
    for (uint32_t i = 0; i < d.memoryProps.memoryTypeCount; ++i)
        if (bits & (1u << i)) return want ? ~0u : i;
    return ~0u;
}

// Device extensions that change how a swapchain presents in ways PushFPS Native does not take over.
bool presentationExtension(const char* e) {
    static const char* kList[] = {"VK_EXT_full_screen_exclusive", "VK_GOOGLE_display_timing", "VK_KHR_shared_presentable_image",
                                  "VK_NV_low_latency2", "VK_AMD_display_native_hdr", "VK_EXT_display_control", "VK_KHR_display_swapchain",
                                  "VK_NV_present_barrier", "VK_EXT_present_timing", "VK_KHR_present_mode_fifo_latest_ready"};
    for (const char* k : kList)
        if (std::strcmp(e, k) == 0) return true;
    return false;
}

template <class T> void loadDevice(Device& d, T& fn, const char* name) { fn = reinterpret_cast<T>(d.gdpa(d.handle, name)); }

void loadDeviceFunctions(Device& d) {
#define L(n) loadDevice(d, d.n, "vk" #n)
    L(DestroyDevice); L(GetDeviceQueue); L(GetDeviceQueue2); L(QueueSubmit); L(QueueSubmit2); L(QueueSubmit2KHR); L(QueueBindSparse);
    L(QueueWaitIdle); L(DeviceWaitIdle); L(CreateSwapchainKHR); L(DestroySwapchainKHR); L(GetSwapchainImagesKHR); L(AcquireNextImageKHR);
    L(AcquireNextImage2KHR); L(QueuePresentKHR); L(GetSwapchainStatusKHR); L(CreateSharedSwapchainsKHR); L(WaitForPresentKHR);
    L(ReleaseSwapchainImagesEXT); L(SetHdrMetadataEXT); L(CreateImage); L(DestroyImage); L(GetImageMemoryRequirements); L(AllocateMemory);
    L(FreeMemory); L(BindImageMemory); L(CreateBuffer); L(DestroyBuffer); L(GetBufferMemoryRequirements); L(BindBufferMemory); L(MapMemory);
    L(UnmapMemory); L(InvalidateMappedMemoryRanges); L(CreateCommandPool); L(DestroyCommandPool); L(AllocateCommandBuffers);
    L(ResetCommandBuffer); L(BeginCommandBuffer); L(EndCommandBuffer); L(CmdPipelineBarrier); L(CmdCopyImage); L(CmdCopyImageToBuffer);
    L(CreateFence); L(DestroyFence); L(WaitForFences); L(ResetFences); L(GetFenceStatus); L(CreateSemaphore); L(DestroySemaphore);
    L(ImportSemaphoreWin32HandleKHR); L(GetMemoryWin32HandlePropertiesKHR);
#undef L
}

Queue* registerQueue(Device& d, VkQueue q, uint32_t family) {
    if (!q) return nullptr;
    std::lock_guard<std::mutex> lock(g_mutex);
    auto it = g_queues.find(q);
    if (it != g_queues.end()) return it->second;
    auto queue = std::make_unique<Queue>();
    queue->handle = q;
    queue->family = family;
    queue->device = &d;
    Queue* raw = queue.get();
    d.queues.push_back(std::move(queue));
    g_queues[q] = raw;
    return raw;
}

// --- Swapchains of PushFPS Native's own ---------------------------------------------------------

void destroySwapchainObjects(Swapchain& s) {
    Device& d = *s.device;
    std::vector<VkFence> fences;
    for (auto& im : s.images)
        if (im.inFlight) fences.push_back(im.copied);
    if (!fences.empty()) d.WaitForFences(d.handle, uint32_t(fences.size()), fences.data(), VK_TRUE, 2000000000ull);
    for (auto& im : s.images) {
        if (im.copied) d.DestroyFence(d.handle, im.copied, nullptr);
        if (im.image) d.DestroyImage(d.handle, im.image, nullptr);
        if (im.memory) d.FreeMemory(d.handle, im.memory, nullptr);
    }
    s.images.clear();
    for (auto& p : s.pools) d.DestroyCommandPool(d.handle, p.second, nullptr);
    s.pools.clear();
    for (int i = 0; i < Engine::kSlots; ++i) {
        if (s.slotImage[i]) d.DestroyImage(d.handle, s.slotImage[i], nullptr);
        if (s.slotMemory[i]) d.FreeMemory(d.handle, s.slotMemory[i], nullptr);
        s.slotImage[i] = VK_NULL_HANDLE;
        s.slotMemory[i] = VK_NULL_HANDLE;
    }
    s.slotsGeneration = ~0u;
    if (s.mapped) d.UnmapMemory(d.handle, s.readbackMemory);
    if (s.readback) d.DestroyBuffer(d.handle, s.readback, nullptr);
    if (s.readbackMemory) d.FreeMemory(d.handle, s.readbackMemory, nullptr);
    s.mapped = nullptr;
    s.readback = VK_NULL_HANDLE;
    s.readbackMemory = VK_NULL_HANDLE;
    if (s.passOn) d.DestroySemaphore(d.handle, s.passOn, nullptr);
    s.passOn = VK_NULL_HANDLE;
}

void destroySemaphores(Swapchain& s) {
    Device& d = *s.device;
    if (s.ready) d.DestroySemaphore(d.handle, s.ready, nullptr);
    if (s.freeSem) d.DestroySemaphore(d.handle, s.freeSem, nullptr);
    s.ready = s.freeSem = VK_NULL_HANDLE;
}

VkSemaphore importFence(Device& d, HANDLE h) {
    VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    ci.pNext = &type;
    VkSemaphore sem = VK_NULL_HANDLE;
    if (d.CreateSemaphore(d.handle, &ci, nullptr, &sem) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkImportSemaphoreWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR};
    imp.semaphore = sem;
    imp.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT;
    imp.handle = h;
    if (d.ImportSemaphoreWin32HandleKHR(d.handle, &imp) != VK_SUCCESS) {
        d.DestroySemaphore(d.handle, sem, nullptr);
        return VK_NULL_HANDLE;
    }
    return sem;
}

// The engine's shared textures as Vulkan images (again whenever the engine made new ones).
bool importSlots(Swapchain& s) {
    if (s.slotsGeneration == s.engine->generation()) return true;
    Device& d = *s.device;
    for (int i = 0; i < Engine::kSlots; ++i) {
        if (s.slotImage[i]) d.DestroyImage(d.handle, s.slotImage[i], nullptr);
        if (s.slotMemory[i]) d.FreeMemory(d.handle, s.slotMemory[i], nullptr);
        s.slotImage[i] = VK_NULL_HANDLE;
        s.slotMemory[i] = VK_NULL_HANDLE;
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.pNext = &ext;
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = slotFormatFor(s.storage);
        ci.extent = {s.extent.width, s.extent.height, 1};
        ci.mipLevels = ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.tiling = VK_IMAGE_TILING_OPTIMAL;
        ci.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (d.CreateImage(d.handle, &ci, nullptr, &s.slotImage[i]) != VK_SUCCESS) return false;
        VkMemoryRequirements req{};
        d.GetImageMemoryRequirements(d.handle, s.slotImage[i], &req);
        VkMemoryWin32HandlePropertiesKHR hp{VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
        if (d.GetMemoryWin32HandlePropertiesKHR(d.handle, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, s.engine->slotHandle(i), &hp) != VK_SUCCESS)
            hp.memoryTypeBits = req.memoryTypeBits;
        VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        dedicated.image = s.slotImage[i];
        VkImportMemoryWin32HandleInfoKHR imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR};
        imp.pNext = &dedicated;
        imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
        imp.handle = s.engine->slotHandle(i);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.pNext = &imp;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memoryType(d, req.memoryTypeBits & hp.memoryTypeBits, 0);
        if (ai.memoryTypeIndex == ~0u || d.AllocateMemory(d.handle, &ai, nullptr, &s.slotMemory[i]) != VK_SUCCESS ||
            d.BindImageMemory(d.handle, s.slotImage[i], s.slotMemory[i], 0) != VK_SUCCESS)
            return false;
    }
    s.slotsGeneration = s.engine->generation();
    return true;
}

bool makeReadback(Swapchain& s) {
    Device& d = *s.device;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = VkDeviceSize(s.extent.width) * s.extent.height * s.bytesPerPixel;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (d.CreateBuffer(d.handle, &bi, nullptr, &s.readback) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    d.GetBufferMemoryRequirements(d.handle, s.readback, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memoryType(d, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
                                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    if (ai.memoryTypeIndex == ~0u || d.AllocateMemory(d.handle, &ai, nullptr, &s.readbackMemory) != VK_SUCCESS ||
        d.BindBufferMemory(d.handle, s.readback, s.readbackMemory, 0) != VK_SUCCESS ||
        d.MapMemory(d.handle, s.readbackMemory, 0, VK_WHOLE_SIZE, 0, &s.mapped) != VK_SUCCESS)
        return false;
    s.coherent = (d.memoryProps.memoryTypes[ai.memoryTypeIndex].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    return true;
}

// The game's images: what it draws into, as a real swapchain's would be (plus copying out).
bool makeImages(Swapchain& s, const VkSwapchainCreateInfoKHR& ci) {
    Device& d = *s.device;
    const uint32_t count = std::max(ci.minImageCount, 2u) + 1;
    const VkImageFormatListCreateInfo* list = nullptr;
    for (auto* p = static_cast<const VkBaseInStructure*>(ci.pNext); p; p = p->pNext)
        if (p->sType == VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO) list = reinterpret_cast<const VkImageFormatListCreateInfo*>(p);
    VkImageFormatListCreateInfo listCopy{};
    if (list) { listCopy = *list; listCopy.pNext = nullptr; }
    s.images.resize(count);
    for (auto& im : s.images) {
        VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ii.pNext = list ? &listCopy : nullptr;
        ii.flags = (ci.flags & VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR) ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0;
        ii.imageType = VK_IMAGE_TYPE_2D;
        ii.format = ci.imageFormat;
        ii.extent = {ci.imageExtent.width, ci.imageExtent.height, 1};
        ii.mipLevels = 1;
        ii.arrayLayers = 1;
        ii.samples = VK_SAMPLE_COUNT_1_BIT;
        ii.tiling = VK_IMAGE_TILING_OPTIMAL;
        ii.usage = ci.imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        ii.sharingMode = ci.imageSharingMode;
        ii.queueFamilyIndexCount = ci.imageSharingMode == VK_SHARING_MODE_CONCURRENT ? ci.queueFamilyIndexCount : 0;
        ii.pQueueFamilyIndices = ci.imageSharingMode == VK_SHARING_MODE_CONCURRENT ? ci.pQueueFamilyIndices : nullptr;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (d.CreateImage(d.handle, &ii, nullptr, &im.image) != VK_SUCCESS) return false;
        VkMemoryRequirements req{};
        d.GetImageMemoryRequirements(d.handle, im.image, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memoryType(d, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (ai.memoryTypeIndex == ~0u) ai.memoryTypeIndex = memoryType(d, req.memoryTypeBits, 0);
        if (d.AllocateMemory(d.handle, &ai, nullptr, &im.memory) != VK_SUCCESS || d.BindImageMemory(d.handle, im.image, im.memory, 0) != VK_SUCCESS)
            return false;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (d.CreateFence(d.handle, &fi, nullptr, &im.copied) != VK_SUCCESS) return false;
    }
    return true;
}

VkCommandBuffer commandBufferFor(Swapchain& s, Swapchain::Image& im, uint32_t family) {
    Device& d = *s.device;
    if (im.cmd && im.cmdFamily == family) return d.ResetCommandBuffer(im.cmd, 0) == VK_SUCCESS ? im.cmd : VK_NULL_HANDLE;
    VkCommandPool& pool = s.pools[family];
    if (!pool) {
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pi.queueFamilyIndex = family;
        if (d.CreateCommandPool(d.handle, &pi, nullptr, &pool) != VK_SUCCESS) return VK_NULL_HANDLE;
    }
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (d.AllocateCommandBuffers(d.handle, &ai, &im.cmd) != VK_SUCCESS) return VK_NULL_HANDLE;
    // Allocated outside the loader's own path: the dispatch pointer comes from the device.
    *reinterpret_cast<void**>(im.cmd) = *reinterpret_cast<void**>(d.handle);
    im.cmdFamily = family;
    return im.cmd;
}

void barrier(Device& d, VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags srcAccess, VkAccessFlags dstAccess,
             uint32_t srcFamily, uint32_t dstFamily) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = srcFamily;
    b.dstQueueFamilyIndex = dstFamily;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    d.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Copies image `index` out on `queue` after the present's wait semaphores; true when submitted.
Deliverer::Copied copyOut(Swapchain& s, Queue& q, uint32_t index, const VkPresentInfoKHR& info, int slot, UINT64 waitFree, UINT64 signalReady,
                          bool passOn) {
    Device& d = *s.device;
    Swapchain::Image& im = s.images[index];
    if (im.inFlight) {
        d.WaitForFences(d.handle, 1, &im.copied, VK_TRUE, 2000000000ull);
        im.inFlight = false;
    }
    d.ResetFences(d.handle, 1, &im.copied);
    if (s.interop && !importSlots(s)) {
        PFN_LOG("Vulkan: the shared textures could not be imported; copies go through the processor from now on");
        s.interop = false;
    }
    if (!s.interop && !s.readback && !makeReadback(s)) return Deliverer::Copied::Failed;
    VkCommandBuffer cmd = commandBufferFor(s, im, q.family);
    if (!cmd) return Deliverer::Copied::Failed;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    d.BeginCommandBuffer(cmd, &bi);
    barrier(d, cmd, im.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED);
    if (s.interop) {
        barrier(d, cmd, s.slotImage[slot], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_QUEUE_FAMILY_EXTERNAL, q.family);
        VkImageCopy region{};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {s.extent.width, s.extent.height, 1};
        d.CmdCopyImage(cmd, im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.slotImage[slot], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        barrier(d, cmd, s.slotImage[slot], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_WRITE_BIT, 0, q.family,
                VK_QUEUE_FAMILY_EXTERNAL);
    } else {
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {s.extent.width, s.extent.height, 1};
        d.CmdCopyImageToBuffer(cmd, im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.readback, 1, &region);
    }
    barrier(d, cmd, im.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_READ_BIT, 0,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED);
    d.EndCommandBuffer(cmd);

    std::vector<VkSemaphore> waits(info.pWaitSemaphores, info.pWaitSemaphores + info.waitSemaphoreCount);
    std::vector<uint64_t> waitValues(waits.size(), 0);
    std::vector<VkSemaphore> signals;
    std::vector<uint64_t> signalValues;
    if (s.interop) {
        waits.push_back(s.freeSem);
        waitValues.push_back(waitFree);
        signals.push_back(s.ready);
        signalValues.push_back(signalReady);
    }
    if (passOn) {
        signals.push_back(s.passOn);
        signalValues.push_back(0);
    }
    std::vector<VkPipelineStageFlags> stages(waits.size(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    VkTimelineSemaphoreSubmitInfo timeline{VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO};
    timeline.waitSemaphoreValueCount = uint32_t(waitValues.size());
    timeline.pWaitSemaphoreValues = waitValues.data();
    timeline.signalSemaphoreValueCount = uint32_t(signalValues.size());
    timeline.pSignalSemaphoreValues = signalValues.data();
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.pNext = s.interop ? &timeline : nullptr;
    si.waitSemaphoreCount = uint32_t(waits.size());
    si.pWaitSemaphores = waits.data();
    si.pWaitDstStageMask = stages.data();
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = uint32_t(signals.size());
    si.pSignalSemaphores = signals.data();
    VkResult r;
    {
        std::lock_guard<std::mutex> lock(q.lock);
        r = d.QueueSubmit(q.handle, 1, &si, im.copied);
    }
    if (r != VK_SUCCESS) { PFN_LOG("Vulkan: the copy could not be submitted (%d)", int(r)); return Deliverer::Copied::Failed; }
    im.inFlight = true;
    im.lastQueue = &q;
    if (s.interop) return Deliverer::Copied::Gpu;
    // Through the processor: the frame is read once the copy is done.
    d.WaitForFences(d.handle, 1, &im.copied, VK_TRUE, 2000000000ull);
    im.inFlight = false;
    if (!s.coherent) {
        VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory = s.readbackMemory;
        range.size = VK_WHOLE_SIZE;
        d.InvalidateMappedMemoryRanges(d.handle, 1, &range);
    }
    const size_t bytes = size_t(s.extent.width) * s.extent.height * s.bytesPerPixel;
    auto pixels = std::make_shared<std::vector<unsigned char>>(bytes);
    std::memcpy(pixels->data(), s.mapped, bytes);
    s.engine->submitPixels(slot, std::move(pixels), s.extent.width * s.bytesPerPixel, s.sync, s.sync == 0 ? DXGI_PRESENT_ALLOW_TEARING : 0);
    return Deliverer::Copied::Cpu;
}

LUID luidOf(Device& d, HWND hwnd) {
    if (d.luidValid && front::adapterExists(d.luid)) return d.luid;
    return front::adapterForWindow(hwnd);
}

// Makes a swapchain of PushFPS Native's own; null when it cannot (the driver's own is made instead).
Swapchain* makeSwapchain(Device& d, const VkSwapchainCreateInfoKHR& ci, std::string& why) {
    HWND hwnd = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto it = g_surfaces.find(ci.surface);
        if (it != g_surfaces.end()) hwnd = it->second;
    }
    if (!hwnd || !IsWindow(hwnd)) { why = "the surface is not a window's"; return nullptr; }
    UINT bpp = 4;
    const DXGI_FORMAT storage = storageFor(ci.imageFormat, bpp);
    if (storage == DXGI_FORMAT_UNKNOWN) { why = "image format " + std::to_string(int(ci.imageFormat)); return nullptr; }
    if (ci.imageArrayLayers != 1 || (ci.flags & ~VkSwapchainCreateFlagsKHR(VK_SWAPCHAIN_CREATE_MUTABLE_FORMAT_BIT_KHR))) { why = "layers or flags"; return nullptr; }
    auto s = std::make_unique<Swapchain>();
    s->device = &d;
    s->hwnd = hwnd;
    s->format = ci.imageFormat;
    s->extent = ci.imageExtent;
    s->storage = storage;
    s->bytesPerPixel = bpp;
    s->sync = (ci.presentMode == VK_PRESENT_MODE_IMMEDIATE_KHR || ci.presentMode == VK_PRESENT_MODE_MAILBOX_KHR) ? 0 : 1;
    s->interop = d.interop;
    // A swapchain made again for the same window takes over the old one's engine (one per window).
    Swapchain* old = ours(ci.oldSwapchain);
    if (old && old->hwnd == hwnd && old->engine) {
        // The old one is retired: images already acquired from it may still be presented, and are dropped.
        s->engine = std::move(old->engine);
        // The game has its new size already: the old one is of no use, so nothing is put back. An engine that
        // could not make its frame textures takes no frame; the game's presents answer "out of date", it
        // makes its swapchain again, and this is tried again.
        s->engine->resize(ci.imageExtent.width, ci.imageExtent.height, storage, false);
    } else {
        Engine::Init init;
        init.luid = luidOf(d, hwnd);
        init.hwnd = hwnd;
        init.width = ci.imageExtent.width;
        init.height = ci.imageExtent.height;
        init.storage = storage;
        init.fullscreen.Windowed = TRUE;
        init.api = "Vulkan";
        hooks::Internal guard;
        s->engine = Engine::create(init, why);
        if (!s->engine) return nullptr;
    }
    if (ci.imageColorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT) s->engine->setColorSpace(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
    if (!makeImages(*s, ci)) { why = "the swapchain images could not be made"; destroySwapchainObjects(*s); return nullptr; }
    if (s->interop) {
        s->ready = importFence(d, s->engine->readyFenceHandle());
        s->freeSem = importFence(d, s->engine->freeFenceHandle());
        if (!s->ready || !s->freeSem || !importSlots(*s)) {
            PFN_LOG("Vulkan: the shared textures or fences could not be imported; frames are copied through the processor");
            destroySemaphores(*s);
            s->interop = false;
        }
    }
    PFN_LOG("Vulkan swapchain: %ux%u, format %d, %u images, present mode %d, %s", ci.imageExtent.width, ci.imageExtent.height, int(ci.imageFormat),
            unsigned(s->images.size()), int(ci.presentMode), s->interop ? "straight into the shared texture" : "copied through the processor");
    hooks::setActive();
    Swapchain* raw = s.release();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_swapchains.push_back(raw);
    return raw;
}

void destroySwapchain(Swapchain* s) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_swapchains.erase(std::remove(g_swapchains.begin(), g_swapchains.end(), s), g_swapchains.end());
    }
    destroySwapchainObjects(*s);
    destroySemaphores(*s);
    s->engine.reset();
    delete s;
    PFN_LOG("Vulkan swapchain released");
}

bool windowMatches(const Swapchain& s) {
    if (!s.engine) return false;
    RECT rc{};
    GetClientRect(s.hwnd, &rc);
    return UINT(rc.right - rc.left) == s.extent.width && UINT(rc.bottom - rc.top) == s.extent.height;
}

VkResult acquire(Swapchain& s, uint64_t timeout, VkSemaphore semaphore, VkFence fence, uint32_t* index) {
    Device& d = *s.device;
    if (!s.engine) return VK_ERROR_OUT_OF_DATE_KHR;      // retired: a newer swapchain has its window
    const uint32_t n = uint32_t(s.images.size());
    uint32_t j = n;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t c = (s.next + k) % n;
        if (!s.images[c].acquired) { j = c; break; }
    }
    if (j == n) return timeout == 0 ? VK_NOT_READY : VK_TIMEOUT;
    Swapchain::Image& im = s.images[j];
    if (im.inFlight && timeout == 0 && d.GetFenceStatus(d.handle, im.copied) != VK_SUCCESS) return VK_NOT_READY;
    // Signalled on the queue the image's last copy ran on: after that copy, in submission order.
    Queue* q = im.lastQueue;
    if (!q) {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (!d.queues.empty()) q = d.queues.front().get();
    }
    if (!q) return VK_ERROR_DEVICE_LOST;
    if (semaphore || fence) {
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.signalSemaphoreCount = semaphore ? 1 : 0;
        si.pSignalSemaphores = &semaphore;
        std::lock_guard<std::mutex> lock(q->lock);
        const VkResult r = d.QueueSubmit(q->handle, 1, &si, fence);
        if (r != VK_SUCCESS) return r;
    }
    im.acquired = true;
    s.next = (j + 1) % n;
    *index = j;
    return windowMatches(s) ? VK_SUCCESS : VK_SUBOPTIMAL_KHR;
}

VkResult present(Queue& q, const VkPresentInfoKHR& info) {
    Device& d = *q.device;
    std::vector<uint32_t> others;
    for (uint32_t i = 0; i < info.swapchainCount; ++i)
        if (!ours(info.pSwapchains[i])) others.push_back(i);
    VkResult overall = VK_SUCCESS;
    bool waited = false;
    for (uint32_t i = 0; i < info.swapchainCount; ++i) {
        Swapchain* s = ours(info.pSwapchains[i]);
        if (!s) continue;
        const uint32_t index = info.pImageIndices[i];
        if (!s->engine) { if (info.pResults) info.pResults[i] = VK_ERROR_OUT_OF_DATE_KHR; overall = VK_ERROR_OUT_OF_DATE_KHR; continue; }
        if (index >= s->images.size()) { if (info.pResults) info.pResults[i] = VK_ERROR_OUT_OF_DATE_KHR; continue; }
        const bool passOn = !others.empty() && !waited;
        if (passOn && !s->passOn) {
            VkSemaphoreCreateInfo ci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            d.CreateSemaphore(d.handle, &ci, nullptr, &s->passOn);
        }
        // The present's wait semaphores are waited by the first copy; the next ones wait for nothing.
        VkPresentInfoKHR waitInfo = info;
        if (waited) waitInfo.waitSemaphoreCount = 0;
        bool submitted = false;
        s->deliverer.deliver(*s->engine, s->sync, s->sync == 0 ? DXGI_PRESENT_ALLOW_TEARING : 0, false, [&](int slot, UINT64 waitFree, UINT64 signalReady) {
            const Deliverer::Copied c = copyOut(*s, q, index, waitInfo, slot, waitFree, signalReady, passOn && s->passOn);
            submitted = c != Deliverer::Copied::Failed;
            return c;
        });
        if (submitted) waited = true;
        s->images[index].acquired = false;
        // PushFPS Native's own graphics device is gone: nothing is shown any more, and the game is told so.
        const VkResult r = s->engine->unusable() ? VK_ERROR_OUT_OF_DATE_KHR : s->engine->lost() ? VK_ERROR_DEVICE_LOST : windowMatches(*s) ? VK_SUCCESS : VK_SUBOPTIMAL_KHR;
        if (info.pResults) info.pResults[i] = r;
        if (r != VK_SUCCESS && overall != VK_ERROR_DEVICE_LOST) overall = r;
    }
    if (others.empty()) return overall;
    // The other swapchains (not PushFPS Native's) are presented by the driver.
    std::vector<VkSwapchainKHR> swaps;
    std::vector<uint32_t> indices;
    std::vector<VkResult> results(others.size());
    for (uint32_t i : others) {
        swaps.push_back(info.pSwapchains[i]);
        indices.push_back(info.pImageIndices[i]);
    }
    VkPresentInfoKHR rest{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    VkSemaphore passOn = VK_NULL_HANDLE;
    for (uint32_t i = 0; i < info.swapchainCount && !passOn; ++i)
        if (Swapchain* s = ours(info.pSwapchains[i])) passOn = s->passOn;
    if (waited && passOn) { rest.waitSemaphoreCount = 1; rest.pWaitSemaphores = &passOn; }
    else { rest.waitSemaphoreCount = info.waitSemaphoreCount; rest.pWaitSemaphores = info.pWaitSemaphores; }
    rest.swapchainCount = uint32_t(swaps.size());
    rest.pSwapchains = swaps.data();
    rest.pImageIndices = indices.data();
    rest.pResults = results.data();
    VkResult r;
    {
        std::lock_guard<std::mutex> lock(q.lock);
        r = d.QueuePresentKHR(q.handle, &rest);
    }
    for (size_t k = 0; k < others.size(); ++k)
        if (info.pResults) info.pResults[others[k]] = results[k];
    return r != VK_SUCCESS ? r : overall;
}

// --- The functions the game calls ----------------------------------------------------------------

PFN_vkVoidFunction ourDeviceFunction(const char* name, Device* d);
PFN_vkVoidFunction ourInstanceFunction(const char* name);

VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* ci, const VkAllocationCallbacks* alloc, VkInstance* out) {
    auto create = reinterpret_cast<PFN_vkCreateInstance>(proxy::realProc(ix::vkCreateInstance));
    const VkResult r = create(ci, alloc, out);
    if (r != VK_SUCCESS || !out || !*out || !hooks::decide()) return r;
    auto inst = std::make_unique<Instance>();
    inst->handle = *out;
    inst->apiVersion = ci && ci->pApplicationInfo && ci->pApplicationInfo->apiVersion ? ci->pApplicationInfo->apiVersion : VK_API_VERSION_1_0;
    inst->gipa = realGipa();
    auto L = [&](const char* n) { return inst->gipa(*out, n); };
    inst->destroy = reinterpret_cast<PFN_vkDestroyInstance>(L("vkDestroyInstance"));
    inst->props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(L("vkGetPhysicalDeviceProperties"));
    inst->props2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(L(inst->apiVersion >= VK_API_VERSION_1_1 ? "vkGetPhysicalDeviceProperties2" : "vkGetPhysicalDeviceProperties2KHR"));
    inst->memory = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(L("vkGetPhysicalDeviceMemoryProperties"));
    inst->families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(L("vkGetPhysicalDeviceQueueFamilyProperties"));
    inst->extensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(L("vkEnumerateDeviceExtensionProperties"));
    inst->imageFormat2 = reinterpret_cast<PFN_vkGetPhysicalDeviceImageFormatProperties2>(L("vkGetPhysicalDeviceImageFormatProperties2"));
    inst->semaphoreProps = reinterpret_cast<PFN_vkGetPhysicalDeviceExternalSemaphoreProperties>(L("vkGetPhysicalDeviceExternalSemaphoreProperties"));
    inst->createDevice = reinterpret_cast<PFN_vkCreateDevice>(L("vkCreateDevice"));
    inst->createSurface = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(L("vkCreateWin32SurfaceKHR"));
    inst->destroySurface = reinterpret_cast<PFN_vkDestroySurfaceKHR>(L("vkDestroySurfaceKHR"));
    std::lock_guard<std::mutex> lock(g_mutex);
    g_instances.push_back(std::move(inst));
    return r;
}

VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance instance, const VkAllocationCallbacks* alloc) {
    Instance* inst = instanceByHandle(instance);
    if (!inst) { reinterpret_cast<PFN_vkDestroyInstance>(proxy::realProc(ix::vkDestroyInstance))(instance, alloc); return; }
    PFN_vkDestroyInstance destroy = inst->destroy;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_instances.erase(std::remove_if(g_instances.begin(), g_instances.end(), [&](auto& i) { return i->handle == instance; }), g_instances.end());
    }
    destroy(instance, alloc);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateWin32SurfaceKHR(VkInstance instance, const VkWin32SurfaceCreateInfoKHR* ci, const VkAllocationCallbacks* alloc,
                                                     VkSurfaceKHR* out) {
    Instance* inst = instanceByHandle(instance);
    auto create = inst && inst->createSurface ? inst->createSurface : reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(proxy::realProc(ix::vkCreateWin32SurfaceKHR));
    const VkResult r = create(instance, ci, alloc, out);
    if (r == VK_SUCCESS && out && ci) {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_surfaces[*out] = ci->hwnd;
    }
    return r;
}

VKAPI_ATTR void VKAPI_CALL DestroySurfaceKHR(VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks* alloc) {
    Instance* inst = instanceByHandle(instance);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_surfaces.erase(surface);
    }
    auto destroy = inst && inst->destroySurface ? inst->destroySurface : reinterpret_cast<PFN_vkDestroySurfaceKHR>(proxy::realProc(ix::vkDestroySurfaceKHR));
    destroy(instance, surface, alloc);
}

bool hasExtension(const std::vector<VkExtensionProperties>& list, const char* name) {
    for (auto& e : list)
        if (std::strcmp(e.extensionName, name) == 0) return true;
    return false;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* ci, const VkAllocationCallbacks* alloc, VkDevice* out) {
    Instance* inst = instanceOf(physical);
    auto real = inst && inst->createDevice ? inst->createDevice : reinterpret_cast<PFN_vkCreateDevice>(proxy::realProc(ix::vkCreateDevice));
    if (!inst || !ci || !hooks::decide()) return real(physical, ci, alloc, out);
    for (uint32_t i = 0; i < ci->enabledExtensionCount; ++i)
        if (presentationExtension(ci->ppEnabledExtensionNames[i])) {
            PFN_LOG("Vulkan device not handled: it uses %s. The driver's own swapchains are used.", ci->ppEnabledExtensionNames[i]);
            return real(physical, ci, alloc, out);
        }
    VkPhysicalDeviceProperties props{};
    inst->props(physical, &props);
    uint32_t n = 0;
    inst->extensions(physical, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> available(n);
    inst->extensions(physical, nullptr, &n, available.data());
    // Straight into the shared texture needs Vulkan 1.2 (timeline semaphores) and the two Win32 extensions.
    const bool interop = props.apiVersion >= VK_API_VERSION_1_2 && inst->apiVersion >= VK_API_VERSION_1_1 &&
                         hasExtension(available, "VK_KHR_external_memory_win32") && hasExtension(available, "VK_KHR_external_semaphore_win32");
    std::vector<const char*> extensions(ci->ppEnabledExtensionNames, ci->ppEnabledExtensionNames + ci->enabledExtensionCount);
    auto add = [&](const char* e) {
        for (const char* x : extensions)
            if (std::strcmp(x, e) == 0) return;
        extensions.push_back(e);
    };
    VkDeviceCreateInfo copy = *ci;
    VkPhysicalDeviceTimelineSemaphoreFeatures timelineFeature{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES};
    VkPhysicalDeviceVulkan12Features* v12 = nullptr;
    VkPhysicalDeviceTimelineSemaphoreFeatures* tsf = nullptr;
    VkBool32 v12Was = VK_FALSE, tsfWas = VK_FALSE;
    if (interop) {
        add("VK_KHR_external_memory_win32");
        add("VK_KHR_external_semaphore_win32");
        for (auto* p = static_cast<const VkBaseInStructure*>(ci->pNext); p; p = p->pNext) {
            if (p->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) v12 = const_cast<VkPhysicalDeviceVulkan12Features*>(reinterpret_cast<const VkPhysicalDeviceVulkan12Features*>(p));
            if (p->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES) tsf = const_cast<VkPhysicalDeviceTimelineSemaphoreFeatures*>(reinterpret_cast<const VkPhysicalDeviceTimelineSemaphoreFeatures*>(p));
        }
        // Timeline semaphores switched on for the call (the game's own structure, put back after).
        if (v12) { v12Was = v12->timelineSemaphore; v12->timelineSemaphore = VK_TRUE; }
        else if (tsf) { tsfWas = tsf->timelineSemaphore; tsf->timelineSemaphore = VK_TRUE; }
        else { timelineFeature.timelineSemaphore = VK_TRUE; timelineFeature.pNext = const_cast<void*>(ci->pNext); copy.pNext = &timelineFeature; }
        copy.enabledExtensionCount = uint32_t(extensions.size());
        copy.ppEnabledExtensionNames = extensions.data();
    }
    VkResult r = real(physical, &copy, alloc, out);
    if (v12) v12->timelineSemaphore = v12Was;
    if (tsf) tsf->timelineSemaphore = tsfWas;
    bool usedInterop = interop;
    if (r != VK_SUCCESS && interop) {
        usedInterop = false;
        r = real(physical, ci, alloc, out);
    }
    if (r != VK_SUCCESS || !out || !*out) return r;
    auto d = std::make_unique<Device>();
    d->handle = *out;
    d->physical = physical;
    d->instance = inst;
    d->touched = true;
    d->interop = usedInterop;
    d->gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(inst->gipa(inst->handle, "vkGetDeviceProcAddr"));
    if (!d->gdpa) d->gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(proxy::realProc(ix::vkGetDeviceProcAddr));
    loadDeviceFunctions(*d);
    inst->memory(physical, &d->memoryProps);
    if (inst->props2) {
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
        p2.pNext = &id;
        inst->props2(physical, &p2);
        if (id.deviceLUIDValid) { std::memcpy(&d->luid, id.deviceLUID, sizeof d->luid); d->luidValid = true; }
    }
    if (d->interop && (!d->ImportSemaphoreWin32HandleKHR || !d->GetMemoryWin32HandlePropertiesKHR)) d->interop = false;
    PFN_LOG("Vulkan device: %s, Vulkan %u.%u, %s", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
            d->interop ? "frames go straight into the shared texture" : "frames are copied through the processor");
    // The queues the game asked for (it may also never call vkGetDeviceQueue for some).
    for (uint32_t i = 0; i < ci->queueCreateInfoCount; ++i)
        for (uint32_t k = 0; k < ci->pQueueCreateInfos[i].queueCount; ++k) {
            if (ci->pQueueCreateInfos[i].flags) continue;      // protected queues need vkGetDeviceQueue2
            VkQueue q = VK_NULL_HANDLE;
            d->GetDeviceQueue(d->handle, ci->pQueueCreateInfos[i].queueFamilyIndex, k, &q);
            registerQueue(*d, q, ci->pQueueCreateInfos[i].queueFamilyIndex);
        }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_devices.push_back(std::move(d));
    return r;
}

VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice device, const VkAllocationCallbacks* alloc) {
    Device* d = deviceOf(device);
    if (!d) { reinterpret_cast<PFN_vkDestroyDevice>(proxy::realProc(ix::vkDestroyDevice))(device, alloc); return; }
    std::vector<Swapchain*> left;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (Swapchain* s : g_swapchains)
            if (s->device == d) left.push_back(s);
    }
    for (Swapchain* s : left) destroySwapchain(s);
    PFN_vkDestroyDevice destroy = d->DestroyDevice;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (auto& q : d->queues) g_queues.erase(q->handle);
        g_devices.erase(std::remove_if(g_devices.begin(), g_devices.end(), [&](auto& x) { return x.get() == d; }), g_devices.end());
    }
    destroy(device, alloc);
}

VKAPI_ATTR void VKAPI_CALL GetDeviceQueue(VkDevice device, uint32_t family, uint32_t index, VkQueue* out) {
    Device* d = deviceOf(device);
    if (!d) { reinterpret_cast<PFN_vkGetDeviceQueue>(proxy::realProc(ix::vkGetDeviceQueue))(device, family, index, out); return; }
    d->GetDeviceQueue(device, family, index, out);
    registerQueue(*d, *out, family);
}

VKAPI_ATTR void VKAPI_CALL GetDeviceQueue2(VkDevice device, const VkDeviceQueueInfo2* info, VkQueue* out) {
    Device* d = deviceOf(device);
    if (!d || !d->GetDeviceQueue2) { reinterpret_cast<PFN_vkGetDeviceQueue2>(proxy::realProc(ix::vkGetDeviceQueue2))(device, info, out); return; }
    d->GetDeviceQueue2(device, info, out);
    registerQueue(*d, *out, info->queueFamilyIndex);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo* submits, VkFence fence) {
    Queue* q = queueOf(queue);
    if (!q) return reinterpret_cast<PFN_vkQueueSubmit>(proxy::realProc(ix::vkQueueSubmit))(queue, count, submits, fence);
    std::lock_guard<std::mutex> lock(q->lock);
    return q->device->QueueSubmit(queue, count, submits, fence);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit2(VkQueue queue, uint32_t count, const VkSubmitInfo2* submits, VkFence fence) {
    Queue* q = queueOf(queue);
    if (!q) return reinterpret_cast<PFN_vkQueueSubmit2>(proxy::realProc(ix::vkQueueSubmit2))(queue, count, submits, fence);
    std::lock_guard<std::mutex> lock(q->lock);
    return (q->device->QueueSubmit2 ? q->device->QueueSubmit2 : q->device->QueueSubmit2KHR)(queue, count, submits, fence);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueBindSparse(VkQueue queue, uint32_t count, const VkBindSparseInfo* info, VkFence fence) {
    Queue* q = queueOf(queue);
    if (!q) return reinterpret_cast<PFN_vkQueueBindSparse>(proxy::realProc(ix::vkQueueBindSparse))(queue, count, info, fence);
    std::lock_guard<std::mutex> lock(q->lock);
    return q->device->QueueBindSparse(queue, count, info, fence);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueWaitIdle(VkQueue queue) {
    Queue* q = queueOf(queue);
    if (!q) return reinterpret_cast<PFN_vkQueueWaitIdle>(proxy::realProc(ix::vkQueueWaitIdle))(queue);
    std::lock_guard<std::mutex> lock(q->lock);
    return q->device->QueueWaitIdle(queue);
}

VKAPI_ATTR VkResult VKAPI_CALL DeviceWaitIdle(VkDevice device) {
    Device* d = deviceOf(device);
    if (!d) return reinterpret_cast<PFN_vkDeviceWaitIdle>(proxy::realProc(ix::vkDeviceWaitIdle))(device);
    std::vector<std::unique_lock<std::mutex>> locks;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (auto& q : d->queues) locks.emplace_back(q->lock, std::defer_lock);
    }
    for (auto& l : locks) l.lock();
    return d->DeviceWaitIdle(device);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* alloc, VkSwapchainKHR* out) {
    Device* d = deviceOf(device);
    if (!d || !ci || !out) return reinterpret_cast<PFN_vkCreateSwapchainKHR>(proxy::realProc(ix::vkCreateSwapchainKHR))(device, ci, alloc, out);
    std::string why;
    if (Swapchain* s = makeSwapchain(*d, *ci, why)) {
        *out = handleOf(s);
        return VK_SUCCESS;
    }
    PFN_LOG("Vulkan swapchain not handled: %s. The driver's own is made.", why.c_str());
    // An old swapchain of PushFPS Native's cannot be handed to the driver.
    VkSwapchainCreateInfoKHR copy = *ci;
    if (ours(ci->oldSwapchain)) copy.oldSwapchain = VK_NULL_HANDLE;
    return d->CreateSwapchainKHR(device, &copy, alloc, out);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSharedSwapchainsKHR(VkDevice device, uint32_t count, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* alloc,
                                                         VkSwapchainKHR* out) {
    Device* d = deviceOf(device);
    auto real = d && d->CreateSharedSwapchainsKHR ? d->CreateSharedSwapchainsKHR
                                                  : reinterpret_cast<PFN_vkCreateSharedSwapchainsKHR>(proxy::realProc(ix::vkCreateSharedSwapchainsKHR));
    return real(device, count, ci, alloc, out);
}

VKAPI_ATTR void VKAPI_CALL DestroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks* alloc) {
    if (Swapchain* s = ours(swapchain)) { destroySwapchain(s); return; }
    Device* d = deviceOf(device);
    auto real = d ? d->DestroySwapchainKHR : reinterpret_cast<PFN_vkDestroySwapchainKHR>(proxy::realProc(ix::vkDestroySwapchainKHR));
    real(device, swapchain, alloc);
}

VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainImagesKHR(VkDevice device, VkSwapchainKHR swapchain, uint32_t* count, VkImage* images) {
    Swapchain* s = ours(swapchain);
    if (!s) {
        Device* d = deviceOf(device);
        auto real = d ? d->GetSwapchainImagesKHR : reinterpret_cast<PFN_vkGetSwapchainImagesKHR>(proxy::realProc(ix::vkGetSwapchainImagesKHR));
        return real(device, swapchain, count, images);
    }
    const uint32_t n = uint32_t(s->images.size());
    if (!images) { *count = n; return VK_SUCCESS; }
    const uint32_t k = std::min(*count, n);
    for (uint32_t i = 0; i < k; ++i) images[i] = s->images[i].image;
    *count = k;
    return k < n ? VK_INCOMPLETE : VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice device, VkSwapchainKHR swapchain, uint64_t timeout, VkSemaphore semaphore, VkFence fence,
                                                   uint32_t* index) {
    if (Swapchain* s = ours(swapchain)) return acquire(*s, timeout, semaphore, fence, index);
    Device* d = deviceOf(device);
    auto real = d ? d->AcquireNextImageKHR : reinterpret_cast<PFN_vkAcquireNextImageKHR>(proxy::realProc(ix::vkAcquireNextImageKHR));
    return real(device, swapchain, timeout, semaphore, fence, index);
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice device, const VkAcquireNextImageInfoKHR* info, uint32_t* index) {
    if (Swapchain* s = info ? ours(info->swapchain) : nullptr) return acquire(*s, info->timeout, info->semaphore, info->fence, index);
    Device* d = deviceOf(device);
    auto real = d ? d->AcquireNextImage2KHR : reinterpret_cast<PFN_vkAcquireNextImage2KHR>(proxy::realProc(ix::vkAcquireNextImage2KHR));
    return real(device, info, index);
}

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) {
    Queue* q = queueOf(queue);
    bool any = false;
    for (uint32_t i = 0; info && i < info->swapchainCount; ++i) any = any || ours(info->pSwapchains[i]);
    if (!q || !any) {
        if (q) {
            std::lock_guard<std::mutex> lock(q->lock);
            return q->device->QueuePresentKHR(queue, info);
        }
        return reinterpret_cast<PFN_vkQueuePresentKHR>(proxy::realProc(ix::vkQueuePresentKHR))(queue, info);
    }
    return present(*q, *info);
}

VKAPI_ATTR VkResult VKAPI_CALL GetSwapchainStatusKHR(VkDevice device, VkSwapchainKHR swapchain) {
    if (Swapchain* s = ours(swapchain)) return windowMatches(*s) ? VK_SUCCESS : VK_SUBOPTIMAL_KHR;
    Device* d = deviceOf(device);
    return d && d->GetSwapchainStatusKHR ? d->GetSwapchainStatusKHR(device, swapchain) : VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL WaitForPresentKHR(VkDevice device, VkSwapchainKHR swapchain, uint64_t id, uint64_t timeout) {
    if (ours(swapchain)) return VK_SUCCESS;     // handed to PushFPS Native's swapchain as soon as presented
    Device* d = deviceOf(device);
    return d && d->WaitForPresentKHR ? d->WaitForPresentKHR(device, swapchain, id, timeout) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR VkResult VKAPI_CALL ReleaseSwapchainImagesEXT(VkDevice device, const VkReleaseSwapchainImagesInfoEXT* info) {
    if (Swapchain* s = info ? ours(info->swapchain) : nullptr) {
        for (uint32_t i = 0; i < info->imageIndexCount; ++i)
            if (info->pImageIndices[i] < s->images.size()) s->images[info->pImageIndices[i]].acquired = false;
        return VK_SUCCESS;
    }
    Device* d = deviceOf(device);
    return d && d->ReleaseSwapchainImagesEXT ? d->ReleaseSwapchainImagesEXT(device, info) : VK_ERROR_EXTENSION_NOT_PRESENT;
}

VKAPI_ATTR void VKAPI_CALL SetHdrMetadataEXT(VkDevice device, uint32_t count, const VkSwapchainKHR* swapchains, const VkHdrMetadataEXT* metadata) {
    Device* d = deviceOf(device);
    std::vector<VkSwapchainKHR> real;
    std::vector<VkHdrMetadataEXT> realMeta;
    for (uint32_t i = 0; i < count; ++i) {
        if (Swapchain* s = ours(swapchains[i])) {
            DXGI_HDR_METADATA_HDR10 m{};
            m.RedPrimary[0] = UINT16(metadata[i].displayPrimaryRed.x * 50000.0f);
            m.RedPrimary[1] = UINT16(metadata[i].displayPrimaryRed.y * 50000.0f);
            m.GreenPrimary[0] = UINT16(metadata[i].displayPrimaryGreen.x * 50000.0f);
            m.GreenPrimary[1] = UINT16(metadata[i].displayPrimaryGreen.y * 50000.0f);
            m.BluePrimary[0] = UINT16(metadata[i].displayPrimaryBlue.x * 50000.0f);
            m.BluePrimary[1] = UINT16(metadata[i].displayPrimaryBlue.y * 50000.0f);
            m.WhitePoint[0] = UINT16(metadata[i].whitePoint.x * 50000.0f);
            m.WhitePoint[1] = UINT16(metadata[i].whitePoint.y * 50000.0f);
            m.MaxMasteringLuminance = UINT(metadata[i].maxLuminance);
            m.MinMasteringLuminance = UINT(metadata[i].minLuminance * 10000.0f);
            m.MaxContentLightLevel = UINT16(metadata[i].maxContentLightLevel);
            m.MaxFrameAverageLightLevel = UINT16(metadata[i].maxFrameAverageLightLevel);
            s->engine->setHdrMetadata(DXGI_HDR_METADATA_TYPE_HDR10, sizeof m, &m);
        } else {
            real.push_back(swapchains[i]);
            realMeta.push_back(metadata[i]);
        }
    }
    if (!real.empty() && d && d->SetHdrMetadataEXT) d->SetHdrMetadataEXT(device, uint32_t(real.size()), real.data(), realMeta.data());
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char* name) {
    Device* d = deviceOf(device);
    if (d && name)
        if (PFN_vkVoidFunction f = ourDeviceFunction(name, d)) return f;
    if (d) return d->gdpa(device, name);
    return reinterpret_cast<PFN_vkGetDeviceProcAddr>(proxy::realProc(ix::vkGetDeviceProcAddr))(device, name);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char* name) {
    PFN_vkVoidFunction real = realGipa()(instance, name);
    if (!name || !real) return real;
    if (PFN_vkVoidFunction f = ourInstanceFunction(name)) return f;
    // Device functions asked of an instance: the loader's trampolines, which PushFPS Native's own
    // versions stand in for (they find the device themselves).
    if (PFN_vkVoidFunction f = ourDeviceFunction(name, nullptr)) return f;
    return real;
}

PFN_vkVoidFunction ourInstanceFunction(const char* name) {
#define F(n) if (std::strcmp(name, "vk" #n) == 0) return reinterpret_cast<PFN_vkVoidFunction>(&n)
    F(CreateInstance); F(DestroyInstance); F(CreateDevice); F(CreateWin32SurfaceKHR); F(DestroySurfaceKHR); F(GetInstanceProcAddr); F(GetDeviceProcAddr);
#undef F
    return nullptr;
}

PFN_vkVoidFunction ourDeviceFunction(const char* name, Device* d) {
    if (std::strncmp(name, "vk", 2) != 0) return nullptr;
#define F(n) if (std::strcmp(name, "vk" #n) == 0) return reinterpret_cast<PFN_vkVoidFunction>(&n)
    F(GetDeviceProcAddr); F(DestroyDevice); F(GetDeviceQueue); F(GetDeviceQueue2); F(QueueSubmit); F(QueueBindSparse); F(QueueWaitIdle);
    F(DeviceWaitIdle); F(CreateSwapchainKHR); F(DestroySwapchainKHR); F(GetSwapchainImagesKHR); F(AcquireNextImageKHR); F(QueuePresentKHR);
    F(CreateSharedSwapchainsKHR);
    if (std::strcmp(name, "vkQueueSubmit2") == 0 || std::strcmp(name, "vkQueueSubmit2KHR") == 0) {
        if (d && !d->QueueSubmit2 && !d->QueueSubmit2KHR) return nullptr;
        return reinterpret_cast<PFN_vkVoidFunction>(&QueueSubmit2);
    }
    // Only offered where the device itself offers them.
    if (!d || d->AcquireNextImage2KHR) F(AcquireNextImage2KHR);
    if (!d || d->GetSwapchainStatusKHR) F(GetSwapchainStatusKHR);
    if (!d || d->WaitForPresentKHR) F(WaitForPresentKHR);
    if (!d || d->ReleaseSwapchainImagesEXT) {
        if (std::strcmp(name, "vkReleaseSwapchainImagesEXT") == 0 || std::strcmp(name, "vkReleaseSwapchainImagesKHR") == 0)
            return reinterpret_cast<PFN_vkVoidFunction>(&ReleaseSwapchainImagesEXT);
    }
    if (!d || d->SetHdrMetadataEXT) F(SetHdrMetadataEXT);
#undef F
    return nullptr;
}

}  // namespace
}  // namespace pfn::vk

// The exports: the same as the functions handed out by vkGetInstanceProcAddr / vkGetDeviceProcAddr.
extern "C" {
using namespace pfn::vk;
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL pfn_vkGetInstanceProcAddr(VkInstance i, const char* n) { return GetInstanceProcAddr(i, n); }
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL pfn_vkGetDeviceProcAddr(VkDevice d, const char* n) { return GetDeviceProcAddr(d, n); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkCreateInstance(const VkInstanceCreateInfo* c, const VkAllocationCallbacks* a, VkInstance* o) { return CreateInstance(c, a, o); }
VKAPI_ATTR void VKAPI_CALL pfn_vkDestroyInstance(VkInstance i, const VkAllocationCallbacks* a) { DestroyInstance(i, a); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkEnumeratePhysicalDevices(VkInstance i, uint32_t* c, VkPhysicalDevice* d) {
    return reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(pfn::proxy::realProc(pfn::proxy::index::vkEnumeratePhysicalDevices))(i, c, d);
}
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkCreateDevice(VkPhysicalDevice p, const VkDeviceCreateInfo* c, const VkAllocationCallbacks* a, VkDevice* o) { return CreateDevice(p, c, a, o); }
VKAPI_ATTR void VKAPI_CALL pfn_vkDestroyDevice(VkDevice d, const VkAllocationCallbacks* a) { DestroyDevice(d, a); }
VKAPI_ATTR void VKAPI_CALL pfn_vkGetDeviceQueue(VkDevice d, uint32_t f, uint32_t i, VkQueue* q) { GetDeviceQueue(d, f, i, q); }
VKAPI_ATTR void VKAPI_CALL pfn_vkGetDeviceQueue2(VkDevice d, const VkDeviceQueueInfo2* i, VkQueue* q) { GetDeviceQueue2(d, i, q); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkQueueSubmit(VkQueue q, uint32_t c, const VkSubmitInfo* s, VkFence f) { return QueueSubmit(q, c, s, f); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkQueueSubmit2(VkQueue q, uint32_t c, const VkSubmitInfo2* s, VkFence f) { return QueueSubmit2(q, c, s, f); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkQueueBindSparse(VkQueue q, uint32_t c, const VkBindSparseInfo* b, VkFence f) { return QueueBindSparse(q, c, b, f); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkQueueWaitIdle(VkQueue q) { return QueueWaitIdle(q); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkDeviceWaitIdle(VkDevice d) { return DeviceWaitIdle(d); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkCreateWin32SurfaceKHR(VkInstance i, const VkWin32SurfaceCreateInfoKHR* c, const VkAllocationCallbacks* a, VkSurfaceKHR* s) {
    return CreateWin32SurfaceKHR(i, c, a, s);
}
VKAPI_ATTR void VKAPI_CALL pfn_vkDestroySurfaceKHR(VkInstance i, VkSurfaceKHR s, const VkAllocationCallbacks* a) { DestroySurfaceKHR(i, s, a); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkCreateSwapchainKHR(VkDevice d, const VkSwapchainCreateInfoKHR* c, const VkAllocationCallbacks* a, VkSwapchainKHR* s) {
    return CreateSwapchainKHR(d, c, a, s);
}
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkCreateSharedSwapchainsKHR(VkDevice d, uint32_t n, const VkSwapchainCreateInfoKHR* c, const VkAllocationCallbacks* a,
                                                              VkSwapchainKHR* s) {
    return CreateSharedSwapchainsKHR(d, n, c, a, s);
}
VKAPI_ATTR void VKAPI_CALL pfn_vkDestroySwapchainKHR(VkDevice d, VkSwapchainKHR s, const VkAllocationCallbacks* a) { DestroySwapchainKHR(d, s, a); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkGetSwapchainImagesKHR(VkDevice d, VkSwapchainKHR s, uint32_t* c, VkImage* i) { return GetSwapchainImagesKHR(d, s, c, i); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkAcquireNextImageKHR(VkDevice d, VkSwapchainKHR s, uint64_t t, VkSemaphore m, VkFence f, uint32_t* i) {
    return AcquireNextImageKHR(d, s, t, m, f, i);
}
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkAcquireNextImage2KHR(VkDevice d, const VkAcquireNextImageInfoKHR* a, uint32_t* i) { return AcquireNextImage2KHR(d, a, i); }
VKAPI_ATTR VkResult VKAPI_CALL pfn_vkQueuePresentKHR(VkQueue q, const VkPresentInfoKHR* p) { return QueuePresentKHR(q, p); }
}  // extern "C"
