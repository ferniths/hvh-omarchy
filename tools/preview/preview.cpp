// preview.cpp — standalone SDL3+Vulkan window that renders the real HvH
// menu (menu.cpp + style.cpp) so you can see it without the game.
//
// Links the actual menu translation units (internal/src/menu/menu.cpp and
// style.cpp) + the imgui SDL3/Vulkan backends, and provides stub
// implementations of the external symbols the menu depends on (see
// preview_stub.cpp):
//   settings(), read_bridge(), antiaim::last_{real,fake}_yaw(),
//   config::{dir,save,load,list}
//
// The fake bridge animates (climbing tick, three named enemies, drifting
// AA yaws) so the Resolver list and the live AA visualizer show real
// motion. Press INSERT to toggle the menu (default bind).
//
// The SDL3 window owns the VkSurfaceKHR; we own the swapchain + per-image
// render targets (framebuffers, fences, semaphores, command pools) built
// on it — the same per-image model vulkan_present.cpp uses, minus the
// funchook/game plumbing. This is a build-only tool target
// (`menu-preview` in CMakeLists.txt); it has zero dependency on the game,
// the shm bridge file, or the hooks.

#include "menu.hpp"
#include "core/settings.hpp"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_vulkan.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstring>
#include <vector>

namespace {

constexpr uint32_t MAX_FRAMES = 8;

// ---- global state ---------------------------------------------------------

VkInstance       g_inst{};
VkPhysicalDevice g_phys{};
VkDevice         g_dev{};
VkQueue          g_que{};
uint32_t         g_qfam = 0;

VkSurfaceKHR      g_surf{};
VkSwapchainKHR    g_sc{};

VkRenderPass      g_rp{};
VkDescriptorPool  g_pool{};
VkPipelineCache   g_cache{};

// Per-image render targets (imgui_impl_vulkan.h helpers, same as the
// internal's vulkan_present.cpp).
ImGui_ImplVulkanH_Frame      g_frames[MAX_FRAMES]{};
ImGui_ImplVulkanH_FrameSemaphores g_sems[MAX_FRAMES]{};
uint32_t                     g_extent_w = 0, g_extent_h = 0;
bool                         g_imgui_up = false;
uint32_t                     g_acq_warn = 0;

// ---- per-image render targets --------------------------------------------

void cleanup_frames() {
    for (uint32_t i = 0; i < MAX_FRAMES; ++i) {
        auto& f = g_frames[i];
        auto& s = g_sems[i];
        if (f.Fence) vkDestroyFence(g_dev, f.Fence, nullptr);
        if (f.CommandBuffer)
            vkFreeCommandBuffers(g_dev, f.CommandPool, 1, &f.CommandBuffer);
        if (f.CommandPool) vkDestroyCommandPool(g_dev, f.CommandPool, nullptr);
        if (f.BackbufferView)
            vkDestroyImageView(g_dev, f.BackbufferView, nullptr);
        if (f.Framebuffer)
            vkDestroyFramebuffer(g_dev, f.Framebuffer, nullptr);
        if (s.ImageAcquiredSemaphore)
            vkDestroySemaphore(g_dev, s.ImageAcquiredSemaphore, nullptr);
        if (s.RenderCompleteSemaphore)
            vkDestroySemaphore(g_dev, s.RenderCompleteSemaphore, nullptr);
        std::memset(&f, 0, sizeof(f));
        std::memset(&s, 0, sizeof(s));
    }
    if (g_rp) { vkDestroyRenderPass(g_dev, g_rp, nullptr); g_rp = VK_NULL_HANDLE; }
}

bool create_swapchain(uint32_t w, uint32_t h) {
    cleanup_frames();
    if (g_sc) { vkDestroySwapchainKHR(g_dev, g_sc, nullptr); g_sc = VK_NULL_HANDLE; }

    VkSurfaceFormatKHR fmt{};
    fmt.format = VK_FORMAT_B8G8R8A8_SRGB;
    fmt.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;

    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(g_phys, g_surf, &caps);

    uint32_t nimgs = caps.minImageCount + 1;
    if (nimgs < 2) nimgs = 2;
    if (nimgs > MAX_FRAMES) nimgs = MAX_FRAMES;

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = g_surf;
    sci.minImageCount = nimgs;
    sci.imageFormat = fmt.format;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;
    sci.imageExtent = { w, h };
    if (vkCreateSwapchainKHR(g_dev, &sci, nullptr, &g_sc) != VK_SUCCESS) {
        std::fprintf(stderr, "vkCreateSwapchainKHR failed\n");
        return false;
    }

    uint32_t count = 0;
    vkGetSwapchainImagesKHR(g_dev, g_sc, &count, nullptr);
    std::vector<VkImage> imgs(count);
    vkGetSwapchainImagesKHR(g_dev, g_sc, &count, imgs.data());
    if (count > MAX_FRAMES) count = MAX_FRAMES;

    g_extent_w = w;
    g_extent_h = h;

    // Renderpass must exist before framebuffers reference it (first call: g_rp null).
    if (!g_rp) {
        VkAttachmentDescription att{};
        att.format = fmt.format;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference ref{};
        ref.attachment = 0;
        ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;
        VkRenderPassCreateInfo rpi{};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpi.attachmentCount = 1;
        rpi.pAttachments = &att;
        rpi.subpassCount = 1;
        rpi.pSubpasses = &sub;
        if (vkCreateRenderPass(g_dev, &rpi, nullptr, &g_rp) != VK_SUCCESS)
            return false;
    }

    for (uint32_t i = 0; i < count; ++i) {
        auto& f = g_frames[i];
        auto& s = g_sems[i];
        f.Backbuffer = imgs[i];

        VkCommandPoolCreateInfo cpi{};
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = g_qfam;
        vkCreateCommandPool(g_dev, &cpi, nullptr, &f.CommandPool);

        VkCommandBufferAllocateInfo cbi{};
        cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbi.commandPool = f.CommandPool;
        cbi.commandBufferCount = 1;
        cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        vkAllocateCommandBuffers(g_dev, &cbi, &f.CommandBuffer);

        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(g_dev, &fi, nullptr, &f.Fence);

        VkSemaphoreCreateInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        vkCreateSemaphore(g_dev, &si, nullptr, &s.ImageAcquiredSemaphore);
        vkCreateSemaphore(g_dev, &si, nullptr, &s.RenderCompleteSemaphore);

        VkImageViewCreateInfo ivi{};
        ivi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivi.format = fmt.format;
        ivi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivi.subresourceRange.levelCount = 1;
        ivi.subresourceRange.layerCount = 1;
        ivi.image = imgs[i];
        vkCreateImageView(g_dev, &ivi, nullptr, &f.BackbufferView);

        VkImageView att = f.BackbufferView;
        VkFramebufferCreateInfo fbi{};
        fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbi.renderPass = g_rp;
        fbi.attachmentCount = 1;
        fbi.pAttachments = &att;
        fbi.width = w;
        fbi.height = h;
        fbi.layers = 1;
        vkCreateFramebuffer(g_dev, &fbi, nullptr, &f.Framebuffer);
    }
    return true;
}

void init_imgui(SDL_Window* win) {
    if (g_imgui_up) return;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    ImGui_ImplVulkan_InitInfo info{};
    info.Instance = g_inst;
    info.PhysicalDevice = g_phys;
    info.Device = g_dev;
    info.QueueFamily = g_qfam;
    info.Queue = g_que;
    info.PipelineCache = g_cache;
    info.DescriptorPool = g_pool;
    info.RenderPass = g_rp;
    info.Subpass = 0;
    info.MinImageCount = 2;
    info.ImageCount = MAX_FRAMES;
    info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ImGui_ImplVulkan_Init(&info);
    ImGui_ImplVulkan_CreateFontsTexture();

    ImGui_ImplSDL3_InitForVulkan(win);
    g_imgui_up = true;
}

// One frame: acquire, record ImGui into the in-flight image, submit, present.
void render_frame() {
    uint32_t idx = 0;
    VkResult r = vkAcquireNextImageKHR(g_dev, g_sc, ~0ull,
                                       g_sems[0].ImageAcquiredSemaphore,
                                       VK_NULL_HANDLE, &idx);
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
        if (g_acq_warn++ % 30 == 0)
            std::fprintf(stderr, "acquire failed: %d\n", (int)r);
        return;
    }
    if (idx >= MAX_FRAMES) idx = 0;

    auto& f = g_frames[idx];
    auto& s = g_sems[idx];

    vkWaitForFences(g_dev, 1, &f.Fence, VK_TRUE, ~0ull);
    vkResetFences(g_dev, 1, &f.Fence);

    vkResetCommandBuffer(f.CommandBuffer, 0);
    VkCommandBufferBeginInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bci.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f.CommandBuffer, &bci);

    VkRenderPassBeginInfo rbi{};
    rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rbi.renderPass = g_rp;
    rbi.framebuffer = f.Framebuffer;
    rbi.renderArea.extent = { g_extent_w, g_extent_h };
    vkCmdBeginRenderPass(f.CommandBuffer, &rbi, VK_SUBPASS_CONTENTS_INLINE);

    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    hvh::menu::render();

    // Overlay label so it's obvious this is the standalone host.
    ImGui::SetNextWindowPos(ImVec2(12, 12));
    ImGui::Begin("preview host", nullptr,
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoResize);
    ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1),
                       "standalone preview — INSERT toggles the HvH menu");
    ImGui::End();

    ImGui::Render();
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), f.CommandBuffer);
    vkCmdEndRenderPass(f.CommandBuffer);
    vkEndCommandBuffer(f.CommandBuffer);

    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo sub{};
    sub.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    sub.commandBufferCount = 1;
    sub.pCommandBuffers = &f.CommandBuffer;
    sub.pWaitDstStageMask = &stage;
    sub.waitSemaphoreCount = 1;
    sub.pWaitSemaphores = &s.ImageAcquiredSemaphore;
    sub.signalSemaphoreCount = 1;
    sub.pSignalSemaphores = &s.RenderCompleteSemaphore;
    if (vkQueueSubmit(g_que, 1, &sub, f.Fence) != VK_SUCCESS)
        std::fprintf(stderr, "vkQueueSubmit failed\n");

    VkPresentInfoKHR pi{};
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &s.RenderCompleteSemaphore;
    pi.swapchainCount = 1;
    pi.pImageIndices = &idx;
    VkResult pr = vkQueuePresentKHR(g_que, &pi);
    if (pr != VK_SUCCESS && pr != VK_SUBOPTIMAL_KHR && pr != VK_ERROR_OUT_OF_DATE_KHR)
        std::fprintf(stderr, "vkQueuePresentKHR failed: %d\n", (int)pr);
}

} // namespace

int main(int argc, char** argv) {
    (void)argc; (void)argv;

    // SDL3 resolves its backend DLLs from the app directory; copy SDL3.dll
    // next to the binary (see build notes) or set PATH to include its folder.
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    std::fprintf(stderr, "SDL_Init ok, creating window...\n");
    SDL_Window* win = SDL_CreateWindow(
        "hvh menu preview", 960, 600,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!win) {
        std::fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return 1;
    }
    std::fprintf(stderr, "window created, building vulkan instance...\n");

    // ---- instance (SDL hands back the platform ext list) ----
    uint32_t ninst = 0;
    const char* const* iexts = SDL_Vulkan_GetInstanceExtensions(&ninst);
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "hvh-preview";
    app.applicationVersion = VK_MAKE_VERSION(0, 0, 1);
    app.pEngineName = "preview";
    app.engineVersion = VK_MAKE_VERSION(0, 0, 1);
    app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = ninst;
    ici.ppEnabledExtensionNames = iexts;
    if (vkCreateInstance(&ici, nullptr, &g_inst) != VK_SUCCESS) {
        std::fprintf(stderr, "vkCreateInstance failed\n");
        return 1;
    }

    // ---- physical device + graphics queue ----
    uint32_t npd = 0;
    vkEnumeratePhysicalDevices(g_inst, &npd, nullptr);
    std::vector<VkPhysicalDevice> pd(npd);
    vkEnumeratePhysicalDevices(g_inst, &npd, pd.data());
    if (npd == 0) {
        std::fprintf(stderr, "no Vulkan devices\n");
        return 1;
    }
    g_phys = pd[0];

    uint32_t nfam = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &nfam, nullptr);
    std::vector<VkQueueFamilyProperties> fams(nfam);
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &nfam, fams.data());
    for (uint32_t i = 0; i < nfam; ++i) {
        if (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { g_qfam = i; break; }
    }

    // ---- device (+ swapchain ext, pipeline cache, descriptor pool) ----
    float qprio = 1.0f;
    VkDeviceQueueCreateInfo dq{};
    dq.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    dq.queueFamilyIndex = g_qfam;
    dq.queueCount = 1;
    dq.pQueuePriorities = &qprio;
    const char* dexts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &dq;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dexts;
    if (vkCreateDevice(g_phys, &dci, nullptr, &g_dev) != VK_SUCCESS) {
        std::fprintf(stderr, "vkCreateDevice failed\n");
        return 1;
    }
    vkGetDeviceQueue(g_dev, g_qfam, 0, &g_que);

    VkPipelineCacheCreateInfo pci{};
    pci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    vkCreatePipelineCache(g_dev, &pci, nullptr, &g_cache);
    constexpr VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
    };
    VkDescriptorPoolCreateInfo dpi{};
    dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpi.maxSets = 1000 * static_cast<uint32_t>(IM_ARRAYSIZE(pool_sizes));
    dpi.poolSizeCount = IM_ARRAYSIZE(pool_sizes);
    dpi.pPoolSizes = pool_sizes;
    vkCreateDescriptorPool(g_dev, &dpi, nullptr, &g_pool);

    // ---- SDL3 surface (the window's present target) ----
    if (!SDL_Vulkan_CreateSurface(win, g_inst, nullptr, &g_surf)) {
        std::fprintf(stderr, "SDL_Vulkan_CreateSurface failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!SDL_Vulkan_CreateSurface(win, g_inst, nullptr, &g_surf)) {
        std::fprintf(stderr, "SDL_Vulkan_CreateSurface failed: %s\n", SDL_GetError());
        return 1;
    }

    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    if (!create_swapchain((uint32_t)w, (uint32_t)h)) {
        std::fprintf(stderr, "swapchain setup failed\n");
        return 1;
    }
    init_imgui(win);

    // ---- main loop ------------------------------------------------------
    bool running = true;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) running = false;
            ImGui_ImplSDL3_ProcessEvent(&ev);
            hvh::menu::poll_event(ev);
        }
        if (!running) break;

        SDL_GetWindowSize(win, &w, &h);
        if ((uint32_t)w != g_extent_w || (uint32_t)h != g_extent_h) {
            vkDeviceWaitIdle(g_dev);
            if (g_imgui_up) {
                ImGui_ImplVulkan_DestroyFontsTexture();
                ImGui_ImplVulkan_Shutdown();
                g_imgui_up = false;
            }
            if (!create_swapchain((uint32_t)w, (uint32_t)h)) return 1;
            init_imgui(win);
        }
        render_frame();
        SDL_Delay(16);
    }

    vkDeviceWaitIdle(g_dev);
    if (g_imgui_up) {
        ImGui_ImplVulkan_DestroyFontsTexture();
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }
    cleanup_frames();
    if (g_cache) vkDestroyPipelineCache(g_dev, g_cache, nullptr);
    if (g_pool) vkDestroyDescriptorPool(g_dev, g_pool, nullptr);
    vkDestroyDevice(g_dev, nullptr);
    SDL_Vulkan_DestroySurface(g_inst, g_surf, nullptr);
    vkDestroyInstance(g_inst, nullptr);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
