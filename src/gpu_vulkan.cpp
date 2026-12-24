#include "gpu.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <VkBootstrap.h>
#define VMA_IMPLEMENTATION
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include <vk_mem_alloc.h>
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace gpu {
namespace {

constexpr int FRAMES = 2, MAX_PASSES = 16, TEX_SLOTS = 3;
constexpr VkDeviceSize RING = 1 << 20;

struct Image {
    VkImage img{};
    VkImageView view{};
    VmaAllocation mem{};
    VkFormat fmt{};
    int w = 0, h = 0;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};
struct Frame {
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquired;
    VkDescriptorPool desc;
    VkQueryPool query;
    VkBuffer ring;
    VmaAllocation ring_mem;
    char* ring_ptr;
    VkDeviceSize used;
    int passes;
};
struct Dead { Image img; int frames; };

vkb::Instance inst;
vkb::Device dev;
vkb::Swapchain swap;
SDL_Window* win;
VkSurfaceKHR surface;
VkQueue queue;
uint32_t family;
VmaAllocator vma;
VkDescriptorSetLayout set_layout;
VkPipelineLayout pipe_layout;
VkSampler sampler;
Frame frames[FRAMES];
int cur;
uint32_t swap_index;
bool swap_stale, use_vsync;
std::vector<Image> images(2); // [NO_TEX], [SCREEN]
std::vector<Image> swap_images;
std::vector<VkSemaphore> rendered; // one per swapchain image
std::vector<VkPipeline> pipes(1);
std::vector<Dead> dead;
std::vector<float> times;
std::string name;
float tick_ns;
VkDeviceSize align_ubo;
int errors;

void check(VkResult r, const char* what) {
    if (r == VK_SUCCESS) return;
    std::fprintf(stderr, "Vulkan: %s failed (%d)\n", what, int(r));
    std::exit(1);
}
#define VK(x) check(x, #x)

VKAPI_ATTR VkBool32 VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT,
                                          const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
    if (sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) errors++;
    std::fprintf(stderr, "[vulkan] %s\n", d->pMessage);
    return VK_FALSE;
}

VkFormat format(Fmt f) {
    switch (f) {
    case Fmt::R16UI: return VK_FORMAT_R16_UINT;
    case Fmt::RGBA16UI: return VK_FORMAT_R16G16B16A16_UINT;
    case Fmt::RGBA16F: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Fmt::D32: return VK_FORMAT_D32_SFLOAT;
    case Fmt::Screen: break;
    }
    return win ? swap.image_format : VK_FORMAT_R8G8B8A8_UNORM;
}

VkImageAspectFlags aspect(VkFormat f) { return f == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT; }

// Simple on purpose: full barriers between passes; each pass depends on the one before, so there is little to overlap
void to_layout(VkCommandBuffer c, Image& i, VkImageLayout l, bool discard = false) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    b.oldLayout = discard ? VK_IMAGE_LAYOUT_UNDEFINED : i.layout;
    b.newLayout = l;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = i.img;
    b.subresourceRange = {aspect(i.fmt), 0, 1, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(c, &d);
    i.layout = l;
}

VkImageView make_view(VkImage img, VkFormat f) {
    VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = img;
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.format = f;
    v.subresourceRange = {aspect(f), 0, 1, 0, 1};
    VkImageView out;
    VK(vkCreateImageView(dev, &v, nullptr, &out));
    return out;
}

Image make_image(int w, int h, VkFormat f, VkImageUsageFlags usage) {
    Image i;
    i.fmt = f; i.w = w; i.h = h;
    VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    c.imageType = VK_IMAGE_TYPE_2D;
    c.format = f;
    c.extent = {uint32_t(w), uint32_t(h), 1};
    c.mipLevels = c.arrayLayers = 1;
    c.samples = VK_SAMPLE_COUNT_1_BIT;
    c.usage = usage;
    VmaAllocationCreateInfo a{};
    a.usage = VMA_MEMORY_USAGE_AUTO;
    VK(vmaCreateImage(vma, &c, &a, &i.img, &i.mem, nullptr));
    i.view = make_view(i.img, f);
    return i;
}

void destroy(Image& i) {
    if (i.view) vkDestroyImageView(dev, i.view, nullptr);
    if (i.mem) vmaDestroyImage(vma, i.img, i.mem);
    i = {};
}

VkBuffer make_buffer(VkDeviceSize n, VkBufferUsageFlags usage, bool read, VmaAllocation& mem, void** ptr) {
    VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    b.size = n;
    b.usage = usage;
    VmaAllocationCreateInfo a{};
    a.usage = VMA_MEMORY_USAGE_AUTO;
    a.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT |
              (read ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    VmaAllocationInfo info;
    VkBuffer out;
    VK(vmaCreateBuffer(vma, &b, &a, &out, &mem, &info));
    *ptr = info.pMappedData;
    return out;
}

template <class F> void run_now(F&& f) { // blocking one-off commands: uploads and readback only
    VkCommandPoolCreateInfo p{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    p.queueFamilyIndex = family;
    VkCommandPool pool;
    VK(vkCreateCommandPool(dev, &p, nullptr, &pool));
    VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    VkCommandBuffer c;
    VK(vkAllocateCommandBuffers(dev, &a, &c));
    VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(c, &b));
    f(c);
    VK(vkEndCommandBuffer(c));
    VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    s.commandBufferCount = 1;
    s.pCommandBuffers = &c;
    VK(vkQueueSubmit(queue, 1, &s, VK_NULL_HANDLE));
    VK(vkQueueWaitIdle(queue));
    vkDestroyCommandPool(dev, pool, nullptr);
}

VkSemaphore make_semaphore() {
    VkSemaphoreCreateInfo s{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkSemaphore out;
    VK(vkCreateSemaphore(dev, &s, nullptr, &out));
    return out;
}

bool make_swapchain() {
    int w, h;
    SDL_GetWindowSizeInPixels(win, &w, &h);
    if (w < 1 || h < 1) return false;
    vkDeviceWaitIdle(dev);
    auto r = vkb::SwapchainBuilder(dev)
                 .set_old_swapchain(swap)
                 .set_desired_format({VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR})
                 // neither tears, but FIFO drops to 30 fps on laptops whose screen hangs off the other GPU
                 .set_desired_present_mode(use_vsync ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR)
                 .add_fallback_present_mode(VK_PRESENT_MODE_FIFO_KHR)
                 .set_desired_extent(uint32_t(w), uint32_t(h))
                 .build();
    if (!r) { std::fprintf(stderr, "Swapchain: %s\n", r.error().message().c_str()); return false; }
    for (auto& i : swap_images) vkDestroyImageView(dev, i.view, nullptr);
    for (auto s : rendered) vkDestroySemaphore(dev, s, nullptr);
    swap_images.clear();
    rendered.clear();
    vkb::destroy_swapchain(swap);
    swap = r.value();
    for (VkImage img : swap.get_images().value()) {
        Image i;
        i.img = img;
        i.fmt = swap.image_format;
        i.view = make_view(img, i.fmt);
        i.w = int(swap.extent.width);
        i.h = int(swap.extent.height);
        swap_images.push_back(i);
        rendered.push_back(make_semaphore());
    }
    swap_stale = false;
    return true;
}

VkShaderModule module(Shader s) {
    VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, s.bytes, s.code};
    VkShaderModule m;
    VK(vkCreateShaderModule(dev, &c, nullptr, &m));
    return m;
}

void begin_rendering(VkCommandBuffer c, Image& color, Image* depth, int w, int h, VkAttachmentLoadOp load) {
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO}, da = ca;
    ca.imageView = color.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = load;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo r{VK_STRUCTURE_TYPE_RENDERING_INFO};
    r.renderArea.extent = {uint32_t(w), uint32_t(h)};
    r.layerCount = 1;
    r.colorAttachmentCount = 1;
    r.pColorAttachments = &ca;
    if (depth) {
        da.imageView = depth->view;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        da.loadOp = load; // clears to 0: infinitely far in reversed-z
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        r.pDepthAttachment = &da;
    }
    vkCmdBeginRendering(c, &r);
}

} // namespace

bool init(SDL_Window* window, int w, int h, bool validate, bool vsync) {
    win = window;
    use_vsync = vsync;
    vkb::InstanceBuilder ib;
    ib.set_app_name("Shards of Scintillation").require_api_version(1, 3, 0).set_headless(!win);
    if (validate) ib.enable_validation_layers().set_debug_callback(on_message);
    auto i = ib.build();
    if (!i) { std::fprintf(stderr, "Vulkan instance: %s\n", i.error().message().c_str()); return false; }
    inst = i.value();
    if (win && !SDL_Vulkan_CreateSurface(win, inst, nullptr, &surface)) {
        std::fprintf(stderr, "Surface: %s\n", SDL_GetError());
        return false;
    }
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f13.dynamicRendering = f13.synchronization2 = f13.shaderDemoteToHelperInvocation = VK_TRUE;
    vkb::PhysicalDeviceSelector sel(inst);
    sel.set_minimum_version(1, 3).set_required_features_13(f13);
    if (win) sel.set_surface(surface);
    auto found = sel.select_devices();
    if (found && !wanted.empty()) {
        std::erase_if(found.value(), [](auto& g) { return g.name.find(wanted) == std::string::npos; });
        if (found.value().empty()) { std::fprintf(stderr, "No suitable GPU has \"%s\" in its name\n", wanted.c_str()); return false; }
    }
    auto p = found ? vkb::Result<vkb::PhysicalDevice>(found.value()[0]) : vkb::Result<vkb::PhysicalDevice>(found.full_error());
    if (!p) { std::fprintf(stderr, "No suitable GPU: %s\n", p.error().message().c_str()); return false; }
    const auto& lim = p.value().properties.limits;
    if (lim.maxUniformBufferRange < 65536) { std::fprintf(stderr, "GPU lacks 64 KB uniform blocks\n"); return false; }
    auto d = vkb::DeviceBuilder(p.value()).build();
    if (!d) { std::fprintf(stderr, "Vulkan device: %s\n", d.error().message().c_str()); return false; }
    dev = d.value();
    name = p.value().name;
    tick_ns = lim.timestampPeriod;
    align_ubo = lim.minUniformBufferOffsetAlignment;
    queue = dev.get_queue(vkb::QueueType::graphics).value();
    family = dev.get_queue_index(vkb::QueueType::graphics).value();

    VmaAllocatorCreateInfo ac{};
    ac.instance = inst;
    ac.physicalDevice = p.value();
    ac.device = dev;
    ac.vulkanApiVersion = VK_API_VERSION_1_3;
    VK(vmaCreateAllocator(&ac, &vma));

    VkDescriptorSetLayoutBinding b[2 + TEX_SLOTS]{};
    for (uint32_t k = 0; k < 2 + TEX_SLOTS; k++)
        b[k] = {k, k < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo sl{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 2 + TEX_SLOTS, b};
    VK(vkCreateDescriptorSetLayout(dev, &sl, nullptr, &set_layout));
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &set_layout;
    VK(vkCreatePipelineLayout(dev, &pl, nullptr, &pipe_layout));
    VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO}; // nearest: shaders only use texelFetch
    VK(vkCreateSampler(dev, &sc, nullptr, &sampler));

    for (auto& f : frames) {
        VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        cp.queueFamilyIndex = family;
        VK(vkCreateCommandPool(dev, &cp, nullptr, &f.pool));
        VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, f.pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
        VK(vkAllocateCommandBuffers(dev, &ca, &f.cmd));
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
        VK(vkCreateFence(dev, &fc, nullptr, &f.fence));
        f.acquired = make_semaphore();
        VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2 * MAX_PASSES},
                                      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, TEX_SLOTS * MAX_PASSES}};
        VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, MAX_PASSES, 2, ps};
        VK(vkCreateDescriptorPool(dev, &dp, nullptr, &f.desc));
        VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qp.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qp.queryCount = 2 * MAX_PASSES;
        VK(vkCreateQueryPool(dev, &qp, nullptr, &f.query));
        void* ptr;
        f.ring = make_buffer(RING, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, false, f.ring_mem, &ptr);
        f.ring_ptr = static_cast<char*>(ptr);
        f.used = 0;
        f.passes = 0;
    }

    if (!win) {
        images[SCREEN] = make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        return true;
    }
    if (!make_swapchain()) return false;
    ImGui_ImplSDL3_InitForVulkan(win);
    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = VK_API_VERSION_1_3;
    ii.Instance = inst;
    ii.PhysicalDevice = p.value();
    ii.Device = dev;
    ii.QueueFamily = family;
    ii.Queue = queue;
    ii.DescriptorPoolSize = 16;
    ii.MinImageCount = 2;
    ii.ImageCount = uint32_t(swap_images.size());
    ii.UseDynamicRendering = true;
    auto& pr = ii.PipelineInfoMain.PipelineRenderingCreateInfo;
    pr.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    pr.colorAttachmentCount = 1;
    pr.pColorAttachmentFormats = &swap.image_format;
    return ImGui_ImplVulkan_Init(&ii);
}

void shutdown() {
    if (!dev.device) return;
    vkDeviceWaitIdle(dev);
    if (win) {
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        images[SCREEN] = {}; // borrowed from swap_images, which is freed below
    }
    for (auto& d : dead) destroy(d.img);
    for (auto& i : images) destroy(i);
    for (auto& i : swap_images) vkDestroyImageView(dev, i.view, nullptr);
    for (auto s : rendered) vkDestroySemaphore(dev, s, nullptr);
    for (auto p : pipes) vkDestroyPipeline(dev, p, nullptr);
    for (auto& f : frames) {
        vkDestroyCommandPool(dev, f.pool, nullptr);
        vkDestroyFence(dev, f.fence, nullptr);
        vkDestroySemaphore(dev, f.acquired, nullptr);
        vkDestroyDescriptorPool(dev, f.desc, nullptr);
        vkDestroyQueryPool(dev, f.query, nullptr);
        vmaDestroyBuffer(vma, f.ring, f.ring_mem);
    }
    vkDestroySampler(dev, sampler, nullptr);
    vkDestroyPipelineLayout(dev, pipe_layout, nullptr);
    vkDestroyDescriptorSetLayout(dev, set_layout, nullptr);
    vmaDestroyAllocator(vma);
    vkb::destroy_swapchain(swap);
    vkb::destroy_device(dev);
    if (surface) vkb::destroy_surface(inst, surface);
    vkb::destroy_instance(inst);
}

Tex texture(int w, int h, Fmt fmt, const void* pixels) {
    VkFormat f = format(fmt);
    VkImageUsageFlags u = VK_IMAGE_USAGE_SAMPLED_BIT;
    u |= pixels ? VK_IMAGE_USAGE_TRANSFER_DST_BIT
                : fmt == Fmt::D32 ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (fmt == Fmt::Screen) u |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // for read()
    Image i = make_image(w, h, f, u);
    if (pixels) {
        VkDeviceSize n = VkDeviceSize(w) * h * (fmt == Fmt::R16UI ? 2 : fmt == Fmt::Screen ? 4 : 8);
        VmaAllocation mem;
        void* ptr;
        VkBuffer b = make_buffer(n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false, mem, &ptr);
        std::memcpy(ptr, pixels, n);
        vmaFlushAllocation(vma, mem, 0, n);
        run_now([&](VkCommandBuffer c) {
            to_layout(c, i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            VkBufferImageCopy r{};
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            r.imageExtent = {uint32_t(w), uint32_t(h), 1};
            vkCmdCopyBufferToImage(c, b, i.img, i.layout, 1, &r);
            to_layout(c, i, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        });
        vmaDestroyBuffer(vma, b, mem);
    }
    for (size_t k = 2; k < images.size(); k++)
        if (!images[k].img) { images[k] = i; return Tex(k); }
    images.push_back(i);
    return Tex(images.size() - 1);
}

void release(Tex t) { // the GPU may still be using it, so destroy it a few frames later
    if (t <= SCREEN || !images[t].img) return;
    dead.push_back({images[t], FRAMES + 1});
    images[t] = {};
}

Pipe pipeline(Shader vs, Shader fs, Fmt color, Mode mode) {
    const bool depth = mode != Mode::Plain;
    VkPipelineShaderStageCreateInfo st[2]{};
    for (int k = 0; k < 2; k++) {
        st[k].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[k].stage = k ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        st[k].module = module(k ? fs : vs);
        st[k].pName = "main";
    }
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.cullMode = mode == Mode::Solid ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = ds.depthWriteEnable = depth;
    ds.depthCompareOp = VK_COMPARE_OP_GREATER;
    VkPipelineColorBlendAttachmentState ba{};
    ba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, dyn};
    VkFormat cf = format(color);
    VkPipelineRenderingCreateInfo r{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    r.colorAttachmentCount = 1;
    r.pColorAttachmentFormats = &cf;
    r.depthAttachmentFormat = depth ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_UNDEFINED;
    VkGraphicsPipelineCreateInfo g{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &r};
    g.stageCount = 2;
    g.pStages = st;
    g.pVertexInputState = &vi;
    g.pInputAssemblyState = &ia;
    g.pViewportState = &vp;
    g.pRasterizationState = &rs;
    g.pMultisampleState = &ms;
    g.pDepthStencilState = &ds;
    g.pColorBlendState = &cb;
    g.pDynamicState = &dy;
    g.layout = pipe_layout;
    VkPipeline out;
    VK(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &g, nullptr, &out));
    for (auto& s : st) vkDestroyShaderModule(dev, s.module, nullptr);
    pipes.push_back(out);
    return Pipe(pipes.size() - 1);
}

bool begin_frame(int& w, int& h) {
    Frame& f = frames[cur];
    VK(vkWaitForFences(dev, 1, &f.fence, VK_TRUE, UINT64_MAX));
    if (f.passes) {
        uint64_t t[2 * MAX_PASSES];
        if (vkGetQueryPoolResults(dev, f.query, 0, uint32_t(2 * f.passes), sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            times.clear();
            for (int k = 0; k < f.passes; k++) times.push_back(float(t[2 * k + 1] - t[2 * k]) * tick_ns * 1e-6f);
        }
    }
    for (size_t k = 0; k < dead.size();)
        if (--dead[k].frames <= 0) { destroy(dead[k].img); dead.erase(dead.begin() + long(k)); } else k++;
    if (win) {
        int pw, ph;
        SDL_GetWindowSizeInPixels(win, &pw, &ph);
        if (swap_stale || uint32_t(pw) != swap.extent.width || uint32_t(ph) != swap.extent.height)
            if (!make_swapchain()) return false;
        VkResult r = vkAcquireNextImageKHR(dev, swap, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &swap_index);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) { swap_stale = true; return false; }
        if (r != VK_SUBOPTIMAL_KHR) check(r, "vkAcquireNextImageKHR");
        images[SCREEN] = swap_images[swap_index];
    }
    VK(vkResetFences(dev, 1, &f.fence));
    VK(vkResetCommandPool(dev, f.pool, 0));
    VK(vkResetDescriptorPool(dev, f.desc, 0));
    f.used = 0;
    f.passes = 0;
    VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    VK(vkBeginCommandBuffer(f.cmd, &b));
    vkCmdResetQueryPool(f.cmd, f.query, 0, 2 * MAX_PASSES);
    images[SCREEN].layout = VK_IMAGE_LAYOUT_UNDEFINED;
    w = images[SCREEN].w;
    h = images[SCREEN].h;
    return true;
}

Slice uniform(const void* data, size_t bytes) {
    Frame& f = frames[cur];
    VkDeviceSize at = (f.used + align_ubo - 1) / align_ubo * align_ubo;
    if (at + bytes > RING) { std::fprintf(stderr, "Uniform ring is full\n"); std::exit(1); }
    std::memcpy(f.ring_ptr + at, data, bytes);
    f.used = at + bytes;
    return {uint32_t(at), uint32_t(bytes)};
}

void pass(const Pass& p) {
    Frame& f = frames[cur];
    if (f.passes >= MAX_PASSES) { std::fprintf(stderr, "Too many passes\n"); std::exit(1); }
    Image& color = images[p.color];
    Image* depth = p.depth ? &images[p.depth] : nullptr;
    for (Tex t : p.tex)
        if (t) to_layout(f.cmd, images[t], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    to_layout(f.cmd, color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, !p.keep);
    if (depth) to_layout(f.cmd, *depth, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, !p.keep);

    VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, f.desc, 1, &set_layout};
    VkDescriptorSet set;
    VK(vkAllocateDescriptorSets(dev, &a, &set));
    VkDescriptorBufferInfo bi[2];
    VkDescriptorImageInfo ii[TEX_SLOTS];
    VkWriteDescriptorSet wr[2 + TEX_SLOTS];
    uint32_t n = 0;
    auto put = [&](uint32_t slot, VkDescriptorType type) -> VkWriteDescriptorSet& {
        wr[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        wr[n].dstSet = set;
        wr[n].dstBinding = slot;
        wr[n].descriptorCount = 1;
        wr[n].descriptorType = type;
        return wr[n++];
    };
    for (uint32_t k = 0; k < 2; k++)
        if (p.uniforms[k].size) {
            bi[k] = {f.ring, p.uniforms[k].offset, p.uniforms[k].size};
            put(k, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER).pBufferInfo = &bi[k];
        }
    for (uint32_t k = 0; k < TEX_SLOTS; k++)
        if (p.tex[k]) {
            ii[k] = {sampler, images[p.tex[k]].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            put(2 + k, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER).pImageInfo = &ii[k];
        }
    vkUpdateDescriptorSets(dev, n, wr, 0, nullptr);

    uint32_t q = uint32_t(2 * f.passes++);
    vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f.query, q);
    begin_rendering(f.cmd, color, depth, p.w, p.h, p.keep ? VK_ATTACHMENT_LOAD_OP_LOAD : depth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    VkViewport vp{0, 0, float(p.w), float(p.h), 0, 1};
    VkRect2D sc{{0, 0}, {uint32_t(p.w), uint32_t(p.h)}};
    vkCmdSetViewport(f.cmd, 0, 1, &vp);
    vkCmdSetScissor(f.cmd, 0, 1, &sc);
    vkCmdBindPipeline(f.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes[p.pipe]);
    vkCmdBindDescriptorSets(f.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe_layout, 0, 1, &set, 0, nullptr);
    vkCmdDraw(f.cmd, uint32_t(p.verts), uint32_t(p.instances), 0, 0);
    vkCmdEndRendering(f.cmd);
    vkCmdWriteTimestamp2(f.cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, f.query, q + 1);
}

void ui_event(const SDL_Event& e) { ImGui_ImplSDL3_ProcessEvent(&e); }

void ui_new_frame() {
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void end_frame() {
    Frame& f = frames[cur];
    Image& s = images[SCREEN];
    if (win) {
        ImGui::Render();
        to_layout(f.cmd, s, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        begin_rendering(f.cmd, s, nullptr, s.w, s.h, VK_ATTACHMENT_LOAD_OP_LOAD);
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), f.cmd);
        vkCmdEndRendering(f.cmd);
        to_layout(f.cmd, s, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    }
    vmaFlushAllocation(vma, f.ring_mem, 0, f.used);
    VK(vkEndCommandBuffer(f.cmd));
    VkCommandBufferSubmitInfo c{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
    c.commandBuffer = f.cmd;
    VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}, sig = wait;
    wait.stageMask = sig.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
    si.commandBufferInfoCount = 1;
    si.pCommandBufferInfos = &c;
    if (win) {
        wait.semaphore = f.acquired;
        sig.semaphore = rendered[swap_index];
        si.waitSemaphoreInfoCount = si.signalSemaphoreInfoCount = 1;
        si.pWaitSemaphoreInfos = &wait;
        si.pSignalSemaphoreInfos = &sig;
    }
    VK(vkQueueSubmit2(queue, 1, &si, f.fence));
    if (win) {
        VkPresentInfoKHR p{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        p.waitSemaphoreCount = 1;
        p.pWaitSemaphores = &rendered[swap_index];
        p.swapchainCount = 1;
        p.pSwapchains = &swap.swapchain;
        p.pImageIndices = &swap_index;
        VkResult r = vkQueuePresentKHR(queue, &p);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) swap_stale = true;
        else check(r, "vkQueuePresentKHR");
    }
    cur = (cur + 1) % FRAMES;
}

const std::vector<float>& pass_ms() { return times; }

std::vector<uint8_t> read(Tex t) {
    Image& s = images[t];
    std::vector<uint8_t> out(size_t(s.w) * s.h * 4);
    if (win && t == SCREEN) return {}; // already handed over for display
    VK(vkDeviceWaitIdle(dev));
    VmaAllocation mem;
    void* ptr;
    VkBuffer b = make_buffer(out.size(), VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, mem, &ptr);
    run_now([&](VkCommandBuffer c) {
        to_layout(c, s, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy r{};
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        r.imageExtent = {uint32_t(s.w), uint32_t(s.h), 1};
        vkCmdCopyImageToBuffer(c, s.img, s.layout, b, 1, &r);
        VkMemoryBarrier2 m{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, nullptr, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                           VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &m;
        vkCmdPipelineBarrier2(c, &d);
    });
    vmaInvalidateAllocation(vma, mem, 0, out.size());
    std::memcpy(out.data(), ptr, out.size());
    vmaDestroyBuffer(vma, b, mem);
    for (size_t i = 0; i < out.size(); i += 4) {
        if (s.fmt == VK_FORMAT_B8G8R8A8_UNORM) std::swap(out[i], out[i + 2]);
        out[i + 3] = 255;
    }
    return out;
}

int error_count() { return errors; }
const char* device_name() { return name.c_str(); }

}
