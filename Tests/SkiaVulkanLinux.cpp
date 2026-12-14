// Standalone GPU smoke test. See Documentation/SkiaGraphiteLinux.md.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <chrono>
#include <cstdio>
#include <thread>
#define SK_RELEASE
#define SK_GRAPHITE
#define SK_VULKAN
#define SK_USE_INTERNAL_VULKAN_HEADERS
#include "IGraphicsSkiaVulkan.h"
#include "include/core/SkPathBuilder.h"

// The window shows red outside the triangle once a frame has been presented.
static bool PresentedRed(Display* pDisplay, Window window, int x, int y)
{
  for (int attempt = 0; attempt < 50; ++attempt)
  {
    XSync(pDisplay, 0);
    if (XImage* pImage = XGetImage(pDisplay, window, x, y, 1, 1, AllPlanes, ZPixmap))
    {
      const unsigned long pixel = XGetPixel(pImage, 0, 0);
      const bool red = (pixel & pImage->red_mask) == pImage->red_mask && !(pixel & pImage->green_mask) &&
                       !(pixel & pImage->blue_mask);
      XDestroyImage(pImage);
      if (red)
        return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return false;
}

static bool TestWindow(Display* pDisplay, Window window)
{
  iplug::igraphics::SkiaVulkanWindow vulkan;
  auto context = vulkan.Initialize(pDisplay, window);
  if (!context)
  {
    std::puts("Vulkan initialization failed");
    return false;
  }

  auto recorder = context->makeRecorder();
  if (!recorder)
    return false;

  for (int width : {320, 400})
  {
    XResizeWindow(pDisplay, window, width, 240);
    XSync(pDisplay, 0);
    vulkan.Resize(width, 240);
    auto surface = SkSurfaces::RenderTarget(recorder.get(), SkImageInfo::MakeN32Premul(width, 240));
    if (!surface)
      return false;

    // A partial redraw must preserve the rest of the window between recordings.
    surface->getCanvas()->clear(SK_ColorRED);
    SkPaint paint;
    paint.setAntiAlias(true);
    SkPathBuilder path;
    path.moveTo(20, 20).lineTo(120, 50).lineTo(30, 120).close();
    for (int i = 0; i < 15; ++i)
    {
      context->checkAsyncWorkCompletion();
      surface->getCanvas()->drawPath(path.snapshot(), paint);
      // The X server may still hold every image. XWayland releases images of windows the
      // compositor does not show only once per second. Retry instead of blocking, as the editor does.
      bool presented = vulkan.Present(*context, *recorder, *surface);
      for (int retry = 0; !presented && vulkan.PresentPending() && retry < 600; ++retry)
      {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        presented = vulkan.Present(*context, *recorder, *surface);
      }
      if (!presented)
      {
        std::puts("Present failed");
        return false;
      }
    }

    bool red = false;
    context->asyncRescaleAndReadPixels(surface.get(), SkImageInfo::MakeN32Premul(1, 1),
                                       SkIRect::MakeWH(1, 1), SkImage::RescaleGamma::kSrc,
                                       SkImage::RescaleMode::kNearest,
                                       [](void* pData, std::unique_ptr<const SkImage::AsyncReadResult> result) {
      if (result && result->count() == 1)
        *static_cast<bool*>(pData) = *static_cast<const SkColor*>(result->data(0)) == SK_ColorRED;
    }, &red);
    skgpu::graphite::SubmitInfo submit;
    submit.fSync = skgpu::graphite::SyncToCpu::kYes;
    if (!context->submit(submit) || !red)
    {
      std::puts("Offscreen readback failed");
      return false;
    }

    if (!PresentedRed(pDisplay, window, width - 1, 239))
    {
      std::puts("Presented window readback failed");
      return false;
    }
  }
  return true;
}

int main()
{
  Display* pDisplay = XOpenDisplay(nullptr);
  if (!pDisplay)
    return 1;

  XSetWindowAttributes attrs {};
  attrs.override_redirect = 1;
  Window window = XCreateWindow(pDisplay, DefaultRootWindow(pDisplay), 0, 0, 320, 240, 0, CopyFromParent,
                                InputOutput, CopyFromParent, CWOverrideRedirect, &attrs);
  XMapWindow(pDisplay, window);
  XSync(pDisplay, 0);

  const bool passed = TestWindow(pDisplay, window) && TestWindow(pDisplay, window);
  XDestroyWindow(pDisplay, window);
  XCloseDisplay(pDisplay);
  std::puts(passed ? "Graphite Vulkan passed" : "Graphite Vulkan failed");
  return passed ? 0 : 1;
}
