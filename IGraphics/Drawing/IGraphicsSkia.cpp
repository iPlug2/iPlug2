#include <cmath>
#include <map>

#include "IGraphicsSkia.h"

#pragma warning( push )
#pragma warning( disable : 4244 )
#include "include/core/SkMaskFilter.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkTypeface.h"
#include "include/core/SkVertices.h"
#include "include/core/SkSwizzle.h"
#include "include/core/SkBitmap.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkPathEffect.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"

#if !defined IGRAPHICS_NO_SKIA_SKPARAGRAPH
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"
#include "modules/skparagraph/include/ParagraphBuilder.h"
#include "modules/skparagraph/include/ParagraphStyle.h"
#include "modules/skparagraph/include/TextStyle.h"
#include "modules/skshaper/include/SkShaper.h"
#include "modules/skunicode/include/SkUnicode_icu.h"
#endif
#pragma warning( pop )
#if defined IGRAPHICS_SKIA_GRAPHITE
  #include "include/gpu/graphite/BackendTexture.h"
  #include "include/gpu/graphite/ContextOptions.h"
  #include "include/gpu/graphite/GraphiteTypes.h"
  #include "include/gpu/graphite/Image.h"
  #include "include/gpu/graphite/ImageProvider.h"
  #include "include/gpu/graphite/Recording.h"
  #include "include/gpu/graphite/Surface.h"
  #include <unordered_map>
#else
  #include "include/gpu/ganesh/SkSurfaceGanesh.h"
  #include "include/gpu/ganesh/GrBackendSurface.h"
#endif

#if defined OS_MAC || defined OS_IOS
  #include "include/utils/mac/SkCGUtils.h"
  #if defined IGRAPHICS_GL2
    #error SKIA doesn't work correctly with IGRAPHICS_GL2
  #elif defined IGRAPHICS_GL3
    #include <OpenGL/gl3.h>
  #elif defined IGRAPHICS_METAL
    // even though this is a .cpp we are in an objc(pp) compilation unit
    #import <Metal/Metal.h>
    #import <QuartzCore/CAMetalLayer.h>
    #if defined IGRAPHICS_SKIA_GRAPHITE
      #include "include/gpu/graphite/mtl/MtlBackendContext.h"
      #include "include/gpu/graphite/mtl/MtlGraphiteTypes.h"
    #else
      #include "include/gpu/ganesh/mtl/GrMtlBackendContext.h"
      #include "include/gpu/ganesh/mtl/GrMtlDirectContext.h"
      #include "include/gpu/ganesh/mtl/GrMtlBackendSurface.h"
    #endif
  #elif !defined IGRAPHICS_CPU
    #error Define either IGRAPHICS_GL2, IGRAPHICS_GL3, IGRAPHICS_METAL, or IGRAPHICS_CPU for IGRAPHICS_SKIA with OS_MAC
  #endif

  #include "include/ports/SkFontMgr_mac_ct.h"

#elif defined OS_WIN
  #include "include/ports/SkTypeface_win.h"
  #if defined IGRAPHICS_VULKAN
    #include "IGraphicsSkiaVulkan.h"
  #endif

  #pragma comment(lib, "skia.lib")

  #ifndef IGRAPHICS_NO_SKIA_SKPARAGRAPH
    #pragma comment(lib, "skparagraph.lib")
    #pragma comment(lib, "skshaper.lib")
    #pragma comment(lib, "skunicode_core.lib")
    #pragma comment(lib, "skunicode_icu.lib")
  #endif


#elif defined OS_LINUX
  #include "include/ports/SkFontMgr_fontconfig.h"
  #include "include/ports/SkFontScanner_FreeType.h"
  #if defined IGRAPHICS_VULKAN
    #include "IGraphicsSkiaVulkan.h"
  #endif
#endif

#if defined IGRAPHICS_GL
  #include "include/gpu/ganesh/gl/GrGLInterface.h"
  #include "include/gpu/ganesh/gl/GrGLDirectContext.h"
  #include "include/gpu/ganesh/gl/GrGLBackendSurface.h"

  #if defined OS_MAC
    #include "include/gpu/ganesh/gl/mac/GrGLMakeMacInterface.h"
  #elif defined OS_WIN
    #include "include/gpu/ganesh/gl/win/GrGLMakeWinInterface.h"
    #pragma comment(lib, "opengl32.lib")
  #endif

#endif

using namespace iplug;
using namespace igraphics;

extern std::map<std::string, MTLTexturePtr> gTextureMap;

#pragma mark - Private Classes and Structs

class IGraphicsSkia::Bitmap : public APIBitmap
{
public:
  Bitmap(sk_sp<SkSurface> surface, int width, int height, float scale, float drawScale);
  Bitmap(const char* path, double sourceScale);
  Bitmap(const void* pData, int size, double sourceScale);
  Bitmap(sk_sp<SkImage>, double sourceScale);

private:
  SkiaDrawable mDrawable;
};
  
IGraphicsSkia::Bitmap::Bitmap(sk_sp<SkSurface> surface, int width, int height, float scale, float drawScale)
{
  mDrawable.mSurface = surface;
  mDrawable.mIsSurface = true;
  
  SetBitmap(&mDrawable, width, height, scale, drawScale);
}

IGraphicsSkia::Bitmap::Bitmap(const char* path, double sourceScale)
{
  sk_sp<SkData> data = SkData::MakeFromFileName(path);
  
  assert(data && "Unable to load file at path");
  
  auto image = SkImages::DeferredFromEncodedData(data);
  
#ifdef IGRAPHICS_CPU
  image = image->makeRasterImage();
#endif
  
  mDrawable.mImage = image;
  
  mDrawable.mIsSurface = false;
  SetBitmap(&mDrawable, mDrawable.mImage->width(), mDrawable.mImage->height(), sourceScale, 1.f);
}

IGraphicsSkia::Bitmap::Bitmap(const void* pData, int size, double sourceScale)
{
  auto data = SkData::MakeWithoutCopy(pData, size);
  auto image = SkImages::DeferredFromEncodedData(data);
  
#ifdef IGRAPHICS_CPU
  image = image->makeRasterImage();
#endif
  
  mDrawable.mImage = image;

  mDrawable.mIsSurface = false;
  SetBitmap(&mDrawable, mDrawable.mImage->width(), mDrawable.mImage->height(), sourceScale, 1.f);
}

IGraphicsSkia::Bitmap::Bitmap(sk_sp<SkImage> image, double sourceScale)
{
#ifdef IGRAPHICS_CPU
  mDrawable.mImage = image->makeRasterImage();
#else
  mDrawable.mImage = image;
#endif

  SetBitmap(&mDrawable, mDrawable.mImage->width(), mDrawable.mImage->height(), sourceScale, 1.f);
}

#if defined IGRAPHICS_SKIA_GRAPHITE
/** Graphite needs CPU-backed images (decoded bitmaps, raster layers) to be uploaded to textures
 * before they can be drawn. This provider caches the uploads by image ID, so static bitmaps are
 * uploaded once rather than every time they are drawn. Entries that are not used for a number of
 * frames are purged, which bounds the memory used by images whose content changes (e.g. snapshots
 * of cacheable raster layers). */
class IGraphicsSkia::GraphiteImageProvider : public skgpu::graphite::ImageProvider
{
public:
  static constexpr uint64_t kMaxUnusedFrames = 120;

  sk_sp<SkImage> findOrCreate(skgpu::graphite::Recorder* pRecorder, const SkImage* pImage, SkImage::RequiredProperties props) override
  {
    const uint64_t key = (static_cast<uint64_t>(pImage->uniqueID()) << 1) | (props.fMipmapped ? 1 : 0);
    auto it = mCache.find(key);

    if (it != mCache.end())
    {
      it->second.mLastUsedFrame = mFrame;
      return it->second.mImage;
    }

    sk_sp<SkImage> textureImage = SkImages::TextureFromImage(pRecorder, pImage, props);

    if (textureImage)
      mCache[key] = { textureImage, mFrame };

    return textureImage;
  }

  /** Call once per frame, after the frame's recording has been snapped */
  void EndFrame()
  {
    for (auto it = mCache.begin(); it != mCache.end();)
    {
      if (mFrame - it->second.mLastUsedFrame > kMaxUnusedFrames)
        it = mCache.erase(it);
      else
        ++it;
    }

    mFrame++;
  }

  void Clear() { mCache.clear(); }

private:
  struct Entry
  {
    sk_sp<SkImage> mImage;
    uint64_t mLastUsedFrame;
  };

  std::unordered_map<uint64_t, Entry> mCache;
  uint64_t mFrame = 0;
};
#endif

struct IGraphicsSkia::Font
{
  Font(IFontDataPtr&& data, sk_sp<SkTypeface> typeFace)
    : mData(std::move(data)), mTypeface(typeFace) {}
    
  IFontDataPtr mData;
  sk_sp<SkTypeface> mTypeface;
};

// Fonts
StaticStorage<IGraphicsSkia::Font> IGraphicsSkia::sFontCache;

#pragma mark - Utility conversions

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

SkColor SkiaColor(const IColor& color, const IBlend* pBlend)
{
  if (pBlend)
    return SkColorSetARGB(Clip(static_cast<int>(pBlend->mWeight * color.A), 0, 255), color.R, color.G, color.B);
  else
    return SkColorSetARGB(color.A, color.R, color.G, color.B);
}

SkRect SkiaRect(const IRECT& r)
{
  return SkRect::MakeLTRB(r.L, r.T, r.R, r.B);
}

SkBlendMode SkiaBlendMode(const IBlend* pBlend)
{
  if (!pBlend)
    return SkBlendMode::kSrcOver;
    
  switch (pBlend->mMethod)
  {
    case EBlend::SrcOver:      return SkBlendMode::kSrcOver;
    case EBlend::SrcIn:        return SkBlendMode::kSrcIn;
    case EBlend::SrcOut:       return SkBlendMode::kSrcOut;
    case EBlend::SrcAtop:      return SkBlendMode::kSrcATop;
    case EBlend::DstOver:      return SkBlendMode::kDstOver;
    case EBlend::DstIn:        return SkBlendMode::kDstIn;
    case EBlend::DstOut:       return SkBlendMode::kDstOut;
    case EBlend::DstAtop:      return SkBlendMode::kDstATop;
    case EBlend::Add:          return SkBlendMode::kPlus;
    case EBlend::XOR:          return SkBlendMode::kXor;
  }
  
  return SkBlendMode::kClear;
}

SkTileMode SkiaTileMode(const IPattern& pattern)
{
  switch (pattern.mExtend)
  {
    case EPatternExtend::None:      return SkTileMode::kDecal;
    case EPatternExtend::Reflect:   return SkTileMode::kMirror;
    case EPatternExtend::Repeat:    return SkTileMode::kRepeat;
    case EPatternExtend::Pad:       return SkTileMode::kClamp;
  }

  return SkTileMode::kClamp;
}

SkPaint SkiaPaint(const IPattern& pattern, const IBlend* pBlend)
{
  SkPaint paint;
  paint.setAntiAlias(true);
  paint.setBlendMode(SkiaBlendMode(pBlend));
  int numStops = pattern.NStops();
    
  if (pattern.mType == EPatternType::Solid || numStops <  2)
  {
    paint.setColor(SkiaColor(pattern.GetStop(0).mColor, pBlend));
  }
  else
  {
    double x1 = 0.0;
    double y1 = 0.0;
    double x2 = 0.0;
    double y2 = 1.0;
      
    IMatrix m = pattern.mTransform;
    m.Invert();
    m.TransformPoint(x1, y1);
    m.TransformPoint(x2, y2);
      
    SkPoint points[2] =
    {
      SkPoint::Make(x1, y1),
      SkPoint::Make(x2, y2)
    };
    
    SkColor4f colors[8];
    SkScalar positions[8];
      
    assert(numStops <= 8);
    
    for(int i = 0; i < numStops; i++)
    {
      const IColorStop& stop = pattern.GetStop(i);
      colors[i] = SkColor4f::FromColor(SkiaColor(stop.mColor, pBlend));
      positions[i] = stop.mOffset;
    }

    const SkSpan<const SkColor4f> colorSpan(colors, numStops);
    const SkSpan<const float> positionSpan(positions, numStops);

    switch (pattern.mType)
    {
    case EPatternType::Linear:
    {
      const SkGradient gradient(SkGradient::Colors(colorSpan, positionSpan, SkiaTileMode(pattern)), {});
      paint.setShader(SkShaders::LinearGradient(points, gradient));
      break;
    }

    case EPatternType::Radial:
    {
      float xd = points[0].x() - points[1].x();
      float yd = points[0].y() - points[1].y();
      float radius = std::sqrt(xd * xd + yd * yd);
      const SkGradient gradient(SkGradient::Colors(colorSpan, positionSpan, SkiaTileMode(pattern)), {});
      paint.setShader(SkShaders::RadialGradient(points[0], radius, gradient));
      break;
    }

    case EPatternType::Sweep:
    {
      SkMatrix matrix = SkMatrix::MakeAll(m.mXX, m.mYX, 0, m.mXY, m.mYY, 0, 0, 0, 1);
      // Stops are spread evenly over the sweep, which ends at the last stop's offset
      const SkGradient gradient(SkGradient::Colors(colorSpan, SkTileMode::kDecal), {});
      paint.setShader(SkShaders::SweepGradient(SkPoint::Make(x1, y1), 0, 360 * positions[numStops - 1], gradient, &matrix));
      break;
    }

    default:
      break;
    }
  }
    
  return paint;
}

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE

#pragma mark -

static sk_sp<SkFontMgr> SFontMgrFactory()
{
#if defined OS_MAC || defined OS_IOS
  return SkFontMgr_New_CoreText(nullptr);
#elif defined OS_WIN
  return SkFontMgr_New_DirectWrite();
#elif defined OS_LINUX
  return SkFontMgr_New_FontConfig(nullptr, SkFontScanner_Make_FreeType());
#else
  #error "Not supported"
#endif
}

bool gFontMgrFactoryCreated = false;

sk_sp<SkFontMgr> SkFontMgrRefDefault()
{
  static std::once_flag flag;
  static sk_sp<SkFontMgr> mgr;
  std::call_once(flag, [] {
    mgr = SFontMgrFactory();
    gFontMgrFactoryCreated = true;
  });
  return mgr;
}

#if !defined IGRAPHICS_NO_SKIA_SKPARAGRAPH

bool gSkUnicodeCreated = false;

sk_sp<SkUnicode> GetUnicode()
{
  static std::once_flag flag;
  static sk_sp<SkUnicode> unicode;
  std::call_once(flag, [] {
    unicode = SkUnicodes::ICU::Make();
    gSkUnicodeCreated = true;
  });

  if (!unicode)
  {
    DBGMSG("Could not load unicode data\n");
    return nullptr;
  }

  return unicode;
}
#endif

IGraphicsSkia::IGraphicsSkia(IGEditorDelegate& dlg, int w, int h, int fps, float scale)
: IGraphics(dlg, w, h, fps, scale)
{
  mMainPath.setIsVolatile(true);
  
#if defined IGRAPHICS_CPU
  DBGMSG("IGraphics Skia CPU @ %i FPS\n", fps);
#elif defined IGRAPHICS_VULKAN
  DBGMSG("IGraphics Skia Vulkan (Graphite) @ %i FPS\n", fps);
#elif defined IGRAPHICS_SKIA_GRAPHITE
  DBGMSG("IGraphics Skia METAL (Graphite) @ %i FPS\n", fps);
#elif defined IGRAPHICS_METAL
  DBGMSG("IGraphics Skia METAL (Ganesh) @ %i FPS\n", fps);
#elif defined IGRAPHICS_GL
  DBGMSG("IGraphics Skia GL @ %i FPS\n", fps);
#endif
  StaticStorage<Font>::Accessor storage(sFontCache);
  storage.Retain();
  
#if !defined IGRAPHICS_NO_SKIA_SKPARAGRAPH
  mFontCollection = sk_make_sp<skia::textlayout::FontCollection>();
  mFontCollection->enableFontFallback();
  mFontCollection->setDefaultFontManager(SkFontMgrRefDefault());
#endif
}

IGraphicsSkia::~IGraphicsSkia()
{
  StaticStorage<Font>::Accessor storage(sFontCache);
  storage.Release();
}

bool IGraphicsSkia::BitmapExtSupported(const char* ext)
{
  char extLower[32];
  ToLower(extLower, ext);
  return (strstr(extLower, "png") != nullptr) || (strstr(extLower, "jpg") != nullptr) || (strstr(extLower, "jpeg") != nullptr);
}

APIBitmap* IGraphicsSkia::LoadAPIBitmap(const char* fileNameOrResID, int scale, EResourceLocation location, const char* ext)
{
//#ifdef OS_IOS
//  if (location == EResourceLocation::kPreloadedTexture)
//  {
//    assert(0 && "SKIA does not yet load KTX textures");
//    GrMtlTextureInfo textureInfo;
//    textureInfo.fTexture.retain((void*)(gTextureMap[fileNameOrResID]));
//    id<MTLTexture> texture = (id<MTLTexture>) textureInfo.fTexture.get();
//
//    MTLPixelFormat pixelFormat = texture.pixelFormat;
//
//    auto grBackendTexture = GrBackendTexture(texture.width, texture.height, GrMipMapped::kNo, textureInfo);
//
//    sk_sp<SkImage> image = SkImage::MakeFromTexture(mGrContext.get(), grBackendTexture, kTopLeft_GrSurfaceOrigin, kBGRA_8888_SkColorType, kOpaque_SkAlphaType, nullptr);
//    return new Bitmap(image, scale);
//  }
//  else
//#endif
#ifdef OS_WIN
  if (location == EResourceLocation::kWinBinary)
  {
    int size = 0;
    const void* pData = LoadWinResource(fileNameOrResID, ext, size, GetWinModuleHandle());
    return new Bitmap(pData, size, scale);
  }
  else
#endif
  return new Bitmap(fileNameOrResID, scale);
}

APIBitmap* IGraphicsSkia::LoadAPIBitmap(const char* name, const void* pData, int dataSize, int scale)
{
  return new Bitmap(pData, dataSize, scale);
}

void IGraphicsSkia::OnViewInitialized(void* pContext)
{
#if defined IGRAPHICS_GL
#if defined OS_MAC
  auto glInterface = GrGLInterfaces::MakeMac();
#elif defined OS_WIN
  auto glInterface = GrGLInterfaces::MakeWin();
#elif defined OS_LINUX
  auto glInterface = GrGLMakeNativeInterface();
#endif
  mGrContext = GrDirectContexts::MakeGL(glInterface);
#elif defined IGRAPHICS_SKIA_GRAPHITE
#if defined IGRAPHICS_VULKAN
  mVulkan = std::make_unique<SkiaVulkanWindow>();
#if defined OS_WIN
  mGraphiteContext = mVulkan->Initialize(static_cast<HWND>(GetWindow()));
#else
  // The Linux platform passes the X11 Display that owns the editor window.
  mGraphiteContext = mVulkan->Initialize(static_cast<Display*>(pContext), static_cast<Window>(reinterpret_cast<uintptr_t>(GetWindow())));
#endif
#else
  CAMetalLayer* pMTLLayer = (CAMetalLayer*) pContext;
  id<MTLDevice> device = pMTLLayer.device;
  id<MTLCommandQueue> commandQueue = [device newCommandQueue];
  skgpu::graphite::MtlBackendContext backendContext = {};
  backendContext.fDevice.retain((CFTypeRef) device);
  backendContext.fQueue.retain((CFTypeRef) commandQueue);
  skgpu::graphite::ContextOptions contextOptions;
  mGraphiteContext = skgpu::graphite::ContextFactory::MakeMetal(backendContext, contextOptions);
  assert(mGraphiteContext && "Failed to create Skia Graphite Metal context");
  mMTLDevice = (void*) device;
  mMTLCommandQueue = (void*) commandQueue;
  mMTLLayer = pContext;
#endif

  if (mGraphiteContext)
  {
    mGraphiteImageProvider = sk_make_sp<GraphiteImageProvider>();
    skgpu::graphite::RecorderOptions recorderOptions;
    recorderOptions.fImageProvider = mGraphiteImageProvider;
    mGraphiteRecorder = mGraphiteContext->makeRecorder(recorderOptions);
  }

#if defined IGRAPHICS_VULKAN
  if (!mGraphiteRecorder)
  {
    DBGMSG("Vulkan unavailable, using Skia CPU\n");
    mGraphiteContext.reset();
    mVulkan.reset();
  }
#endif
#elif defined IGRAPHICS_METAL
  CAMetalLayer* pMTLLayer = (CAMetalLayer*) pContext;
  id<MTLDevice> device = pMTLLayer.device;
  id<MTLCommandQueue> commandQueue = [device newCommandQueue];
  GrMtlBackendContext backendContext = {};
  backendContext.fDevice.retain((__bridge GrMTLHandle) device);
  backendContext.fQueue.retain((__bridge GrMTLHandle) commandQueue);
  mGrContext = GrDirectContexts::MakeMetal(backendContext);
  mMTLDevice = (void*) device;
  mMTLCommandQueue = (void*) commandQueue;
  mMTLLayer = pContext;
#endif

  DrawResize();
}

void IGraphicsSkia::OnViewDestroyed()
{
  RemoveAllControls();

#if defined IGRAPHICS_GL
  mSurface = nullptr;
  mScreenSurface = nullptr;
  mGrContext = nullptr;
#elif defined IGRAPHICS_SKIA_GRAPHITE
  // Flush outstanding work and wait for the GPU, then tear down in dependency order
  if (mGraphiteContext && mGraphiteRecorder)
    SubmitGraphiteRecording(true);

  mCanvas = nullptr;
  mSurface = nullptr;
  mScreenSurface = nullptr;
  mGraphiteRecorder = nullptr;
  if (mGraphiteImageProvider)
    mGraphiteImageProvider->Clear();
  mGraphiteImageProvider = nullptr;
  mGraphiteContext = nullptr;
#if defined IGRAPHICS_VULKAN
  mVulkan.reset();
#else
  mMTLDrawable = nullptr;
  [(id<MTLCommandQueue>) mMTLCommandQueue release];
  mMTLCommandQueue = nullptr;
  mMTLLayer = nullptr;
  mMTLDevice = nullptr;
#endif
#elif defined IGRAPHICS_METAL
  [(id<MTLCommandQueue>) mMTLCommandQueue release];
  mMTLCommandQueue = nullptr;
  mMTLLayer = nullptr;
  mMTLDevice = nullptr;
#endif
}

void IGraphicsSkia::DrawResize()
{
  ScopedGLContext scopedGLContext{this};
  auto w = static_cast<int>(std::ceil(static_cast<float>(WindowWidth()) * GetScreenScale()));
  auto h = static_cast<int>(std::ceil(static_cast<float>(WindowHeight()) * GetScreenScale()));
  
#if defined IGRAPHICS_SKIA_GRAPHITE
  if (mGraphiteRecorder)
  {
    SkImageInfo info = SkImageInfo::MakeN32Premul(w, h);
    mSurface = SkSurfaces::RenderTarget(mGraphiteRecorder.get(), info);
  }
#if defined IGRAPHICS_VULKAN
  if (mVulkan)
    mVulkan->Resize(w, h);
  else
    mSurface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(w, h));
#endif
#elif defined IGRAPHICS_GL || defined IGRAPHICS_METAL
  if (mGrContext.get())
  {
    SkImageInfo info = SkImageInfo::MakeN32Premul(w, h);
    mSurface = SkSurfaces::RenderTarget(mGrContext.get(), skgpu::Budgeted::kYes, info);
  }
#else
  SkImageInfo info = SkImageInfo::MakeN32Premul(w, h);
  mSurface = SkSurfaces::Raster(info);
#endif
  if (mSurface)
  {
    mCanvas = mSurface->getCanvas();
    mCanvas->save();
  }
}

void IGraphicsSkia::BeginFrame()
{
#if defined IGRAPHICS_GL
  if (mGrContext.get())
  {
    int width = WindowWidth() * GetScreenScale();
    int height = WindowHeight() * GetScreenScale();
    
    // Bind to the current main framebuffer
    int fbo = 0, samples = 0, stencilBits = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);
    glGetIntegerv(GL_SAMPLES, &samples);
#if defined IGRAPHICS_GL3 && !defined OS_LINUX
    glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_STENCIL, GL_FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE, &stencilBits);
#else
    // On Linux the GL3 context is a compatibility profile, where the default
    // GLX framebuffer's stencil size is read with GL_STENCIL_BITS.
    glGetIntegerv(GL_STENCIL_BITS, &stencilBits);
#endif
    
    GrGLFramebufferInfo fbInfo;
    fbInfo.fFBOID = fbo;
    fbInfo.fFormat = 0x8058;

    auto backendRT = GrBackendRenderTargets::MakeGL(width, height, samples, stencilBits, fbInfo);

    mScreenSurface = SkSurfaces::WrapBackendRenderTarget(mGrContext.get(), backendRT, kBottomLeft_GrSurfaceOrigin, kRGBA_8888_SkColorType, nullptr, nullptr);
    assert(mScreenSurface);
  }
#elif defined IGRAPHICS_SKIA_GRAPHITE
  if (mGraphiteRecorder)
  {
    mGraphiteContext->checkAsyncWorkCompletion();
#if defined IGRAPHICS_METAL

    id<CAMetalDrawable> drawable = [(CAMetalLayer*) mMTLLayer nextDrawable];
    mMTLDrawable = (void*) drawable;
    mScreenSurface = nullptr;

    if (drawable)
    {
      id<MTLTexture> texture = drawable.texture;
      auto backendTex = skgpu::graphite::BackendTextures::MakeMetal(SkISize::Make((int) texture.width, (int) texture.height), (CFTypeRef) texture);
      mScreenSurface = SkSurfaces::WrapBackendTexture(mGraphiteRecorder.get(), backendTex, nullptr, nullptr);
      assert(mScreenSurface);
    }
#endif
  }
#elif defined IGRAPHICS_METAL
  if (mGrContext.get())
  {
    int width = WindowWidth() * GetScreenScale();
    int height = WindowHeight() * GetScreenScale();
    
    id<CAMetalDrawable> drawable = [(CAMetalLayer*) mMTLLayer nextDrawable];
    
    GrMtlTextureInfo fbInfo;
    fbInfo.fTexture.retain((const void*)(drawable.texture));
    auto backendRT = GrBackendRenderTargets::MakeMtl(width, height, fbInfo);
    mScreenSurface = SkSurfaces::WrapBackendRenderTarget(mGrContext.get(), backendRT, kTopLeft_GrSurfaceOrigin, kBGRA_8888_SkColorType, nullptr, nullptr);
    
    mMTLDrawable = (void*) drawable;
    assert(mScreenSurface);
  }
#endif

  IGraphics::BeginFrame();
}

#if defined OS_WIN && (defined IGRAPHICS_CPU || defined IGRAPHICS_VULKAN)
void IGraphicsSkia::PresentRasterFrame()
{
  SkPixmap pixels;
  if (!mSurface || !mSurface->peekPixels(&pixels))
    return;

  BITMAPINFO info {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = pixels.width();
  info.bmiHeader.biHeight = -pixels.height(); // top-down DIB
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  HWND hwnd = static_cast<HWND>(GetWindow());
  PAINTSTRUCT ps;
  HDC dc = BeginPaint(hwnd, &ps);
  StretchDIBits(dc, 0, 0, pixels.width(), pixels.height(), 0, 0, pixels.width(), pixels.height(),
                pixels.addr(), &info, DIB_RGB_COLORS, SRCCOPY);
  EndPaint(hwnd, &ps);
}
#endif

void IGraphicsSkia::EndFrame()
{
#ifdef IGRAPHICS_CPU
  #if defined OS_MAC || defined OS_IOS
    SkPixmap pixmap;
    mSurface->peekPixels(&pixmap);
    SkBitmap bmp;
    bmp.installPixels(pixmap);  
    CGContext* pCGContext = (CGContextRef) GetPlatformContext();
    CGContextSaveGState(pCGContext);
    CGContextScaleCTM(pCGContext, 1.0 / GetScreenScale(), 1.0 / GetScreenScale());
    SkCGDrawBitmap(pCGContext, bmp, 0, 0);
    CGContextRestoreGState(pCGContext);
  #elif defined OS_WIN
    PresentRasterFrame();
  #elif defined OS_LINUX
    SkPixmap pixels;
    if (mSurface && mSurface->peekPixels(&pixels))
      PresentCPUFrame(pixels);
  #else
    #error NOT IMPLEMENTED
  #endif
#elif defined IGRAPHICS_VULKAN
  if (mVulkan)
  {
    if (!mVulkan->Present(*mGraphiteContext, *mGraphiteRecorder, *mSurface))
      SubmitGraphiteRecording(false);
    mGraphiteImageProvider->EndFrame();
  }
  else
  {
  #if defined OS_WIN
    PresentRasterFrame();
  #else
    SkPixmap pixels;
    if (mSurface && mSurface->peekPixels(&pixels))
      PresentCPUFrame(pixels);
  #endif
  }
#elif defined IGRAPHICS_SKIA_GRAPHITE
  if (!mGraphiteRecorder)
    return;

  if (mScreenSurface)
    mSurface->draw(mScreenSurface->getCanvas(), 0.0, 0.0, nullptr);

  // Graphite submits to the same MTLCommandQueue, so the present below is ordered after the draw
  SubmitGraphiteRecording(false);
  mGraphiteImageProvider->EndFrame();
  mScreenSurface = nullptr;

  if (mMTLDrawable)
  {
    id<MTLCommandBuffer> commandBuffer = [(id<MTLCommandQueue>) mMTLCommandQueue commandBuffer];
    commandBuffer.label = @"Present";
    [commandBuffer presentDrawable:(id<CAMetalDrawable>) mMTLDrawable];
    [commandBuffer commit];
    mMTLDrawable = nullptr;
  }
#else // GPU (Ganesh)
  mSurface->draw(mScreenSurface->getCanvas(), 0.0, 0.0, nullptr);

  if (auto dContext = GrAsDirectContext(mScreenSurface->getCanvas()->recordingContext())) {
    dContext->flushAndSubmit();
  }

  #ifdef IGRAPHICS_METAL
    id<MTLCommandBuffer> commandBuffer = [(id<MTLCommandQueue>) mMTLCommandQueue commandBuffer];
    commandBuffer.label = @"Present";
  
    [commandBuffer presentDrawable:(id<CAMetalDrawable>) mMTLDrawable];
    [commandBuffer commit];
  #endif
#endif
}

#if defined IGRAPHICS_VULKAN
void IGraphicsSkia::RetryPendingPresent()
{
  if (!mVulkan || !mVulkan->PresentPending() || !mSurface)
    return;

  mGraphiteContext->checkAsyncWorkCompletion();
  if (!mVulkan->Present(*mGraphiteContext, *mGraphiteRecorder, *mSurface))
    SubmitGraphiteRecording(false);
}
#endif

#if defined IGRAPHICS_SKIA_GRAPHITE
void IGraphicsSkia::SubmitGraphiteRecording(bool syncToCpu)
{
  std::unique_ptr<skgpu::graphite::Recording> recording = mGraphiteRecorder->snap();

  if (recording)
  {
    skgpu::graphite::InsertRecordingInfo insertInfo;
    insertInfo.fRecording = recording.get();
    mGraphiteContext->insertRecording(insertInfo);
  }

  skgpu::graphite::SubmitInfo submitInfo;
  submitInfo.fSync = syncToCpu ? skgpu::graphite::SyncToCpu::kYes : skgpu::graphite::SyncToCpu::kNo;
  mGraphiteContext->submit(submitInfo);
}

bool IGraphicsSkia::ReadGraphiteSurfacePixels(SkSurface* pSurface, const SkImageInfo& info, void* pData, size_t rowBytes, int x, int y)
{
  if (!mGraphiteContext || !mGraphiteRecorder)
    return false;

  struct ReadContext
  {
    const SkImageInfo& mInfo;
    void* mData;
    size_t mRowBytes;
    bool mSuccess = false;
  } readContext { info, pData, rowBytes };

  const SkIRect srcRect = SkIRect::MakeXYWH(x, y, info.width(), info.height());

  if (!SkIRect::MakeSize(pSurface->imageInfo().dimensions()).contains(srcRect))
    return false;

  // Make sure all drawing recorded so far is on the GPU before reading back
  SubmitGraphiteRecording(false);

  mGraphiteContext->asyncRescaleAndReadPixels(pSurface, info, srcRect,
                                              SkImage::RescaleGamma::kSrc, SkImage::RescaleMode::kNearest,
                                              [](SkImage::ReadPixelsContext ctx, std::unique_ptr<const SkImage::AsyncReadResult> result) {
    auto* pReadContext = static_cast<ReadContext*>(ctx);
    if (result && result->count() == 1)
    {
      const auto* pSrc = static_cast<const uint8_t*>(result->data(0));
      auto* pDst = static_cast<uint8_t*>(pReadContext->mData);
      const size_t bytesPerRow = pReadContext->mInfo.minRowBytes();
      for (int row = 0; row < pReadContext->mInfo.height(); row++)
        memcpy(pDst + row * pReadContext->mRowBytes, pSrc + row * result->rowBytes(0), bytesPerRow);
      pReadContext->mSuccess = true;
    }
  }, &readContext);

  // Blocks until the read has completed and the callback has been called
  skgpu::graphite::SubmitInfo submitInfo;
  submitInfo.fSync = skgpu::graphite::SyncToCpu::kYes;
  mGraphiteContext->submit(submitInfo);

  return readContext.mSuccess;
}
#endif

void IGraphicsSkia::DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend)
{
  SkPaint p;
  
  p.setAntiAlias(true);
  p.setBlendMode(SkiaBlendMode(pBlend));
  if (pBlend)
    p.setAlpha(Clip(static_cast<int>(pBlend->mWeight * 255), 0, 255));
    
  SkiaDrawable* image = bitmap.GetAPIBitmap()->GetBitmap();

  double scale1 = 1.0 / (bitmap.GetScale() * bitmap.GetDrawScale());
  double scale2 = bitmap.GetScale() * bitmap.GetDrawScale();
  
  mCanvas->save();
  mCanvas->clipRect(SkiaRect(dest));
  mCanvas->translate(dest.L, dest.T);
  mCanvas->scale(scale1, scale1);
  mCanvas->translate(-srcX * scale2, -srcY * scale2);
  
#ifdef IGRAPHICS_CPU
  auto samplingOptions = SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone);
#else
  auto samplingOptions = SkSamplingOptions(SkCubicResampler::Mitchell());
#endif
    
  if (image->mIsSurface)
    image->mSurface->draw(mCanvas, 0.0, 0.0, samplingOptions, &p);
  else
    mCanvas->drawImage(image->mImage, 0.0, 0.0, samplingOptions, &p);
    
  mCanvas->restore();
}

void IGraphicsSkia::PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding)
{
  SkPathBuilder arc;
  arc.setIsVolatile(true);
  
  float sweep = (a2 - a1);

  if (sweep >= 360.f || sweep <= -360.f)
  {
    arc.addCircle(cx, cy, r);
    mMainPath.addPath(arc.detach(), mMatrix, SkPath::kAppend_AddPathMode);
  }
  else
  {
    if (winding == EWinding::CW)
    {
      while (sweep < 0)
        sweep += 360.f;
    }
    else
    {
      while (sweep > 0)
        sweep -= 360.f;
    }
      
    arc.arcTo(SkRect::MakeLTRB(cx - r, cy - r, cx + r, cy + r), a1 - 90.f, sweep, false);
    mMainPath.addPath(arc.detach(), mMatrix, SkPath::kExtend_AddPathMode);
  }
}

IColor IGraphicsSkia::GetPoint(int x, int y)
{
  SkBitmap bitmap;
  bitmap.allocPixels(SkImageInfo::MakeN32Premul(1, 1));
#if defined IGRAPHICS_SKIA_GRAPHITE
  // Graphite canvases can't read back synchronously
  if (!mCanvas->readPixels(bitmap, x, y))
  {
    SkSurface* pSurface = mCanvas->getSurface();
    if (pSurface)
      ReadGraphiteSurfacePixels(pSurface, bitmap.info(), bitmap.getPixels(), bitmap.rowBytes(), x, y);
  }
#else
  mCanvas->readPixels(bitmap, x, y);
#endif
  auto color = bitmap.getColor(0,0);
  return IColor(SkColorGetA(color), SkColorGetR(color), SkColorGetG(color), SkColorGetB(color));
}

bool IGraphicsSkia::LoadAPIFont(const char* fontID, const PlatformFontPtr& font)
{
  StaticStorage<Font>::Accessor storage(sFontCache);
  Font* cached = storage.Find(fontID);
  
  if (cached)
    return true;
  
  IFontDataPtr data = font->GetFontData();
  
  if (data->IsValid())
  {
    auto wrappedData = SkData::MakeWithoutCopy(data->Get(), data->GetSize());
    auto typeFace = SkFontMgrRefDefault()->makeFromData(wrappedData);
    if (typeFace)
    {
      storage.Add(new Font(std::move(data), typeFace), fontID);
      return true;
    }
  }
  
  return false;
}

void IGraphicsSkia::PrepareAndMeasureText(const IText& text, const char* str, IRECT& r, double& x, double & y, SkFont& font) const
{
  SkFontMetrics metrics;
  SkPaint paint;
  //SkRect bounds;
  
  StaticStorage<Font>::Accessor storage(sFontCache);
  Font* pFont = storage.Find(text.mFont);
  
  assert(pFont && "No font found - did you forget to load it?");

  font.setTypeface(pFont->mTypeface);
  font.setHinting(SkFontHinting::kSlight);
  font.setForceAutoHinting(false);
  font.setSubpixel(true);
  font.setSize(text.mSize * pFont->mData->GetHeightEMRatio());
  
  // Draw / measure
  const double textWidth = font.measureText(str, strlen(str), SkTextEncoding::kUTF8, nullptr/* &bounds*/);
  font.getMetrics(&metrics);
  
  const double textHeight = text.mSize;
  const double ascender = metrics.fAscent;
  const double descender = metrics.fDescent;
  
  switch (text.mAlign)
  {
    case EAlign::Near:     x = r.L;                          break;
    case EAlign::Center:   x = r.MW() - (textWidth / 2.0);   break;
    case EAlign::Far:      x = r.R - textWidth;              break;
  }
  
  switch (text.mVAlign)
  {
    case EVAlign::Top:      y = r.T - ascender;                            break;
    case EVAlign::Middle:   y = r.MH() - descender + (textHeight / 2.0);   break;
    case EVAlign::Bottom:   y = r.B - descender;                           break;
  }
  
  r = IRECT((float) x, (float) y + ascender, (float) (x + textWidth), (float) (y + ascender + textHeight));
}

float IGraphicsSkia::DoMeasureText(const IText& text, const char* str, IRECT& bounds) const
{
  SkFont font;
  font.setEdging(SkFont::Edging::kSubpixelAntiAlias);

  IRECT r = bounds;
  double x, y;
  PrepareAndMeasureText(text, str, bounds, x, y, font);
  DoMeasureTextRotation(text, r, bounds);
  return bounds.W();
}

void IGraphicsSkia::DoDrawText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend)
{
  IRECT measured = bounds;
  
  SkFont font;
  font.setEdging(SkFont::Edging::kSubpixelAntiAlias);

  double x, y;

  PrepareAndMeasureText(text, str, measured, x, y, font);
  PathTransformSave();
  DoTextRotation(text, bounds, measured);
  SkPaint paint;
  paint.setColor(SkiaColor(text.mFGColor, pBlend));
  mCanvas->drawSimpleText(str, strlen(str), SkTextEncoding::kUTF8, x, y, font, paint);
  PathTransformRestore();
}

void IGraphicsSkia::PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options, const IBlend* pBlend)
{
  SkPaint paint = SkiaPaint(pattern, pBlend);
  paint.setStyle(SkPaint::kStroke_Style);

  switch (options.mCapOption)
  {
    case ELineCap::Butt:   paint.setStrokeCap(SkPaint::kButt_Cap);     break;
    case ELineCap::Round:  paint.setStrokeCap(SkPaint::kRound_Cap);    break;
    case ELineCap::Square: paint.setStrokeCap(SkPaint::kSquare_Cap);   break;
  }

  switch (options.mJoinOption)
  {
    case ELineJoin::Miter: paint.setStrokeJoin(SkPaint::kMiter_Join);   break;
    case ELineJoin::Round: paint.setStrokeJoin(SkPaint::kRound_Join);   break;
    case ELineJoin::Bevel: paint.setStrokeJoin(SkPaint::kBevel_Join);   break;
  }
  
  if (options.mDash.GetCount())
  {
    // N.B. support odd counts by reading the array twice
    int dashCount = options.mDash.GetCount();
    int dashMax = dashCount & 1 ? dashCount * 2 : dashCount;
    float dashArray[16];
      
    for (int i = 0; i < dashMax; i += 2)
    {
      dashArray[i + 0] = options.mDash.GetArray()[i % dashCount];
      dashArray[i + 1] = options.mDash.GetArray()[(i + 1) % dashCount];
    }
    
    paint.setPathEffect(SkDashPathEffect::Make({dashArray, static_cast<size_t>(dashMax)}, options.mDash.GetOffset()));
  }
  
  paint.setStrokeWidth(thickness);
  paint.setStrokeMiter(options.mMiterLimit);
    
  RenderPath(paint);
  
  if (!options.mPreserve)
    PathClear();
}

void IGraphicsSkia::PathFill(const IPattern& pattern, const IFillOptions& options, const IBlend* pBlend)
{
  SkPaint paint = SkiaPaint(pattern, pBlend);
  paint.setStyle(SkPaint::kFill_Style);
  
  if (options.mFillRule == EFillRule::Winding)
    mMainPath.setFillType(SkPathFillType::kWinding);
  else
    mMainPath.setFillType(SkPathFillType::kEvenOdd);
  
  RenderPath(paint);
  
  if (!options.mPreserve)
    PathClear();
}

#ifdef IGRAPHICS_DRAWFILL_DIRECT
void IGraphicsSkia::DrawRect(const IColor& color, const IRECT& bounds, const IBlend* pBlend, float thickness)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kStroke_Style);
  paint.setStrokeWidth(thickness);
  mCanvas->drawRect(SkiaRect(bounds), paint);
}

void IGraphicsSkia::DrawRoundRect(const IColor& color, const IRECT& bounds, float cornerRadius, const IBlend* pBlend, float thickness)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kStroke_Style);
  paint.setStrokeWidth(thickness);
  mCanvas->drawRoundRect(SkiaRect(bounds), cornerRadius, cornerRadius, paint);
}

void IGraphicsSkia::DrawArc(const IColor& color, float cx, float cy, float r, float a1, float a2, const IBlend* pBlend, float thickness)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kStroke_Style);
  paint.setStrokeWidth(thickness);
  mCanvas->drawArc(SkRect::MakeLTRB(cx - r, cy - r, cx + r, cy + r), a1 - 90.f, (a2 - a1), false, paint);
}

void IGraphicsSkia::DrawCircle(const IColor& color, float cx, float cy, float r, const IBlend* pBlend, float thickness)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kStroke_Style);
  paint.setStrokeWidth(thickness);
  mCanvas->drawCircle(cx, cy, r, paint);
}

void IGraphicsSkia::DrawEllipse(const IColor& color, const IRECT& bounds, const IBlend* pBlend, float thickness)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kStroke_Style);
  paint.setStrokeWidth(thickness);
  mCanvas->drawOval(SkiaRect(bounds), paint);
}

void IGraphicsSkia::FillRect(const IColor& color, const IRECT& bounds, const IBlend* pBlend)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kFill_Style);
  mCanvas->drawRect(SkiaRect(bounds), paint);
}

void IGraphicsSkia::FillRoundRect(const IColor& color, const IRECT& bounds, float cornerRadius, const IBlend* pBlend)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kFill_Style);
  mCanvas->drawRoundRect(SkiaRect(bounds), cornerRadius, cornerRadius, paint);
}

void IGraphicsSkia::FillArc(const IColor& color, float cx, float cy, float r, float a1, float a2, const IBlend* pBlend)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kFill_Style);
  mCanvas->drawArc(SkRect::MakeLTRB(cx - r, cy - r, cx + r, cy + r), a1 - 90.f, (a2 - a1), true, paint);
}

void IGraphicsSkia::FillCircle(const IColor& color, float cx, float cy, float r, const IBlend* pBlend)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kFill_Style);
  mCanvas->drawCircle(cx, cy, r, paint);
}

void IGraphicsSkia::FillEllipse(const IColor& color, const IRECT& bounds, const IBlend* pBlend)
{
  auto paint = SkiaPaint(color, pBlend);
  paint.setStyle(SkPaint::Style::kFill_Style);
  mCanvas->drawOval(SkiaRect(bounds), paint);
}
#endif

void IGraphicsSkia::RenderPath(SkPaint& paint)
{
  SkMatrix invMatrix;
    
  if (!mMatrix.isIdentity() && mMatrix.invert(&invMatrix))
  {
    mCanvas->drawPath(mMainPath.snapshot(&invMatrix), paint);
  }
  else
  {
    mCanvas->drawPath(mMainPath.snapshot(), paint);
  }
}

void IGraphicsSkia::PathTransformSetMatrix(const IMatrix& m)
{
  double xTranslate = 0.0;
  double yTranslate = 0.0;
    
  if (!mCanvas)
    return;
    
  if (!mLayers.empty())
  {
    IRECT bounds = mLayers.top()->Bounds();
    
    xTranslate = -bounds.L;
    yTranslate = -bounds.T;
  }

  mMatrix = SkMatrix::MakeAll(m.mXX, m.mXY, m.mTX, m.mYX, m.mYY, m.mTY, 0, 0, 1);
  auto scale = GetTotalScale();
  SkMatrix globalMatrix = SkMatrix::Scale(scale, scale);
  mClipMatrix = SkMatrix();
  mFinalMatrix = mMatrix;
  globalMatrix.preTranslate(xTranslate, yTranslate);
  mClipMatrix.postConcat(globalMatrix);
  mFinalMatrix.postConcat(globalMatrix);
  mCanvas->setMatrix(mFinalMatrix);
}

void IGraphicsSkia::SetClipRegion(const IRECT& r)
{
  mCanvas->restoreToCount(0);
  mCanvas->save();
  mCanvas->setMatrix(mClipMatrix);
  mCanvas->clipRect(SkiaRect(r));
  mCanvas->setMatrix(mFinalMatrix);
}

APIBitmap* IGraphicsSkia::CreateAPIBitmap(int width, int height, float scale, double drawScale, bool cacheable)
{
  sk_sp<SkSurface> surface;
  SkImageInfo info = SkImageInfo::MakeN32Premul(width, height);

  #if defined IGRAPHICS_SKIA_GRAPHITE
  if (cacheable || !mGraphiteRecorder)
  {
    surface = SkSurfaces::Raster(info);
  }
  else
  {
    surface = SkSurfaces::RenderTarget(mGraphiteRecorder.get(), info);
  }
  #elif !defined IGRAPHICS_CPU
  if (cacheable)
  {
    surface = SkSurfaces::Raster(info);
  }
  else
  {
    surface = SkSurfaces::RenderTarget(mGrContext.get(), skgpu::Budgeted::kYes, info);
  }
  #else
  surface = SkSurfaces::Raster(info);
  #endif

  surface->getCanvas()->save();

  return new Bitmap(std::move(surface), width, height, scale, drawScale);
}

void IGraphicsSkia::UpdateLayer()
{
  mCanvas = mLayers.empty() ? mSurface->getCanvas() : mLayers.top()->GetAPIBitmap()->GetBitmap()->mSurface->getCanvas();
}

static size_t CalcRowBytes(int width)
{
  width = ((width + 7) & (-8));
  return width * sizeof(uint32_t);
}

void IGraphicsSkia::ApplyLayerDropShadow(ILayerPtr& layer, const IShadow& shadow)
{
#ifdef IGRAPHICS_CPU
  bool useFilter = false;
#else
  bool useFilter = shadow.mPattern.mNStops <= 1;
#endif
  
  if (useFilter)
  {
    auto makeFilter = [&shadow](float scale)
    {
      // The constant of 3.f matches the IGraphics scaling of blur
      const auto dx = shadow.mXOffset * scale;
      const auto dy = shadow.mYOffset * scale;
      const auto r = shadow.mBlurSize * scale / 3.f;
      const IBlend blend(EBlend::Default, shadow.mOpacity);
      const auto color = SkiaColor(shadow.mPattern.GetStop(0).mColor, &blend);
      
      if (shadow.mDrawForeground)
        return SkImageFilters::DropShadow(dx, dy, r, r, color, nullptr);
      else
        return SkImageFilters::DropShadowOnly(dx, dy, r, r, color, nullptr);
    };
    
    auto shadowFilter = makeFilter(layer->GetAPIBitmap()->GetScale());
    
    SkPaint p;
    SkMatrix m;
    m.reset();
    
    p.setAntiAlias(true);
    p.setImageFilter(shadowFilter);
    
    sk_sp<SkSurface> surface = layer->GetAPIBitmap()->GetBitmap()->mSurface;
    SkCanvas* pCanvas = surface->getCanvas();
    sk_sp<SkImage> contents = surface->makeImageSnapshot();
    
    pCanvas->setMatrix(m);
    pCanvas->clear(SK_ColorTRANSPARENT);
    pCanvas->drawImage(contents.get(), 0.0, 0.0, SkSamplingOptions(), &p);
  }
  else
  {
    IGraphics::ApplyLayerDropShadow(layer, shadow);
  }
}

void IGraphicsSkia::GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data)
{
  SkiaDrawable* pDrawable = layer->GetAPIBitmap()->GetBitmap();
  size_t rowBytes = CalcRowBytes(pDrawable->mSurface->width());
  int size = pDrawable->mSurface->height() * static_cast<int>(rowBytes);
    
  data.Resize(size);
   
  if (data.GetSize() >= size)
  {
    SkImageInfo info = SkImageInfo::MakeN32Premul(pDrawable->mSurface->width(), pDrawable->mSurface->height());
#if defined IGRAPHICS_SKIA_GRAPHITE
    if (!pDrawable->mSurface->readPixels(info, data.Get(), rowBytes, 0, 0))
      ReadGraphiteSurfacePixels(pDrawable->mSurface.get(), info, data.Get(), rowBytes, 0, 0);
#else
    pDrawable->mSurface->readPixels(info, data.Get(), rowBytes, 0, 0);
#endif
  }
}

void IGraphicsSkia::ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow)
{
  SkiaDrawable* pDrawable = layer->GetAPIBitmap()->GetBitmap();
  int width = pDrawable->mSurface->width();
  int height = pDrawable->mSurface->height();
  size_t rowBytes = CalcRowBytes(width);
  double scale = layer->GetAPIBitmap()->GetDrawScale() * layer->GetAPIBitmap()->GetScale();
  
  SkCanvas* pCanvas = pDrawable->mSurface->getCanvas();
    
  SkMatrix m;
  m.reset();
    
  SkImageInfo info = SkImageInfo::MakeN32Premul(width, height);
  SkPixmap pixMap(info, mask.Get(), rowBytes);
  sk_sp<SkImage> image = SkImages::RasterFromPixmap(pixMap, nullptr, nullptr);
  sk_sp<SkImage> foreground;
    
  // Copy the foreground if needed
    
  if (shadow.mDrawForeground)
    foreground = pDrawable->mSurface->makeImageSnapshot();
 
  pCanvas->clear(SK_ColorTRANSPARENT);
 
  IBlend blend(EBlend::Default, shadow.mOpacity);
  pCanvas->setMatrix(m);
  pCanvas->drawImage(image.get(), shadow.mXOffset * scale, shadow.mYOffset * scale);
  m = SkMatrix::Scale(scale, scale);
  pCanvas->setMatrix(m);
  pCanvas->translate(-layer->Bounds().L, -layer->Bounds().T);
  SkPaint p = SkiaPaint(shadow.mPattern, &blend);
  p.setBlendMode(SkBlendMode::kSrcIn);
  pCanvas->drawPaint(p);

  if (shadow.mDrawForeground)
  {
    m.reset();
    pCanvas->setMatrix(m);
    pCanvas->drawImage(foreground.get(), 0.0, 0.0);
  }
}

void IGraphicsSkia::DrawFastDropShadow(const IRECT& innerBounds, const IRECT& outerBounds, float xyDrop, float roundness, float blur, IBlend* pBlend)
{
  SkRect r = SkiaRect(innerBounds.GetTranslated(xyDrop, xyDrop));
  
  SkPaint paint = SkiaPaint(COLOR_BLACK_DROP_SHADOW, pBlend);
  paint.setStyle(SkPaint::Style::kFill_Style);
  
  paint.setMaskFilter(SkMaskFilter::MakeBlur(kSolid_SkBlurStyle, blur * 0.5)); // 0.5 seems to match nanovg
  mCanvas->drawRoundRect(r, roundness, roundness, paint);
}

void IGraphicsSkia::DrawMultiLineText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend)
{
#if !defined IGRAPHICS_NO_SKIA_SKPARAGRAPH
  using namespace skia::textlayout;
  
  auto ConvertTextAlign = [](EAlign align) {
    switch (align)
    {
      case EAlign::Near: return TextAlign::kLeft;
      case EAlign::Center: return TextAlign::kCenter;
      case EAlign::Far: return TextAlign::kRight;
      default: return TextAlign::kLeft;
    }
  };

  ParagraphStyle paragraphStyle;
  paragraphStyle.setTextAlign(ConvertTextAlign(text.mAlign));

  auto builder = ParagraphBuilder::make(paragraphStyle, mFontCollection, GetUnicode());

  assert(builder && "Paragraph Builder couldn't be created");
  
  TextStyle textStyle;
  textStyle.setColor(SkiaColor(text.mFGColor, pBlend));
  
  std::string fontFamily = text.mFont;
      
  size_t pos = fontFamily.find('-');
  if (pos != std::string::npos)
  {
    fontFamily = fontFamily.substr(0, pos);
  }
  
  textStyle.setFontFamilies({SkString(fontFamily)});
  textStyle.setFontSize(text.mSize * 0.9);
  textStyle.setFontStyle(SkFontStyle(SkFontStyle::kNormal_Weight,
                                     SkFontStyle::kNormal_Width,
                                     SkFontStyle::kUpright_Slant));
  
  builder->pushStyle(textStyle);
  builder->addText(str);
  builder->pop();
  
  auto paragraph = builder->Build();
  
  paragraph->layout(bounds.W());
  
  float yOffset = 0;
  switch (text.mVAlign)
  {
    case EVAlign::Top:
      yOffset = 0;
      break;
    case EVAlign::Middle:
      yOffset = (bounds.H() - paragraph->getHeight()) / 2;
      break;
    case EVAlign::Bottom:
      yOffset = bounds.H() - paragraph->getHeight();
      break;
  }
    
  mCanvas->save();
  mCanvas->translate(bounds.L, bounds.T + yOffset);
  paragraph->paint(mCanvas, 0, 0);
  mCanvas->restore();
#else
  DrawText(text, str, bounds, pBlend);
#endif
}

const char* IGraphicsSkia::GetDrawingAPIStr()
{
#ifdef IGRAPHICS_CPU
  return "SKIA | CPU";
#elif defined IGRAPHICS_VULKAN
  return mVulkan ? "SKIA | Vulkan (Graphite)" : "SKIA | CPU";
#elif defined IGRAPHICS_GL2
  return "SKIA | GL2";
#elif defined IGRAPHICS_GL3
  return "SKIA | GL3";
#elif defined IGRAPHICS_METAL
  return "SKIA | Metal";
#endif
}
