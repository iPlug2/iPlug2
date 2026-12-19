/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

#include <memory>
#include <vector>

#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

#include "IPlugPlatform.h"
#include "IGraphics.h"

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

/** IGraphics draw class using CoreGraphics and CoreText, for macOS and iOS
 * Draws on the CPU into a small pool of IOSurfaces, which are presented by setting them as the contents of the view's CALayer
*   @ingroup DrawClasses */
class IGraphicsCoreGraphics : public IGraphics
{
private:
  class Bitmap;
  struct Font;
  struct Surface;
public:
  IGraphicsCoreGraphics(IGEditorDelegate& dlg, int w, int h, int fps, float scale);
  ~IGraphicsCoreGraphics();

  const char* GetDrawingAPIStr() override { return "CoreGraphics"; }

  void BeginFrame() override;
  void EndFrame() override;
  void OnViewInitialized(void* pContext) override;
  void OnViewDestroyed() override;
  void DrawResize() override;

  void DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend) override;

  void PathClear() override;
  void PathClose() override;
  void PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding) override;
  void PathMoveTo(float x, float y) override;
  void PathLineTo(float x, float y) override;
  void PathCubicBezierTo(float x1, float y1, float x2, float y2, float x3, float y3) override;
  void PathQuadraticBezierTo(float cx, float cy, float x2, float y2) override;
  void PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options, const IBlend* pBlend) override;
  void PathFill(const IPattern& pattern, const IFillOptions& options, const IBlend* pBlend) override;

  void DrawFastDropShadow(const IRECT& innerBounds, const IRECT& outerBounds, float xyDrop, float roundness, float blur, IBlend* pBlend) override;
  void DrawMultiLineText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend) override;

  IColor GetPoint(int x, int y) override;

  /** @return The CGContextRef that is being drawn to, set up with IGraphics' coordinates (y pointing down), or nullptr if called outside of drawing */
  void* GetDrawContext() override { return (void*) mContext; }

  bool BitmapExtSupported(const char* ext) override;
  int AlphaChannel() const override { return 3; }
  bool FlippedBitmap() const override { return false; }

  APIBitmap* CreateAPIBitmap(int width, int height, float scale, double drawScale, bool cacheable = false) override;

  void GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data) override;
  void ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow) override;

  void UpdateLayer() override;

protected:
  float DoMeasureText(const IText& text, const char* str, IRECT& bounds) const override;
  void DoDrawText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend) override;

  bool LoadAPIFont(const char* fontID, const PlatformFontPtr& font) override;

  APIBitmap* LoadAPIBitmap(const char* fileNameOrResID, int scale, EResourceLocation location, const char* ext) override;
  APIBitmap* LoadAPIBitmap(const char* name, const void* pData, int dataSize, int scale) override;

private:
  /** Lay out a single line of text
   * @return The line, which the caller must release, or nullptr if it can't be drawn */
  CTLineRef PrepareAndMeasureText(const IText& text, const char* str, IRECT& r, double& x, double& y) const;

  void PathTransformSetMatrix(const IMatrix& m) override;
  void SetClipRegion(const IRECT& r) override;
  void CompleteRegion(const IRECT& bounds) override;

  /** @return The transform from untransformed IGraphics coordinates to the pixels of the surface or layer being drawn to */
  CGAffineTransform GetBaseTransform() const;

  /** Set mMainPath as the context's path, so that it can be drawn with the current transform
   * @return false if there is nothing to draw */
  bool AddMainPathToContext();

  Surface* NextSurface();

  CGContextRef mContext = nullptr; // not owned: belongs to mBackSurface or the top layer
  CGMutablePathRef mMainPath = nullptr; // the points have had mMatrix applied
  CGAffineTransform mMatrix = CGAffineTransformIdentity;

  void* mLayer = nullptr; // CALayer*, retained
  std::vector<std::unique_ptr<Surface>> mSurfaces;
  Surface* mFrontSurface = nullptr; // the last one presented
  Surface* mBackSurface = nullptr; // the one being drawn to, only set during a frame
  IRECTList mDamage; // in pixels
  uint64_t mFrameCount = 0;

  static StaticStorage<Font> sFontCache;
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
