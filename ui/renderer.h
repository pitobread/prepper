/* Minimal SDL3 + Vulkan renderer for prepper-gui, mirroring cyanbox's stack
 * (SDL3 window, Vulkan swapchain, ImGui via imgui_impl_vulkan). Built on the
 * vendored ImGui_ImplVulkanH_* helpers so it stays small; the GUI owns its
 * renderer and never links cyanbox's gpu module, folding in later by
 * swapping this for cyanbox's CBWindow. */
#ifndef PREPPER_GUI_RENDERER_H
#define PREPPER_GUI_RENDERER_H

#include <vulkan/vulkan.h>
#include "imgui.h"
#include "imgui_impl_vulkan.h"
struct SDL_Window;
struct SDL_Surface;

struct GuiRenderer {
    SDL_Window *window = nullptr;
    SDL_Surface *surface = nullptr;
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface_vk = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    ImGui_ImplVulkanH_Window wd;   /* swapchain, render pass, pipeline, frames */
    bool ok = false;
};

bool gui_renderer_create(GuiRenderer *r, SDL_Window *win, const char *title);
void gui_renderer_destroy(GuiRenderer *r);
bool gui_renderer_begin(GuiRenderer *r);
void gui_renderer_end(GuiRenderer *r);
void gui_renderer_size(const GuiRenderer *r, int *w, int *h);
float gui_renderer_scale(const GuiRenderer *r);

#endif /* PREPPER_GUI_RENDERER_H */