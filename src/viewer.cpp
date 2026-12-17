#include "renderer.hpp"
#include <cstdio>
#include <deque>
#include <sstream>
#include <tracy/Tracy.hpp>
#ifdef _WIN32
#include <windows.h>
#else
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <pictor/surface/glfw_surface_provider.h>
#endif
using namespace velox;
namespace {
struct Action {
  int dy = 0, dx = 0;
  bool reopen = false, scroll = false;
  velox::Time start = Clock::now();
};
std::deque<Action> actions;
bool quit = false;
#ifdef _WIN32
class ViewerWindow final : public pictor::ISurfaceProvider {
  HWND hwnd{};
  HINSTANCE instance = GetModuleHandleW(nullptr);
  static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_CLOSE) {
      quit = true;
      return 0;
    }
    if (m == WM_MOUSEWHEEL) {
      actions.push_back(
          {-GET_WHEEL_DELTA_WPARAM(w) * 3 / WHEEL_DELTA, 0, false, true});
      return 0;
    }
    if (m == WM_KEYDOWN) {
      switch (w) {
      case VK_UP:
        actions.push_back({-1});
        break;
      case VK_DOWN:
        actions.push_back({1});
        break;
      case VK_LEFT:
        actions.push_back({0, -1});
        break;
      case VK_RIGHT:
        actions.push_back({0, 1});
        break;
      case VK_PRIOR:
        actions.push_back({-height});
        break;
      case VK_NEXT:
        actions.push_back({height});
        break;
      case VK_F5:
        actions.push_back({0, 0, true});
        break;
      case VK_ESCAPE:
        quit = true;
        break;
      }
      return 0;
    }
    return DefWindowProcW(h, m, w, l);
  }

public:
  bool create() {
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"Velox";
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc))
      return false;
    RECT rc{0, 0, width_px, height_px};
    constexpr DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&rc, style, FALSE);
    hwnd =
        CreateWindowW(wc.lpszClassName, L"Velox", style | WS_VISIBLE,
                      CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                      rc.bottom - rc.top, nullptr, nullptr, instance, nullptr);
    return hwnd != nullptr;
  }
  ~ViewerWindow() {
    if (hwnd)
      DestroyWindow(hwnd);
  }
  pictor::NativeWindowHandle get_native_handle() const override {
    pictor::NativeWindowHandle h;
    h.type = pictor::NativeWindowHandle::Type::Win32;
    h.win32 = {hwnd, instance};
    return h;
  }
  pictor::SwapchainConfig get_swapchain_config() const override {
    return {width_px, height_px, false, 3};
  }
  uint32_t get_required_instance_extensions(const char **out,
                                            uint32_t n) const override {
    if (n < 2)
      return 0;
    out[0] = VK_KHR_SURFACE_EXTENSION_NAME;
    out[1] = VK_KHR_WIN32_SURFACE_EXTENSION_NAME;
    return 2;
  }
  void pump() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
  }
  void title(const std::string &text) { SetWindowTextA(hwnd, text.c_str()); }
};
#else
class ViewerWindow final : public pictor::GlfwSurfaceProvider {
public:
  // Pictor uses Xlib even when GLFW advertises the XCB extension.
  uint32_t get_required_instance_extensions(const char **out,
                                            uint32_t n) const override {
    if (n < 2)
      return 0;
    out[0] = VK_KHR_SURFACE_EXTENSION_NAME;
    out[1] = VK_KHR_XLIB_SURFACE_EXTENSION_NAME;
    return 2;
  }
  bool create() {
    if (!GlfwSurfaceProvider::create(
            {width_px, height_px, "Velox", false, false}))
      return false;
    glfwSetKeyCallback(glfw_window(),
                       [](GLFWwindow *, int k, int, int state, int) {
                         if (state == GLFW_RELEASE)
                           return;
                         switch (k) {
                         case GLFW_KEY_UP:
                           actions.push_back({-1});
                           break;
                         case GLFW_KEY_DOWN:
                           actions.push_back({1});
                           break;
                         case GLFW_KEY_LEFT:
                           actions.push_back({0, -1});
                           break;
                         case GLFW_KEY_RIGHT:
                           actions.push_back({0, 1});
                           break;
                         case GLFW_KEY_PAGE_UP:
                           actions.push_back({-height});
                           break;
                         case GLFW_KEY_PAGE_DOWN:
                           actions.push_back({height});
                           break;
                         case GLFW_KEY_F5:
                           actions.push_back({0, 0, true});
                           break;
                         case GLFW_KEY_ESCAPE:
                           quit = true;
                           break;
                         }
                       });
    glfwSetScrollCallback(glfw_window(), [](GLFWwindow *, double, double y) {
      actions.push_back({int(-3 * y), 0, false, true});
    });
    return true;
  }
  void pump() {
    poll_events();
    quit = quit || should_close();
  }
  void title(const std::string &text) {
    glfwSetWindowTitle(glfw_window(), text.c_str());
  }
};
#endif

struct App {
  ViewerWindow window;
  Renderer renderer;
  Worker worker;
  File file;
  View view;
  bool reported = false;
  int run = 0;
  std::expected<Frame, std::string> draw() {
    auto lines = file->lines();
    auto pos = file->line_at(view.top);
    return renderer.draw(view, double(pos - 1) / lines);
  }
  std::expected<void, std::string> load(const std::filesystem::path &path,
                                        velox::Time start, bool bench) {
    ZoneScopedN("open");
    auto accepted = Clock::now();
    auto opened = open_file(path, start);
    if (!opened)
      return std::unexpected(opened.error());
    worker.submit(*opened, std::move(file));
    file = *opened;
    reported = false;

    auto t = Clock::now();
    {
      ZoneScopedN("split");
      view = View{};
      auto result = view.layout(file->bytes, file->sjis);
      if (!result)
        return result;
    }
    double split = ms(t);
    auto frame = draw();
    if (!frame)
      return std::unexpected(frame.error());
    if (bench && (!frame->text || !frame->optimal))
      return std::unexpected(
          "benchmark requires text and an optimal swapchain");
    double prepare = ms(accepted, t) - file->map_ms - file->detect_ms;
    std::printf(
        "open run=%d bytes=%zu encoding=%s estimate=%zu dispatch=%.6f "
        "prepare=%.6f mmap=%.6f "
        "encoding_ms=%.6f split=%.6f glyph=%.6f submit=%.6f "
        "present=%.6f total=%.6f acquire=%.6f text=%zu width=%u height=%u "
        "image=%u images=%u optimal=%d queued=1\n",
        run, file->bytes.size(), file->sjis ? "SJIS" : "UTF8", file->estimate,
        ms(start, accepted), prepare, file->map_ms, file->detect_ms, split,
        frame->glyph, frame->submit, frame->present, ms(start, frame->end),
        frame->acquire, frame->text, frame->extent.width, frame->extent.height,
        frame->image, frame->images, int(frame->optimal));
    return {};
  }
  void status() {
    std::ostringstream s;
    s << "Velox  |  Read only  |  " << (file->sjis ? "Shift_JIS" : "UTF-8")
      << "  |  " << (reported ? "" : "~")
      << (reported ? file->lines() : file->estimate) << " lines  |  F5 reopen";
    window.title(s.str());
  }
  std::expected<void, std::string> loop(const std::filesystem::path &path,
                                        bool bench) {
    if (!window.create() || !renderer.init(window))
      return std::unexpected("window, font or Vulkan initialization");
    actions.push_back({0, 0, true});
    while (!quit) {
      const auto scheduled = actions.size();
      window.pump();
      if (bench && (actions.size() != scheduled))
        return std::unexpected("unexpected input during benchmark");
      if (!actions.empty()) {
        Action a = actions.front();
        actions.pop_front();
        if (a.reopen) {
          auto result = load(path, a.start, bench);
          if (!result)
            return result;
          status();
        } else if (file) {
          view.move(file->bytes, file->sjis, a.dy, a.dx, a.scroll);
          auto frame = draw();
          if (!frame)
            return std::unexpected(frame.error());
          std::printf("move dx=%d dy=%d top=%zu y=%d x=%d\n", a.dx, a.dy,
                      view.top, view.y, view.x);
        }
        continue;
      }
      if (file && !reported && file->ready.load()) {
        reported = true;
        std::printf("index run=%d lines=%zu index_ms=%.6f\n", run,
                    file->lines(), file->index_ms);
        status();
        auto frame = draw();
        if (!frame)
          return std::unexpected(frame.error());
        if (bench) {
          if (run == 20) {
            std::puts("benchmark complete");
            return {};
          }
          ++run;
          std::this_thread::sleep_for(std::chrono::milliseconds(30));
          actions.push_back({0, 0, true});
          continue;
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(reported ? 8 : 1));
    }
    if (bench)
      return std::unexpected("benchmark interrupted");
    return {};
  }
};
} // namespace
#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
#else
int main(int argc, char **argv) {
#endif
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  if (argc < 2 || argc > 3 ||
      (argc == 3 && std::filesystem::path(argv[2]) != "--bench")) {
    std::fprintf(stderr, "velox FILE [--bench]\n");
    return 2;
  }
  App app;
  auto result = app.loop(argv[1], argc == 3);
  if (!result) {
    std::fprintf(stderr, "Velox: %s\n", result.error().c_str());
    return 1;
  }
}
