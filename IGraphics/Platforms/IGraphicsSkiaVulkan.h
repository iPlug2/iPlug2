// Vulkan presentation for Skia Graphite on Windows (Win32 surface) and Linux (Xlib surface).
#pragma once

#include <algorithm>
#include <vector>
#if defined OS_WIN
  #include <windows.h>
#else
  // X11/Xlib.h must already be included (vulkan_xlib.h uses Display and Window).
  #include <dlfcn.h>
#endif
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkSurface.h"
#include "include/gpu/graphite/BackendSemaphore.h"
#include "include/gpu/graphite/Context.h"
#include "include/gpu/graphite/ContextOptions.h"
#include "include/gpu/graphite/Recorder.h"
#include "include/gpu/graphite/Recording.h"
#include "include/gpu/graphite/Surface.h"
#include "include/gpu/graphite/vk/VulkanGraphiteContext.h"
#include "include/gpu/graphite/vk/VulkanGraphiteTypes.h"
#include "include/gpu/vk/VulkanBackendContext.h"
#include "include/gpu/vk/VulkanExtensions.h"
#include "include/gpu/vk/VulkanMutableTextureState.h"
#include "include/gpu/vk/VulkanPreferredFeatures.h"
#if defined OS_WIN
  #include "include/third_party/vulkan/vulkan/vulkan_win32.h"
  #define IPLUG_VK_SURFACE_FUNCTION(X) X(vkCreateWin32SurfaceKHR)
  #define IPLUG_VK_SURFACE_EXTENSION_NAME VK_KHR_WIN32_SURFACE_EXTENSION_NAME
#else
  #include "include/third_party/vulkan/vulkan/vulkan_xlib.h"
  #define IPLUG_VK_SURFACE_FUNCTION(X) X(vkCreateXlibSurfaceKHR)
  #define IPLUG_VK_SURFACE_EXTENSION_NAME VK_KHR_XLIB_SURFACE_EXTENSION_NAME
#endif
// m158 requires the client to supply an allocator. Use the VMA implementation in the Skia library.
#include "src/gpu/GpuTypesPriv.h"
#include "src/gpu/vk/vulkanmemoryallocator/VulkanMemoryAllocatorPriv.h"

namespace iplug::igraphics {

class SkiaVulkanWindow final
{
#define IPLUG_VK_FUNCTIONS(X) \
  X(vkDestroyInstance) IPLUG_VK_SURFACE_FUNCTION(X) X(vkDestroySurfaceKHR) \
  X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) \
  X(vkGetPhysicalDeviceSurfaceSupportKHR) X(vkEnumerateDeviceExtensionProperties) X(vkGetPhysicalDeviceFeatures2) \
  X(vkCreateDevice) X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkGetDeviceProcAddr) X(vkDeviceWaitIdle) \
  X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
  X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) X(vkGetSwapchainImagesKHR) \
  X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR)
#define IPLUG_DECLARE_VK(name) PFN_##name name = nullptr;
  IPLUG_VK_FUNCTIONS(IPLUG_DECLARE_VK)
#undef IPLUG_DECLARE_VK

public:
  SkiaVulkanWindow() = default;
  SkiaVulkanWindow(const SkiaVulkanWindow&) = delete;
  SkiaVulkanWindow& operator=(const SkiaVulkanWindow&) = delete;

  ~SkiaVulkanWindow()
  {
    if (mDevice)
    {
      _destroySwapchain();
      vkDestroyDevice(mDevice, nullptr);
    }
    if (mSurface)
      vkDestroySurfaceKHR(mInstance, mSurface, nullptr);
    if (mInstance && vkDestroyInstance)
      vkDestroyInstance(mInstance, nullptr);
    if (mLoader)
    {
#if defined OS_WIN
      FreeLibrary(mLoader);
#else
      dlclose(mLoader);
#endif
    }
  }

#if defined OS_WIN
  std::unique_ptr<skgpu::graphite::Context> Initialize(HWND hwnd)
  {
    // A plug-in must still load on machines with no Vulkan runtime.
    mLoader = LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!mLoader)
      return {};

    auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(mLoader, "vkGetInstanceProcAddr"));
    return _initialize(getProc, [hwnd](SkiaVulkanWindow& self) {
      VkWin32SurfaceCreateInfoKHR surface {VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
      surface.hwnd = hwnd;
      surface.hinstance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(hwnd, GWLP_HINSTANCE));
      return self.vkCreateWin32SurfaceKHR(self.mInstance, &surface, nullptr, &self.mSurface) == VK_SUCCESS;
    });
  }
#else
  /** @param pDisplay The Xlib connection that owns window. It must stay open until this object is destroyed. */
  std::unique_ptr<skgpu::graphite::Context> Initialize(Display* pDisplay, Window window)
  {
    // A plug-in must still load on machines with no Vulkan runtime, so the loader is not linked.
    mLoader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!mLoader)
      return {};

    auto getProc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(mLoader, "vkGetInstanceProcAddr"));
    return _initialize(getProc, [pDisplay, window](SkiaVulkanWindow& self) {
      VkXlibSurfaceCreateInfoKHR surface {VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR};
      surface.dpy = pDisplay;
      surface.window = window;
      return self.vkCreateXlibSurfaceKHR(self.mInstance, &surface, nullptr, &self.mSurface) == VK_SUCCESS;
    });
  }
#endif

private:
  template <class CreateSurface>
  std::unique_ptr<skgpu::graphite::Context> _initialize(PFN_vkGetInstanceProcAddr getProc, CreateSurface createSurface)
  {
    if (!getProc)
      return {};

    auto enumerateVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(getProc(nullptr, "vkEnumerateInstanceVersion"));
    uint32_t version = 0;
    if (!enumerateVersion || enumerateVersion(&version) != VK_SUCCESS || version < VK_API_VERSION_1_1)
      return {};

    VkApplicationInfo app {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.apiVersion = std::min(version, VK_API_VERSION_1_3);
    const char* instanceExt[] = {VK_KHR_SURFACE_EXTENSION_NAME, IPLUG_VK_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo instance {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    instance.pApplicationInfo = &app;
    instance.enabledExtensionCount = 2;
    instance.ppEnabledExtensionNames = instanceExt;
    auto create = reinterpret_cast<PFN_vkCreateInstance>(getProc(nullptr, "vkCreateInstance"));
    if (!create || create(&instance, nullptr, &mInstance) != VK_SUCCESS)
      return {};

#define IPLUG_LOAD_VK(name) name = reinterpret_cast<PFN_##name>(getProc(mInstance, #name)); if (!name) return {};
    IPLUG_VK_FUNCTIONS(IPLUG_LOAD_VK)
#undef IPLUG_LOAD_VK
#undef IPLUG_VK_FUNCTIONS
#undef IPLUG_VK_SURFACE_FUNCTION
#undef IPLUG_VK_SURFACE_EXTENSION_NAME

    if (!createSurface(*this))
      return {};

    uint32_t count = 0;
    if (vkEnumeratePhysicalDevices(mInstance, &count, nullptr) != VK_SUCCESS || !count)
      return {};
    std::vector<VkPhysicalDevice> devices(count);
    if (vkEnumeratePhysicalDevices(mInstance, &count, devices.data()) != VK_SUCCESS)
      return {};

    for (auto gpu : devices)
    {
      VkPhysicalDeviceProperties props;
      vkGetPhysicalDeviceProperties(gpu, &props);
      if (props.apiVersion < VK_API_VERSION_1_1)
        continue;

      vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
      std::vector<VkQueueFamilyProperties> families(count);
      vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
      uint32_t family = 0;
      for (; family < count; ++family)
      {
        VkBool32 present = VK_FALSE;
        if ((families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
            vkGetPhysicalDeviceSurfaceSupportKHR(gpu, family, mSurface, &present) == VK_SUCCESS && present)
          break;
      }
      if (family == count || vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, nullptr) != VK_SUCCESS)
        continue;

      std::vector<VkExtensionProperties> available(count);
      if (vkEnumerateDeviceExtensionProperties(gpu, nullptr, &count, available.data()) != VK_SUCCESS)
        continue;

      skgpu::VulkanPreferredFeatures preferred;
      // Use extension features on older devices. m158's Vulkan 1.2 feature
      // chain can contain an uninitialized Vulkan 1.3 features structure.
      preferred.init(std::min(app.apiVersion, props.apiVersion) >= VK_API_VERSION_1_3
                     ? VK_API_VERSION_1_3 : VK_API_VERSION_1_1);
      VkPhysicalDeviceFeatures2 features {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
      preferred.addFeaturesToQuery(available.data(), count, features);
      vkGetPhysicalDeviceFeatures2(gpu, &features);
      std::vector<const char*> deviceExt {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
      preferred.addFeaturesToEnable(deviceExt, features);

      const float priority = 1.f;
      VkDeviceQueueCreateInfo queue {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
      queue.queueFamilyIndex = family;
      queue.queueCount = 1;
      queue.pQueuePriorities = &priority;
      VkDeviceCreateInfo device {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
      device.pNext = &features;
      device.queueCreateInfoCount = 1;
      device.pQueueCreateInfos = &queue;
      device.enabledExtensionCount = static_cast<uint32_t>(deviceExt.size());
      device.ppEnabledExtensionNames = deviceExt.data();
      if (vkCreateDevice(gpu, &device, nullptr, &mDevice) != VK_SUCCESS)
        continue;

      mGPU = gpu;
      vkGetDeviceQueue(mDevice, family, 0, &mQueue);
      if (!_createSwapchain())
        return {};
      skgpu::VulkanBackendContext backend;
      backend.fInstance = mInstance;
      backend.fPhysicalDevice = gpu;
      backend.fDevice = mDevice;
      backend.fQueue = mQueue;
      backend.fGraphicsQueueIndex = family;
      backend.fMaxAPIVersion = app.apiVersion;
      backend.fDeviceFeatures2 = &features;
      backend.fGetProc = [getProc, this](const char* name, VkInstance instance, VkDevice device) {
        return device ? vkGetDeviceProcAddr(device, name) : getProc(instance, name);
      };
      skgpu::VulkanExtensions extensions;
      extensions.init(backend.fGetProc, mInstance, gpu, 2, instanceExt, device.enabledExtensionCount, deviceExt.data());
      backend.fVkExtensions = &extensions;
      backend.fMemoryAllocator = skgpu::VulkanMemoryAllocators::Make(backend, skgpu::ThreadSafe::kYes);
      if (!backend.fMemoryAllocator)
        return {};
      skgpu::graphite::ContextOptions options;
      // m158's internal MSAA leaves black tiles on partial redraws on the RX 580.
      // Use Graphite's single-sample path with analytic antialiasing.
      options.fInternalMultisampleCount = skgpu::graphite::SampleCount::k1;
      return skgpu::graphite::ContextFactory::MakeVulkan(backend, options);
    }
    return {};
  }

public:
  void Resize(int width, int height)
  {
    if (mSize != SkISize::Make(width, height))
      mResize = true;
  }

  /** True if the last Present() found no free swapchain image. Present again to show the frame. */
  bool PresentPending() const { return mPresentPending; }

  /** Copy source to the next swapchain image and present it. Returns false if source was not
   *  submitted; the caller must then submit the recorded work itself. */
  bool Present(skgpu::graphite::Context& context, skgpu::graphite::Recorder& recorder, SkSurface& source)
  {
    mPresentPending = false;
    if (mResize && !_createSwapchain())
      return false;

    uint32_t index = 0;
    VkResult result = vkAcquireNextImageKHR(mDevice, mSwapchain, kAcquireTimeout, mAcquire, VK_NULL_HANDLE, &index);
    if (result == VK_ERROR_OUT_OF_DATE_KHR && _createSwapchain())
      result = vkAcquireNextImageKHR(mDevice, mSwapchain, kAcquireTimeout, mAcquire, VK_NULL_HANDLE, &index);

    if (result == VK_NOT_READY || result == VK_TIMEOUT)
    {
      // Every image is still queued for presentation. Keep the swapchain and retry later.
      mPresentPending = true;
      return false;
    }

    mResize = true;
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR)
      return false;

    // Reacquiring an image lets us recycle its previous acquire semaphore. Keep
    // presentation semaphores tied to their images until presentation has finished.
    auto& image = mImages[index];
    std::swap(image.mReady, mAcquire);
    skgpu::graphite::VulkanTextureInfo info;
    info.fFormat = mFormat;
    info.fImageUsageFlags = kUsage;
    auto texture = skgpu::graphite::BackendTextures::MakeVulkan(
      mSize, info, VK_IMAGE_LAYOUT_UNDEFINED, VK_QUEUE_FAMILY_IGNORED, image.mImage, {});
    auto target = SkSurfaces::WrapBackendTexture(&recorder, texture, nullptr, nullptr);
    if (!target)
      return false;

    target->getCanvas()->clear(SK_ColorTRANSPARENT);
    source.draw(target->getCanvas(), 0, 0, nullptr);
    auto recording = recorder.snap();
    if (!recording)
      return false;

    auto wait = skgpu::graphite::BackendSemaphores::MakeVulkan(image.mReady);
    auto signal = skgpu::graphite::BackendSemaphores::MakeVulkan(image.mFinished);
    auto state = skgpu::MutableTextureStates::MakeVulkan(VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_QUEUE_FAMILY_IGNORED);
    skgpu::graphite::InsertRecordingInfo insert;
    insert.fRecording = recording.get();
    insert.fTargetSurface = target.get();
    insert.fTargetTextureState = &state;
    insert.fNumWaitSemaphores = insert.fNumSignalSemaphores = 1;
    insert.fWaitSemaphores = &wait;
    insert.fSignalSemaphores = &signal;
    if (!context.insertRecording(insert) || !context.submit())
      return false;

    VkPresentInfoKHR present {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1;
    present.pWaitSemaphores = &image.mFinished;
    present.swapchainCount = 1;
    present.pSwapchains = &mSwapchain;
    present.pImageIndices = &index;
    const VkResult presented = vkQueuePresentKHR(mQueue, &present);
    mResize = presented != VK_SUCCESS || result == VK_SUBOPTIMAL_KHR;
    return presented == VK_SUCCESS || presented == VK_SUBOPTIMAL_KHR;
  }

private:
  struct Image
  {
    VkImage mImage = VK_NULL_HANDLE;
    VkSemaphore mReady = VK_NULL_HANDLE;
    VkSemaphore mFinished = VK_NULL_HANDLE;
  };

  void _destroySwapchain()
  {
    vkDeviceWaitIdle(mDevice);
    for (auto& image : mImages)
    {
      vkDestroySemaphore(mDevice, image.mReady, nullptr);
      vkDestroySemaphore(mDevice, image.mFinished, nullptr);
    }
    mImages.clear();
    vkDestroySemaphore(mDevice, mAcquire, nullptr);
    mAcquire = VK_NULL_HANDLE;
    vkDestroySwapchainKHR(mDevice, mSwapchain, nullptr);
    mSwapchain = VK_NULL_HANDLE;
  }

  bool _createSwapchain()
  {
    mResize = true;
    _destroySwapchain();
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(mGPU, mSurface, &caps) != VK_SUCCESS ||
        !caps.currentExtent.width || !caps.currentExtent.height || (caps.supportedUsageFlags & kUsage) != kUsage)
      return false;

    uint32_t count = 0;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(mGPU, mSurface, &count, nullptr) != VK_SUCCESS || !count)
      return false;
    std::vector<VkSurfaceFormatKHR> formats(count);
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(mGPU, mSurface, &count, formats.data()) != VK_SUCCESS)
      return false;
    auto format = std::find_if(formats.begin(), formats.end(), [](const auto& f) {
      return (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
             f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    if (format == formats.end())
      return false;

    VkSwapchainCreateInfoKHR create {VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    create.surface = mSurface;
    create.minImageCount = caps.minImageCount + 1;
    if (caps.maxImageCount && create.minImageCount > caps.maxImageCount)
      create.minImageCount = caps.maxImageCount;
    create.imageFormat = mFormat = format->format;
    create.imageColorSpace = format->colorSpace;
    create.imageExtent = caps.currentExtent;
    create.imageArrayLayers = 1;
    create.imageUsage = kUsage;
    create.preTransform = caps.currentTransform;
    create.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    create.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    create.clipped = VK_TRUE;
    mSize = SkISize::Make(create.imageExtent.width, create.imageExtent.height);
    if (vkCreateSwapchainKHR(mDevice, &create, nullptr, &mSwapchain) != VK_SUCCESS ||
        vkGetSwapchainImagesKHR(mDevice, mSwapchain, &count, nullptr) != VK_SUCCESS)
      return false;

    std::vector<VkImage> images(count);
    VkSemaphoreCreateInfo semaphore {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (vkGetSwapchainImagesKHR(mDevice, mSwapchain, &count, images.data()) != VK_SUCCESS ||
        vkCreateSemaphore(mDevice, &semaphore, nullptr, &mAcquire) != VK_SUCCESS)
      return false;
    mImages.resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
      mImages[i].mImage = images[i];
      if (vkCreateSemaphore(mDevice, &semaphore, nullptr, &mImages[i].mReady) != VK_SUCCESS ||
          vkCreateSemaphore(mDevice, &semaphore, nullptr, &mImages[i].mFinished) != VK_SUCCESS)
        return false;
    }
    mResize = false;
    return true;
  }

#if defined OS_WIN
  static constexpr uint64_t kAcquireTimeout = UINT64_MAX;
#else
  // X11 servers (XWayland in particular) withhold FIFO images of windows that are not shown,
  // so a blocking acquire could stall the host's UI thread indefinitely.
  static constexpr uint64_t kAcquireTimeout = 0;
#endif
  // Graphite requires input attachment usage for renderable Vulkan color textures.
  static constexpr VkImageUsageFlags kUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT |
                                              VK_IMAGE_USAGE_TRANSFER_DST_BIT;
#if defined OS_WIN
  HMODULE mLoader = nullptr;
#else
  void* mLoader = nullptr;
#endif
  VkInstance mInstance = VK_NULL_HANDLE;
  VkSurfaceKHR mSurface = VK_NULL_HANDLE;
  VkPhysicalDevice mGPU = VK_NULL_HANDLE;
  VkDevice mDevice = VK_NULL_HANDLE;
  VkQueue mQueue = VK_NULL_HANDLE;
  VkSwapchainKHR mSwapchain = VK_NULL_HANDLE;
  VkSemaphore mAcquire = VK_NULL_HANDLE;
  std::vector<Image> mImages;
  VkFormat mFormat = VK_FORMAT_UNDEFINED;
  SkISize mSize = {};
  bool mResize = true;
  bool mPresentPending = false;
};

} // namespace iplug::igraphics
