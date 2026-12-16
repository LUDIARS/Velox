#pragma once
#include "document.hpp"
#include <pictor/surface/vulkan_context.h>
#include <pictor/text/text_rasterizer.h>
namespace velox {
constexpr int width_px = 1000, height_px = 736;
struct Frame {
  double glyph = 0, submit = 0, present = 0;
  Time end;
};
class Renderer {
  pictor::FontLoader fonts;
  pictor::FontHandle font{};
  pictor::TextRasterizer atlas{fonts};
  pictor::VulkanContext vk;
  VkDevice device{};
  VkDescriptorSetLayout sets{};
  VkPipelineLayout layout{};
  VkPipeline pipeline{};
  VkDescriptorPool pool{};
  struct Upload {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkDescriptorSet set{};
    void *data{};
    size_t version = 0;
  };
  std::vector<Upload> uploads;
  bool init_buffers();
  bool init_pipeline();
  struct Glyph {
    float x, y, w, h, u, v, sx, sy;
  };
  std::vector<Glyph> glyphs;
  void place(const View &, double);

public:
  ~Renderer();
  bool init(pictor::ISurfaceProvider &);
  std::expected<Frame, std::string> draw(const View &, double progress);
};
} // namespace velox
