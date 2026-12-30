// Domain: rendering
#include "velox/render/renderer.h"

#include "canvas.h"
#include "glyph_atlas.h"
#include "instance.h"
#include "velox/base/log.h"
#include "velox/base/marks.h"

#include <pictor/surface/vulkan_context.h>

#include <lorica/contracts.hpp>
#include <tracy/Tracy.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <span>
#include <string>
#include <thread>
#include <utility>

namespace velox::render {
namespace {

using scene::Color;
using scene::Item;
using scene::Rect;

constexpr std::uint32_t kVertexShader[] =
#include "scene.vert.inc"
    ;
constexpr std::uint32_t kFragmentShader[] =
#include "scene.frag.inc"
    ;

bool ok(VkResult result, std::string_view what) {
    if (result == VK_SUCCESS) return true;
    base::log_error("Vulkan: " + std::string(what) + " failed (" +
                    std::to_string(static_cast<int>(result)) + ")");
    return false;
}

class SurfaceProvider final : public pictor::ISurfaceProvider {
public:
    SurfaceProvider(Surface surface, bool vsync) : surface_(std::move(surface)), vsync_(vsync) {}

    [[nodiscard]] std::pair<std::uint32_t, std::uint32_t> size() const { return size_; }
    /// ウィンドウの大きさを読む。ウィンドウを持つスレッドから呼ぶ。
    std::pair<std::uint32_t, std::uint32_t> measure() { return size_ = surface_.size(); }
    [[nodiscard]] Surface& surface() noexcept { return surface_; }
    [[nodiscard]] pictor::NativeWindowHandle get_native_handle() const override {
        note("vk_instance");
        pictor::NativeWindowHandle handle;
        switch (surface_.type) {
            case Surface::Type::Win32:
                handle.type = pictor::NativeWindowHandle::Type::Win32;
                handle.win32 = {surface_.window, surface_.display};
                break;
            case Surface::Type::Xlib:
                handle.type = pictor::NativeWindowHandle::Type::Xlib;
                handle.xlib = {surface_.display, surface_.xid};
                break;
            case Surface::Type::Wayland:
                handle.type = pictor::NativeWindowHandle::Type::Wayland;
                handle.wayland = {surface_.display, surface_.window};
                break;
        }
        return handle;
    }
    [[nodiscard]] pictor::SwapchainConfig get_swapchain_config() const override {
        note("vk_device");
        return {size_.first, size_.second, vsync_, 3};
    }
    std::uint32_t get_required_instance_extensions(const char** out,
                                                   std::uint32_t count) const override {
        if (count < 2) return 0;
        steps_ = 1; // ここからインスタンスを作り始める
        out[0] = VK_KHR_SURFACE_EXTENSION_NAME;
        switch (surface_.type) {
            case Surface::Type::Win32: out[1] = "VK_KHR_win32_surface"; break;
            case Surface::Type::Xlib: out[1] = "VK_KHR_xlib_surface"; break;
            case Surface::Type::Wayland: out[1] = "VK_KHR_wayland_surface"; break;
        }
        return 2;
    }

private:
    /// Pictor が聞きに来る順から、用意がどこまで進んだかを残す。
    void note(std::string_view name) const {
        const int step = name == "vk_instance" ? 1 : 2;
        if (steps_ != step) return;
        base::mark(name);
        ++steps_;
    }

    Surface surface_;
    std::pair<std::uint32_t, std::uint32_t> size_;
    bool vsync_;
    mutable int steps_ = 0;
};

/// CPU から書ける GPU のバッファ。足りなくなったら作り直す。
struct HostBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    std::byte* data = nullptr;
    VkDeviceSize capacity = 0;
};

struct Flight {
    HostBuffer instances;
    HostBuffer staging;
    VkDescriptorSet set = VK_NULL_HANDLE;
};

} // namespace

std::string_view to_string(RenderError error) noexcept {
    switch (error) {
        case RenderError::VulkanUnavailable:
            return "Vulkan を使えません。グラフィックスドライバーを確認してください";
        case RenderError::OutOfMemory: return "描画に使うメモリが足りません";
        case RenderError::DeviceLost: return "グラフィックスドライバーが停止しました";
    }
    std::unreachable();
}

struct Renderer::Impl {
    Impl(Surface surface, base::JobPool& pool, Config config)
        : config(std::move(config)),
          provider(std::move(surface), this->config.vsync),
          jobs(pool),
          atlas(pool) {}
    ~Impl() {
        if (starter.joinable()) starter.join();
        destroy();
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    Config config;
    SurfaceProvider provider;
    base::JobPool& jobs;
    Canvas canvas;
    std::atomic<Stage> stage = Stage::Cpu; // Starting の間は、GPU の物に starter だけが触る
    bool on_gpu = false;                   // 描く側が GPU に替わったか
    std::thread starter;
    pictor::VulkanContext context;
    GlyphAtlas atlas;
    VkDevice device = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory image_memory = VK_NULL_HANDLE;
    VkImageView image_view = VK_NULL_HANDLE;
    bool image_ready = false; // 最初の写しでレイアウトを決めたか
    std::vector<Flight> flights;
    std::vector<Instance> instances;
    bool size_changed = false;

    [[nodiscard]] bool init();
    void start();
    /// GPU の用意ができていれば、描く側を替える。
    void take_gpu();
    void fall_back();
    [[nodiscard]] std::expected<FrameReport, RenderError> draw_cpu(const scene::Scene& scene,
                                                                   std::uint32_t width,
                                                                   std::uint32_t height);
    [[nodiscard]] std::expected<FrameReport, RenderError> draw_gpu(const scene::Scene& scene);
    [[nodiscard]] bool init_descriptors();
    [[nodiscard]] bool init_image();
    [[nodiscard]] bool init_pipeline();
    void destroy() noexcept;

    [[nodiscard]] std::uint32_t memory_type(std::uint32_t allowed,
                                            VkMemoryPropertyFlags wanted) const;
    [[nodiscard]] bool reserve(HostBuffer& buffer, VkDeviceSize size,
                               VkBufferUsageFlags usage) const;
    void release(HostBuffer& buffer) const noexcept;

    std::size_t build(const scene::Scene& scene);
    [[nodiscard]] bool record(VkCommandBuffer commands, std::uint32_t index, Flight& flight,
                              Color background);
    [[nodiscard]] bool copy_glyphs(VkCommandBuffer commands, Flight& flight);
};

void Renderer::Impl::start() {
    if (starter.joinable()) starter.join();
    stage.store(Stage::Starting, std::memory_order_release);
    starter = std::thread([this] {
        const bool ready = init();
        base::mark(ready ? "gpu_ready" : "gpu_failed");
        // しまってある間は作れないので、次に描くときにやり直す。
        const bool hidden = !ready && provider.surface().size().first == 0;
        stage.store(ready    ? Stage::Gpu
                    : hidden ? Stage::Cpu
                             : Stage::Failed,
                    std::memory_order_release);
        if (config.settled) config.settled();
    });
}

void Renderer::Impl::take_gpu() {
    if (on_gpu || stage.load(std::memory_order_acquire) != Stage::Gpu) return;
    on_gpu = true;
    atlas.keep_page(false);
    canvas = {};
    if (const auto& show = provider.surface().show_pixels) show({}, 0, 0);
    const auto extent = context.swapchain_extent();
    size_changed = std::pair{extent.width, extent.height} != provider.measure();
}

void Renderer::Impl::fall_back() {
    destroy();
    on_gpu = false;
    stage.store(Stage::Failed, std::memory_order_release);
    atlas.keep_page(true);
}

bool Renderer::Impl::init() {
    pictor::VulkanContextConfig context_config;
    context_config.app_name = "Velox";
    context_config.validation = config.validation;
    if (!context.initialize(&provider, context_config)) return false;
    base::mark("vk_swapchain");
    device = context.device();
    return init_image() && init_descriptors() && init_pipeline();
}

void Renderer::Impl::destroy() noexcept {
    if (device == VK_NULL_HANDLE) return;
    context.device_wait_idle();
    for (auto& flight : flights) {
        release(flight.instances);
        release(flight.staging);
    }
    vkDestroyPipeline(device, pipeline, nullptr);
    vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
    vkDestroyDescriptorPool(device, pool, nullptr);
    vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
    vkDestroySampler(device, sampler, nullptr);
    vkDestroyImageView(device, image_view, nullptr);
    vkDestroyImage(device, image, nullptr);
    vkFreeMemory(device, image_memory, nullptr);
    flights.clear();
    image_ready = false;
    context.shutdown();
    device = VK_NULL_HANDLE;
}

std::uint32_t Renderer::Impl::memory_type(std::uint32_t allowed,
                                          VkMemoryPropertyFlags wanted) const {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(context.physical_device(), &properties);
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        const bool usable = (allowed & 1U << i) != 0;
        if (usable && (properties.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
    }
    return UINT32_MAX;
}

void Renderer::Impl::release(HostBuffer& buffer) const noexcept {
    if (buffer.data != nullptr) vkUnmapMemory(device, buffer.memory);
    vkDestroyBuffer(device, buffer.buffer, nullptr);
    vkFreeMemory(device, buffer.memory, nullptr);
    buffer = {};
}

bool Renderer::Impl::reserve(HostBuffer& buffer, VkDeviceSize size,
                             VkBufferUsageFlags usage) const {
    if (size <= buffer.capacity) return true;
    release(buffer);
    const VkDeviceSize capacity = std::bit_ceil(std::max<VkDeviceSize>(size, 65536));
    VkBufferCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    info.size = capacity;
    info.usage = usage;
    if (!ok(vkCreateBuffer(device, &info, nullptr, &buffer.buffer), "create buffer")) return false;
    VkMemoryRequirements needs{};
    vkGetBufferMemoryRequirements(device, buffer.buffer, &needs);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = needs.size;
    allocation.memoryTypeIndex =
        memory_type(needs.memoryTypeBits,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* data = nullptr;
    if (allocation.memoryTypeIndex == UINT32_MAX ||
        !ok(vkAllocateMemory(device, &allocation, nullptr, &buffer.memory), "allocate buffer") ||
        !ok(vkBindBufferMemory(device, buffer.buffer, buffer.memory, 0), "bind buffer") ||
        !ok(vkMapMemory(device, buffer.memory, 0, VK_WHOLE_SIZE, 0, &data), "map buffer")) {
        release(buffer);
        return false;
    }
    buffer.data = static_cast<std::byte*>(data);
    buffer.capacity = capacity;
    return true;
}

bool Renderer::Impl::init_image() {
    VkImageCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = VK_FORMAT_R8_UNORM;
    info.extent = {GlyphAtlas::kSide, GlyphAtlas::kSide, 1};
    info.mipLevels = 1;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!ok(vkCreateImage(device, &info, nullptr, &image), "create glyph image")) return false;
    VkMemoryRequirements needs{};
    vkGetImageMemoryRequirements(device, image, &needs);
    VkMemoryAllocateInfo allocation{};
    allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize = needs.size;
    allocation.memoryTypeIndex =
        memory_type(needs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (allocation.memoryTypeIndex == UINT32_MAX ||
        !ok(vkAllocateMemory(device, &allocation, nullptr, &image_memory),
            "allocate glyph image") ||
        !ok(vkBindImageMemory(device, image, image_memory, 0), "bind glyph image")) {
        return false;
    }
    VkImageViewCreateInfo view{};
    view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view.image = image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = info.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkSamplerCreateInfo sampling{};
    sampling.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    return ok(vkCreateImageView(device, &view, nullptr, &image_view), "create glyph view") &&
           ok(vkCreateSampler(device, &sampling, nullptr, &sampler), "create sampler");
}

bool Renderer::Impl::init_descriptors() {
    std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT,
                   nullptr};
    VkDescriptorSetLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layout.bindingCount = static_cast<std::uint32_t>(bindings.size());
    layout.pBindings = bindings.data();
    if (!ok(vkCreateDescriptorSetLayout(device, &layout, nullptr, &set_layout),
            "create descriptor layout"))
        return false;
    const std::uint32_t count = context.frames_in_flight();
    const std::array<VkDescriptorPoolSize, 2> sizes{
        {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, count},
         {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count}}};
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = count;
    pool_info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    pool_info.pPoolSizes = sizes.data();
    if (!ok(vkCreateDescriptorPool(device, &pool_info, nullptr, &pool), "create descriptor pool"))
        return false;
    flights.resize(count);
    for (auto& flight : flights) {
        VkDescriptorSetAllocateInfo allocation{};
        allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocation.descriptorPool = pool;
        allocation.descriptorSetCount = 1;
        allocation.pSetLayouts = &set_layout;
        if (!ok(vkAllocateDescriptorSets(device, &allocation, &flight.set), "allocate descriptors"))
            return false;
        const VkDescriptorImageInfo sampled{sampler, image_view,
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = flight.set;
        write.dstBinding = 1;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &sampled;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }
    return true;
}

bool Renderer::Impl::init_pipeline() {
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, 2 * sizeof(float)};
    VkPipelineLayoutCreateInfo layout{};
    layout.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &set_layout;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    if (!ok(vkCreatePipelineLayout(device, &layout, nullptr, &pipeline_layout),
            "create pipeline layout"))
        return false;

    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    const auto add_stage = [&](std::size_t i, VkShaderStageFlagBits stage,
                               std::span<const std::uint32_t> code) {
        VkShaderModuleCreateInfo module{};
        module.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module.codeSize = code.size_bytes();
        module.pCode = code.data();
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage = stage;
        stages[i].pName = "main";
        return ok(vkCreateShaderModule(device, &module, nullptr, &stages[i].module),
                  "create shader");
    };
    VkPipelineVertexInputStateCreateInfo vertex{};
    vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{};
    samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{};
    blend.blendEnable = VK_TRUE;
    blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo blending{};
    blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blending.attachmentCount = 1;
    blending.pAttachments = &blend;
    const std::array<VkDynamicState, 2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,
                                                       VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(dynamic_states.size());
    dynamic.pDynamicStates = dynamic_states.data();

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &vertex;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pColorBlendState = &blending;
    info.pDynamicState = &dynamic;
    info.layout = pipeline_layout;
    info.renderPass = context.default_render_pass();
    const bool created =
        add_stage(0, VK_SHADER_STAGE_VERTEX_BIT, kVertexShader) &&
        add_stage(1, VK_SHADER_STAGE_FRAGMENT_BIT, kFragmentShader) &&
        ok(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
           "create pipeline");
    for (const auto& shader : stages) vkDestroyShaderModule(device, shader.module, nullptr);
    return created;
}

std::size_t Renderer::Impl::build(const scene::Scene& scene) {
    atlas.prepare(scene.items());
    instances.clear();
    std::size_t glyphs = 0;
    for (const auto& item : scene.items()) {
        const Rect& clip = scene.clips()[item.clip];
        Instance out{};
        out.color = std::bit_cast<std::uint32_t>(item.color);
        Rect rect = item.rect;
        if (item.kind == Item::Kind::Glyph) {
            const GlyphSlot& slot = atlas.find(item.codepoint, item.size);
            if (slot.width == 0) continue;
            // 割り当てた幅より細い字形は中央に寄せる。ピクセルに揃えて、にじませない。
            const float slack =
                item.rect.width > slot.advance ? (item.rect.width - slot.advance) / 2 : 0;
            rect = {std::floor(item.rect.x + slack + 0.5F) + slot.left,
                    std::floor(item.rect.y + 0.5F) - slot.top, static_cast<float>(slot.width),
                    static_cast<float>(slot.height)};
            out.kind = 1;
            out.u = slot.u;
            out.v = slot.v;
            ++glyphs;
        } else {
            out.u = std::min(item.size, std::min(rect.width, rect.height) / 2);
        }
        const Rect seen = intersect(rect, clip);
        if (seen.width <= 0 || seen.height <= 0) {
            glyphs -= item.kind == Item::Kind::Glyph ? 1 : 0;
            continue;
        }
        if (item.kind == Item::Kind::Glyph) {
            out.u += seen.x - rect.x;
            out.v += seen.y - rect.y;
        } else if (seen != rect) {
            out.u = 0; // 端で切れた塗りは角を丸めない
        }
        out.x = seen.x;
        out.y = seen.y;
        out.width = seen.width;
        out.height = seen.height;
        instances.push_back(out);
    }
    return glyphs;
}

bool Renderer::Impl::copy_glyphs(VkCommandBuffer commands, Flight& flight) {
    const auto uploads = atlas.take_uploads();
    if (uploads.empty() && image_ready) return true;
    VkDeviceSize total = 0;
    for (const auto& upload : uploads) total += (upload.pixels.size() + 3) & ~VkDeviceSize{3};
    if (!reserve(flight.staging, std::max<VkDeviceSize>(total, 4),
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT))
        return false;
    std::vector<VkBufferImageCopy> regions;
    regions.reserve(uploads.size());
    VkDeviceSize at = 0;
    for (const auto& upload : uploads) {
        std::memcpy(flight.staging.data + at, upload.pixels.data(), upload.pixels.size());
        VkBufferImageCopy region{};
        region.bufferOffset = at;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageOffset = {upload.u, upload.v, 0};
        region.imageExtent = {upload.width, upload.height, 1};
        regions.push_back(region);
        at += (upload.pixels.size() + 3) & ~VkDeviceSize{3};
    }
    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout =
        image_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcAccessMask = image_ready ? VK_ACCESS_SHADER_READ_BIT : 0;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    if (!regions.empty()) {
        vkCmdCopyBufferToImage(commands, flight.staging.buffer, image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               static_cast<std::uint32_t>(regions.size()), regions.data());
    }
    barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                         &barrier);
    image_ready = true;
    return true;
}

bool Renderer::Impl::record(VkCommandBuffer commands, std::uint32_t index, Flight& flight,
                            Color background) {
    // 作り直したバッファが前と同じハンドルになることがあるので、大きさで見分ける。
    const VkDeviceSize before = flight.instances.capacity;
    const VkDeviceSize size =
        std::max<VkDeviceSize>(instances.size() * sizeof(Instance), sizeof(Instance));
    if (!reserve(flight.instances, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) return false;
    if (flight.instances.capacity != before) {
        const VkDescriptorBufferInfo storage{flight.instances.buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = flight.set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &storage;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }
    if (!instances.empty())
        std::memcpy(flight.instances.data, instances.data(), instances.size() * sizeof(Instance));

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!ok(vkResetCommandBuffer(commands, 0), "reset commands") ||
        !ok(vkBeginCommandBuffer(commands, &begin), "begin commands")) {
        return false;
    }
    if (!copy_glyphs(commands, flight)) return false;
    const VkExtent2D extent = context.swapchain_extent();
    const auto linear = [](std::uint8_t value) {
        const float c = static_cast<float>(value) / 255.0F;
        return c <= 0.04045F ? c / 12.92F : std::pow((c + 0.055F) / 1.055F, 2.4F);
    };
    VkClearValue clear{};
    clear.color = {{linear(background.r), linear(background.g), linear(background.b), 1.0F}};
    VkRenderPassBeginInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    pass.renderPass = context.default_render_pass();
    pass.framebuffer = context.framebuffers()[index];
    pass.renderArea = {{0, 0}, extent};
    pass.clearValueCount = 1;
    pass.pClearValues = &clear;
    vkCmdBeginRenderPass(commands, &pass, VK_SUBPASS_CONTENTS_INLINE);
    if (!instances.empty()) {
        const auto width = static_cast<float>(extent.width);
        const auto height = static_cast<float>(extent.height);
        const VkViewport viewport{0, 0, width, height, 0, 1};
        const std::array<float, 2> scale{2.0F / width, 2.0F / height};
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &pass.renderArea);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout, 0, 1,
                                &flight.set, 0, nullptr);
        vkCmdPushConstants(commands, pipeline_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(scale),
                           scale.data());
        vkCmdDraw(commands, 4, static_cast<std::uint32_t>(instances.size()), 0, 0);
    }
    vkCmdEndRenderPass(commands);
    return ok(vkEndCommandBuffer(commands), "end commands");
}

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Renderer::~Renderer() = default;
Renderer::Renderer(Renderer&&) noexcept = default;
Renderer& Renderer::operator=(Renderer&&) noexcept = default;

std::expected<Renderer, RenderError> Renderer::create(Surface surface, base::JobPool& pool,
                                                      const Config& config) {
    auto impl = std::make_unique<Impl>(std::move(surface), pool, config);
    impl->provider.measure();
    if (impl->provider.surface().show_pixels) {
        impl->atlas.keep_page(true);
    } else {
        if (!impl->init()) return std::unexpected(RenderError::VulkanUnavailable);
        impl->stage = Stage::Gpu;
        impl->on_gpu = true;
    }
    return Renderer(std::move(impl));
}

Renderer::Stage Renderer::stage() const noexcept {
    return impl_->stage.load(std::memory_order_acquire);
}
void Renderer::set_fonts(std::vector<std::shared_ptr<const FontSource>> faces) {
    impl_->atlas.set_faces(std::move(faces));
}
void Renderer::resized() noexcept { impl_->size_changed = true; }

std::expected<FrameReport, RenderError> Renderer::draw(const scene::Scene& scene) {
    ZoneScopedN("draw");
    auto& impl = *impl_;
    // 用意をしている間は、大きさも裏のスレッドが読む。
    const auto [width, height] =
        impl.stage == Stage::Starting ? impl.provider.surface().size() : impl.provider.measure();
    if (width == 0 || height == 0) return FrameReport{}; // 最小化している
    impl.take_gpu();
    if (impl.on_gpu) {
        auto report = impl.draw_gpu(scene);
        if (report || !impl.provider.surface().show_pixels) return report;
        base::log_error("Vulkan が止まったので、CPU で描きます");
        impl.fall_back();
        if (impl.config.settled) impl.config.settled();
    }
    return impl.draw_cpu(scene, width, height);
}

std::expected<FrameReport, RenderError> Renderer::Impl::draw_cpu(const scene::Scene& scene,
                                                                 std::uint32_t width,
                                                                 std::uint32_t height) {
    FrameReport report;
    const auto begin = base::Clock::now();
    report.glyphs = build(scene);
    const auto built = base::Clock::now();
    report.glyph_ms = base::elapsed_ms(begin, built);
    canvas.draw(instances, atlas.page(), GlyphAtlas::kSide, scene.background(), width, height,
                jobs);
    const auto painted = base::Clock::now();
    report.submit_ms = base::elapsed_ms(built, painted);
    report.presented = provider.surface().show_pixels(canvas.pixels(), width, height);
    report.end = base::Clock::now();
    report.present_ms = base::elapsed_ms(painted, report.end);
    report.width = width;
    report.height = height;
    const Stage now = stage.load(std::memory_order_acquire);
    if (now == Stage::Failed) static_cast<void>(atlas.take_uploads()); // 写す先はもう無い
    if (now == Stage::Cpu) start();
    if (report.presented) return report;
    // CPU の画面を出せない環境では、GPU を待つしかない。
    if (starter.joinable()) starter.join();
    provider.surface().show_pixels = nullptr;
    take_gpu();
    if (!on_gpu) return std::unexpected(RenderError::VulkanUnavailable);
    return draw_gpu(scene);
}

std::expected<FrameReport, RenderError> Renderer::Impl::draw_gpu(const scene::Scene& scene) {
    FrameReport report;
    if (std::exchange(size_changed, false)) static_cast<void>(context.recreate_swapchain());

    const auto begin = base::Clock::now();
    report.glyphs = build(scene);
    const auto built = base::Clock::now();
    report.glyph_ms = base::elapsed_ms(begin, built);

    const auto acquired = context.acquire_frame();
    if (acquired.status == pictor::FrameStatus::DeviceLost ||
        acquired.status == pictor::FrameStatus::SurfaceLost ||
        acquired.status == pictor::FrameStatus::Error) {
        return std::unexpected(RenderError::DeviceLost);
    }
    if (!acquired.has_image()) return report;
    const auto ready = base::Clock::now();
    report.acquire_ms = base::elapsed_ms(built, ready);
    report.width = context.swapchain_extent().width;
    report.height = context.swapchain_extent().height;
    report.image = acquired.image_index;
    report.images = static_cast<std::uint32_t>(context.command_buffers().size());

    // 取得のときにこの番のフェンスを待っているので、この番のバッファは書き換えてよい。
    auto& flight = flights[context.current_frame()];
    const VkCommandBuffer commands = context.command_buffers()[acquired.image_index];
    if (!record(commands, acquired.image_index, flight, scene.background()))
        return std::unexpected(RenderError::OutOfMemory);
    const VkSemaphore wait = context.image_available_semaphore();
    const VkSemaphore signal = context.render_finished_semaphore();
    const VkPipelineStageFlags pipeline_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.waitSemaphoreCount = 1;
    submit.pWaitSemaphores = &wait;
    submit.pWaitDstStageMask = &pipeline_stage;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &commands;
    submit.signalSemaphoreCount = 1;
    submit.pSignalSemaphores = &signal;
    if (!ok(vkQueueSubmit(context.graphics_queue(), 1, &submit, context.in_flight_fence()),
            "submit")) {
        return std::unexpected(RenderError::DeviceLost);
    }
    const auto submitted = base::Clock::now();
    report.submit_ms = base::elapsed_ms(ready, submitted);

    const auto presented = context.present_frame(acquired.image_index);
    report.end = base::Clock::now();
    report.present_ms = base::elapsed_ms(submitted, report.end);
    if (presented.status == pictor::FrameStatus::DeviceLost ||
        presented.status == pictor::FrameStatus::SurfaceLost ||
        presented.status == pictor::FrameStatus::Error) {
        return std::unexpected(RenderError::DeviceLost);
    }
    report.presented =
        presented.status == pictor::FrameStatus::Ready && !presented.swapchain_recreated;
    if (acquired.recreate_requested || presented.recreate_requested) size_changed = true;
    return report;
}

} // namespace velox::render
