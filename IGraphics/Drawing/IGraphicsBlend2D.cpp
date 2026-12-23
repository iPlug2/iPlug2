/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for more info.

 ==============================================================================
*/

#include "IGraphicsBlend2D.h"
#include <cmath>
#include <cstring>
#include <limits>

#ifdef IGRAPHICS_METAL
  #import <Metal/Metal.h>
  #import <QuartzCore/CAMetalLayer.h>
#endif

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

namespace {

class BlendBitmap final : public APIBitmap
{
public:
  BlendBitmap(BLImage image, float scale, float drawScale = 1.f)
  : mImage(std::move(image))
  {
    SetBitmap(&mImage, mImage.width(), mImage.height(), scale, drawScale);
  }

private:
  BLImage mImage;
};

BLMatrix2D BlendMatrix(const IMatrix& m)
{
  return BLMatrix2D(m.mXX, m.mYX, m.mXY, m.mYY, m.mTX, m.mTY);
}

BLRgba32 BlendColor(const IColor& c)
{
  return BLRgba32(c.R, c.G, c.B, c.A);
}

BLVar BlendStyle(const IPattern& pattern)
{
  if (!pattern.NStops())
    return BLVar(BLRgba32(0));

  if (pattern.mType == EPatternType::Solid || pattern.NStops() == 1)
    return BLVar(BlendColor(pattern.GetStop(0).mColor));

  BLGradient gradient;
  if (pattern.mType == EPatternType::Sweep)
  {
    const auto& m = pattern.mTransform;
    const double angle = std::atan2(m.mYX, m.mXX) - DegToRad(90.);
    gradient.create(BLConicGradientValues(-m.mTX, -m.mTY, angle));
  }
  else
  {
    // IPattern maps user coordinates to a unit gradient. Blend2D takes the inverse.
    auto matrix = BlendMatrix(pattern.mTransform);
    if (matrix.invert() != BL_SUCCESS || !std::isfinite(matrix.m00))
      return BLVar(BlendColor(pattern.GetStop(0).mColor));

    if (pattern.mType == EPatternType::Linear)
      gradient.create(BLLinearGradientValues(0., 0., 0., 1.));
    else
      gradient.create(BLRadialGradientValues(0., 0., 0., 0., 1.));

    gradient.set_transform(matrix);
    if (pattern.mExtend == EPatternExtend::Repeat)
      gradient.set_extend_mode(BL_EXTEND_MODE_REPEAT);
    else if (pattern.mExtend == EPatternExtend::Reflect)
      gradient.set_extend_mode(BL_EXTEND_MODE_REFLECT);
  }

  // Paired stops at the endpoints provide a transparent border in pad mode.
  if (pattern.mExtend == EPatternExtend::None)
  {
    gradient.add_stop(0., BLRgba32(0));
    gradient.add_stop(0., BlendColor(pattern.GetStop(0).mColor));
  }
  for (int i = 0; i < pattern.NStops(); ++i)
  {
    const auto& stop = pattern.GetStop(i);
    gradient.add_stop(stop.mOffset, BlendColor(stop.mColor));
  }
  const auto& last = pattern.GetStop(pattern.NStops() - 1);
  if (pattern.mExtend == EPatternExtend::None)
  {
    gradient.add_stop(1., BlendColor(last.mColor));
    gradient.add_stop(1., BLRgba32(0));
  }
  else if (pattern.mType == EPatternType::Sweep && last.mOffset < 1.f)
    gradient.add_stop(last.mOffset, BLRgba32(0));

  return BLVar(std::move(gradient));
}

uint8_t* PixelRow(const BLImageData& data, int y)
{
  return static_cast<uint8_t*>(data.pixel_data) + y * data.stride;
}

} // namespace

struct IGraphicsBlend2D::Font
{
  IFontDataPtr mData; // Must outlive the face, which refers to the original bytes.
  BLFontFace mFace;
};

StaticStorage<IGraphicsBlend2D::Font> IGraphicsBlend2D::sFontCache;

#ifdef IGRAPHICS_METAL
// Keep a single, persistent bitmap so that partial redraws preserve unchanged pixels.
// Blend2D writes directly to shared memory. Only the final copy runs on the GPU.
struct IGraphicsBlend2D::MetalPresenter
{
  explicit MetalPresenter(CAMetalLayer* pLayer)
  : mLayer([pLayer retain]), mQueue([pLayer.device newCommandQueue])
  {
    mLayer.framebufferOnly = NO; // The blit encoder needs write access to the drawable.
    mLayer.pixelFormat = MTLPixelFormatBGRA8Unorm;
  }

  ~MetalPresenter()
  {
    [mPending release];
    [mQueue release];
    [mLayer release];
  }

  bool Resize(BLImage& image, int w, int h)
  {
    const NSUInteger stride = (static_cast<NSUInteger>(w) * 4 + 255) & ~NSUInteger(255);
    id<MTLBuffer> buffer = [mLayer.device newBufferWithLength:stride * h options:MTLResourceStorageModeShared];
    if (!buffer)
      return false;

    auto releaseBuffer = [](void*, void*, void* pBuffer) noexcept { [(id<MTLBuffer>)pBuffer release]; };
    if (image.create_from_data(w, h, BL_FORMAT_PRGB32, buffer.contents, stride, BL_DATA_ACCESS_RW,
                               releaseBuffer, buffer) != BL_SUCCESS)
    {
      [buffer release];
      return false;
    }
    mBuffer = buffer; // The BLImage owns the buffer.
    mStride = stride;
    mLayer.drawableSize = CGSizeMake(w, h);
    return true;
  }

  bool WaitForCopy()
  {
    if (!mPending)
      return true;

    [mPending waitUntilCompleted];
    const bool success = mPending.status == MTLCommandBufferStatusCompleted;
    [mPending release];
    mPending = nil;
    return success;
  }

  bool Present(int w, int h)
  {
    @autoreleasepool
    {
      // A new drawable may contain any previous frame. Copy the whole backing store.
      if (!CGSizeEqualToSize(mLayer.drawableSize, CGSizeMake(w, h)))
        mLayer.drawableSize = CGSizeMake(w, h);
      id<CAMetalDrawable> drawable = [mLayer nextDrawable];
      if (drawable.texture.width != w || drawable.texture.height != h)
        return false;

      id<MTLCommandBuffer> command = [mQueue commandBuffer];
      id<MTLBlitCommandEncoder> blit = [command blitCommandEncoder];
      if (!blit)
        return false;

      [blit copyFromBuffer:mBuffer sourceOffset:0 sourceBytesPerRow:mStride sourceBytesPerImage:mStride * h
                sourceSize:MTLSizeMake(w, h, 1) toTexture:drawable.texture destinationSlice:0
          destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
      [blit endEncoding];
      [command presentDrawable:drawable];
      mPending = [command retain];
      [command commit];
      return true;
    }
  }

  CAMetalLayer* mLayer;
  id<MTLCommandQueue> mQueue;
  id<MTLCommandBuffer> mPending = nil;
  id<MTLBuffer> mBuffer = nil;
  NSUInteger mStride = 0;
};
#endif

IGraphicsBlend2D::IGraphicsBlend2D(IGEditorDelegate& dlg, int w, int h, int fps, float scale)
: IGraphics(dlg, w, h, fps, scale)
{
  StaticStorage<Font>::Accessor(sFontCache).Retain();
}

IGraphicsBlend2D::~IGraphicsBlend2D()
{
  StaticStorage<Font>::Accessor(sFontCache).Release();
}

void IGraphicsBlend2D::OnViewInitialized(void* pContext)
{
#ifdef IGRAPHICS_METAL
  mMetal = std::make_unique<MetalPresenter>((CAMetalLayer*)pContext);
#endif
  DrawResize();
}

void IGraphicsBlend2D::OnViewDestroyed()
{
  RemoveAllControls();
  mContext.end();
  mSurface.reset();
  mPath.reset();
#ifdef IGRAPHICS_METAL
  mMetal.reset();
#endif
}

void IGraphicsBlend2D::DrawResize()
{
  const int w = static_cast<int>(std::ceil(WindowWidth() * GetScreenScale()));
  const int h = static_cast<int>(std::ceil(WindowHeight() * GetScreenScale()));
  mContext.end();
#ifdef IGRAPHICS_METAL
  if (w <= 0 || h <= 0 || !mMetal || !mMetal->Resize(mSurface, w, h))
#else
  if (w <= 0 || h <= 0 || mSurface.create(w, h, BL_FORMAT_PRGB32) != BL_SUCCESS)
#endif
  {
    mSurface.reset();
    return;
  }

  mContext.begin(mSurface);
  mContext.clear_all();
  mClipRECT = GetBounds();
  PathTransformReset(true);
  SetClipRegion(mClipRECT);
}

#ifdef IGRAPHICS_METAL
void IGraphicsBlend2D::BeginFrame()
{
  // Do not overwrite pixels while the previous blit is still reading them.
  if (mMetal && !mMetal->WaitForCopy())
    SetAllControlsDirty();
  IGraphics::BeginFrame();
}
#endif

void IGraphicsBlend2D::EndFrame()
{
  if (!mSurface)
    return;

  mContext.flush(BL_CONTEXT_FLUSH_SYNC);
#if defined IGRAPHICS_METAL
  if (!mMetal->Present(mSurface.width(), mSurface.height()))
    SetAllControlsDirty();
#elif defined OS_LINUX
  PresentCPUFrame(mSurface);
#else
  BLImageData data;
  if (mSurface.get_data(&data) != BL_SUCCESS)
    return;

  const int w = mSurface.width();
  const int h = mSurface.height();
  #if defined OS_MAC || defined OS_IOS
  auto context = static_cast<CGContextRef>(GetPlatformContext());
  if (!context)
    return;

  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGDataProviderRef provider = CGDataProviderCreateWithData(nullptr, data.pixel_data, h * data.stride, nullptr);
  const CGBitmapInfo format = kCGBitmapByteOrder32Host | static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst);
  CGImageRef image = CGImageCreate(w, h, 8, 32, data.stride, space, format, provider, nullptr, false, kCGRenderingIntentDefault);
  if (image)
  {
    // Both NSView and UIView use a top-left origin. Quartz images draw bottom-up.
    const CGFloat scale = 1. / GetScreenScale();
    CGContextSaveGState(context);
    CGContextScaleCTM(context, scale, -scale);
    CGContextSetBlendMode(context, kCGBlendModeCopy);
    CGContextDrawImage(context, CGRectMake(0, -h, w, h), image);
    CGContextRestoreGState(context);
    CGImageRelease(image);
  }
  CGDataProviderRelease(provider);
  CGColorSpaceRelease(space);
  #elif defined OS_WIN
  HWND window = static_cast<HWND>(GetWindow());
  if (!window)
    return;

  BITMAPINFO info {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = static_cast<LONG>(data.stride / 4);
  info.bmiHeader.biHeight = -h;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  PAINTSTRUCT ps {};
  HDC dc = BeginPaint(window, &ps);
  StretchDIBits(dc, 0, 0, w, h, 0, 0, w, h, data.pixel_data, &info, DIB_RGB_COLORS, SRCCOPY);
  EndPaint(window, &ps);
  #endif
#endif
}

BLImage& IGraphicsBlend2D::_target()
{
  return mLayers.empty() ? mSurface : *mLayers.top()->GetAPIBitmap()->GetBitmap();
}

void IGraphicsBlend2D::UpdateLayer()
{
  mContext.end();
  if (_target())
    mContext.begin(_target());
}

void IGraphicsBlend2D::PathTransformSetMatrix(const IMatrix& matrix)
{
  mMatrix = BlendMatrix(matrix);
  auto transform = mMatrix;
  if (!mLayers.empty())
  {
    const auto& bounds = mLayers.top()->Bounds();
    transform.post_translate(-bounds.L, -bounds.T);
  }
  transform.post_scale(GetTotalScale());
  mContext.set_transform(transform);
}

void IGraphicsBlend2D::SetClipRegion(const IRECT& r)
{
  if (!mContext)
    return;

  // IGraphics resets the user transform before setting a clip.
  const auto& transform = mContext.final_transform();
  BLPoint origin = transform.map_point(r.L, r.T);
  mClip = BLRect(origin.x, origin.y, r.W() * transform.m00, r.H() * transform.m11);
  mContext.restore_clipping();
  mContext.clip_to_rect(r.L, r.T, r.W(), r.H());
}

IColor IGraphicsBlend2D::GetPoint(int x, int y)
{
  BLImageData data;
  auto& image = _target();
  if (x < 0 || y < 0 || x >= image.width() || y >= image.height() || image.get_data(&data) != BL_SUCCESS)
    return COLOR_TRANSPARENT;

  const uint8_t* p = PixelRow(data, y) + x * 4;
  const int alpha = p[3];
  if (!alpha)
    return COLOR_TRANSPARENT;

  const auto channel = [alpha](int c) { return std::min(255, (c * 255 + alpha / 2) / alpha); };
  return IColor(alpha, channel(p[2]), channel(p[1]), channel(p[0]));
}

// The portable Blend2D pipeline implements only source-over and source-copy.
// Rasterize the other Porter-Duff operations into the dirty region. Source pixels
// include coverage, but operations that replace the destination also need the
// geometry's coverage independently of the source alpha (e.g. a transparent mask).
template <typename DrawFunc>
void IGraphicsBlend2D::_draw(const IBlend* pBlend, DrawFunc draw)
{
  if (!mContext)
    return;

  const EBlend method = pBlend ? pBlend->mMethod : EBlend::Default;
  if (method == EBlend::SrcOver)
  {
    mContext.set_global_alpha(BlendWeight(pBlend));
    draw(mContext, false);
    mContext.set_global_alpha(1.);
    return;
  }

  auto& target = _target();
  const int x = std::max(0, static_cast<int>(std::floor(mClip.x)));
  const int y = std::max(0, static_cast<int>(std::floor(mClip.y)));
  const int w = std::min(target.width(), static_cast<int>(std::ceil(mClip.x + mClip.w))) - x;
  const int h = std::min(target.height(), static_cast<int>(std::ceil(mClip.y + mClip.h))) - y;
  if (w <= 0 || h <= 0)
    return;

  const auto render = [&](BLImage& image, bool coverage) {
    if (image.create(w, h, coverage ? BL_FORMAT_A8 : BL_FORMAT_PRGB32) != BL_SUCCESS)
      return false;
    BLContext ctx(image);
    ctx.clear_all();
    ctx.clip_to_rect(mClip.x - x, mClip.y - y, mClip.w, mClip.h);
    ctx.set_transform(mContext.final_transform());
    ctx.post_translate(-x, -y);
    ctx.set_global_alpha(coverage ? 1. : BlendWeight(pBlend));
    draw(ctx, coverage);
    return ctx.end() == BL_SUCCESS;
  };

  BLImage source, mask;
  const bool replace = method == EBlend::SrcIn || method == EBlend::SrcOut ||
                       method == EBlend::DstIn || method == EBlend::DstAtop;
  if (!render(source, false) || (replace && !render(mask, true)))
    return;

  BLImageData src, dst, coverage;
  source.get_data(&src);
  target.get_data(&dst);
  if (replace)
    mask.get_data(&coverage);

  for (int j = 0; j < h; ++j)
  {
    const uint8_t* pSrc = PixelRow(src, j);
    const uint8_t* pMask = replace ? PixelRow(coverage, j) : nullptr;
    uint8_t* pDst = PixelRow(dst, y + j) + 4 * x;
    for (int i = 0; i < w; ++i, pSrc += 4, pDst += 4)
    {
      const int sa = pSrc[3], da = pDst[3];
      int s = 255, d = 255;
      switch (method)
      {
        case EBlend::SrcIn:   s = da;       d -= pMask[i];      break;
        case EBlend::SrcOut:  s -= da;      d -= pMask[i];      break;
        case EBlend::SrcAtop: s = da;       d -= sa;            break;
        case EBlend::DstOver: s -= da;                          break;
        case EBlend::DstIn:   s = 0;        d += sa - pMask[i]; break;
        case EBlend::DstOut:  s = 0;        d -= sa;            break;
        case EBlend::DstAtop: s -= da;      d += sa - pMask[i]; break;
        case EBlend::XOR:     s -= da;      d -= sa;            break;
        case EBlend::Add:                                       break;
        case EBlend::SrcOver:               d -= sa;            break;
      }
      for (int k = 0; k < 4; ++k)
        pDst[k] = static_cast<uint8_t>(std::min(255, (pSrc[k] * s + pDst[k] * d + 127) / 255));
    }
  }
}

void IGraphicsBlend2D::PathCubicBezierTo(float x1, float y1, float x2, float y2, float x3, float y3)
{
  mPath.cubic_to(mMatrix.map_point(x1, y1), mMatrix.map_point(x2, y2), mMatrix.map_point(x3, y3));
}

void IGraphicsBlend2D::PathQuadraticBezierTo(float cx, float cy, float x, float y)
{
  mPath.quad_to(mMatrix.map_point(cx, cy), mMatrix.map_point(x, y));
}

void IGraphicsBlend2D::PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding)
{
  double sweep = a2 - a1;
  if (std::abs(sweep) >= 360.)
    sweep = winding == EWinding::CW ? 360. : -360.;
  else if (winding == EWinding::CW && sweep < 0.)
    sweep += 360.;
  else if (winding == EWinding::CCW && sweep > 0.)
    sweep -= 360.;

  const size_t start = mPath.size();
  mPath.arc_to(cx, cy, r, r, DegToRad(a1 - 90.), DegToRad(sweep));
  if (mMatrix != BLMatrix2D::make_identity())
    mPath.transform(BLRange(start, mPath.size()), mMatrix);
}

BLPath IGraphicsBlend2D::_userPath() const
{
  // IGraphics fixes points as they are added (PathEllipse changes transforms
  // mid-path). Paint and stroke width use the transform in effect at draw time.
  BLPath path = mPath;
  if (mMatrix != BLMatrix2D::make_identity())
  {
    auto inverse = mMatrix;
    if (inverse.invert() == BL_SUCCESS)
      path.transform(inverse);
    else
      path.reset();
  }
  return path;
}

void IGraphicsBlend2D::PathFill(const IPattern& pattern, const IFillOptions& options, const IBlend* pBlend)
{
  const auto path = _userPath();
  const auto style = BlendStyle(pattern);
  _draw(pBlend, [&](BLContext& ctx, bool coverage) {
    ctx.set_fill_rule(options.mFillRule == EFillRule::Winding ? BL_FILL_RULE_NON_ZERO : BL_FILL_RULE_EVEN_ODD);
    ctx.fill_path(path, coverage ? BLVar(BLRgba32(0xFFFFFFFF)) : style);
  });
  if (!options.mPreserve)
    PathClear();
}

namespace {

// Blend2D stores the dash array but its stroker does not consume it yet.
// Split line segments in user space and flatten only the curves being dashed.
BLPath DashedPath(const BLPath& path, const IStrokeOptions::DashOptions& dash, double scale)
{
  const int count = dash.GetCount();
  if (count <= 0 || count > 8)
    return path;

  const float* pLengths = dash.GetArray();
  double period = 0.;
  for (int i = 0; i < count; ++i)
  {
    if (!(pLengths[i] > 0.))
      return path;
    period += pLengths[i];
  }
  if (count & 1)
    period *= 2.;
  double offset = std::fmod(dash.GetOffset(), period);
  if (offset < 0.)
    offset += period;

  BLPath result;
  BLPoint first {}, last {};
  int index = 0;
  double remaining = 0.;
  bool drawing = false;

  const auto line = [&](BLPoint end) {
    const auto delta = end - last;
    const double length = std::hypot(delta.x, delta.y);
    double pos = 0.;
    while (pos < length)
    {
      const double step = std::min(length - pos, remaining);
      if (pos + step <= pos)
        break;
      if (!(index & 1))
      {
        if (!drawing)
          result.move_to(last + delta * (pos / length));
        result.line_to(last + delta * ((pos + step) / length));
        drawing = true;
      }
      else
        drawing = false;

      pos += step;
      remaining -= step;
      if (remaining <= 0.)
        remaining = pLengths[++index % count];
    }
    last = end;
  };

  const auto curve = [&](auto& self, BLPoint a, BLPoint b, BLPoint c, BLPoint d, int depth) -> void {
    const auto u = a - b * 2. + c;
    const auto v = b - c * 2. + d;
    if (depth == 12 || std::max({std::abs(u.x), std::abs(u.y), std::abs(v.x), std::abs(v.y)}) * scale < 0.25)
    {
      line(d);
      return;
    }
    const auto ab = (a + b) * 0.5, bc = (b + c) * 0.5, cd = (c + d) * 0.5;
    const auto abc = (ab + bc) * 0.5, bcd = (bc + cd) * 0.5, mid = (abc + bcd) * 0.5;
    self(self, a, ab, abc, mid, depth + 1);
    self(self, mid, bcd, cd, d, depth + 1);
  };

  const auto* p = path.vertex_data();
  for (size_t i = 0; i < path.size(); ++i)
  {
    switch (path.command_data()[i])
    {
      case BL_PATH_CMD_MOVE:
        first = last = p[i];
        drawing = false;
        index = 0;
        remaining = pLengths[0] - offset;
        while (remaining <= 0.)
          remaining += pLengths[++index % count];
        break;
      case BL_PATH_CMD_ON: line(p[i]); break;
      case BL_PATH_CMD_CLOSE: line(first); break;
      case BL_PATH_CMD_QUAD:
        curve(curve, last, last + (p[i] - last) * (2. / 3.), p[i + 1] + (p[i] - p[i + 1]) * (2. / 3.), p[i + 1], 0);
        ++i;
        break;
      case BL_PATH_CMD_CUBIC:
        curve(curve, last, p[i], p[i + 1], p[i + 2], 0);
        i += 2;
        break;
    }
  }
  return result;
}

} // namespace

void IGraphicsBlend2D::PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options, const IBlend* pBlend)
{
  auto path = _userPath();
  if (options.mDash.GetCount())
    path = DashedPath(path, options.mDash, GetTotalScale());

  const auto style = BlendStyle(pattern);
  _draw(pBlend, [&](BLContext& ctx, bool coverage) {
    ctx.set_stroke_width(thickness);
    ctx.set_stroke_miter_limit(options.mMiterLimit);
    switch (options.mCapOption)
    {
      case ELineCap::Butt:   ctx.set_stroke_caps(BL_STROKE_CAP_BUTT); break;
      case ELineCap::Round:  ctx.set_stroke_caps(BL_STROKE_CAP_ROUND); break;
      case ELineCap::Square: ctx.set_stroke_caps(BL_STROKE_CAP_SQUARE); break;
    }
    switch (options.mJoinOption)
    {
      case ELineJoin::Miter: ctx.set_stroke_join(BL_STROKE_JOIN_MITER_BEVEL); break;
      case ELineJoin::Round: ctx.set_stroke_join(BL_STROKE_JOIN_ROUND); break;
      case ELineJoin::Bevel: ctx.set_stroke_join(BL_STROKE_JOIN_BEVEL); break;
    }
    ctx.stroke_path(path, coverage ? BLVar(BLRgba32(0xFFFFFFFF)) : style);
  });
  if (!options.mPreserve)
    PathClear();
}

bool IGraphicsBlend2D::BitmapExtSupported(const char* pExt)
{
  if (!pExt || std::strlen(pExt) > 4)
    return false;

  char ext[5] {};
  ToLower(ext, pExt);
  return !std::strcmp(ext, "png") || !std::strcmp(ext, "jpg") || !std::strcmp(ext, "jpeg") ||
         !std::strcmp(ext, "bmp") || !std::strcmp(ext, "qoi");
}

APIBitmap* IGraphicsBlend2D::LoadAPIBitmap(const char* pName, int scale, EResourceLocation location, const char* pExt)
{
#ifdef OS_WIN
  if (location == EResourceLocation::kWinBinary)
  {
    int size = 0;
    const void* pData = LoadWinResource(pName, pExt, size, GetWinModuleHandle());
    return LoadAPIBitmap(pName, pData, size, scale);
  }
#endif
  BLImage image;
  if (image.read_from_file(pName) != BL_SUCCESS)
    return nullptr;
  return new BlendBitmap(std::move(image), scale);
}

APIBitmap* IGraphicsBlend2D::LoadAPIBitmap(const char* pName, const void* pData, int dataSize, int scale)
{
  BLImage image;
  if (!pData || dataSize <= 0 || image.read_from_data(pData, dataSize) != BL_SUCCESS)
    return nullptr;
  return new BlendBitmap(std::move(image), scale);
}

APIBitmap* IGraphicsBlend2D::CreateAPIBitmap(int width, int height, float scale, double drawScale, bool cacheable)
{
  BLImage image(width, height, BL_FORMAT_PRGB32);
  if (image)
    BLContext(image).clear_all();
  return new BlendBitmap(std::move(image), scale, static_cast<float>(drawScale));
}

IBitmap IGraphicsBlend2D::ScaleBitmap(const IBitmap& bitmap, const char* pName, int targetScale)
{
  if (!bitmap.IsValid() || targetScale <= 0)
    return IBitmap();

  // Scaling resources must not disturb the target, clip or fractional screen scale.
  BLImage scaled;
  const BLSizeI size(bitmap.W() * targetScale, bitmap.H() * targetScale);
  if (BLImage::scale(scaled, *bitmap.GetAPIBitmap()->GetBitmap(), size, BL_IMAGE_SCALE_FILTER_BILINEAR) != BL_SUCCESS)
    return IBitmap();

  auto* pBitmap = new BlendBitmap(std::move(scaled), targetScale, bitmap.GetDrawScale());
  IBitmap result(pBitmap, bitmap.N(), bitmap.GetFramesAreHorizontal(), pName);
  RetainBitmap(result, pName);
  return result;
}

void IGraphicsBlend2D::DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend)
{
  if (!bitmap.IsValid() || dest.W() <= 0 || dest.H() <= 0)
    return;

  const auto& image = *bitmap.GetAPIBitmap()->GetBitmap();
  const double scale = bitmap.GetScale() * bitmap.GetDrawScale();
  if (!image || scale <= 0.)
    return;

  // Limit bilinear sampling to the requested frame of a bitmap strip. Use
  // the original pixel scale even if the layer has a fractional logical size.
  const int left = std::max(0, static_cast<int>(std::round(srcX * scale)));
  const int top = std::max(0, static_cast<int>(std::round(srcY * scale)));
  const int right = std::min(image.width(), static_cast<int>(std::ceil((srcX + dest.W()) * scale)));
  const int bottom = std::min(image.height(), static_cast<int>(std::ceil((srcY + dest.H()) * scale)));
  if (right <= left || bottom <= top)
    return;

  const double x = dest.L + left / scale - srcX;
  const double y = dest.T + top / scale - srcY;
  const BLRect rect(x, y, std::min<double>(dest.R - x, (right - left) / scale),
                          std::min<double>(dest.B - y, (bottom - top) / scale));
  const BLRectI area(left, top, right - left, bottom - top);
  const BLMatrix2D transform(1. / scale, 0., 0., 1. / scale, x, y);
  const BLPattern pattern(image, area, BL_EXTEND_MODE_PAD, transform);
  _draw(pBlend, [&](BLContext& ctx, bool coverage) {
    ctx.set_pattern_quality(BL_PATTERN_QUALITY_BILINEAR);
    if (coverage)
      ctx.fill_rect(rect, BLRgba32(0xFFFFFFFF));
    else
      ctx.fill_rect(rect, pattern);
  });
}

void IGraphicsBlend2D::GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data)
{
  const auto& image = *layer->GetAPIBitmap()->GetBitmap();
  BLImageData pixels;
  data.Resize(0);
  if (!image || image.get_data(&pixels) != BL_SUCCESS)
    return;

  const int rowBytes = image.width() * 4;
  if (image.height() > std::numeric_limits<int>::max() / rowBytes || !data.ResizeOK(rowBytes * image.height()))
    return;

  for (int y = 0; y < image.height(); ++y)
    std::memcpy(data.Get() + y * rowBytes, PixelRow(pixels, y), rowBytes);
}

void IGraphicsBlend2D::ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow)
{
  const auto* pBitmap = layer->GetAPIBitmap();
  auto& image = *pBitmap->GetBitmap();
  const int w = image.width(), h = image.height();
  if (!image || static_cast<size_t>(mask.GetSize()) < static_cast<size_t>(w) * h * 4)
    return;

  const double scale = pBitmap->GetScale() * pBitmap->GetDrawScale();
  const BLPoint offset(shadow.mXOffset * scale, shadow.mYOffset * scale);
  BLImage tinted(w, h, BL_FORMAT_PRGB32);
  BLContext paint(tinted);
  paint.clear_all();
  paint.scale(scale);
  paint.translate(-layer->Bounds().L + shadow.mXOffset, -layer->Bounds().T + shadow.mYOffset);
  paint.set_global_alpha(shadow.mOpacity);
  paint.fill_all(BlendStyle(shadow.mPattern));
  paint.end();

  // The framework blurs just the alpha channel. Multiply all premultiplied
  // components of the shadow paint by that alpha before offsetting the result.
  BLImageData pixels;
  if (!tinted || tinted.get_data(&pixels) != BL_SUCCESS)
    return;
  const uint8_t* pAlpha = mask.Get() + AlphaChannel();
  for (int y = 0; y < h; ++y)
  {
    uint8_t* p = PixelRow(pixels, y);
    for (int x = 0; x < w; ++x, pAlpha += 4)
      for (int k = 0; k < 4; ++k, ++p)
        *p = static_cast<uint8_t>((*p * *pAlpha + 127) / 255);
  }

  BLImage result(w, h, BL_FORMAT_PRGB32);
  BLContext ctx(result);
  if (!ctx)
    return;
  ctx.clear_all();
  ctx.blit_image(offset, tinted);
  if (shadow.mDrawForeground)
    ctx.blit_image(BLPointI(0, 0), image);
  ctx.end();
  image = std::move(result);
}

void IGraphicsBlend2D::DrawFastDropShadow(const IRECT& inner, const IRECT& outer, float xyDrop, float roundness, float blur, IBlend* pBlend)
{
  if (outer.W() <= 0 || outer.H() <= 0 || inner.W() <= 0 || inner.H() <= 0)
    return;

  // Approximate a box blur from the signed distance to the rounded rectangle.
  // This avoids switching layers (which resets clipping) and two convolution passes.
  const float scale = GetTotalScale();
  const int w = static_cast<int>(std::ceil(outer.W() * scale));
  const int h = static_cast<int>(std::ceil(outer.H() * scale));
  BLImage image(w, h, BL_FORMAT_PRGB32);
  BLImageData pixels;
  if (!image || image.make_mutable(&pixels) != BL_SUCCESS)
    return;

  const float radius = Clip(roundness, 0.f, std::min(inner.W(), inner.H()) * 0.5f);
  const float feather = std::max(blur, 1.f / scale);
  const float cx = inner.MW() + xyDrop - outer.L;
  const float cy = inner.MH() + xyDrop - outer.T;
  for (int y = 0; y < h; ++y)
  {
    auto* p = reinterpret_cast<uint32_t*>(PixelRow(pixels, y));
    const float dy = std::abs((y + 0.5f) / scale - cy) - inner.H() * 0.5f + radius;
    for (int x = 0; x < w; ++x)
    {
      const float dx = std::abs((x + 0.5f) / scale - cx) - inner.W() * 0.5f + radius;
      const float distance = (dx > 0.f && dy > 0.f ? std::sqrt(dx * dx + dy * dy) : std::max(dx, dy)) - radius;
      const float t = Clip(0.5f - distance / feather, 0.f, 1.f);
      p[x] = static_cast<uint32_t>(COLOR_BLACK_DROP_SHADOW.A * t * t * (3.f - 2.f * t) + 0.5f) << 24;
    }
  }

  BlendBitmap bitmap(std::move(image), GetScreenScale(), GetDrawScale());
  DrawBitmap(IBitmap(&bitmap, 1, false), outer, 0, 0, pBlend);
}

bool IGraphicsBlend2D::LoadAPIFont(const char* pFontID, const PlatformFontPtr& font)
{
  StaticStorage<Font>::Accessor storage(sFontCache);
  if (storage.Find(pFontID))
    return true;

  auto data = font->GetFontData();
  if (!data || !data->IsValid())
    return false;

  BLFontData bytes;
  BLFontFace face;
  if (bytes.create_from_data(data->Get(), data->GetSize()) != BL_SUCCESS ||
      face.create_from_data(bytes, data->GetFaceIdx()) != BL_SUCCESS)
    return false;

  storage.Add(new Font {std::move(data), std::move(face)}, pFontID);
  return true;
}

bool IGraphicsBlend2D::_getFont(const IText& text, BLFont& font) const
{
  StaticStorage<Font>::Accessor storage(sFontCache);
  const auto* pFont = storage.Find(text.mFont);
  if (!pFont || text.mSize <= 0.f)
    return false;

  const float em = static_cast<float>(text.mSize * pFont->mData->GetHeightEMRatio());
  return font.create_from_face(pFont->mFace, em) == BL_SUCCESS;
}

bool IGraphicsBlend2D::_layoutText(const IText& text, const char* pStr, IRECT& bounds, BLFont& font, BLGlyphBuffer& glyphs) const
{
  BLTextMetrics metrics;
  if (!_getFont(text, font) || glyphs.set_utf8_text(pStr) != BL_SUCCESS ||
      font.get_text_metrics(glyphs, metrics) != BL_SUCCESS)
    return false;

  const float w = static_cast<float>(metrics.advance.x);
  float x = bounds.L;
  float y = bounds.T;
  if (text.mAlign == EAlign::Center)
    x = bounds.MW() - w * 0.5f;
  else if (text.mAlign == EAlign::Far)
    x = bounds.R - w;
  if (text.mVAlign == EVAlign::Middle)
    y = bounds.MH() - text.mSize * 0.5f;
  else if (text.mVAlign == EVAlign::Bottom)
    y = bounds.B - text.mSize;

  bounds = IRECT(x, y, x + w, y + text.mSize);
  return true;
}

float IGraphicsBlend2D::DoMeasureText(const IText& text, const char* pStr, IRECT& bounds) const
{
  BLFont font;
  BLGlyphBuffer glyphs;
  const IRECT original = bounds;
  if (!_layoutText(text, pStr, bounds, font, glyphs))
    return 0.f;
  DoMeasureTextRotation(text, original, bounds);
  return bounds.W();
}

void IGraphicsBlend2D::DoDrawText(const IText& text, const char* pStr, const IRECT& bounds, const IBlend* pBlend)
{
  BLFont font;
  BLGlyphBuffer glyphs;
  IRECT measured = bounds;
  if (!_layoutText(text, pStr, measured, font, glyphs))
    return;

  PathTransformSave();
  DoTextRotation(text, bounds, measured);
  const BLPoint origin(measured.L, measured.T + font.metrics().ascent);
  _draw(pBlend, [&](BLContext& ctx, bool coverage) {
    ctx.fill_glyph_run(origin, font, glyphs.glyph_run(), BlendColor(coverage ? COLOR_WHITE : text.mFGColor));
  });
  PathTransformRestore();
}

void IGraphicsBlend2D::DrawMultiLineText(const IText& text, const char* pStr, const IRECT& bounds, const IBlend* pBlend)
{
  BLFont font;
  if (!pStr || bounds.W() <= 0.f || !_getFont(text, font))
    return;

  BLGlyphBuffer glyphs;
  const auto fits = [&](const char* pStart, const char* pEnd) {
    BLTextMetrics metrics;
    return glyphs.set_utf8_text(pStart, pEnd - pStart) == BL_SUCCESS &&
           font.get_text_metrics(glyphs, metrics) == BL_SUCCESS && metrics.advance.x <= bounds.W();
  };

  struct Line { const char* mStart; int mLength; };
  WDL_TypedBuf<Line> lines;
  const char* p = pStr;
  while (*p)
  {
    const char* pStart = p;
    const char* pEnd = p;
    while (*p && *p != '\n' && *p != '\r')
    {
      const char* pWord = p;
      while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r')
        ++p;

      if (!fits(pStart, p))
      {
        if (pWord != pStart)
        {
          p = pWord;
          break;
        }
        // A word wider than the line must still advance by a whole UTF-8 character.
        p = pStart;
        do
        {
          const char* pNext = p + 1;
          while ((*pNext & 0xC0) == 0x80)
            ++pNext;
          if (p != pStart && !fits(pStart, pNext))
            break;
          p = pNext;
        } while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r');
        pEnd = p;
        break;
      }
      pEnd = p;
      while (*p == ' ' || *p == '\t')
        ++p;
    }
    lines.Add(Line {pStart, static_cast<int>(pEnd - pStart)});
    if (*p == '\r')
      ++p;
    if (*p == '\n')
      ++p;
  }

  const float step = text.mSize + font.metrics().line_gap;
  const float height = step * lines.GetSize() - font.metrics().line_gap;
  float y = bounds.T;
  if (text.mVAlign == EVAlign::Middle)
    y = bounds.MH() - height * 0.5f;
  else if (text.mVAlign == EVAlign::Bottom)
    y = bounds.B - height;

  IText lineText = text;
  lineText.mVAlign = EVAlign::Top;
  WDL_String line;
  for (int i = 0; i < lines.GetSize(); ++i, y += step)
  {
    const auto& row = lines.Get()[i];
    if (!row.mLength)
      continue;
    line.Set(row.mStart, row.mLength);
    DrawText(lineText, line.Get(), IRECT(bounds.L, y, bounds.R, y + text.mSize), pBlend);
  }
}

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
