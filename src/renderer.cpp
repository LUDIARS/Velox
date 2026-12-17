#include "renderer.hpp"
#include <algorithm>
#include <cstring>
#include <tracy/Tracy.hpp>
namespace velox {
static constexpr uint32_t vert[] =
#include "text.vert.inc"
    ;
static constexpr uint32_t frag[] =
#include "text.frag.inc"
    ;
constexpr uint32_t side = 2048, atlas_bytes = side * side;
constexpr size_t instances =
    columns * height + 2; // text, cursor and scroll thumb
constexpr size_t capacity = atlas_bytes + instances * 32;
Renderer::~Renderer() {
  if (!device)
    return;
  vk.device_wait_idle();
  vkDestroyPipeline(device, pipeline, nullptr);
  vkDestroyPipelineLayout(device, layout, nullptr);
  vkDestroyDescriptorPool(device, pool, nullptr);
  vkDestroyDescriptorSetLayout(device, sets, nullptr);
  for (auto &u : uploads) {
    if (u.data)
      vkUnmapMemory(device, u.memory);
    vkDestroyBuffer(device, u.buffer, nullptr);
    vkFreeMemory(device, u.memory, nullptr);
  }
}
bool Renderer::init(pictor::ISurfaceProvider &surface) {
  font = fonts.load_from_file(VELOX_FONT);
  pictor::TextRasterizer::Config config{side, side, 18};
  if (!atlas.build_atlas(font, {{32, 126}}, config) || !vk.initialize(&surface))
    return false;
  device = vk.device();
  return init_buffers() && init_pipeline();
}
bool Renderer::init_buffers() {
  VkDescriptorSetLayoutBinding binding{
      0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
      VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_VERTEX_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo si{
      VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, 1,
      &binding};
  if (vkCreateDescriptorSetLayout(device, &si, nullptr, &sets))
    return false;
  VkDescriptorPoolSize size{binding.descriptorType, vk.frames_in_flight()};
  VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                nullptr,
                                0,
                                size.descriptorCount,
                                1,
                                &size};
  if (vkCreateDescriptorPool(device, &pi, nullptr, &pool))
    return false;
  VkPhysicalDeviceMemoryProperties props;
  vkGetPhysicalDeviceMemoryProperties(vk.physical_device(), &props);
  uploads.resize(size.descriptorCount);
  for (auto &u : uploads) {
    VkDescriptorSetAllocateInfo ai{
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, pool, 1,
        &sets};
    if (vkAllocateDescriptorSets(device, &ai, &u.set))
      return false;
    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = capacity;
    bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (vkCreateBuffer(device, &bi, nullptr, &u.buffer))
      return false;
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, u.buffer, &req);
    constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t i = 0;
    while (i < props.memoryTypeCount &&
           (!(req.memoryTypeBits & (1u << i)) ||
            (props.memoryTypes[i].propertyFlags & flags) != flags))
      ++i;
    if (i == props.memoryTypeCount)
      return false;
    VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr,
                            req.size, i};
    if (vkAllocateMemory(device, &mi, nullptr, &u.memory) ||
        vkBindBufferMemory(device, u.buffer, u.memory, 0) ||
        vkMapMemory(device, u.memory, 0, capacity, 0, &u.data))
      return false;
    VkDescriptorBufferInfo buffer{u.buffer, 0, capacity};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                               nullptr,
                               u.set,
                               0,
                               0,
                               1,
                               binding.descriptorType,
                               nullptr,
                               &buffer,
                               nullptr};
    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
  }
  return true;
}
bool Renderer::init_pipeline() {
  static_assert(sizeof(Glyph) == 32);
  VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                  nullptr,
                                  0,
                                  1,
                                  &sets,
                                  0,
                                  nullptr};
  if (vkCreatePipelineLayout(device, &info, nullptr, &layout))
    return false;
  VkPipelineShaderStageCreateInfo stages[2]{};
  auto module = [&](int i, VkShaderStageFlagBits type, const auto &code) {
    VkShaderModuleCreateInfo shader{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                    nullptr, 0, sizeof(code), code};
    stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[i].stage = type;
    stages[i].pName = "main";
    return vkCreateShaderModule(device, &shader, nullptr, &stages[i].module);
  };
  VkPipelineVertexInputStateCreateInfo vertex{};
  vertex.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};
  assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
  auto extent = vk.swapchain_extent();
  VkViewport port{0, 0, float(extent.width), float(extent.height), 0, 1};
  VkRect2D clip{{0, 0}, extent};
  VkPipelineViewportStateCreateInfo viewport{
      VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      nullptr,
      0,
      1,
      &port,
      1,
      &clip};
  VkPipelineRasterizationStateCreateInfo raster{};
  raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.lineWidth = 1;
  VkPipelineMultisampleStateCreateInfo samples{};
  samples.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState attachment{
      VK_TRUE,
      VK_BLEND_FACTOR_SRC_ALPHA,
      VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
      VK_BLEND_OP_ADD,
      VK_BLEND_FACTOR_ONE,
      VK_BLEND_FACTOR_ZERO,
      VK_BLEND_OP_ADD,
      15};
  VkPipelineColorBlendStateCreateInfo blend{};
  blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  blend.attachmentCount = 1;
  blend.pAttachments = &attachment;
  VkGraphicsPipelineCreateInfo p{};
  p.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  p.stageCount = 2;
  p.pStages = stages;
  p.pVertexInputState = &vertex;
  p.pInputAssemblyState = &assembly;
  p.pViewportState = &viewport;
  p.pRasterizationState = &raster;
  p.pMultisampleState = &samples;
  p.pColorBlendState = &blend;
  p.layout = layout;
  p.renderPass = vk.default_render_pass();
  bool ok = !module(0, VK_SHADER_STAGE_VERTEX_BIT, vert) &&
            !module(1, VK_SHADER_STAGE_FRAGMENT_BIT, frag) &&
            !vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &p, nullptr,
                                       &pipeline);
  for (auto &stage : stages)
    vkDestroyShaderModule(device, stage.module, nullptr);
  return ok;
}
size_t Renderer::place(const View &view, double progress) {
  glyphs.clear();
  size_t text = 0;
  auto add = [&](float x, float y, float w, float h, float u = -2048,
                 float v = 0) {
    glyphs.push_back({x, y, w, h, u, v, 2.f / width_px, 2.f / height_px});
  };
  add(990, 12 + float(std::clamp(progress, 0., 1.)) * 678, 4, 34);
  // Bound atlas storage even after scrolling through many different scripts.
  if (atlas.page_count() > 1 || atlas.all_glyphs().size() > 5000) {
    atlas.build_atlas(font, {{32, 126}}, {side, side, 18});
    for (auto &u : uploads)
      u.version = 0;
  }
  int row = 0;
  for (auto &line : view.rows) {
    float x = 16, y = 31 + 22 * row;
    int col = 0;
    for (auto cp : line.text) {
      if (row == view.y && col == view.x)
        add(x - 1, y - 16, 2, 20);
      if (!atlas.has_glyph(cp))
        atlas.add_codepoints(font, {{cp, cp}});
      auto g = atlas.get_glyph(cp);
      bool original = g && !g->atlas_page;
      if (!original)
        g = atlas.get_glyph('?');
      if (g && g->metrics.width && g->metrics.height) {
        if (original && cp != ' ' && cp != 0x3000 && cp != 0xfffd)
          ++text;
        auto m = g->metrics;
        add(x + m.bearing_x, y - m.bearing_y, m.width, m.height,
            g->uv_x0 * side, g->uv_y0 * side);
      }
      x += cp > 127 ? 20 : 10;
      ++col;
    }
    if (row == view.y && col == view.x)
      add(x - 1, y - 16, 2, 20);
    ++row;
  }
  return text;
}
std::expected<Frame, std::string> Renderer::draw(const View &view,
                                                 double progress) {
  Frame f;
  auto begin = Clock::now();
  {
    ZoneScopedN("glyphs");
    f.text = place(view, progress);
  }
  auto acquiring = Clock::now();
  f.glyph = ms(begin, acquiring);
  {
    ZoneScopedN("acquire");
    auto acquired = vk.acquire_frame();
    if (!acquired.has_image())
      return std::unexpected("acquire");
    f.optimal = !acquired.recreate_requested;
    f.image = acquired.image_index;
    f.extent = vk.swapchain_extent();
    f.images = vk.swapchain_image_count();
    if (!vk.swapchain() || !f.extent.width || !f.extent.height ||
        f.image >= f.images || f.image >= vk.swapchain_images().size() ||
        !vk.swapchain_images()[f.image] ||
        f.image >= vk.framebuffers().size() || !vk.framebuffers()[f.image] ||
        f.image >= vk.command_buffers().size() ||
        !vk.command_buffers()[f.image])
      return std::unexpected("invalid swapchain image");
  }
  auto submit = Clock::now();
  f.acquire = ms(acquiring, submit);
  auto image = f.image;
  {
    ZoneScopedN("submit");
    // acquire waits for this flight's fence before we update its atlas.
    auto &u = uploads[vk.current_frame()];
    if (u.version != atlas.all_glyphs().size()) {
      std::memcpy(u.data, atlas.get_page(0)->pixels.data(), atlas_bytes);
      u.version = atlas.all_glyphs().size();
    }
    std::memcpy(static_cast<std::byte *>(u.data) + atlas_bytes, glyphs.data(),
                glyphs.size() * sizeof(Glyph));
    auto cmd = vk.command_buffers()[image];
    VkCommandBufferBeginInfo start{};
    start.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    if (vkResetCommandBuffer(cmd, 0) || vkBeginCommandBuffer(cmd, &start))
      return std::unexpected("command buffer");
    VkClearValue clear{};
    clear.color = {{0.009f, 0.015f, 0.026f, 1.f}};
    VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                               nullptr,
                               vk.default_render_pass(),
                               vk.framebuffers()[image],
                               {{0, 0}, vk.swapchain_extent()},
                               1,
                               &clear};
    vkCmdBeginRenderPass(cmd, &pass, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                            &u.set, 0, nullptr);
    vkCmdDraw(cmd, 4, static_cast<uint32_t>(glyphs.size()), 0, 0);
    vkCmdEndRenderPass(cmd);
    auto wait = vk.image_available_semaphore(),
         signal = vk.render_finished_semaphore();
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO,
                      nullptr,
                      1,
                      &wait,
                      &stage,
                      1,
                      &cmd,
                      1,
                      &signal};
    if (vkEndCommandBuffer(cmd) ||
        vkQueueSubmit(vk.graphics_queue(), 1, &info, vk.in_flight_fence()))
      return std::unexpected("submit");
  }
  auto present = Clock::now();
  {
    ZoneScopedN("Present");
    if (!vk.present(image))
      return std::unexpected("Present");
    f.end = Clock::now();
  }
  const auto result = vk.last_frame_result();
  f.optimal = f.optimal && result.status == pictor::FrameStatus::Ready &&
              !result.swapchain_recreated && !result.recreate_requested;
  f.submit = ms(submit, present);
  f.present = ms(present, f.end);
  return f;
}
} // namespace velox
