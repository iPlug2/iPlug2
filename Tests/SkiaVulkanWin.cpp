// Standalone GPU smoke test. See Documentation/SkiaGraphiteWindows.md.
#define OS_WIN
#define NOMINMAX
#define SK_RELEASE
#define SK_GRAPHITE
#define SK_VULKAN
#define SK_USE_INTERNAL_VULKAN_HEADERS
#include "IGraphicsSkiaVulkan.h"
#include "include/core/SkPathBuilder.h"
#include <cstdio>

static bool TestWindow(HWND hwnd)
{
  iplug::igraphics::SkiaVulkanWindow window;
  auto context = window.Initialize(hwnd);
  if (!context)
    return false;

  auto recorder = context->makeRecorder();
  if (!recorder)
    return false;

  for (int width : {320, 400})
  {
    if (!MoveWindow(hwnd, 0, 0, width, 240, FALSE))
      return false;
    window.Resize(width, 240);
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
      if (!window.Present(*context, *recorder, *surface))
        return false;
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
      return false;
  }
  return true;
}

int main()
{
  HWND hwnd = CreateWindowW(L"STATIC", L"Graphite", WS_POPUP, 0, 0, 320, 240, nullptr, nullptr,
                            GetModuleHandleW(nullptr), nullptr);
  if (!hwnd)
    return 1;

  const bool passed = TestWindow(hwnd) && TestWindow(hwnd);
  DestroyWindow(hwnd);
  std::puts(passed ? "Graphite Vulkan passed" : "Graphite Vulkan failed");
  return passed ? 0 : 1;
}
