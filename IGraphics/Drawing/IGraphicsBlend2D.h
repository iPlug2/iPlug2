/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for more info.

 ==============================================================================
*/

#pragma once

#include "IGraphics.h"
#include <blend2d/blend2d.h>

#if defined IGRAPHICS_GL || defined(IGRAPHICS_CPU) + defined(IGRAPHICS_METAL) != 1
  #error Select IGRAPHICS_CPU or IGRAPHICS_METAL for Blend2D
#elif defined IGRAPHICS_METAL && !defined OS_MAC && !defined OS_IOS
  #error Blend2D Metal presentation requires an Apple platform
#endif

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

/** CPU raster drawing with Blend2D. GetDrawContext() returns the current BLContext*.
 * @ingroup DrawClasses */
class IGraphicsBlend2D : public IGraphics
{
public:
  IGraphicsBlend2D(IGEditorDelegate& dlg, int w, int h, int fps, float scale);
  ~IGraphicsBlend2D() override;

#ifdef IGRAPHICS_METAL
  const char* GetDrawingAPIStr() override { return "Blend2D CPU / Metal"; }
  void BeginFrame() override;
#else
  const char* GetDrawingAPIStr() override { return "Blend2D CPU"; }
#endif
  void* GetDrawContext() override { return &mContext; }
  void OnViewInitialized(void* pContext) override;
  void OnViewDestroyed() override;
  void DrawResize() override;
  void EndFrame() override;

  void PathClear() override { mPath.clear(); }
  void PathClose() override { mPath.close(); }
  void PathMoveTo(float x, float y) override { mPath.move_to(mMatrix.map_point(x, y)); }
  void PathLineTo(float x, float y) override { mPath.line_to(mMatrix.map_point(x, y)); }
  void PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding) override;
  void PathCubicBezierTo(float x1, float y1, float x2, float y2, float x3, float y3) override;
  void PathQuadraticBezierTo(float cx, float cy, float x, float y) override;
  void PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options, const IBlend* pBlend) override;
  void PathFill(const IPattern& pattern, const IFillOptions& options, const IBlend* pBlend) override;

  IColor GetPoint(int x, int y) override;
  bool BitmapExtSupported(const char* pExt) override;
  IBitmap ScaleBitmap(const IBitmap& bitmap, const char* pName, int targetScale) override;
  void DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend) override;
  void UpdateLayer() override;
  void GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data) override;
  void ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow) override;
  void DrawFastDropShadow(const IRECT& inner, const IRECT& outer, float xyDrop, float roundness, float blur, IBlend* pBlend) override;
  void DrawMultiLineText(const IText& text, const char* pStr, const IRECT& bounds, const IBlend* pBlend) override;

protected:
#ifdef OS_LINUX
  virtual void PresentCPUFrame(const BLImage& pixels) = 0;
#endif
  int AlphaChannel() const override { return 3; }
  bool FlippedBitmap() const override { return false; }
  APIBitmap* CreateAPIBitmap(int width, int height, float scale, double drawScale, bool cacheable) override;
  APIBitmap* LoadAPIBitmap(const char* pName, int scale, EResourceLocation location, const char* pExt) override;
  APIBitmap* LoadAPIBitmap(const char* pName, const void* pData, int dataSize, int scale) override;
  bool LoadAPIFont(const char* pFontID, const PlatformFontPtr& font) override;
  float DoMeasureText(const IText& text, const char* pStr, IRECT& bounds) const override;
  void DoDrawText(const IText& text, const char* pStr, const IRECT& bounds, const IBlend* pBlend) override;

private:
  struct Font;
  static StaticStorage<Font> sFontCache;
  bool _getFont(const IText& text, BLFont& font) const;
  bool _layoutText(const IText& text, const char* pStr, IRECT& bounds, BLFont& font, BLGlyphBuffer& glyphs) const;

  void PathTransformSetMatrix(const IMatrix& matrix) override;
  void SetClipRegion(const IRECT& r) override;
  BLImage& _target();
  BLPath _userPath() const;
  template <typename DrawFunc> void _draw(const IBlend* pBlend, DrawFunc draw);

#ifdef IGRAPHICS_METAL
  struct MetalPresenter;
  std::unique_ptr<MetalPresenter> mMetal;
#endif
  BLImage mSurface;
  BLContext mContext;
  BLPath mPath;
  BLMatrix2D mMatrix = BLMatrix2D::make_identity();
  BLRect mClip {};
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
