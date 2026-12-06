// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// A small Vulkan "game" for the integration test: Scene.h's frames are copied from a buffer into the
// swapchain image it acquired, and presented. It loads vulkan-1.dll by name, as a game does (PushFPS
// Native's file beside it, or the system's loader).
#define VK_USE_PLATFORM_WIN32_KHR
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>

#include "TestCommon.h"

#define VKF(name) PFN_vk##name name = nullptr
struct Vk {
    VKF(GetInstanceProcAddr); VKF(CreateInstance); VKF(EnumeratePhysicalDevices); VKF(GetPhysicalDeviceQueueFamilyProperties);
    VKF(GetPhysicalDeviceMemoryProperties); VKF(CreateDevice); VKF(GetDeviceQueue); VKF(CreateWin32SurfaceKHR); VKF(GetPhysicalDeviceSurfaceSupportKHR);
    VKF(GetPhysicalDeviceSurfaceCapabilitiesKHR); VKF(CreateSwapchainKHR); VKF(GetSwapchainImagesKHR); VKF(AcquireNextImageKHR); VKF(QueuePresentKHR);
    VKF(CreateBuffer); VKF(GetBufferMemoryRequirements); VKF(AllocateMemory); VKF(BindBufferMemory); VKF(MapMemory); VKF(CreateCommandPool);
    VKF(AllocateCommandBuffers); VKF(BeginCommandBuffer); VKF(EndCommandBuffer); VKF(CmdPipelineBarrier); VKF(CmdCopyBufferToImage);
    VKF(QueueSubmit); VKF(QueueWaitIdle); VKF(CreateSemaphore); VKF(DeviceWaitIdle); VKF(DestroySwapchainKHR); VKF(DestroyDevice); VKF(DestroyInstance);
    VKF(DestroySurfaceKHR); VKF(ResetCommandBuffer);
};

static int vkFail(const char* what, VkResult r) { return testgame::fail(what, long(r)); }

int main(int argc, char** argv) {
    testgame::Args a = testgame::parse(argc, argv);
    a.bgra = true;
    HWND hwnd = testgame::window(a, L"PushFPS Native test game (Vulkan)");
    HMODULE lib = LoadLibraryW(L"vulkan-1.dll");
    if (!lib) return testgame::fail("vulkan-1.dll", long(GetLastError()));
    Vk v;
    v.GetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(lib, "vkGetInstanceProcAddr"));
    v.CreateInstance = reinterpret_cast<PFN_vkCreateInstance>(v.GetInstanceProcAddr(nullptr, "vkCreateInstance"));
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = VK_API_VERSION_1_1;
    const char* exts[] = {"VK_KHR_surface", "VK_KHR_win32_surface"};
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 2;
    ici.ppEnabledExtensionNames = exts;
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = v.CreateInstance(&ici, nullptr, &inst);
    if (r != VK_SUCCESS) return vkFail("vkCreateInstance", r);
#define LI(n) v.n = reinterpret_cast<PFN_vk##n>(v.GetInstanceProcAddr(inst, "vk" #n))
    LI(EnumeratePhysicalDevices); LI(GetPhysicalDeviceQueueFamilyProperties); LI(GetPhysicalDeviceMemoryProperties); LI(CreateDevice); LI(GetDeviceQueue);
    LI(CreateWin32SurfaceKHR); LI(GetPhysicalDeviceSurfaceSupportKHR); LI(GetPhysicalDeviceSurfaceCapabilitiesKHR); LI(CreateSwapchainKHR);
    LI(GetSwapchainImagesKHR); LI(AcquireNextImageKHR); LI(QueuePresentKHR); LI(CreateBuffer); LI(GetBufferMemoryRequirements); LI(AllocateMemory);
    LI(BindBufferMemory); LI(MapMemory); LI(CreateCommandPool); LI(AllocateCommandBuffers); LI(BeginCommandBuffer); LI(EndCommandBuffer);
    LI(CmdPipelineBarrier); LI(CmdCopyBufferToImage); LI(QueueSubmit); LI(QueueWaitIdle); LI(CreateSemaphore); LI(DeviceWaitIdle);
    LI(DestroySwapchainKHR); LI(DestroyDevice); LI(DestroyInstance); LI(DestroySurfaceKHR); LI(ResetCommandBuffer);
#undef LI
    VkWin32SurfaceCreateInfoKHR sci{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    sci.hinstance = GetModuleHandleW(nullptr);
    sci.hwnd = hwnd;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    if ((r = v.CreateWin32SurfaceKHR(inst, &sci, nullptr, &surface)) != VK_SUCCESS) return vkFail("vkCreateWin32SurfaceKHR", r);
    uint32_t n = 0;
    v.EnumeratePhysicalDevices(inst, &n, nullptr);
    if (!n) return testgame::fail("no Vulkan device", 0);
    std::vector<VkPhysicalDevice> gpus(n);
    v.EnumeratePhysicalDevices(inst, &n, gpus.data());
    VkPhysicalDevice gpu = gpus[0];
    uint32_t fc = 0;
    v.GetPhysicalDeviceQueueFamilyProperties(gpu, &fc, nullptr);
    std::vector<VkQueueFamilyProperties> fams(fc);
    v.GetPhysicalDeviceQueueFamilyProperties(gpu, &fc, fams.data());
    uint32_t family = ~0u;
    for (uint32_t i = 0; i < fc; ++i) {
        VkBool32 present = VK_FALSE;
        v.GetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &present);
        if ((fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) { family = i; break; }
    }
    if (family == ~0u) return testgame::fail("no queue that presents", 0);
    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;
    const char* dexts[] = {"VK_KHR_swapchain"};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dexts;
    VkDevice dev = VK_NULL_HANDLE;
    if ((r = v.CreateDevice(gpu, &dci, nullptr, &dev)) != VK_SUCCESS) return vkFail("vkCreateDevice", r);
    VkQueue queue = VK_NULL_HANDLE;
    v.GetDeviceQueue(dev, family, 0, &queue);
    VkSurfaceCapabilitiesKHR caps{};
    v.GetPhysicalDeviceSurfaceCapabilitiesKHR(gpu, surface, &caps);
    VkSwapchainCreateInfoKHR swci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    swci.surface = surface;
    swci.minImageCount = std::max(caps.minImageCount, 2u);
    swci.imageFormat = VK_FORMAT_B8G8R8A8_UNORM;
    swci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    swci.imageExtent = {uint32_t(a.width), uint32_t(a.height)};
    swci.imageArrayLayers = 1;
    swci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    swci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    swci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    swci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    swci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    swci.clipped = VK_TRUE;
    VkSwapchainKHR swap = VK_NULL_HANDLE;
    if ((r = v.CreateSwapchainKHR(dev, &swci, nullptr, &swap)) != VK_SUCCESS) return vkFail("vkCreateSwapchainKHR", r);
    uint32_t ic = 0;
    v.GetSwapchainImagesKHR(dev, swap, &ic, nullptr);
    std::vector<VkImage> images(ic);
    v.GetSwapchainImagesKHR(dev, swap, &ic, images.data());
    const VkDeviceSize bytes = VkDeviceSize(a.width) * a.height * 4;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = bytes;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    VkBuffer buffer = VK_NULL_HANDLE;
    v.CreateBuffer(dev, &bci, nullptr, &buffer);
    VkMemoryRequirements req{};
    v.GetBufferMemoryRequirements(dev, buffer, &req);
    VkPhysicalDeviceMemoryProperties mp{};
    v.GetPhysicalDeviceMemoryProperties(gpu, &mp);
    uint32_t type = ~0u;
    for (uint32_t i = 0; i < mp.memoryTypeCount && type == ~0u; ++i)
        if ((req.memoryTypeBits & (1u << i)) &&
            (mp.memoryTypes[i].propertyFlags & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
            type = i;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = type;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    if (type == ~0u || v.AllocateMemory(dev, &mai, nullptr, &memory) != VK_SUCCESS) return testgame::fail("staging memory", 0);
    v.BindBufferMemory(dev, buffer, memory, 0);
    void* mapped = nullptr;
    v.MapMemory(dev, memory, 0, bytes, 0, &mapped);
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = family;
    VkCommandPool pool = VK_NULL_HANDLE;
    v.CreateCommandPool(dev, &pci, nullptr, &pool);
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = pool;
    cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    v.AllocateCommandBuffers(dev, &cai, &cmd);
    VkSemaphoreCreateInfo semci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore acquired = VK_NULL_HANDLE, drawn = VK_NULL_HANDLE;
    v.CreateSemaphore(dev, &semci, nullptr, &acquired);
    v.CreateSemaphore(dev, &semci, nullptr, &drawn);
    for (int k = 0; k < a.frames; ++k) {
        testgame::pump();
        uint32_t index = 0;
        r = v.AcquireNextImageKHR(dev, swap, UINT64_MAX, acquired, VK_NULL_HANDLE, &index);
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return vkFail("vkAcquireNextImageKHR", r);
        const std::vector<unsigned char> px = testgame::frame(a, k);
        std::memcpy(mapped, px.data(), px.size());
        v.ResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        v.BeginCommandBuffer(cmd, &cbi);
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = images[index];
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        v.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {uint32_t(a.width), uint32_t(a.height), 1};
        v.CmdCopyBufferToImage(cmd, buffer, images[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = 0;
        v.CmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        v.EndCommandBuffer(cmd);
        const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &acquired;
        si.pWaitDstStageMask = &stage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &drawn;
        if ((r = v.QueueSubmit(queue, 1, &si, VK_NULL_HANDLE)) != VK_SUCCESS) return vkFail("vkQueueSubmit", r);
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &drawn;
        pi.swapchainCount = 1;
        pi.pSwapchains = &swap;
        pi.pImageIndices = &index;
        r = v.QueuePresentKHR(queue, &pi);
        if (a.expectLost && r == VK_ERROR_DEVICE_LOST) return testgame::toldLost(k, long(r));
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) return vkFail("vkQueuePresentKHR", r);
        v.QueueWaitIdle(queue);          // the staging buffer is written again next frame
    }
    v.DeviceWaitIdle(dev);
    v.DestroySwapchainKHR(dev, swap, nullptr);
    v.DestroyDevice(dev, nullptr);
    v.DestroySurfaceKHR(inst, surface, nullptr);
    v.DestroyInstance(inst, nullptr);
    if (a.expectLost) return testgame::neverTold();
    std::printf("OK %d frames shown\n", a.frames);
    return 0;
}
