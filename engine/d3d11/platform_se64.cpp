// Runtime-selectable Vulkan platform extensions for the SE64 D3D11 bridge.
//
// Default (no opt-in): the offscreen probe profile. No surface extension is
// requested and no window surface is fabricated, exactly like the former
// platform_offscreen.cpp translation unit.
//
// SE64_ANDROID_WINDOW=1 after se_d3d11_set_android_window() registered a real
// ANativeWindow: instance creation requests VK_KHR_surface and
// VK_KHR_android_surface, and the donor WSI registration routes
// wsi::createSurface() for the returned made-up HWND to
// vkCreateAndroidSurfaceKHR, so the original swapchain presents to the real
// Android window. No surface is ever invented; without a registered window the
// bridge stops instead.
//
// Added (iOS): SE64_IOS_WINDOW=1 (set by the iOS app entry, which made the
// full-screen SDL_WINDOW_VULKAN window on the main thread) requests
// VK_KHR_surface and VK_EXT_metal_surface; the swapchain's HWND is that
// SDL_Window and the SDL2 WSI makes its CAMetalLayer-backed surface on
// MoltenVK (SDL_Vulkan_CreateSurface, on the main thread).
#include "dxvk_platform_exts.h"

#include "sdl2/wsi_native_surface.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace {

  std::mutex g_lock;
  void*      g_window = nullptr;  // ANativeWindow* supplied by the embedder
  uint32_t   g_width  = 0;
  uint32_t   g_height = 0;
  // Stable made-up HWND identity for the registered window. The donor WSI
  // compares HWNDs by pointer value; a file-static address is unique and can
  // never collide with a real SDL_Window*.
  alignas(8) char g_hwnd_storage = 0;

  bool env_opt_in() {
    const char* value = std::getenv("SE64_ANDROID_WINDOW");
    return value && value[0] == '1' && !value[1];
  }

  bool ios_window_opt_in() {
#if defined(__APPLE__)
    const char* value = std::getenv("SE64_IOS_WINDOW");
    return value && value[0] == '1' && !value[1];
#else
    return false;
#endif
  }

}

extern "C" void se_d3d11_set_android_window(void* window, uint32_t width, uint32_t height) {
  std::lock_guard<std::mutex> lock(g_lock);
  g_window = window;
  g_width  = width;
  g_height = height;
}

extern "C" void se_d3d11_clear_android_window(void) {
  std::lock_guard<std::mutex> lock(g_lock);
  // The donor table clears its registration only for a null window pointer.
  if (g_window)
    dxvk_native_surface(&g_hwnd_storage, nullptr, 0, 0);
  g_window = nullptr;
  g_width  = 0;
  g_height = 0;
}

extern "C" int se_d3d11_android_window_active(void) {
  std::lock_guard<std::mutex> lock(g_lock);
  return (env_opt_in() && g_window) ? 1 : 0;
}

extern "C" void* se_d3d11_android_window_begin(uint32_t width, uint32_t height) {
  std::lock_guard<std::mutex> lock(g_lock);
  if (!env_opt_in() || !g_window)
    return nullptr;
  void* hwnd = &g_hwnd_storage;
  const uint32_t w = width ? width : g_width;
  const uint32_t h = height ? height : g_height;
  dxvk_native_surface(hwnd, g_window, w, h);
  return hwnd;
}

namespace dxvk {

  DxvkPlatformExts DxvkPlatformExts::s_instance;

  std::string_view DxvkPlatformExts::getName() {
    if (ios_window_opt_in())
      return std::string_view("SE64 iOS SDL window (VK_EXT_metal_surface)");
    return se_d3d11_android_window_active()
      ? std::string_view("SE64 ANativeWindow (VK_KHR_android_surface)")
      : std::string_view("SE64 offscreen probe (no window surface)");
  }

  DxvkNameSet DxvkPlatformExts::getInstanceExtensions() {
    DxvkNameSet names;
    if (ios_window_opt_in()) {
      names.add("VK_KHR_surface");
      names.add("VK_EXT_metal_surface");
    } else if (se_d3d11_android_window_active()) {
      names.add("VK_KHR_surface");
      names.add("VK_KHR_android_surface");
    }
    return names;
  }

  DxvkNameSet DxvkPlatformExts::getDeviceExtensions(uint32_t) {
    return DxvkNameSet();
  }

  void DxvkPlatformExts::initInstanceExtensions() {
  }

  void DxvkPlatformExts::initDeviceExtensions(const DxvkInstance*) {
  }

}
