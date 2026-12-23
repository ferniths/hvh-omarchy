// vulkan_present.cpp — in-process Vulkan overlay + ImGui backend.
//
// The game runs on Vulkan. We create our own fake instance/device only to
// resolve the driver's device-proc addresses, then hook the game's three
// procs through funchook:
//
//   vkAcquireNextImageKHR — capture the game's real VkDevice (g_device)
//   vkCreateSwapchainKHR  — drop cached render targets on resize
//   vkQueuePresentKHR     — record menu + ESP into the game's command
//                           buffer on the presented image, then forward
//
// funchook semantics: funchook_prepare(hook, &orig_ptr, shim) patches
// *orig_ptr's code prologue in place; after install, *orig_ptr is rewritten
// to hold a trampoline that calls the ORIGINAL proc. We keep the original
// proc in a separate static captured *before* prepare so the shim can
// forward through it directly — calling the trampoline from the shim would
// recurse (the trampoline's target is the patched slot that jumped to the
// shim in the first place).
//
// The overlay is drawn *inside* the game's swapchain, not in a separate
// surface, so Hyprland never sees a second window and the XWayland game
// never receives a FocusOut. Input goes through the SDL3 backend bound to
// the game's surface handle.
//
// The per-image render-target setup (framebuffers, semaphores, fences,
// command pools) follows the imgui_impl_vulkan sample layout, one slot
// per swapchain image, lazily built on the first present of a new
// device/swapchain and torn down on vkCreateSwapchainKHR.

#include <vulkan/vulkan.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <SDL3/SDL.h>

#include <funchook.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "logger.hpp"
#include "offsets.hpp"
#include "features/esp.hpp"
#include "menu.hpp"

namespace hvh {

namespace {

constexpr uint32_t MAX_FRAMES = 8;
constexpr uint32_t MIN_IMAGE_COUNT = 2;

VkInstance g_instance = VK_NULL_HANDLE;
VkPhysicalDevice g_phys = VK_NULL_HANDLE;
VkDevice g_fake = VK_NULL_HANDLE;
VkDevice g_device = VK_NULL_HANDLE;
uint32_t g_queue_family = UINT32_MAX;
std::vector<VkQueueFamilyProperties> g_families;
VkExtent2D g_extent = {};

VkPipelineCache g_pipeline_cache = VK_NULL_HANDLE;
VkDescriptorPool g_descriptor_pool = VK_NULL_HANDLE;
VkRenderPass g_render_pass = VK_NULL_HANDLE;

ImGui_ImplVulkanH_Frame g_frames[MAX_FRAMES] = {};
ImGui_ImplVulkanH_FrameSemaphores g_frame_sems[MAX_FRAMES] = {};

// Copies of the original driver procs, captured before the hooks patch
// the live slots. The shims forward through these.
typedef VkResult (*AcquireNextImageFn)(VkDevice, VkSwapchainKHR, uint64_t,
                                       VkSemaphore, VkSemaphore, uint32_t*);
typedef VkResult (*QueuePresentFn)(VkQueue, const VkPresentInfoKHR*);
typedef VkResult (*CreateSwapchainFn)(VkDevice, const VkSwapchainCreateInfoKHR*,
                                      const VkAllocationCallbacks*, VkSwapchainKHR*);

AcquireNextImageFn g_orig_acquire = nullptr;
QueuePresentFn     g_orig_present = nullptr;
CreateSwapchainFn  g_orig_swapchain = nullptr;

// ---- fake device: proc lookup only ------------------------------------

bool create_fake_device() {
    VkApplicationInfo app{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "hvh";
    app.apiVersion = VK_API_VERSION_1_1;

    const char* inst_ext = "VK_KHR_surface";
    VkInstanceCreateInfo ici{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = 1;
    ici.ppEnabledExtensionNames = &inst_ext;
    if (vkCreateInstance(&ici, nullptr, &g_instance) != VK_SUCCESS) {
        LOG("vulkan: instance create failed");
        return false;
    }

    uint32_t n = 0;
    vkEnumeratePhysicalDevices(g_instance, &n, nullptr);
    if (n == 0) { LOG("vulkan: no GPU"); return false; }
    VkPhysicalDevice gpus[16];
    vkEnumeratePhysicalDevices(g_instance, &n, gpus);
    // Prefer a discrete GPU when one is present.
    uint32_t pick = 0;
    for (uint32_t i = 0; i < n; ++i) {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(gpus[i], &p);
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { pick = i; break; }
    }
    g_phys = gpus[pick];

    uint32_t qcount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &qcount, nullptr);
    g_families.resize(qcount);
    vkGetPhysicalDeviceQueueFamilyProperties(g_phys, &qcount, g_families.data());
    for (uint32_t i = 0; i < qcount; ++i) {
        if (g_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) { g_queue_family = i; break; }
    }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo dqci{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    dqci.queueFamilyIndex = g_queue_family;
    dqci.queueCount = 1;
    dqci.pQueuePriorities = &prio;
    const char* dev_ext = "VK_KHR_swapchain";
    VkDeviceCreateInfo dci{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &dqci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = &dev_ext;
    if (vkCreateDevice(g_phys, &dci, nullptr, &g_fake) != VK_SUCCESS) {
        LOG("vulkan: fake device create failed");
        return false;
    }
    return true;
}

VkQueue graphics_queue() {
    for (uint32_t i = 0; i < g_families.size(); ++i) {
        if (!(g_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
        for (uint32_t j = 0; j < g_families[i].queueCount; ++j) {
            VkQueue q;
            vkGetDeviceQueue(g_device, i, j, &q);
            if (q) return q;
        }
    }
    return VK_NULL_HANDLE;
}

// ---- render targets ------------------------------------------------------

void create_render_target(VkDevice d, VkSwapchainKHR sc) {
    uint32_t count = 0;
    vkGetSwapchainImagesKHR(d, sc, &count, nullptr);
    VkImage back[MAX_FRAMES] = {};
    if (count > MAX_FRAMES) count = MAX_FRAMES;
    vkGetSwapchainImagesKHR(d, sc, &count, back);

    for (uint32_t i = 0; i < count; ++i) {
        auto& fd = g_frames[i];
        auto& fs = g_frame_sems[i];
        fd.Backbuffer = back[i];

        VkCommandPoolCreateInfo cpi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = g_queue_family;
        vkCreateCommandPool(d, &cpi, nullptr, &fd.CommandPool);

        VkCommandBufferAllocateInfo cbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cbi.commandPool = fd.CommandPool;
        cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbi.commandBufferCount = 1;
        vkAllocateCommandBuffers(d, &cbi, &fd.CommandBuffer);

        VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(d, &fi, nullptr, &fd.Fence);

        VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        vkCreateSemaphore(d, &si, nullptr, &fs.ImageAcquiredSemaphore);
        vkCreateSemaphore(d, &si, nullptr, &fs.RenderCompleteSemaphore);

        VkImageViewCreateInfo ivi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        ivi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivi.format = VK_FORMAT_R8G8B8A8_UNORM;
        ivi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivi.subresourceRange.levelCount = 1;
        ivi.subresourceRange.layerCount = 1;
        ivi.image = fd.Backbuffer;
        vkCreateImageView(d, &ivi, nullptr, &fd.BackbufferView);

        VkImageView att = fd.BackbufferView;
        VkFramebufferCreateInfo fbi{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fbi.renderPass = g_render_pass;
        fbi.attachmentCount = 1;
        fbi.pAttachments = &att;
        fbi.width = g_extent.width;
        fbi.height = g_extent.height;
        fbi.layers = 1;
        vkCreateFramebuffer(d, &fbi, nullptr, &fd.Framebuffer);
    }

    if (!g_render_pass) {
        VkAttachmentDescription att{};
        att.format = VK_FORMAT_R8G8B8A8_UNORM;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        VkAttachmentReference ref{};
        ref.attachment = 0;
        ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;

        VkRenderPassCreateInfo rpi{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rpi.attachmentCount = 1;
        rpi.pAttachments = &att;
        rpi.subpassCount = 1;
        rpi.pSubpasses = &sub;
        vkCreateRenderPass(d, &rpi, nullptr, &g_render_pass);
    }

    if (!g_descriptor_pool) {
        constexpr VkDescriptorPoolSize sizes[] = {
            { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
            { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
            { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
            { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
            { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
            { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 },
        };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        dpi.maxSets = 1000 * static_cast<uint32_t>(IM_ARRAYSIZE(sizes));
        dpi.poolSizeCount = IM_ARRAYSIZE(sizes);
        dpi.pPoolSizes = sizes;
        vkCreateDescriptorPool(d, &dpi, nullptr, &g_descriptor_pool);
    }
}

void cleanup_render_target() {
    for (uint32_t i = 0; i < MAX_FRAMES; ++i) {
        auto& fd = g_frames[i];
        if (!fd.Backbuffer) continue;
        if (fd.Fence) vkDestroyFence(g_device, fd.Fence, nullptr);
        if (fd.CommandBuffer) vkFreeCommandBuffers(g_device, fd.CommandPool, 1, &fd.CommandBuffer);
        if (fd.CommandPool) vkDestroyCommandPool(g_device, fd.CommandPool, nullptr);
        if (fd.BackbufferView) vkDestroyImageView(g_device, fd.BackbufferView, nullptr);
        if (fd.Framebuffer) vkDestroyFramebuffer(g_device, fd.Framebuffer, nullptr);
        std::memset(&fd, 0, sizeof(fd));
    }
    for (uint32_t i = 0; i < MAX_FRAMES; ++i) {
        auto& fs = g_frame_sems[i];
        if (fs.ImageAcquiredSemaphore) vkDestroySemaphore(g_device, fs.ImageAcquiredSemaphore, nullptr);
        if (fs.RenderCompleteSemaphore) vkDestroySemaphore(g_device, fs.RenderCompleteSemaphore, nullptr);
        std::memset(&fs, 0, sizeof(fs));
    }
    g_extent = {};
}

// ---- ImGui backend lifecycle --------------------------------------------

bool imgui_backend_init(VkQueue q) {
    if (ImGui::GetIO().BackendRendererUserData) return true;

    ImGui_ImplVulkan_InitInfo info = {};
    info.Instance = g_instance;
    info.PhysicalDevice = g_phys;
    info.Device = g_device;
    info.QueueFamily = g_queue_family;
    info.Queue = q;
    info.PipelineCache = g_pipeline_cache;
    info.DescriptorPool = g_descriptor_pool;
    info.RenderPass = g_render_pass;
    info.Subpass = 0;
    info.MinImageCount = MIN_IMAGE_COUNT;
    info.ImageCount = MIN_IMAGE_COUNT;
    info.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ImGui_ImplVulkan_Init(&info);

    // SDL3 input backend. On Linux the game window is an X11 (XWayland)
    // or wl_display surface; SDL3's instance API does not hand back "the"
    // window through a stable public getter, so we initialize with a null
    // window. Keyboard input still flows via SDL_PollEvent +
    // ImGui_ImplSDL3_ProcessEvent, which is all the menu needs.
    ImGui_ImplSDL3_InitForVulkan(nullptr);
    return true;
}

// ---- render + shims -----------------------------------------------------

void render_overlay(VkQueue q, const VkPresentInfoKHR* p) {
    // Nothing else in libhvh.so creates the overlay's ImGui context
    // (only tools/preview does, separate target). Without this the
    // guard below returns forever and the present hook renders nothing.
    if (!ImGui::GetCurrentContext()) ImGui::CreateContext();
    if (!g_device) return;

    if (g_extent.width == 0 || g_extent.height == 0) {
        g_extent.width = static_cast<uint32_t>(ImGui::GetIO().DisplaySize.x);
        g_extent.height = static_cast<uint32_t>(ImGui::GetIO().DisplaySize.y);
        if (g_extent.width == 0) { g_extent.width = 1920; g_extent.height = 1080; }
    }

    VkQueue gq = graphics_queue();
    if (!gq) gq = q;
    if (!gq) return;

    for (uint32_t i = 0; i < p->swapchainCount; ++i) {
        VkSwapchainKHR sc = p->pSwapchains[i];
        uint32_t img = p->pImageIndices[i];
        if (img >= MAX_FRAMES) img = 0;

        if (g_frames[0].Framebuffer == VK_NULL_HANDLE) {
            create_render_target(g_device, sc);
            if (!g_render_pass) return;
            imgui_backend_init(gq);
        }

        auto& fd = g_frames[img];
        auto& fs = g_frame_sems[img];

        vkWaitForFences(g_device, 1, &fd.Fence, VK_TRUE, ~0ull);
        vkResetFences(g_device, 1, &fd.Fence);

        vkResetCommandBuffer(fd.CommandBuffer, 0);
        VkCommandBufferBeginInfo bci{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bci.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(fd.CommandBuffer, &bci);

        VkRenderPassBeginInfo rbi{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rbi.renderPass = g_render_pass;
        rbi.framebuffer = fd.Framebuffer;
        rbi.renderArea.extent = g_extent;
        vkCmdBeginRenderPass(fd.CommandBuffer, &rbi, VK_SUBPASS_CONTENTS_INLINE);

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();

        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
        }

        ImGui::NewFrame();
        menu::render();
        features::esp::render();
        ImGui::Render();

        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), fd.CommandBuffer);
        vkCmdEndRenderPass(fd.CommandBuffer);
        vkEndCommandBuffer(fd.CommandBuffer);

        const uint32_t wait_count = i == 0 ? p->waitSemaphoreCount : 0;
        if (wait_count == 0) {
            const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
            VkSubmitInfo sig{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
            sig.pWaitDstStageMask = &stage;
            sig.signalSemaphoreCount = 1;
            sig.pSignalSemaphores = &fs.RenderCompleteSemaphore;
            vkQueueSubmit(gq, 1, &sig, VK_NULL_HANDLE);

            VkSubmitInfo sub{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
            sub.commandBufferCount = 1;
            sub.pCommandBuffers = &fd.CommandBuffer;
            sub.pWaitDstStageMask = &stage;
            sub.waitSemaphoreCount = 1;
            sub.pWaitSemaphores = &fs.RenderCompleteSemaphore;
            sub.signalSemaphoreCount = 1;
            sub.pSignalSemaphores = &fs.ImageAcquiredSemaphore;
            vkQueueSubmit(gq, 1, &sub, fd.Fence);
        } else {
            std::vector<VkPipelineStageFlags> stages(wait_count, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            VkSubmitInfo sub{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
            sub.commandBufferCount = 1;
            sub.pCommandBuffers = &fd.CommandBuffer;
            sub.pWaitDstStageMask = stages.data();
            sub.waitSemaphoreCount = wait_count;
            sub.pWaitSemaphores = p->pWaitSemaphores;
            vkQueueSubmit(gq, 1, &sub, fd.Fence);
        }
    }
}

} // namespace

// ---- funchook shims ------------------------------------------------------
// The shims forward through the *original* proc copies captured at install
// time (g_orig_*). funchook patches the live driver-proc slots to jump
// here; calling the original directly (rather than through funchook's
// trampoline) keeps the ABI trivial and matches the cs2-sdk CallOriginal
// model.

void vulkan_shim_acquire_next_image(VkDevice d, VkSwapchainKHR sc, uint64_t t,
                                   VkSemaphore s, VkSemaphore f, uint32_t* idx) {
    g_device = d;
    if (g_orig_acquire) g_orig_acquire(d, sc, t, s, f, idx);
}

void vulkan_shim_present(VkQueue q, const VkPresentInfoKHR* p) {
    render_overlay(q, p);
    if (g_orig_present) g_orig_present(q, p);
}

void vulkan_shim_create_swapchain(VkDevice d, const VkSwapchainCreateInfoKHR* c,
                                  const VkAllocationCallbacks* a, VkSwapchainKHR* out) {
    cleanup_render_target();
    g_extent = c->imageExtent;
    if (g_orig_swapchain) g_orig_swapchain(d, c, a, out);
}

namespace {

funchook_t* g_hk_acquire = nullptr;
funchook_t* g_hk_present = nullptr;
funchook_t* g_hk_swapchain = nullptr;

// The live slots we patch. After install, the driver's table entry points
// at our shim; the original is what we call through g_orig_*.
void* g_live_acquire = nullptr;
void* g_live_present = nullptr;
void* g_live_swapchain = nullptr;

} // namespace

bool vulkan_install_all() {
    if (!create_fake_device()) return false;

    g_orig_acquire = (AcquireNextImageFn)vkGetDeviceProcAddr(g_fake, "vkAcquireNextImageKHR");
    g_orig_present = (QueuePresentFn)vkGetDeviceProcAddr(g_fake, "vkQueuePresentKHR");
    g_orig_swapchain = (CreateSwapchainFn)vkGetDeviceProcAddr(g_fake, "vkCreateSwapchainKHR");

    if (!g_orig_present) {
        LOG("vulkan: present proc not captured");
        return false;
    }

    // Patch the driver's live table entries. The slots we get from the fake
    // device are the same code pointers the game's real device calls into
    // (device procs are per-driver, not per-device), so patching them
    // catches every call path.
    g_live_acquire = (void*)g_orig_acquire;
    g_live_present = (void*)g_orig_present;
    g_live_swapchain = (void*)g_orig_swapchain;

    g_hk_acquire = funchook_create();
    if (g_live_acquire) {
        funchook_prepare(g_hk_acquire, &g_live_acquire, (void*)vulkan_shim_acquire_next_image);
        funchook_install(g_hk_acquire, 0);
    }

    g_hk_present = funchook_create();
    if (g_live_present) {
        if (funchook_prepare(g_hk_present, &g_live_present,
                             (void*)vulkan_shim_present) != FUNCHOOK_ERROR_SUCCESS ||
            funchook_install(g_hk_present, 0) != FUNCHOOK_ERROR_SUCCESS) {
            LOG("vulkan: present hook failed: %s", funchook_error_message(g_hk_present));
            return false;
        }
    }

    g_hk_swapchain = funchook_create();
    if (g_live_swapchain) {
        funchook_prepare(g_hk_swapchain, &g_live_swapchain, (void*)vulkan_shim_create_swapchain);
        funchook_install(g_hk_swapchain, 0);
    }

    // Store the originals in the offsets table so other translation units
    // (e.g. the menu renderer) can query the captured device.
    offsets::vk_acquire_next_image_fn = (void*)g_orig_acquire;
    offsets::vk_create_swapchain_fn = (void*)g_orig_swapchain;

    LOG("vulkan: hooks installed (present @ %p)", (void*)g_orig_present);
    return true;
}

void vulkan_uninstall_all() {
    if (g_hk_acquire) { funchook_uninstall(g_hk_acquire, 0); funchook_destroy(g_hk_acquire); g_hk_acquire = nullptr; }
    if (g_hk_present) { funchook_uninstall(g_hk_present, 0); funchook_destroy(g_hk_present); g_hk_present = nullptr; }
    if (g_hk_swapchain) { funchook_uninstall(g_hk_swapchain, 0); funchook_destroy(g_hk_swapchain); g_hk_swapchain = nullptr; }

    if (ImGui::GetCurrentContext()) {
        if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplVulkan_Shutdown();
        if (ImGui::GetIO().BackendPlatformUserData) ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
    }
    cleanup_render_target();
    if (g_fake) vkDestroyDevice(g_fake, nullptr);
    if (g_instance) vkDestroyInstance(g_instance, nullptr);
}

} // namespace hvh
