/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

// N.B. this file is included by IGraphicsMac.mm/IGraphicsIOS.mm, which are not compiled with ARC

#include <algorithm>
#include <cmath>
#include <cstring>

#import <QuartzCore/QuartzCore.h>
#include <ImageIO/ImageIO.h>
#include <IOSurface/IOSurfaceRef.h>
#include <mach/kern_return.h>

#include "IGraphicsCoreGraphics.h"
#include "IGraphicsCoreText.h"

using namespace iplug;
using namespace igraphics;

#pragma mark - Utility conversions

static constexpr int kMaxSurfaces = 3;
static constexpr int kMaxStaleRects = 64;
static constexpr int kNumSweepWedges = 720;
static constexpr CGBitmapInfo kBitmapInfo = (CGBitmapInfo) kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little; // BGRA in memory

static CGColorSpaceRef SRGBColorSpace()
{
  static CGColorSpaceRef sColorSpace = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  return sColorSpace;
}

static CGRect CGRectFromIRECT(const IRECT& r)
{
  return CGRectMake(r.L, r.T, std::max(0.f, r.W()), std::max(0.f, r.H()));
}

static CGAffineTransform ToCGAffineTransform(const IMatrix& m)
{
  return CGAffineTransformMake(m.mXX, m.mYX, m.mXY, m.mYY, m.mTX, m.mTY);
}

static bool IsInvertible(const CGAffineTransform& t)
{
  const double det = t.a * t.d - t.b * t.c;
  return std::isfinite(det) && std::isfinite(t.tx) && std::isfinite(t.ty) && det != 0.0;
}

static CGBlendMode ToCGBlendMode(const IBlend* pBlend)
{
  if (!pBlend)
    return kCGBlendModeNormal;

  switch (pBlend->mMethod)
  {
    case EBlend::SrcOver:      return kCGBlendModeNormal;
    case EBlend::SrcIn:        return kCGBlendModeSourceIn;
    case EBlend::SrcOut:       return kCGBlendModeSourceOut;
    case EBlend::SrcAtop:      return kCGBlendModeSourceAtop;
    case EBlend::DstOver:      return kCGBlendModeDestinationOver;
    case EBlend::DstIn:        return kCGBlendModeDestinationIn;
    case EBlend::DstOut:       return kCGBlendModeDestinationOut;
    case EBlend::DstAtop:      return kCGBlendModeDestinationAtop;
    case EBlend::Add:          return kCGBlendModePlusLighter;
    case EBlend::XOR:          return kCGBlendModeXOR;
  }

  return kCGBlendModeNormal;
}

static void GetColorComponents(const IColor& color, float weight, CGFloat* pComponents)
{
  pComponents[0] = color.R / 255.0;
  pComponents[1] = color.G / 255.0;
  pComponents[2] = color.B / 255.0;
  pComponents[3] = Clip(weight * color.A / 255.0, 0.0, 1.0);
}

static void SetFillColor(CGContextRef context, const IColor& color, float weight)
{
  CGFloat c[4];
  GetColorComponents(color, weight, c);
  CFLocal<CGColorRef> cgColor(CGColorCreate(SRGBColorSpace(), c));
  CGContextSetFillColorWithColor(context, cgColor.Get());
}

static void SetStrokeColor(CGContextRef context, const IColor& color, float weight)
{
  CGFloat c[4];
  GetColorComponents(color, weight, c);
  CFLocal<CGColorRef> cgColor(CGColorCreate(SRGBColorSpace(), c));
  CGContextSetStrokeColorWithColor(context, cgColor.Get());
}

/** Do the setup that is shared by the contexts of the window's surfaces and of layers.
 * The state saved here has y pointing down, with one unit per pixel. Two states are kept on top of it: the first adds the clip
 * and the second adds the transform. That way either can be replaced, which CoreGraphics has no direct way of doing. */
static void InitContext(CGContextRef context, int height)
{
  CGContextTranslateCTM(context, 0, height);
  CGContextScaleCTM(context, 1, -1);
  CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
  CGContextSetAllowsFontSmoothing(context, false); // LCD smoothing is no use in layers, which are transparent
  CGContextSetShouldSmoothFonts(context, false);
  CGContextSetAllowsFontSubpixelPositioning(context, true);
  CGContextSetShouldSubpixelPositionFonts(context, true);
  CGContextSaveGState(context);
  CGContextSaveGState(context);
}

/** Draw an image at its size in pixels, the right way up, at the origin of a context that has y pointing down */
static void DrawImage(CGContextRef context, CGImageRef image)
{
  const CGFloat w = CGImageGetWidth(image);
  const CGFloat h = CGImageGetHeight(image);

  CGContextSaveGState(context);
  CGContextTranslateCTM(context, 0, h);
  CGContextScaleCTM(context, 1, -1);
  CGContextDrawImage(context, CGRectMake(0, 0, w, h), image);
  CGContextRestoreGState(context);
}

#pragma mark - Gradients

/** Find the color of a gradient, where t is between 0 and 1 */
static void EvaluateStops(const IPattern& pattern, float weight, double t, CGFloat* pComponents)
{
  const int nStops = pattern.NStops();
  int i = 0;

  while (i < nStops && pattern.GetStop(i).mOffset <= t)
    i++;

  if (i == 0 || i == nStops)
  {
    GetColorComponents(pattern.GetStop(i == 0 ? 0 : nStops - 1).mColor, weight, pComponents);
    return;
  }

  const IColorStop& s1 = pattern.GetStop(i - 1);
  const IColorStop& s2 = pattern.GetStop(i);
  const double frac = (t - s1.mOffset) / (s2.mOffset - s1.mOffset);
  CGFloat c1[4], c2[4];

  GetColorComponents(s1.mColor, weight, c1);
  GetColorComponents(s2.mColor, weight, c2);

  for (int c = 0; c < 4; c++)
    pComponents[c] = c1[c] + frac * (c2[c] - c1[c]);
}

static CGGradientRef CreateGradient(const IPattern& pattern, float weight)
{
  constexpr int kMaxStops = 16 + 2;
  CGFloat components[kMaxStops * 4];
  CGFloat locations[kMaxStops];
  int nStops = pattern.NStops();

  for (int i = 0; i < nStops; i++)
  {
    GetColorComponents(pattern.GetStop(i).mColor, weight, components + i * 4);
    locations[i] = pattern.GetStop(i).mOffset;
  }

  // A sweep can be less than a full turn, in which case nothing is drawn in the remainder
  if (pattern.mType == EPatternType::Sweep && locations[nStops - 1] < 1.0)
  {
    const int last = nStops - 1;

    for (int i = 0; i < 2; i++, nStops++)
    {
      std::copy(components + last * 4, components + last * 4 + 3, components + nStops * 4);
      components[nStops * 4 + 3] = 0.0;
      locations[nStops] = i == 0 ? locations[last] : 1.0;
    }
  }

  return CGGradientCreateWithColorComponents(SRGBColorSpace(), components, locations, nStops);
}

/** Make a function that repeats or reflects the stops of a gradient
 * @param start The position in the gradient, which can be outside of 0 to 1, for an input of 0
 * @param end The position in the gradient for an input of 1 */
static CGFunctionRef CreateExtendFunction(const IPattern& pattern, float weight, double start, double end)
{
  struct Info
  {
    IPattern mPattern;
    float mWeight;
    double mStart;
    double mEnd;
  };

  static const CGFunctionCallbacks callbacks =
  {
    0,
    [](void* pInfo, const CGFloat* pIn, CGFloat* pOut)
    {
      const Info* pGradient = static_cast<const Info*>(pInfo);
      const double pos = pGradient->mStart + pIn[0] * (pGradient->mEnd - pGradient->mStart);
      const double cycle = std::floor(pos);
      double t = pos - cycle;

      if (pGradient->mPattern.mExtend == EPatternExtend::Reflect && std::fmod(cycle, 2.0) != 0.0)
        t = 1.0 - t;

      EvaluateStops(pGradient->mPattern, pGradient->mWeight, t, pOut);
    },
    [](void* pInfo) { delete static_cast<Info*>(pInfo); }
  };

  static const CGFloat domain[2] = {0, 1};
  static const CGFloat range[8] = {0, 1, 0, 1, 0, 1, 0, 1};

  return CGFunctionCreate(new Info {pattern, weight, start, end}, 1, domain, 4, range, &callbacks);
}

/** @return The distance to the furthest corner of a rectangle from the origin */
static CGFloat FurthestDistance(const CGRect& r)
{
  return std::hypot(std::max(std::abs(CGRectGetMinX(r)), std::abs(CGRectGetMaxX(r))),
                    std::max(std::abs(CGRectGetMinY(r)), std::abs(CGRectGetMaxY(r))));
}

/** Draw a sweep gradient as a fan of solid wedges, for systems without CGContextDrawConicGradient() */
static void DrawSweepWedges(CGContextRef context, const IPattern& pattern, float weight)
{
  const double step = 2.0 * M_PI / kNumSweepWedges;
  const double radius = FurthestDistance(CGContextGetClipBoundingBox(context)) / std::cos(step / 2.0) + 1.0;
  const int nWedges = static_cast<int>(std::ceil(pattern.GetStop(pattern.NStops() - 1).mOffset * kNumSweepWedges));

  // Without this there would be gaps between the wedges
  CGContextSetShouldAntialias(context, false);

  for (int i = 0; i < nWedges; i++)
  {
    CGFloat c[4];
    EvaluateStops(pattern, weight, (i + 0.5) / kNumSweepWedges, c);
    CFLocal<CGColorRef> color(CGColorCreate(SRGBColorSpace(), c));
    CGContextSetFillColorWithColor(context, color.Get());

    const CGPoint points[3] =
    {
      CGPointZero,
      CGPointMake(radius * std::cos(i * step), radius * std::sin(i * step)),
      CGPointMake(radius * std::cos((i + 1) * step), radius * std::sin((i + 1) * step))
    };

    CGContextBeginPath(context);
    CGContextAddLines(context, points, 3);
    CGContextClosePath(context);
    CGContextFillPath(context);
  }
}

static bool IsSolid(const IPattern& pattern)
{
  return pattern.mType == EPatternType::Solid || pattern.NStops() < 2;
}

/** Fill everything inside of the context's clip. Changes the context's state, so it should be saved first
 * @param area The bounds of what is being filled. This shouldn't depend on which part of the window is being redrawn, since gradients
 * that repeat are sampled across it, and would otherwise not quite line up with what is already there */
static void FillClip(CGContextRef context, const IPattern& pattern, float weight, const CGRect& area)
{
  IMatrix inverse = IMatrix(pattern.mTransform).Invert();

  if (IsSolid(pattern) || !IsInvertible(ToCGAffineTransform(inverse)))
  {
    // A gradient between two points in the same place can't be drawn, so fill with the color it ends with
    SetFillColor(context, pattern.GetStop(std::max(0, pattern.NStops() - 1)).mColor, weight);
    CGContextFillRect(context, CGContextGetClipBoundingBox(context));
    return;
  }

  if (pattern.mType == EPatternType::Sweep)
  {
    // See IPattern::CreateSweepGradient(): the translation isn't rotated, so the transform can't be inverted as a whole
    const CGAffineTransform rotate = CGAffineTransformMake(inverse.mXX, inverse.mXY, inverse.mYX, inverse.mYY, 0, 0);
    CGContextConcatCTM(context, rotate);
    CGContextTranslateCTM(context, inverse.mTX, inverse.mTY);

    if (@available(macOS 14.0, iOS 17.0, *))
    {
      CFLocal<CGGradientRef> gradient(CreateGradient(pattern, weight));
      CGContextDrawConicGradient(context, gradient.Get(), CGPointZero, 0.0);
    }
    else
    {
      DrawSweepWedges(context, pattern, weight);
    }

    return;
  }

  // The pattern's transform goes to a space where linear gradients go from (0, 0) to (0, 1), and radial ones have a radius of 1
  CGContextConcatCTM(context, ToCGAffineTransform(inverse));

  const bool radial = pattern.mType == EPatternType::Radial;

  if (pattern.mExtend == EPatternExtend::Repeat || pattern.mExtend == EPatternExtend::Reflect)
  {
    const CGRect gradientArea = CGRectApplyAffineTransform(area, ToCGAffineTransform(pattern.mTransform));

    if (CGRectIsEmpty(gradientArea))
      return;

    const CGFloat start = radial ? 0.0 : CGRectGetMinY(gradientArea);
    const CGFloat end = radial ? FurthestDistance(gradientArea) : CGRectGetMaxY(gradientArea);
    CFLocal<CGFunctionRef> function(CreateExtendFunction(pattern, weight, start, end));
    CFLocal<CGShadingRef> shading(radial
      ? CGShadingCreateRadial(SRGBColorSpace(), CGPointZero, start, CGPointZero, end, function.Get(), true, true)
      : CGShadingCreateAxial(SRGBColorSpace(), CGPointMake(0, start), CGPointMake(0, end), function.Get(), true, true));

    if (shading.Get())
      CGContextDrawShading(context, shading.Get());
  }
  else
  {
    const CGGradientDrawingOptions options = pattern.mExtend == EPatternExtend::Pad
      ? (kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation) : (CGGradientDrawingOptions) 0;
    CFLocal<CGGradientRef> gradient(CreateGradient(pattern, weight));

    if (radial)
      CGContextDrawRadialGradient(context, gradient.Get(), CGPointZero, 0.0, CGPointZero, 1.0, options);
    else
      CGContextDrawLinearGradient(context, gradient.Get(), CGPointZero, CGPointMake(0, 1), options);
  }
}

#pragma mark - Private Classes and Structs

class IGraphicsCoreGraphics::Bitmap : public APIBitmap
{
public:
  /** Create a transparent bitmap that can be drawn to */
  Bitmap(int width, int height, float scale, float drawScale)
  {
    // The context allocates its own memory, so that making an image from it doesn't copy the pixels unless it is then drawn to
    mDrawable.mContext = CGBitmapContextCreate(nullptr, std::max(1, width), std::max(1, height), 8, 0, SRGBColorSpace(), kBitmapInfo);

    if (mDrawable.mContext)
    {
      CGContextClearRect(mDrawable.mContext, CGRectMake(0, 0, width, height));
      InitContext(mDrawable.mContext, std::max(1, height));
    }

    SetBitmap(&mDrawable, width, height, scale, drawScale);
  }

  /** Create a bitmap from an image file */
  Bitmap(CGImageSourceRef source, float scale)
  {
    CFLocal<CGImageRef> image(source ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr);

    assert(image.Get() && "Unable to load image");

    const int width = image.Get() ? static_cast<int>(CGImageGetWidth(image.Get())) : 0;
    const int height = image.Get() ? static_cast<int>(CGImageGetHeight(image.Get())) : 0;

    if (image.Get())
    {
      // Decode and color match once here, rather than every time the image is drawn
      CFLocal<CGContextRef> context(CGBitmapContextCreate(nullptr, width, height, 8, 0, SRGBColorSpace(), kBitmapInfo));

      if (context.Get())
      {
        CGContextSetBlendMode(context.Get(), kCGBlendModeCopy);
        CGContextDrawImage(context.Get(), CGRectMake(0, 0, width, height), image.Get());
        mDrawable.mImage = CGBitmapContextCreateImage(context.Get());
      }
    }

    SetBitmap(&mDrawable, width, height, scale, 1.f);
  }

  ~Bitmap()
  {
    CGImageRelease(mDrawable.mImage);
    CGContextRelease(mDrawable.mContext);
  }

  /** @return An image of a drawable's current contents, owned by the drawable */
  static CGImageRef GetImage(CoreGraphicsDrawable* pDrawable)
  {
    if (!pDrawable->mImage && pDrawable->mContext)
      pDrawable->mImage = CGBitmapContextCreateImage(pDrawable->mContext);

    return pDrawable->mImage;
  }

  /** Call before drawing to a drawable */
  static void InvalidateImage(CoreGraphicsDrawable* pDrawable)
  {
    if (pDrawable->mContext)
    {
      CGImageRelease(pDrawable->mImage);
      pDrawable->mImage = nullptr;
    }
  }

private:
  CoreGraphicsDrawable mDrawable;
};

struct IGraphicsCoreGraphics::Font
{
  Font(CTFontDescriptorRef descriptor, const IFontData& data)
  : mDescriptor((CTFontDescriptorRef) CFRetain(descriptor))
  , mEMRatio(data.GetHeightEMRatio())
  {
    const double emScale = mEMRatio / data.GetUnitsPerEM();
    mAscent = data.GetAscender() * emScale;
    mDescent = -data.GetDescender() * emScale;
    mLineHeight = data.GetLineHeight() * emScale;
  }

  ~Font()
  {
    if (mCTFont)
      CFRelease(mCTFont);

    CFRelease(mDescriptor);
  }

  Font(const Font&) = delete;
  Font& operator=(const Font&) = delete;

  /** Get the font at a particular size, which must be released by the caller. Keeps hold of the last one, since text is usually measured and then drawn */
  CTFontRef CopyCTFont(float size)
  {
    if (!mCTFont || size != mCTFontSize)
    {
      if (mCTFont)
        CFRelease(mCTFont);

      mCTFont = CTFontCreateWithFontDescriptor(mDescriptor, size * mEMRatio, nullptr);
      mCTFontSize = size;
    }

    return mCTFont ? (CTFontRef) CFRetain(mCTFont) : nullptr;
  }

  // These are relative to the size of the text
  double mAscent;
  double mDescent;
  double mLineHeight;

private:
  CTFontDescriptorRef mDescriptor;
  CTFontRef mCTFont = nullptr;
  float mCTFontSize = 0.f;
  double mEMRatio;
};

StaticStorage<IGraphicsCoreGraphics::Font> IGraphicsCoreGraphics::sFontCache;

/** One of the buffers that the window is drawn to */
struct IGraphicsCoreGraphics::Surface
{
  Surface(int width, int height)
  : mWidth(width)
  , mHeight(height)
  {
    const size_t bytesPerRow = IOSurfaceAlignProperty(kIOSurfaceBytesPerRow, width * 4);
    const int64_t values[] = {width, height, 4, (int64_t) bytesPerRow, 'BGRA'};
    const CFStringRef keys[] = {kIOSurfaceWidth, kIOSurfaceHeight, kIOSurfaceBytesPerElement, kIOSurfaceBytesPerRow, kIOSurfacePixelFormat};
    CFLocal<CFMutableDictionaryRef> properties(CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));

    for (int i = 0; i < 5; i++)
    {
      CFLocal<CFNumberRef> number(CFNumberCreate(nullptr, kCFNumberSInt64Type, &values[i]));
      CFDictionarySetValue(properties.Get(), keys[i], number.Get());
    }

    mSurface = IOSurfaceCreate(properties.Get());

    if (mSurface)
    {
      CFLocal<CFPropertyListRef> colorSpace(CGColorSpaceCopyPropertyList(SRGBColorSpace()));
      IOSurfaceSetValue(mSurface, kIOSurfaceColorSpace, colorSpace.Get());
    }
  }

  ~Surface()
  {
    CGContextRelease(mContext);

    if (mSurface)
      CFRelease(mSurface);
  }

  Surface(const Surface&) = delete;
  Surface& operator=(const Surface&) = delete;

  /** Lock the surface for drawing
   * @return false if it can't be drawn to */
  bool Lock()
  {
    if (!mSurface || IOSurfaceLock(mSurface, 0, nullptr) != KERN_SUCCESS)
      return false;

    void* pPixels = IOSurfaceGetBaseAddress(mSurface);

    // The address is only guaranteed to be valid while the surface is locked, although in practice it doesn't change
    if (!mContext || CGBitmapContextGetData(mContext) != pPixels)
    {
      CGContextRelease(mContext);
      mContext = CGBitmapContextCreate(pPixels, mWidth, mHeight, 8, IOSurfaceGetBytesPerRow(mSurface), SRGBColorSpace(), kBitmapInfo);

      if (mContext)
        InitContext(mContext, mHeight);
    }

    if (!mContext)
      Unlock();

    return mContext != nullptr;
  }

  void Unlock()
  {
    IOSurfaceUnlock(mSurface, 0, nullptr);
  }

  /** Record that an area of this surface is out of date */
  void AddStaleRect(const IRECT& r)
  {
    for (int i = 0; i < mStale.Size(); i++)
    {
      if (mStale.Get(i).Contains(r))
        return;
    }

    if (mStale.Size() >= kMaxStaleRects)
    {
      const IRECT bounds = mStale.Bounds().Union(r);
      mStale.Clear();
      mStale.Add(bounds);
    }
    else
      mStale.Add(r);
  }

  /** Bring this surface, which must be locked, up to date by copying from the one that was last drawn */
  void CopyStaleRects(Surface& source)
  {
    if (mStale.Size() && IOSurfaceLock(source.mSurface, kIOSurfaceLockReadOnly, nullptr) == KERN_SUCCESS)
    {
      const uint8_t* pSrc = static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(source.mSurface));
      uint8_t* pDst = static_cast<uint8_t*>(IOSurfaceGetBaseAddress(mSurface));
      const size_t srcStride = IOSurfaceGetBytesPerRow(source.mSurface);
      const size_t dstStride = IOSurfaceGetBytesPerRow(mSurface);

      for (int i = 0; i < mStale.Size(); i++)
      {
        const IRECT r = mStale.Get(i);
        const size_t offset = static_cast<size_t>(r.L) * 4;
        const size_t size = static_cast<size_t>(r.W()) * 4;

        for (size_t y = static_cast<size_t>(r.T); y < static_cast<size_t>(r.B); y++)
          memcpy(pDst + y * dstStride + offset, pSrc + y * srcStride + offset, size);
      }

      IOSurfaceUnlock(source.mSurface, kIOSurfaceLockReadOnly, nullptr);
    }

    mStale.Clear();
  }

  const int mWidth;
  const int mHeight;
  IOSurfaceRef mSurface = nullptr;
  CGContextRef mContext = nullptr;
  IRECTList mStale; // in pixels
  uint64_t mLastUsed = 0;
};

#pragma mark - Setup and presentation

IGraphicsCoreGraphics::IGraphicsCoreGraphics(IGEditorDelegate& dlg, int w, int h, int fps, float scale)
: IGraphics(dlg, w, h, fps, scale)
, mMainPath(CGPathCreateMutable())
{
  DBGMSG("IGraphics CoreGraphics @ %i FPS\n", fps);
  StaticStorage<Font>::Accessor storage(sFontCache);
  storage.Retain();
}

IGraphicsCoreGraphics::~IGraphicsCoreGraphics()
{
  StaticStorage<Font>::Accessor storage(sFontCache);
  storage.Release();
  CGPathRelease(mMainPath);
}

void IGraphicsCoreGraphics::OnViewInitialized(void* pContext)
{
  mLayer = pContext;

  CALayer* pLayer = (__bridge CALayer*) mLayer;
  CFRetain(mLayer);
  pLayer.opaque = YES;
  // Keeps the contents at the top left, rather than stretching them, between the view being resized and the next frame.
  // N.B. top and bottom are swapped here because the view's geometry is flipped. UIKit does the same for UIViewContentModeTopLeft
  pLayer.contentsGravity = kCAGravityBottomLeft;

  DrawResize();
}

void IGraphicsCoreGraphics::OnViewDestroyed()
{
  RemoveAllControls();

  if (mLayer)
  {
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    ((__bridge CALayer*) mLayer).contents = nil;
    [CATransaction commit];

    CFRelease(mLayer);
    mLayer = nullptr;
  }

  DrawResize();
}

void IGraphicsCoreGraphics::DrawResize()
{
  // The surfaces are made when they are needed. The layer keeps hold of the one that it is showing
  if (mBackSurface)
    mBackSurface->Unlock();

  mContext = nullptr;
  mFrontSurface = nullptr;
  mBackSurface = nullptr;
  mSurfaces.clear();
  mDamage.Clear();

  if (mLayer)
  {
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    ((__bridge CALayer*) mLayer).contentsScale = GetScreenScale();
    [CATransaction commit];
  }
}

IGraphicsCoreGraphics::Surface* IGraphicsCoreGraphics::NextSurface()
{
  Surface* pOldest = nullptr;
  Surface* pOldestFree = nullptr;

  for (auto& surface : mSurfaces)
  {
    Surface* pSurface = surface.get();

    if (pSurface == mFrontSurface)
      continue;

    if (!pOldest || pSurface->mLastUsed < pOldest->mLastUsed)
      pOldest = pSurface;

    // A surface can still be on screen after it has been replaced
    if (!IOSurfaceIsInUse(pSurface->mSurface) && (!pOldestFree || pSurface->mLastUsed < pOldestFree->mLastUsed))
      pOldestFree = pSurface;
  }

  if (pOldestFree)
    return pOldestFree;

  if (static_cast<int>(mSurfaces.size()) < kMaxSurfaces)
  {
    const int w = static_cast<int>(std::ceil(static_cast<float>(WindowWidth()) * GetScreenScale()));
    const int h = static_cast<int>(std::ceil(static_cast<float>(WindowHeight()) * GetScreenScale()));
    auto surface = std::make_unique<Surface>(w, h);

    if (surface->mSurface)
    {
      surface->AddStaleRect(IRECT(0.f, 0.f, static_cast<float>(w), static_cast<float>(h)));
      mSurfaces.push_back(std::move(surface));
      return mSurfaces.back().get();
    }

    DBGMSG("Could not create a %i x %i surface\n", w, h);
  }

  return pOldest;
}

void IGraphicsCoreGraphics::BeginFrame()
{
  assert(!mBackSurface);

  Surface* pSurface = NextSurface();

  if (pSurface && pSurface->Lock())
  {
    if (mFrontSurface)
      pSurface->CopyStaleRects(*mFrontSurface);

    pSurface->mStale.Clear();
    mBackSurface = pSurface;
    mContext = pSurface->mContext;
  }

  mDamage.Clear();

  IGraphics::BeginFrame();
}

void IGraphicsCoreGraphics::CompleteRegion(const IRECT& bounds)
{
  if (!mBackSurface)
    return;

  const float scale = GetTotalScale();
  const IRECT surfaceBounds(0.f, 0.f, static_cast<float>(mBackSurface->mWidth), static_cast<float>(mBackSurface->mHeight));
  const IRECT r = IRECT(std::floor(bounds.L * scale), std::floor(bounds.T * scale), std::ceil(bounds.R * scale), std::ceil(bounds.B * scale)).Intersect(surfaceBounds);

  if (!r.Empty())
    mDamage.Add(r);
}

void IGraphicsCoreGraphics::EndFrame()
{
  mContext = nullptr;

  if (!mBackSurface)
    return;

  CGContextFlush(mBackSurface->mContext);
  mBackSurface->Unlock();

  for (auto& surface : mSurfaces)
  {
    if (surface.get() != mBackSurface)
    {
      for (int i = 0; i < mDamage.Size(); i++)
        surface->AddStaleRect(mDamage.Get(i));
    }
  }

  mBackSurface->mLastUsed = ++mFrameCount;
  mFrontSurface = mBackSurface;
  mBackSurface = nullptr;

  if (mLayer)
  {
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    ((__bridge CALayer*) mLayer).contents = (__bridge id) mFrontSurface->mSurface;
    [CATransaction commit];
  }
}

#pragma mark - Transform and clip

CGAffineTransform IGraphicsCoreGraphics::GetBaseTransform() const
{
  const CGFloat scale = GetTotalScale();
  CGAffineTransform t = CGAffineTransformMakeScale(scale, scale);

  if (!mLayers.empty())
  {
    const IRECT bounds = mLayers.top()->Bounds();
    t = CGAffineTransformTranslate(t, -bounds.L, -bounds.T);
  }

  return t;
}

void IGraphicsCoreGraphics::PathTransformSetMatrix(const IMatrix& m)
{
  mMatrix = ToCGAffineTransform(m);

  if (!mContext)
    return;

  // Back to the state that has the clip, see InitContext()
  CGContextRestoreGState(mContext);
  CGContextSaveGState(mContext);
  CGContextConcatCTM(mContext, CGAffineTransformConcat(mMatrix, GetBaseTransform()));
}

void IGraphicsCoreGraphics::SetClipRegion(const IRECT& r)
{
  if (!mContext)
    return;

  const CGAffineTransform base = GetBaseTransform();

  CGContextRestoreGState(mContext);
  CGContextRestoreGState(mContext);
  CGContextSaveGState(mContext);
  CGContextClipToRect(mContext, CGRectApplyAffineTransform(CGRectFromIRECT(r), base));
  CGContextSaveGState(mContext);
  CGContextConcatCTM(mContext, CGAffineTransformConcat(mMatrix, base));
}

#pragma mark - Paths

void IGraphicsCoreGraphics::PathClear()
{
  if (!CGPathIsEmpty(mMainPath))
  {
    CGPathRelease(mMainPath);
    mMainPath = CGPathCreateMutable();
  }
}

void IGraphicsCoreGraphics::PathClose()
{
  if (!CGPathIsEmpty(mMainPath))
    CGPathCloseSubpath(mMainPath);
}

void IGraphicsCoreGraphics::PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding)
{
  float sweep = (a2 - a1);

  if (sweep >= 360.f || sweep <= -360.f)
  {
    CGPathAddEllipseInRect(mMainPath, &mMatrix, CGRectMake(cx - r, cy - r, r * 2.f, r * 2.f));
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

    // This adds a line to the start of the arc if there is already something in the path
    CGPathAddRelativeArc(mMainPath, &mMatrix, cx, cy, r, DegToRad(a1 - 90.f), DegToRad(sweep));
  }
}

void IGraphicsCoreGraphics::PathMoveTo(float x, float y)
{
  CGPathMoveToPoint(mMainPath, &mMatrix, x, y);
}

void IGraphicsCoreGraphics::PathLineTo(float x, float y)
{
  if (CGPathIsEmpty(mMainPath))
    PathMoveTo(x, y);
  else
    CGPathAddLineToPoint(mMainPath, &mMatrix, x, y);
}

void IGraphicsCoreGraphics::PathCubicBezierTo(float x1, float y1, float x2, float y2, float x3, float y3)
{
  if (CGPathIsEmpty(mMainPath))
    PathMoveTo(x1, y1);

  CGPathAddCurveToPoint(mMainPath, &mMatrix, x1, y1, x2, y2, x3, y3);
}

void IGraphicsCoreGraphics::PathQuadraticBezierTo(float cx, float cy, float x2, float y2)
{
  if (CGPathIsEmpty(mMainPath))
    PathMoveTo(cx, cy);

  CGPathAddQuadCurveToPoint(mMainPath, &mMatrix, cx, cy, x2, y2);
}

bool IGraphicsCoreGraphics::AddMainPathToContext()
{
  if (CGPathIsEmpty(mMainPath) || !IsInvertible(mMatrix))
    return false;

  CGContextBeginPath(mContext);

  if (CGAffineTransformIsIdentity(mMatrix))
  {
    CGContextAddPath(mContext, mMainPath);
  }
  else
  {
    // The path has already been transformed, but the transform still needs to apply to the stroke and pattern
    CGContextConcatCTM(mContext, CGAffineTransformInvert(mMatrix));
    CGContextAddPath(mContext, mMainPath);
    CGContextConcatCTM(mContext, mMatrix);
  }

  return true;
}

void IGraphicsCoreGraphics::PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options, const IBlend* pBlend)
{
  if (mContext && thickness > 0.f)
  {
    CGContextSaveGState(mContext);

    if (AddMainPathToContext())
    {
      switch (options.mCapOption)
      {
        case ELineCap::Butt:   CGContextSetLineCap(mContext, kCGLineCapButt);     break;
        case ELineCap::Round:  CGContextSetLineCap(mContext, kCGLineCapRound);    break;
        case ELineCap::Square: CGContextSetLineCap(mContext, kCGLineCapSquare);   break;
      }

      switch (options.mJoinOption)
      {
        case ELineJoin::Miter: CGContextSetLineJoin(mContext, kCGLineJoinMiter);   break;
        case ELineJoin::Round: CGContextSetLineJoin(mContext, kCGLineJoinRound);   break;
        case ELineJoin::Bevel: CGContextSetLineJoin(mContext, kCGLineJoinBevel);   break;
      }

      if (const int dashCount = options.mDash.GetCount())
      {
        // N.B. support odd counts by reading the array twice
        const int dashMax = dashCount & 1 ? dashCount * 2 : dashCount;
        CGFloat dashArray[16];
        CGFloat total = 0.0;

        for (int i = 0; i < dashMax; i++)
        {
          dashArray[i] = options.mDash.GetArray()[i % dashCount];
          total += dashArray[i];
        }

        if (total > 0.0)
          CGContextSetLineDash(mContext, options.mDash.GetOffset(), dashArray, dashMax);
      }

      CGContextSetLineWidth(mContext, thickness);
      CGContextSetMiterLimit(mContext, options.mMiterLimit);
      CGContextSetBlendMode(mContext, ToCGBlendMode(pBlend));

      if (IsSolid(pattern))
      {
        SetStrokeColor(mContext, pattern.GetStop(0).mColor, BlendWeight(pBlend));
        CGContextStrokePath(mContext);
      }
      else
      {
        CGContextReplacePathWithStrokedPath(mContext);

        if (!CGContextIsPathEmpty(mContext))
        {
          const CGRect area = CGContextGetPathBoundingBox(mContext);
          CGContextClip(mContext);
          FillClip(mContext, pattern, BlendWeight(pBlend), area);
        }
      }
    }

    CGContextRestoreGState(mContext);
  }

  if (!options.mPreserve)
    PathClear();
}

void IGraphicsCoreGraphics::PathFill(const IPattern& pattern, const IFillOptions& options, const IBlend* pBlend)
{
  if (mContext)
  {
    CGContextSaveGState(mContext);

    if (AddMainPathToContext())
    {
      const bool winding = options.mFillRule == EFillRule::Winding;

      CGContextSetBlendMode(mContext, ToCGBlendMode(pBlend));

      if (IsSolid(pattern))
      {
        SetFillColor(mContext, pattern.GetStop(0).mColor, BlendWeight(pBlend));

        if (winding)
          CGContextFillPath(mContext);
        else
          CGContextEOFillPath(mContext);
      }
      else
      {
        const CGRect area = CGContextGetPathBoundingBox(mContext);

        if (winding)
          CGContextClip(mContext);
        else
          CGContextEOClip(mContext);

        FillClip(mContext, pattern, BlendWeight(pBlend), area);
      }
    }

    CGContextRestoreGState(mContext);
  }

  if (!options.mPreserve)
    PathClear();
}

void IGraphicsCoreGraphics::DrawFastDropShadow(const IRECT& innerBounds, const IRECT& outerBounds, float xyDrop, float roundness, float blur, IBlend* pBlend)
{
  if (!mContext || innerBounds.Empty())
    return;

  const CGAffineTransform ctm = CGContextGetCTM(mContext);

  if (!IsInvertible(ctm))
    return;

  // Only the shadow should be drawn, so draw the shape to the left of the context and offset its shadow back to where it should be.
  // N.B. the offset and blur of shadows aren't affected by the transform
  const CGFloat offset = CGBitmapContextGetWidth(mContext) * 2.0;
  const CGSize userOffset = CGSizeApplyAffineTransform(CGSizeMake(-offset, 0), CGAffineTransformInvert(ctm));
  const CGFloat scale = std::sqrt(std::abs(ctm.a * ctm.d - ctm.b * ctm.c));
  const CGRect r = CGRectFromIRECT(innerBounds.GetTranslated(xyDrop, xyDrop));
  const CGFloat radius = Clip<CGFloat>(roundness, 0.0, std::min(r.size.width, r.size.height) / 2.0);

  CGFloat c[4];
  GetColorComponents(COLOR_BLACK_DROP_SHADOW, BlendWeight(pBlend), c);
  CFLocal<CGColorRef> color(CGColorCreate(SRGBColorSpace(), c));
  CFLocal<CGPathRef> path(CGPathCreateWithRoundedRect(r, radius, radius, nullptr));

  CGContextSaveGState(mContext);
  CGContextSetBlendMode(mContext, ToCGBlendMode(pBlend));
  CGContextSetShadowWithColor(mContext, CGSizeMake(offset, 0), blur * scale, color.Get());
  CGContextTranslateCTM(mContext, userOffset.width, userOffset.height);
  SetFillColor(mContext, COLOR_BLACK, 1.f);
  CGContextBeginPath(mContext);
  CGContextAddPath(mContext, path.Get());
  CGContextFillPath(mContext);
  CGContextRestoreGState(mContext);
}

#pragma mark - Text

bool IGraphicsCoreGraphics::LoadAPIFont(const char* fontID, const PlatformFontPtr& font)
{
  StaticStorage<Font>::Accessor storage(sFontCache);

  if (storage.Find(fontID))
    return true;

  IFontDataPtr data = font->GetFontData();

  if (!data->IsValid() || !font->GetDescriptor())
    return false;

  storage.Add(new Font(font->GetDescriptor(), *data), fontID);
  return true;
}

static CFStringRef CreateCFString(const char* str)
{
  CFStringRef cfStr = CFStringCreateWithCString(nullptr, str, kCFStringEncodingUTF8);

  // Draw something, even if the string isn't valid UTF-8
  return cfStr ? cfStr : CFStringCreateWithCString(nullptr, str, kCFStringEncodingISOLatin1);
}

static CFAttributedStringRef CreateAttributedString(const char* str, CTFontRef font)
{
  CFLocal<CFStringRef> cfStr(CreateCFString(str));

  if (!cfStr.Get())
    return nullptr;

  const CFStringRef keys[] = { kCTFontAttributeName, kCTForegroundColorFromContextAttributeName };
  const CFTypeRef values[] = { font, kCFBooleanTrue };
  CFLocal<CFDictionaryRef> attributes(CFDictionaryCreate(nullptr, (const void**) &keys, (const void**) &values, 2, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));

  return CFAttributedStringCreate(nullptr, cfStr.Get(), attributes.Get());
}

/** Draw a line of text with its baseline starting at x, y in a context that has y pointing down */
static void DrawTextLine(CGContextRef context, CTLineRef line, double x, double y)
{
  CGContextSetTextMatrix(context, CGAffineTransformMakeScale(1, -1));
  CGContextSetTextPosition(context, x, y);
  CTLineDraw(line, context);
}

CTLineRef IGraphicsCoreGraphics::PrepareAndMeasureText(const IText& text, const char* str, IRECT& r, double& x, double& y) const
{
  StaticStorage<Font>::Accessor storage(sFontCache);
  Font* pFont = storage.Find(text.mFont);

  assert(pFont && "No font found - did you forget to load it?");

  x = r.L;
  y = r.T;

  CTLineRef line = nullptr;
  double textWidth = 0.0;
  double ascent = 0.0;
  double descent = 0.0;

  if (pFont)
  {
    CFLocal<CTFontRef> font(pFont->CopyCTFont(text.mSize));
    CFLocal<CFAttributedStringRef> attributedStr(font.Get() ? CreateAttributedString(str, font.Get()) : nullptr);

    if (attributedStr.Get())
      line = CTLineCreateWithAttributedString(attributedStr.Get());

    if (line)
      textWidth = CTLineGetTypographicBounds(line, nullptr, nullptr, nullptr);

    ascent = pFont->mAscent * text.mSize;
    descent = pFont->mDescent * text.mSize;
  }

  switch (text.mAlign)
  {
    case EAlign::Near:     x = r.L;                          break;
    case EAlign::Center:   x = r.MW() - (textWidth / 2.0);   break;
    case EAlign::Far:      x = r.R - textWidth;              break;
  }

  switch (text.mVAlign)
  {
    case EVAlign::Top:      y = r.T + ascent;                               break;
    case EVAlign::Middle:   y = r.MH() - descent + (text.mSize / 2.0);      break;
    case EVAlign::Bottom:   y = r.B - descent;                              break;
  }

  r = IRECT((float) x, (float) (y - ascent), (float) (x + textWidth), (float) (y - ascent + text.mSize));

  return line;
}

float IGraphicsCoreGraphics::DoMeasureText(const IText& text, const char* str, IRECT& bounds) const
{
  IRECT r = bounds;
  double x, y;
  CFLocal<CTLineRef> line(PrepareAndMeasureText(text, str, bounds, x, y));
  DoMeasureTextRotation(text, r, bounds);

  return bounds.W();
}

void IGraphicsCoreGraphics::DoDrawText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend)
{
  if (!mContext)
    return;

  IRECT measured = bounds;
  double x, y;
  CFLocal<CTLineRef> line(PrepareAndMeasureText(text, str, measured, x, y));

  if (!line.Get())
    return;

  PathTransformSave();
  DoTextRotation(text, bounds, measured);
  CGContextSaveGState(mContext);
  CGContextSetBlendMode(mContext, ToCGBlendMode(pBlend));
  SetFillColor(mContext, text.mFGColor, BlendWeight(pBlend));
  DrawTextLine(mContext, line.Get(), x, y);
  CGContextRestoreGState(mContext);
  PathTransformRestore();
}

void IGraphicsCoreGraphics::DrawMultiLineText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend)
{
  if (!mContext || bounds.Empty() || !CStringHasContents(str))
    return;

  CFLocal<CFMutableArrayRef> lines(CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks));
  double ascent, lineHeight;

  {
    StaticStorage<Font>::Accessor storage(sFontCache);
    Font* pFont = storage.Find(text.mFont);

    assert(pFont && "No font found - did you forget to load it?");

    if (!pFont)
      return;

    ascent = pFont->mAscent * text.mSize;
    lineHeight = pFont->mLineHeight * text.mSize;

    CFLocal<CTFontRef> font(pFont->CopyCTFont(text.mSize));
    CFLocal<CFAttributedStringRef> attributedStr(font.Get() ? CreateAttributedString(str, font.Get()) : nullptr);

    if (!attributedStr.Get())
      return;

    CFLocal<CTTypesetterRef> typesetter(CTTypesetterCreateWithAttributedString(attributedStr.Get()));
    const CFIndex length = CFAttributedStringGetLength(attributedStr.Get());

    for (CFIndex start = 0; start < length;)
    {
      const CFIndex count = std::max<CFIndex>(1, CTTypesetterSuggestLineBreak(typesetter.Get(), start, bounds.W()));
      CFLocal<CTLineRef> line(CTTypesetterCreateLine(typesetter.Get(), CFRangeMake(start, count)));
      CFArrayAppendValue(lines.Get(), line.Get());
      start += count;
    }
  }

  const CFIndex nLines = CFArrayGetCount(lines.Get());
  double flush = 0.0;
  double y = bounds.T;

  switch (text.mAlign)
  {
    case EAlign::Near:     flush = 0.0;   break;
    case EAlign::Center:   flush = 0.5;   break;
    case EAlign::Far:      flush = 1.0;   break;
  }

  switch (text.mVAlign)
  {
    case EVAlign::Top:      y = bounds.T;                                   break;
    case EVAlign::Middle:   y = bounds.MH() - (nLines * lineHeight / 2.0);  break;
    case EVAlign::Bottom:   y = bounds.B - (nLines * lineHeight);           break;
  }

  CGContextSaveGState(mContext);
  CGContextSetBlendMode(mContext, ToCGBlendMode(pBlend));
  SetFillColor(mContext, text.mFGColor, BlendWeight(pBlend));

  for (CFIndex i = 0; i < nLines; i++, y += lineHeight)
  {
    CTLineRef line = (CTLineRef) CFArrayGetValueAtIndex(lines.Get(), i);
    DrawTextLine(mContext, line, bounds.L + CTLineGetPenOffsetForFlush(line, flush, bounds.W()), y + ascent);
  }

  CGContextRestoreGState(mContext);
}

#pragma mark - Bitmaps and layers

bool IGraphicsCoreGraphics::BitmapExtSupported(const char* ext)
{
  char extLower[32];
  ToLower(extLower, ext);
  return (strstr(extLower, "png") != nullptr) || (strstr(extLower, "jpg") != nullptr) || (strstr(extLower, "jpeg") != nullptr);
}

APIBitmap* IGraphicsCoreGraphics::LoadAPIBitmap(const char* fileNameOrResID, int scale, EResourceLocation location, const char* ext)
{
  CFLocal<CFURLRef> url(CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8*) fileNameOrResID, strlen(fileNameOrResID), false));
  CFLocal<CGImageSourceRef> source(url.Get() ? CGImageSourceCreateWithURL(url.Get(), nullptr) : nullptr);

  return new Bitmap(source.Get(), scale);
}

APIBitmap* IGraphicsCoreGraphics::LoadAPIBitmap(const char* name, const void* pData, int dataSize, int scale)
{
  // The data doesn't need to be copied, because the image is decoded straight away
  CFLocal<CFDataRef> data(CFDataCreateWithBytesNoCopy(nullptr, (const UInt8*) pData, dataSize, kCFAllocatorNull));
  CFLocal<CGImageSourceRef> source(data.Get() ? CGImageSourceCreateWithData(data.Get(), nullptr) : nullptr);

  return new Bitmap(source.Get(), scale);
}

APIBitmap* IGraphicsCoreGraphics::CreateAPIBitmap(int width, int height, float scale, double drawScale, bool cacheable)
{
  return new Bitmap(width, height, scale, drawScale);
}

void IGraphicsCoreGraphics::DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend)
{
  const APIBitmap* pAPIBitmap = bitmap.GetAPIBitmap();

  assert(pAPIBitmap);

  CGImageRef image = mContext && pAPIBitmap ? Bitmap::GetImage(pAPIBitmap->GetBitmap()) : nullptr;

  if (!image)
    return;

  const CGFloat scale = 1.0 / (pAPIBitmap->GetScale() * pAPIBitmap->GetDrawScale());

  CGContextSaveGState(mContext);
  CGContextClipToRect(mContext, CGRectFromIRECT(dest));
  CGContextTranslateCTM(mContext, dest.L - srcX, dest.T - srcY);
  CGContextScaleCTM(mContext, scale, scale);
  CGContextSetBlendMode(mContext, ToCGBlendMode(pBlend));
  CGContextSetAlpha(mContext, Clip(BlendWeight(pBlend), 0.f, 1.f));
  DrawImage(mContext, image);
  CGContextRestoreGState(mContext);
}

void IGraphicsCoreGraphics::UpdateLayer()
{
  if (mLayers.empty())
  {
    mContext = mBackSurface ? mBackSurface->mContext : nullptr;
  }
  else
  {
    CoreGraphicsDrawable* pDrawable = mLayers.top()->GetAPIBitmap()->GetBitmap();
    Bitmap::InvalidateImage(pDrawable);
    mContext = pDrawable->mContext;
  }
}

void IGraphicsCoreGraphics::GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data)
{
  CGContextRef context = layer->GetAPIBitmap()->GetBitmap()->mContext;

  if (!context)
  {
    data.Resize(0);
    return;
  }

  const size_t rowBytes = CGBitmapContextGetWidth(context) * 4;
  const size_t height = CGBitmapContextGetHeight(context);
  const int size = static_cast<int>(rowBytes * height);

  data.Resize(size);

  if (data.GetSize() >= size)
  {
    const uint8_t* pSrc = static_cast<const uint8_t*>(CGBitmapContextGetData(context));
    const size_t srcRowBytes = CGBitmapContextGetBytesPerRow(context);

    for (size_t y = 0; y < height; y++)
      memcpy(data.Get() + y * rowBytes, pSrc + y * srcRowBytes, rowBytes);
  }
}

void IGraphicsCoreGraphics::ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow)
{
  const APIBitmap* pBitmap = layer->GetAPIBitmap();
  CoreGraphicsDrawable* pDrawable = pBitmap->GetBitmap();
  CGContextRef context = pDrawable->mContext;

  if (!context)
    return;

  const size_t width = CGBitmapContextGetWidth(context);
  const size_t height = CGBitmapContextGetHeight(context);
  const CGRect bounds = CGRectMake(0, 0, width, height);
  const CGFloat scale = pBitmap->GetDrawScale() * pBitmap->GetScale();

  CFLocal<CFDataRef> data(CFDataCreateWithBytesNoCopy(nullptr, mask.Get(), mask.GetSize(), kCFAllocatorNull));
  CFLocal<CGDataProviderRef> provider(CGDataProviderCreateWithCFData(data.Get()));
  CFLocal<CGImageRef> maskImage(CGImageCreate(width, height, 8, 32, width * 4, SRGBColorSpace(), kBitmapInfo, provider.Get(), nullptr, false, kCGRenderingIntentDefault));
  CFLocal<CGImageRef> foreground(shadow.mDrawForeground ? CGImageRetain(Bitmap::GetImage(pDrawable)) : nullptr);

  Bitmap::InvalidateImage(pDrawable);

  // Back to the state without a clip or transform, see InitContext()
  CGContextRestoreGState(context);
  CGContextRestoreGState(context);

  CGContextClearRect(context, bounds);

  // Only the mask's alpha is of interest, its color gets replaced by the pattern
  CGContextSaveGState(context);
  CGContextTranslateCTM(context, shadow.mXOffset * scale, shadow.mYOffset * scale);
  DrawImage(context, maskImage.Get());
  CGContextRestoreGState(context);

  CGContextSaveGState(context);
  CGContextScaleCTM(context, scale, scale);
  CGContextTranslateCTM(context, -layer->Bounds().L, -layer->Bounds().T);
  CGContextSetBlendMode(context, kCGBlendModeSourceIn);
  FillClip(context, shadow.mPattern, shadow.mOpacity, CGContextGetClipBoundingBox(context));
  CGContextRestoreGState(context);

  if (foreground.Get())
    DrawImage(context, foreground.Get());

  CGContextSaveGState(context);
  CGContextSaveGState(context);
}

IColor IGraphicsCoreGraphics::GetPoint(int x, int y)
{
  Surface* pFrontSurface = mContext ? nullptr : mFrontSurface;
  CGContextRef context = pFrontSurface ? pFrontSurface->mContext : mContext;

  if (!context || x < 0 || y < 0 || x >= CGBitmapContextGetWidth(context) || y >= CGBitmapContextGetHeight(context))
    return COLOR_TRANSPARENT;

  if (pFrontSurface && IOSurfaceLock(pFrontSurface->mSurface, kIOSurfaceLockReadOnly, nullptr) != KERN_SUCCESS)
    return COLOR_TRANSPARENT;

  const uint8_t* pPixels = static_cast<const uint8_t*>(pFrontSurface ? IOSurfaceGetBaseAddress(pFrontSurface->mSurface) : CGBitmapContextGetData(context));
  uint8_t bgra[4];
  memcpy(bgra, pPixels + y * CGBitmapContextGetBytesPerRow(context) + x * 4, 4);

  if (pFrontSurface)
    IOSurfaceUnlock(pFrontSurface->mSurface, kIOSurfaceLockReadOnly, nullptr);

  const int alpha = bgra[3];

  if (!alpha)
    return COLOR_TRANSPARENT;

  auto unpremultiply = [alpha](int c) { return std::min(255, (c * 255 + alpha / 2) / alpha); };

  return IColor(alpha, unpremultiply(bgra[2]), unpremultiply(bgra[1]), unpremultiply(bgra[0]));
}
