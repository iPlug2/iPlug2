// This file is part of the iPlug 2 library. See LICENSE.txt for more info.
#pragma once

#include "IGraphics.h"

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

/** Direct2D drawing backend for Windows. GetDrawContext returns a borrowed ID2D1DeviceContext*. */
class IGraphicsD2D : public IGraphics
{
public:
  IGraphicsD2D(IGEditorDelegate& dlg, int w, int h, int fps, float scale);
  ~IGraphicsD2D() override;

  void OnViewInitialized(void* pContext) override;
  void OnViewDestroyed() override;
  void BeginFrame() override;
  void EndFrame() override;
  void* GetDrawContext() override;
  const char* GetDrawingAPIStr() override { return "Direct2D"; }
  IColor GetPoint(int x, int y) override;
  void DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend = nullptr) override;
  void DrawFastDropShadow(const IRECT& innerBounds, const IRECT& outerBounds, float xyDrop, float roundness, float blur, IBlend* pBlend) override;
  void DrawMultiLineText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend = nullptr) override;
  bool BitmapExtSupported(const char* ext) override;

  void PathClear() override;
  void PathClose() override;
  void PathMoveTo(float x, float y) override;
  void PathLineTo(float x, float y) override;
  void PathCubicBezierTo(float c1x, float c1y, float c2x, float c2y, float x, float y) override;
  void PathQuadraticBezierTo(float cx, float cy, float x, float y) override;
  void PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding = EWinding::CW) override;
  void PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options = {}, const IBlend* pBlend = nullptr) override;
  void PathFill(const IPattern& pattern, const IFillOptions& options = {}, const IBlend* pBlend = nullptr) override;
  void PathTransformSetMatrix(const IMatrix& matrix) override;
  void SetClipRegion(const IRECT& r) override;
  void UpdateLayer() override;
  void GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data) override;
  void ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow) override;

private:
  APIBitmap* LoadAPIBitmap(const char* name, int scale, EResourceLocation location, const char* ext) override;
  APIBitmap* LoadAPIBitmap(const char* name, const void* pData, int size, int scale) override;
  APIBitmap* CreateAPIBitmap(int width, int height, float scale, double drawScale, bool cacheable) override;
  bool LoadAPIFont(const char* fontID, const PlatformFontPtr& font) override;
  float DoMeasureText(const IText& text, const char* str, IRECT& bounds) const override;
  void DoDrawText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend) override;
  int AlphaChannel() const override { return 3; }
  bool FlippedBitmap() const override { return false; }

  struct State;
  std::unique_ptr<State> mState;
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
