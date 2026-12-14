// This file is part of the iPlug 2 library. See LICENSE.txt for more info.
#include "IGraphicsWin.h"
#include "IGraphicsEditorDelegate.h"
#include <cstdio>

using namespace iplug;
using namespace igraphics;

// Normally provided by the plug-in entry point.
float GetScaleForHWND(HWND) { return 1.f; }

struct TestDelegate : IGEditorDelegate
{
  TestDelegate() : IGEditorDelegate(1) {}
  void BeginInformHostOfParamChangeFromUI(int) override {}
  void EndInformHostOfParamChangeFromUI(int) override {}
};

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed at line %d, %s\n", __LINE__, #expr); return 1; } } while (false)

int main()
{
  TestDelegate delegate;
  IGraphicsWin g(delegate, 128, 128, 60, 1.f);
  CHECK(g.GetDrawContext());
  CHECK(g.LoadFont("Roboto-Regular", "Arial", ETextStyle::Normal));
  IRECT bounds(0, 0, 128, 128);
  CHECK(g.MeasureText(IText(20), "Hello", bounds) > 10.f);

  g.StartLayer(nullptr, IRECT(10, 10, 110, 110));
  g.FillRect(COLOR_RED, IRECT(20, 20, 50, 50));
  g.DrawText(IText(20), "Hello", IRECT(10, 60, 110, 100));
  auto layer = g.EndLayer();
  RawBitmapData data;
  g.GetLayerBitmapData(layer, data);
  CHECK(data.GetSize() == 40000);
  auto pixel = [&](int x, int y) { return data.Get() + 4 * (y * 100 + x); };
  CHECK(pixel(15, 15)[0] == 255 && !pixel(1, 1)[3]);
  int glyphPixels = 0;
  for (int i = 5000; i < 10000; ++i)
    if (data.Get()[4 * i + 3])
      ++glyphPixels;
  CHECK(glyphPixels > 0);

  g.ApplyLayerDropShadow(layer, IShadow(COLOR_BLUE, 2, 10, 0, 1, true));
  g.GetLayerBitmapData(layer, data);
  CHECK(data.GetSize() == 40000);
  CHECK(pixel(45, 20)[2] > 200 && pixel(20, 20)[0] == 255);

  g.StartLayer(nullptr, IRECT(0, 0, 100, 100));
  g.FillRect(COLOR_RED, IRECT(0, 0, 100, 100));
  IBlend erase(EBlend::DstOut);
  g.FillCircle(COLOR_BLUE, 50, 50, 20, &erase);
  layer = g.EndLayer();
  g.GetLayerBitmapData(layer, data);
  CHECK(data.GetSize() == 40000);
  CHECK(!pixel(50, 50)[3] && pixel(10, 10)[0] == 255);
  g.StartLayer(nullptr, IRECT(0, 0, 100, 100));
  g.PathTransformTranslate(10, 10);
  g.PathTransformScale(2.f);
  g.PathRect(IRECT(0, 0, 40, 40));
  g.PathFill(IPattern::CreateLinearGradient(0, 0, 40, 0, {{COLOR_RED, 0}, {COLOR_BLUE, 1}}));
  g.PathTransformReset();
  g.SetClipRegion(IRECT(40, 40, 60, 60));
  g.FillRect(COLOR_GREEN, IRECT(0, 0, 100, 100));
  layer = g.EndLayer();
  g.GetLayerBitmapData(layer, data);
  CHECK(data.GetSize() == 40000);
  CHECK(!pixel(5, 5)[3] && pixel(15, 50)[0] > 200 && pixel(85, 50)[2] > 200);
  CHECK(pixel(50, 50)[1] == 255);
  g.StartLayer(nullptr, IRECT(0, 0, 100, 100));
  g.DrawFastDropShadow(IRECT(20, 20, 80, 80), IRECT(0, 0, 100, 100), 0, 5, 10, nullptr);
  layer = g.EndLayer();
  g.GetLayerBitmapData(layer, data);
  CHECK(data.GetSize() == 40000);
  CHECK(pixel(50, 50)[3] > pixel(19, 50)[3] && pixel(19, 50)[3] > 0);
  // A reused layout must still honor placement and font size.
  const IRECT area(0, 0, 100, 100);
  IRECT left = area, right = area, large = area;
  const float width = g.MeasureText(IText(16).WithAlign(EAlign::Near), "Gain", left);
  CHECK(width > 0.f && left.L == area.L);
  CHECK(g.MeasureText(IText(16).WithAlign(EAlign::Far), "Gain", right) > 0.f);
  CHECK(right.R == area.R && right.L > left.L);
  CHECK(g.MeasureText(IText(32), "Gain", large) > width * 1.8f);

  // Reuse a caller-owned buffer and exceed the bounded label cache.
  char label[32];
  for (int i = 0; i < 96; ++i)
  {
    snprintf(label, sizeof(label), "Gain %d", i);
    IRECT r = area;
    CHECK(g.MeasureText(IText(16), label, r) > width);
  }
  IRECT again = area;
  CHECK(fabsf(g.MeasureText(IText(16), "Gain", again) - width) < 0.001f);

  // A reused brush must reset opacity as well as color.
  g.StartLayer(nullptr, area);
  IBlend faded(EBlend::Default, 0.25f);
  g.FillRect(COLOR_RED, IRECT(0, 0, 50, 100), &faded);
  g.FillRect(COLOR_BLUE, IRECT(50, 0, 100, 100));
  layer = g.EndLayer();
  g.GetLayerBitmapData(layer, data);
  CHECK(data.GetSize() == 40000);
  CHECK(pixel(10, 10)[3] >= 63 && pixel(10, 10)[3] <= 65);
  CHECK(pixel(75, 10)[2] == 255 && pixel(75, 10)[3] == 255);
  return 0;
}
