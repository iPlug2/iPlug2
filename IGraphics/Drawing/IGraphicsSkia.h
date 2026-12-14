#pragma once

#include "IPlugPlatform.h"
#include "IGraphics.h"

// The prebuilt Skia libraries are Release builds. Skia's headers change inline code and object
// layout depending on SK_DEBUG/SK_RELEASE (e.g. SkRefCnt), so they must match the library, not the
// plug-in's configuration. Define SK_DEBUG project-wide if you link a Debug build of Skia.
#if !defined SK_DEBUG && !defined SK_RELEASE
  #define SK_RELEASE
#endif

// N.B. - this must be defined according to the skia build, not the iPlug build
#if (defined OS_MAC || defined OS_IOS) && !defined IGRAPHICS_SKIA_NO_METAL
#define SK_METAL
#endif

#if defined IGRAPHICS_GL
#define SK_GL
#endif

// Skia GPU backend selection.
// Graphite is Skia's next-generation GPU backend. It supports Metal (and Vulkan/Dawn), but not
// OpenGL. Vulkan (Windows and Linux) always uses Graphite and OpenGL always uses Ganesh.
// - On macOS, Graphite is the default for IGRAPHICS_METAL. Define IGRAPHICS_SKIA_GANESH to use Ganesh.
// - On iOS, define IGRAPHICS_SKIA_GRAPHITE to opt in (requires a Skia build with skia_enable_graphite = true).
#if defined IGRAPHICS_VULKAN
  #if !(defined OS_WIN || defined OS_LINUX) || defined IGRAPHICS_GL || defined IGRAPHICS_CPU || defined IGRAPHICS_SKIA_GANESH
    #error IGRAPHICS_VULKAN requires Windows or Linux Skia Graphite as the sole renderer
  #endif
  #define SK_VULKAN
  #define SK_USE_INTERNAL_VULKAN_HEADERS
  #ifndef IGRAPHICS_SKIA_GRAPHITE
    #define IGRAPHICS_SKIA_GRAPHITE
  #endif
#elif defined IGRAPHICS_METAL && defined SK_METAL && !defined IGRAPHICS_SKIA_GANESH
  #if defined OS_MAC && !defined IGRAPHICS_SKIA_GRAPHITE
    #define IGRAPHICS_SKIA_GRAPHITE
  #endif
#else
  #undef IGRAPHICS_SKIA_GRAPHITE
#endif

#if defined IGRAPHICS_SKIA_GRAPHITE
#define SK_GRAPHITE
#endif

#pragma warning( push )
#pragma warning( disable : 4244 )
#include "include/core/SkSurface.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#if defined IGRAPHICS_SKIA_GRAPHITE
#include "include/gpu/graphite/Context.h"
#include "include/gpu/graphite/Recorder.h"
#else
#include "include/gpu/ganesh/GrDirectContext.h"
#endif
#pragma warning( pop )

namespace skia::textlayout {
class FontCollection;
}

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

/** Converts IRECT to a SkRect */
SkRect SkiaRect(const IRECT& r);

/** Converts IBlend to a SkBlendMode */
SkBlendMode SkiaBlendMode(const IBlend* pBlend);

/** Converts IColor to a SkColor */
SkColor SkiaColor(const IColor& color, const IBlend* pBlend);

/** Get SkTileMode for IPattern */
SkTileMode SkiaTileMode(const IPattern& pattern);

/** Converts IPattern to SkPaint */
SkPaint SkiaPaint(const IPattern& pattern, const IBlend* pBlend);

#if defined IGRAPHICS_VULKAN
class SkiaVulkanWindow;
#endif

/** IGraphics draw class using Skia
*   @ingroup DrawClasses */
class IGraphicsSkia : public IGraphics
{
private:
  class Bitmap;
  struct Font;
public:
  IGraphicsSkia(IGEditorDelegate& dlg, int w, int h, int fps, float scale);
  ~IGraphicsSkia();

  const char* GetDrawingAPIStr() override ;

  void BeginFrame() override;
  void EndFrame() override;
  void OnViewInitialized(void* pContext) override;
  void OnViewDestroyed() override;
  void DrawResize() override;

  void DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend) override;

  void PathClear() override { mMainPath.reset().setIsVolatile(true); }
  void PathClose() override { mMainPath.close(); }
  void PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding) override;

  void PathMoveTo(float x, float y) override { mMainPath.moveTo(mMatrix.mapPoint({x, y})); }
  void PathLineTo(float x, float y) override { mMainPath.lineTo(mMatrix.mapPoint({x, y})); }

  void PathCubicBezierTo(float x1, float y1, float x2, float y2, float x3, float y3) override
  {
    mMainPath.cubicTo(mMatrix.mapPoint({x1, y1}), mMatrix.mapPoint({x2, y2}), mMatrix.mapPoint({x3, y3}));
  }
    
  void PathQuadraticBezierTo(float cx, float cy, float x2, float y2) override
  {
    mMainPath.quadTo(mMatrix.mapPoint({cx, cy}), mMatrix.mapPoint({x2, y2}));
  }
    
  void PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options, const IBlend* pBlend) override;
  void PathFill(const IPattern& pattern, const IFillOptions& options, const IBlend* pBlend) override;

#ifdef IGRAPHICS_DRAWFILL_DIRECT
  //void DrawPoint(const IColor& color, float x, float y, const IBlend* pBlend) override;
  //void DrawLine(const IColor& color, float x1, float y1, float x2, float y2, const IBlend* pBlend, float thickness) override;
  //void DrawGrid(const IColor& color, const IRECT& bounds, float gridSizeH, float gridSizeV, const IBlend* pBlend, float thickness) override;
  //void DrawData(const IColor& color, const IRECT& bounds, float* normYPoints, int nPoints, float* normXPoints, const IBlend* pBlend, float thickness) override;
  //void DrawDottedLine(const IColor& color, float x1, float y1, float x2, float y2, const IBlend* pBlend, float thickness, float dashLen) override;
  //void DrawTriangle(const IColor& color, float x1, float y1, float x2, float y2, float x3, float y3, const IBlend* pBlend, float thickness) override;
  void DrawRect(const IColor& color, const IRECT& bounds, const IBlend* pBlend, float thickness) override;
  void DrawRoundRect(const IColor& color, const IRECT& bounds, float cornerRadius, const IBlend* pBlend, float thickness) override;
  //void DrawRoundRect(const IColor& color, const IRECT& bounds, float cRTL, float cRTR, float cRBR, float cRBL, const IBlend* pBlend, float thickness) override;
  //void DrawConvexPolygon(const IColor& color, float* x, float* y, int nPoints, const IBlend* pBlend, float thickness) override;
  void DrawArc(const IColor& color, float cx, float cy, float r, float a1, float a2, const IBlend* pBlend, float thickness) override;
  void DrawCircle(const IColor& color, float cx, float cy, float r, const IBlend* pBlend, float thickness) override;
  //void DrawDottedRect(const IColor& color, const IRECT& bounds, const IBlend* pBlend, float thickness, float dashLen) override;
  void DrawEllipse(const IColor& color, const IRECT& bounds, const IBlend* pBlend, float thickness) override;
  //void DrawEllipse(const IColor& color, float x, float y, float r1, float r2, float angle, const IBlend* pBlend, float thickness) override;

  //void FillTriangle(const IColor& color, float x1, float y1, float x2, float y2, float x3, float y3, const IBlend* pBlend) override;
  void FillRect(const IColor& color, const IRECT& bounds, const IBlend* pBlend) override;
  void FillRoundRect(const IColor& color, const IRECT& bounds, float cornerRadius, const IBlend* pBlend) override;
  //void FillRoundRect(const IColor& color, const IRECT& bounds, float cRTL, float cRTR, float cRBR, float cRBL, const IBlend* pBlend) override;
  //void FillConvexPolygon(const IColor& color, float* x, float* y, int nPoints, const IBlend* pBlend) override;
  void FillArc(const IColor& color, float cx, float cy, float r, float a1, float a2, const IBlend* pBlend) override;
  void FillCircle(const IColor& color, float cx, float cy, float r, const IBlend* pBlend) override;
  void FillEllipse(const IColor& color, const IRECT& bounds, const IBlend* pBlend) override;
  //void FillEllipse(const IColor& color, float x, float y, float r1, float r2, float angle, const IBlend* pBlend) override;
#endif
  void DrawFastDropShadow(const IRECT& innerBounds, const IRECT& outerBounds, float xyDrop, float roundness, float blur, IBlend* pBlend) override;
  
  IColor GetPoint(int x, int y) override;
  void* GetDrawContext() override { return (void*) mCanvas; }

  bool BitmapExtSupported(const char* ext) override;
  int AlphaChannel() const override { return 3; }
  bool FlippedBitmap() const override { return false; }

  APIBitmap* CreateAPIBitmap(int width, int height, float scale, double drawScale, bool cacheable = false) override;

  void ApplyLayerDropShadow(ILayerPtr& layer, const IShadow& shadow) override;
  void GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data) override;
  void ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow) override;

  void UpdateLayer() override;
  
  void DrawMultiLineText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend) override;

protected:
#if defined OS_LINUX && (defined IGRAPHICS_CPU || defined IGRAPHICS_VULKAN)
  /** Present the raster surface using the Linux platform window (also the Vulkan fallback). */
  virtual void PresentCPUFrame(const SkPixmap& pixels) = 0;
#endif
#if defined IGRAPHICS_VULKAN
  /** Present the last frame again if no swapchain image was free when it was drawn.
   *  Call this from the platform's display timer when nothing needs redrawing. */
  void RetryPendingPresent();
#endif

    
  float DoMeasureText(const IText& text, const char* str, IRECT& bounds) const override;
  void DoDrawText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend) override;

  bool LoadAPIFont(const char* fontID, const PlatformFontPtr& font) override;

  APIBitmap* LoadAPIBitmap(const char* fileNameOrResID, int scale, EResourceLocation location, const char* ext) override;
  APIBitmap* LoadAPIBitmap(const char* name, const void* pData, int dataSize, int scale) override;
private:  
  void PrepareAndMeasureText(const IText& text, const char* str, IRECT& r, double& x, double & y, SkFont& font) const;

  void PathTransformSetMatrix(const IMatrix& m) override;
  void SetClipRegion(const IRECT& r) override;
    
  void RenderPath(SkPaint& paint);
    
#if defined IGRAPHICS_VULKAN
  // The Vulkan device must outlive the context and its surfaces.
  std::unique_ptr<SkiaVulkanWindow> mVulkan;
#endif
  sk_sp<SkSurface> mSurface;
  SkCanvas* mCanvas = nullptr;
  SkPathBuilder mMainPath;
  SkMatrix mMatrix;
  SkMatrix mClipMatrix;
  SkMatrix mFinalMatrix;

#if defined OS_WIN && (defined IGRAPHICS_CPU || defined IGRAPHICS_VULKAN)
  void PresentRasterFrame();
#endif
  
#if defined IGRAPHICS_SKIA_GRAPHITE
  class GraphiteImageProvider;

  /** Snap the work recorded so far and submit it to the GPU */
  void SubmitGraphiteRecording(bool syncToCpu);
  /** Read back pixels from a Graphite surface (blocks until the GPU work is done) */
  bool ReadGraphiteSurfacePixels(SkSurface* pSurface, const SkImageInfo& info, void* pData, size_t rowBytes, int x, int y);

  std::unique_ptr<skgpu::graphite::Context> mGraphiteContext;
  std::unique_ptr<skgpu::graphite::Recorder> mGraphiteRecorder;
  sk_sp<GraphiteImageProvider> mGraphiteImageProvider;
  sk_sp<SkSurface> mScreenSurface;
#elif !defined IGRAPHICS_CPU
  sk_sp<GrDirectContext> mGrContext;
  sk_sp<SkSurface> mScreenSurface;
#endif
  
#if !defined IGRAPHICS_NO_SKIA_SKPARAGRAPH
  sk_sp<skia::textlayout::FontCollection> mFontCollection;
#endif
  
#ifdef IGRAPHICS_METAL
  void* mMTLDevice = nullptr;
  void* mMTLCommandQueue = nullptr;
  void* mMTLDrawable = nullptr;
  void* mMTLLayer = nullptr;
#endif

  static StaticStorage<Font> sFontCache;
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE

