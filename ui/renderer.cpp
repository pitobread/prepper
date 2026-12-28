#include "renderer.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include "imgui_impl_sdl3.h"
#include <vector>
#include <cstdio>

static void check_vk(VkResult r)
{
    if (r < 0) fprintf(stderr, "[vulkan] error %d\n", (int)r);
}

bool gui_renderer_create(GuiRenderer *r, SDL_Window *win, const char *title)
{
    r->window = win;
    SDL_SetWindowTitle(win, title);

    /* Instance with SDL's surface extensions. */
    uint32_t count = 0;
    const char *const *exts = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!exts || count == 0) {
        fprintf(stderr, "[vulkan] no instance extensions\n");
        return false;
    }
    VkInstanceCreateInfo ici = {};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.enabledExtensionCount = count;
    ici.ppEnabledExtensionNames = exts;
    VkApplicationInfo ai = {};
    ai.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    ai.apiVersion = VK_API_VERSION_1_3;
    ici.pApplicationInfo = &ai;
    if (vkCreateInstance(&ici, nullptr, &r->instance) != VK_SUCCESS) return false;

    if (!SDL_Vulkan_CreateSurface(win, r->instance, nullptr, &r->surface_vk)) {
        fprintf(stderr, "[vulkan] no surface\n");
        return false;
    }

    r->phys = ImGui_ImplVulkanH_SelectPhysicalDevice(r->instance);
    if (r->phys == VK_NULL_HANDLE) return false;
    r->queue_family = ImGui_ImplVulkanH_SelectQueueFamilyIndex(r->phys);

    const char *dev_ext = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    float priority = 0.0f;
    VkDeviceQueueCreateInfo qci = {};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = r->queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci = {};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = &dev_ext;
    if (vkCreateDevice(r->phys, &dci, nullptr, &r->device) != VK_SUCCESS) return false;
    vkGetDeviceQueue(r->device, r->queue_family, 0, &r->queue);
    if (r->queue == VK_NULL_HANDLE) {
        fprintf(stderr, "[vulkan] no queue for family %u\n", r->queue_family);
        return false;
    }

    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    if (w <= 0) w = 1280;
    if (h <= 0) h = 800;

    /* Swapchain + render pass + pipeline + frames via the vendored helpers. */
    static const VkFormat k_formats[] = {
        VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM,
        VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM,
    };
    static const VkPresentModeKHR k_modes[] = {
        VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR,
        VK_PRESENT_MODE_FIFO_KHR,
    };
    r->wd.Surface = r->surface_vk;
    r->wd.SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(
        r->phys, r->surface_vk, k_formats,
        (int)(sizeof(k_formats) / sizeof(k_formats[0])),
        VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
    r->wd.PresentMode = ImGui_ImplVulkanH_SelectPresentMode(
        r->phys, r->surface_vk, k_modes,
        (int)(sizeof(k_modes) / sizeof(k_modes[0])));
    r->wd.AttachmentDesc.format = r->wd.SurfaceFormat.format;
    r->wd.AttachmentDesc.samples = VK_SAMPLE_COUNT_1_BIT;
    r->wd.AttachmentDesc.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    r->wd.AttachmentDesc.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    r->wd.AttachmentDesc.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    r->wd.AttachmentDesc.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    r->wd.AttachmentDesc.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    r->wd.AttachmentDesc.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    r->wd.ClearValue.color.float32[0] = 0.07f;
    r->wd.ClearValue.color.float32[1] = 0.07f;
    r->wd.ClearValue.color.float32[2] = 0.07f;
    r->wd.ClearValue.color.float32[3] = 1.0f;

    ImGui_ImplVulkanH_CreateOrResizeWindow(r->instance, r->phys, r->device,
                                           &r->wd, r->queue_family, nullptr,
                                           w, h, 2,
                                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);

    ImGui_ImplVulkan_InitInfo ii = {};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = r->instance;
    ii.PhysicalDevice = r->phys;
    ii.Device = r->device;
    ii.QueueFamily = r->queue_family;
    ii.Queue = r->queue;
    ii.DescriptorPoolSize = 1000;
    ii.MinImageCount = 2;
    ii.ImageCount = r->wd.ImageCount;
    ii.PipelineInfoMain.RenderPass = r->wd.RenderPass;
    ii.PipelineInfoMain.Subpass = 0;
    ii.CheckVkResultFn = check_vk;
    if (!ImGui_ImplVulkan_Init(&ii)) return false;

    r->ok = true;
    return true;
}

void gui_renderer_destroy(GuiRenderer *r)
{
    if (!r->ok) return;
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplVulkanH_DestroyWindow(r->instance, r->device, &r->wd, nullptr);
    if (r->device) vkDestroyDevice(r->device, nullptr);
    if (r->surface_vk) vkDestroySurfaceKHR(r->instance, r->surface_vk, nullptr);
    if (r->instance) vkDestroyInstance(r->instance, nullptr);
    r->ok = false;
}

bool gui_renderer_begin(GuiRenderer *r)
{
    ImGui_ImplVulkanH_Frame &f = r->wd.Frames[r->wd.FrameIndex];
    /* Wait for the previous frame using this slot. */
    vkWaitForFences(r->device, 1, &f.Fence, VK_TRUE, UINT64_MAX);
    vkResetFences(r->device, 1, &f.Fence);

    uint32_t image_index = 0;
    ImGui_ImplVulkanH_FrameSemaphores &sem =
        r->wd.FrameSemaphores[r->wd.SemaphoreIndex];
    VkResult res = vkAcquireNextImageKHR(r->device, r->wd.Swapchain, UINT64_MAX,
                                         sem.ImageAcquiredSemaphore, VK_NULL_HANDLE,
                                         &image_index);
    if (res == VK_ERROR_OUT_OF_DATE_KHR) return false;

    vkResetCommandBuffer(f.CommandBuffer, 0);
    VkCommandBufferBeginInfo bi = {};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.CommandBuffer, &bi);

    VkClearValue clear = r->wd.ClearValue;
    VkRenderPassBeginInfo rpi = {};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpi.renderPass = r->wd.RenderPass;
    rpi.framebuffer = f.Framebuffer;
    rpi.renderArea.extent = { (uint32_t)r->wd.Width, (uint32_t)r->wd.Height };
    rpi.clearValueCount = 1;
    rpi.pClearValues = &clear;
    vkCmdBeginRenderPass(f.CommandBuffer, &rpi, VK_SUBPASS_CONTENTS_INLINE);

    ImGui_ImplSDL3_NewFrame();
    ImGui_ImplVulkan_NewFrame();
    ImGui::NewFrame();
    return true;
}

void gui_renderer_end(GuiRenderer *r)
{
    ImGui_ImplVulkanH_Frame &f = r->wd.Frames[r->wd.FrameIndex];
    ImGui_ImplVulkanH_FrameSemaphores &sem =
        r->wd.FrameSemaphores[r->wd.SemaphoreIndex];

    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), f.CommandBuffer,
                                    r->wd.Pipeline);
    vkCmdEndRenderPass(f.CommandBuffer);
    vkEndCommandBuffer(f.CommandBuffer);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si = {};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &sem.ImageAcquiredSemaphore;
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f.CommandBuffer;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &sem.RenderCompleteSemaphore;
    vkQueueSubmit(r->queue, 1, &si, f.Fence);

    VkPresentInfoKHR pi = {};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &sem.RenderCompleteSemaphore;
    pi.swapchainCount = 1;
    pi.pSwapchains = &r->wd.Swapchain;
    pi.pImageIndices = &r->wd.FrameIndex;
    vkQueuePresentKHR(r->queue, &pi);

    r->wd.FrameIndex = (r->wd.FrameIndex + 1) % r->wd.ImageCount;
    r->wd.SemaphoreIndex = (r->wd.SemaphoreIndex + 1) % r->wd.SemaphoreCount;
}

void gui_renderer_size(const GuiRenderer *r, int *w, int *h)
{
    if (w) *w = r->wd.Width;
    if (h) *h = r->wd.Height;
}

float gui_renderer_scale(const GuiRenderer *r)
{
    return r->window ? SDL_GetWindowPixelDensity(r->window) : 1.0f;
}