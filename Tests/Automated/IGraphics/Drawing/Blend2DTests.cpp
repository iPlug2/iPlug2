/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for more info.

 ==============================================================================
*/

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "IGraphicsBlend2D.h"
#include "TestEditorDelegate.h"

#ifdef IGRAPHICS_METAL
  #import <Metal/Metal.h>
  #import <QuartzCore/CAMetalLayer.h>

// Keep the most recent texture for readback after presentation.
@interface Blend2DTestLayer : CAMetalLayer
@property (nonatomic, retain) id<MTLTexture> captured;
@end

@implementation Blend2DTestLayer
- (id<CAMetalDrawable>) nextDrawable
{
  id<CAMetalDrawable> drawable = [super nextDrawable];
  self.captured = drawable.texture;
  return drawable;
}
- (void) dealloc
{
  self.captured = nil;
  [super dealloc];
}
@end
#endif

using namespace iplug;
using namespace igraphics;
using Catch::Approx;

namespace {

// Exercise the native rasterizer without opening a window or starting a timer.
class RasterGraphics final : public IGraphicsBlend2D
{
public:
  using IGraphicsBlend2D::IGraphicsBlend2D;
  using IGraphicsBlend2D::LoadAPIBitmap;
#ifdef OS_LINUX
  void PresentCPUFrame(const BLImage&) override {}
#endif
  void GetMouseLocation(float&, float&) const override {}
  void HideMouseCursor(bool, bool) override {}
  void MoveMouseCursor(float, float) override {}
  void ForceEndUserEdit() override {}
  void* OpenWindow(void*) override { return nullptr; }
  void CloseWindow() override {}
  void* GetWindow() override { return nullptr; }
  bool GetTextFromClipboard(WDL_String&) override { return false; }
  bool SetTextInClipboard(const char*) override { return false; }
  void UpdateTooltips() override {}
  EMsgBoxResult ShowMessageBox(const char*, const char*, EMsgBoxType, IMsgBoxCompletionHandlerFunc) override { return {}; }
  void PromptForFile(WDL_String&, WDL_String&, EFileAction, const char*, IFileDialogCompletionHandlerFunc) override {}
  void PromptForDirectory(WDL_String&, IFileDialogCompletionHandlerFunc) override {}
  bool OpenURL(const char*, const char*, const char*, const char*) override { return false; }
  PlatformFontPtr LoadPlatformFont(const char*, const char*) override { return {}; }
  PlatformFontPtr LoadPlatformFont(const char*, const char*, ETextStyle) override { return {}; }
  void CachePlatformFont(const char*, const PlatformFontPtr&) override {}
  void CreatePlatformTextEntry(int, const IText&, const IRECT&, int, const char*) override {}
  IPopupMenu* CreatePlatformPopupMenu(IPopupMenu&, IRECT, bool&) override { return nullptr; }
  bool CreatePlatformColorPicker(IColor&, const char*, IColorPickerHandlerFunc) override { return false; }

  PlatformFontPtr LoadPlatformFont(const char*, void* pData, int size) override
  {
    struct MemoryFont : PlatformFont
    {
      MemoryFont(void* pData, int size) : PlatformFont(false), mData(new IFontData(pData, size, 0)) {}
      IFontDataPtr GetFontData() override { return std::move(mData); }
      IFontDataPtr mData;
    };
    return std::make_unique<MemoryFont>(pData, size);
  }
};

struct Fixture
{
  TestEditorDelegate mDelegate {0};
  RasterGraphics mGraphics {mDelegate, 100, 80, 60, 1.f};
  IGraphics& g = mGraphics;
#ifdef IGRAPHICS_METAL
  Blend2DTestLayer* mLayer = nil;
  void Open()
  {
    @autoreleasepool
    {
      mLayer = [Blend2DTestLayer layer];
      mLayer.device = [MTLCreateSystemDefaultDevice() autorelease];
      if (!mLayer.device)
        SKIP("This test requires a Metal device");
      g.OnViewInitialized(mLayer);
    }
  }
#else
  void Open() { g.OnViewInitialized(nullptr); }
#endif
  Fixture() { Open(); }
  ~Fixture() { g.OnViewDestroyed(); }
};

} // namespace

TEST_CASE_METHOD(Fixture, "Blend2D recognizes its image codecs by extension", "[unit][blend2d]")
{
  for (const char* pExt : {"png", "JPG", "jpeg", "BMP", "qoi"})
    CHECK(g.BitmapExtSupported(pExt));
  CHECK_FALSE(g.BitmapExtSupported("gif"));
  CHECK_FALSE(g.BitmapExtSupported("notpng"));
  CHECK_FALSE(g.BitmapExtSupported(nullptr));
}

TEST_CASE_METHOD(Fixture, "Blend2D clips dirty regions in device space", "[integration][blend2d]")
{
  g.SetScreenScale(2.f);
  g.FillRect(COLOR_BLUE, g.GetBounds());
  g.PathClipRegion(IRECT(20, 20, 30, 30));
  g.PathTransformTranslate(10, 10);
  g.FillRect(COLOR_RED, IRECT(0, 0, 40, 40));
  REQUIRE((g.GetPoint(45, 45) == COLOR_RED));
  REQUIRE((g.GetPoint(35, 45) == COLOR_BLUE));
  REQUIRE((g.GetPoint(65, 45) == COLOR_BLUE));
  g.PathClipRegion();
  g.FillEllipse(COLOR_GREEN, 40, 10, 8, 4);
  REQUIRE((g.GetPoint(100, 40) == COLOR_GREEN));
  REQUIRE((g.GetPoint(100, 52) == COLOR_BLUE));
  REQUIRE((g.GetPoint(200, 0) == COLOR_TRANSPARENT));
  REQUIRE((g.GetPoint(-1, 0) == COLOR_TRANSPARENT));
}

TEST_CASE_METHOD(Fixture, "Blend2D draws preserved paths, winding, arcs and dashed strokes", "[integration][blend2d]")
{
  g.PathRect(IRECT(5, 5, 65, 65));
  g.PathRect(IRECT(20, 20, 50, 50));
  g.PathFill(COLOR_GREEN, IFillOptions(true, EFillRule::EvenOdd));
  g.PathStroke(COLOR_BLUE, 4.f);
  REQUIRE((g.GetPoint(10, 10) == COLOR_GREEN));
  REQUIRE((g.GetPoint(35, 35) == COLOR_TRANSPARENT));
  REQUIRE((g.GetPoint(20, 35) == COLOR_BLUE));
  g.FillArc(COLOR_RED, 35, 35, 10, 0, 90);
  REQUIRE((g.GetPoint(38, 31) == COLOR_RED));
  REQUIRE((g.GetPoint(31, 31) == COLOR_TRANSPARENT));
  g.DrawDottedLine(COLOR_RED, 0, 72, 90, 72, nullptr, 2.f, 5.f);
  REQUIRE((g.GetPoint(2, 72) == COLOR_RED));
  REQUIRE((g.GetPoint(7, 72) == COLOR_TRANSPARENT));
  REQUIRE((g.GetPoint(12, 72) == COLOR_RED));
}

TEST_CASE_METHOD(Fixture, "Blend2D transforms linear, radial and sweep gradients", "[integration][blend2d]")
{
  const auto stops = {IColorStop(COLOR_RED, 0.f), IColorStop(COLOR_BLUE, 1.f)};
  auto linear = IPattern::CreateLinearGradient(10, 0, 50, 0, stops);
  linear.mExtend = EPatternExtend::Reflect;
  g.PathRect(IRECT(0, 0, 100, 20));
  g.PathFill(linear);
  CHECK(g.GetPoint(11, 10).R > 230);
  CHECK(g.GetPoint(49, 10).B > 230);
  CHECK(g.GetPoint(89, 10).R > 230);

  g.PathRect(IRECT(0, 20, 50, 80));
  g.PathFill(IPattern::CreateRadialGradient(25, 50, 20, stops));
  CHECK(g.GetPoint(25, 50).R > 230);
  CHECK(g.GetPoint(44, 50).B > 230);
  g.PathRect(IRECT(50, 20, 100, 80));
  g.PathFill(IPattern::CreateSweepGradient(75, 50, stops));
  CHECK(g.GetPoint(76, 30).R > 230);
  CHECK(g.GetPoint(73, 30).B > 230);
}

TEST_CASE_METHOD(Fixture, "Blend2D composites transparent source pixels only inside the mask", "[integration][blend2d]")
{
  const IRECT rect(10, 10, 50, 50);
  g.FillRect(COLOR_RED, rect);
  g.FillRect(COLOR_TRANSPARENT, IRECT(20, 20, 40, 40), &BLEND_DST_IN);
  REQUIRE((g.GetPoint(30, 30) == COLOR_TRANSPARENT));
  REQUIRE((g.GetPoint(15, 15) == COLOR_RED));
  g.FillRect(COLOR_BLUE, rect, &BLEND_DST_OVER);
  REQUIRE((g.GetPoint(30, 30) == COLOR_BLUE));
  REQUIRE((g.GetPoint(15, 15) == COLOR_RED));
  g.FillRect(COLOR_BLUE, rect, &BLEND_50);
  CHECK(g.GetPoint(15, 15).R == Approx(128).margin(1));
  CHECK(g.GetPoint(15, 15).B == Approx(128).margin(1));
}

TEST_CASE_METHOD(Fixture, "Blend2D supports nested, resumed and shadowed layers", "[integration][blend2d]")
{
  g.StartLayer(nullptr, IRECT(20, 10, 79, 60));
  g.StartLayer(nullptr, IRECT(25, 15, 45, 35));
  g.FillRect(COLOR_GREEN, IRECT(25, 15, 45, 35));
  auto inner = g.EndLayer();
  g.DrawLayer(inner);
  auto outer = g.EndLayer();
  REQUIRE(g.CheckLayer(outer));
  g.ResumeLayer(outer);
  g.FillRect(COLOR_RED, IRECT(55, 20, 65, 30));
  outer = g.EndLayer();

  RawBitmapData pixels;
  g.GetLayerBitmapData(outer, pixels);
  REQUIRE(pixels.GetSize() == 59 * 50 * 4);
  g.ApplyLayerDropShadow(outer, IShadow(COLOR_BLUE, 2.f, 5.f, 8.f, 0.5f));
  g.DrawLayer(outer);
  CHECK((g.GetPoint(30, 20) == COLOR_GREEN));
  CHECK((g.GetPoint(60, 25) == COLOR_RED));
  CHECK(g.GetPoint(41, 38).A == Approx(128).margin(1));
  CHECK(g.GetPoint(41, 38).B == 255);
  CHECK(g.GetPoint(10, 10).A == 0);
}

TEST_CASE_METHOD(Fixture, "Blend2D decodes PNGs and selects scaled bitmap frames", "[integration][blend2d]")
{
  auto file = std::unique_ptr<APIBitmap>(mGraphics.LoadAPIBitmap(TEST_RESOURCES "/img/smiley.png", 1, kAbsolutePath, "png"));
  REQUIRE(file);
  BLArray<uint8_t> bytes;
  REQUIRE(BLFileSystem::read_file(TEST_RESOURCES "/img/smiley.png", bytes) == BL_SUCCESS);
  const auto png = g.LoadBitmap("smiley.PNG", bytes.data(), static_cast<int>(bytes.size()), 1, false, 2);
  REQUIRE(png.IsValid());
  CHECK(png.W() == file->GetWidth());
  CHECK(png.GetScale() == 2);

  g.SetScreenScale(2.f);
  g.StartLayer(nullptr, IRECT(0, 0, 40, 20));
  g.FillRect(COLOR_RED, IRECT(0, 0, 20, 20));
  g.FillRect(COLOR_GREEN, IRECT(20, 0, 40, 20));
  auto layer = g.EndLayer();
  const IBitmap strip(layer->GetBitmap().GetAPIBitmap(), 2, true);
  g.DrawBitmap(strip, IRECT(5, 5, 25, 25), 2);
  CHECK((g.GetPoint(10, 10) == COLOR_GREEN));
  CHECK((g.GetPoint(49, 49) == COLOR_GREEN));
  CHECK((g.GetPoint(50, 50) == COLOR_TRANSPARENT));
}

TEST_CASE_METHOD(Fixture, "Blend2D measures and draws UTF-8 from a cached font", "[integration][blend2d]")
{
  BLArray<uint8_t> bytes;
  REQUIRE(BLFileSystem::read_file(TEST_RESOURCES "/fonts/Roboto-Regular.ttf", bytes) == BL_SUCCESS);
  uint8_t* pData = nullptr;
  REQUIRE(bytes.make_mutable(&pData) == BL_SUCCESS);
  REQUIRE(g.LoadFont("Roboto", pData, static_cast<int>(bytes.size())));
  bytes.reset();
  IText text(18, COLOR_WHITE, "Roboto");
  IRECT bounds = g.GetBounds();
  const float w = g.MeasureText(text, "Café", bounds);
  REQUIRE(w > 20.f);
  CHECK(bounds.H() == Approx(18.f));
  CHECK(bounds.MW() == Approx(50.f));
  CHECK(bounds.MH() == Approx(40.f));
  g.DrawText(text, "Café", g.GetBounds());
  int ink = 0;
  for (int y = 31; y < 49; ++y)
    for (int x = 0; x < 100; ++x)
      ink += g.GetPoint(x, y).A > 0;
  CHECK(ink > 50);
  text.mAngle = 90;
  bounds = g.GetBounds();
  CHECK(g.MeasureText(text, "Café", bounds) == Approx(18.f));
  CHECK(bounds.H() == Approx(w));

  text.mAngle = 0;
  text.mVAlign = EVAlign::Top;
  g.DrawMultiLineText(text, "Café Café", IRECT(0, 0, w + 1, 80));
  bool firstLine = false, secondLine = false;
  for (int y = 0; y < 31; ++y)
    for (int x = 0; x < w; ++x)
      if (g.GetPoint(x, y).A > 0)
        (y < 18 ? firstLine : secondLine) = true;
  CHECK(firstLine);
  CHECK(secondLine);
}

#if defined IGRAPHICS_METAL
TEST_CASE_METHOD(Fixture, "Blend2D presents dirty regions and survives resize on Metal", "[integration][blend2d][metal]")
{
  @autoreleasepool
  {
    REQUIRE_FALSE(mLayer.framebufferOnly);
    auto queue = [[mLayer.device newCommandQueue] autorelease];
    for (int scale : {1, 2, 1})
    {
      g.SetScreenScale(scale);
      g.BeginFrame();
      g.FillRect(COLOR_RED, g.GetBounds());
      g.EndFrame();
      g.BeginFrame();
      g.PathClipRegion(IRECT(0, 0, 40, 40));
      g.FillRect(COLOR_BLUE, g.GetBounds());
      g.EndFrame();
      g.BeginFrame(); // Wait for the previous copy before reading its destination.

      auto texture = mLayer.captured;
      REQUIRE(texture.width == 100 * scale);
      REQUIRE(texture.height == 80 * scale);
      const NSUInteger stride = 1024;
      auto dst = [[mLayer.device newBufferWithLength:stride * texture.height options:MTLResourceStorageModeShared] autorelease];
      auto command = [queue commandBuffer];
      auto encoder = [command blitCommandEncoder];
      [encoder copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                    sourceSize:MTLSizeMake(texture.width, texture.height, 1) toBuffer:dst destinationOffset:0
        destinationBytesPerRow:stride destinationBytesPerImage:stride * texture.height];
      [encoder endEncoding];
      [command commit];
      [command waitUntilCompleted];
      REQUIRE(command.status == MTLCommandBufferStatusCompleted);
      auto* pPixels = static_cast<uint32_t*>(dst.contents);
      CHECK(pPixels[0] == 0xff0000ffu);
      CHECK(pPixels[40 * scale - 1] == 0xff0000ffu);
      CHECK(pPixels[40 * scale] == 0xffff0000u);
      CHECK(pPixels[(texture.height - 1) * stride / 4 + texture.width - 1] == 0xffff0000u);
    }
  }
}
#elif defined OS_MAC
TEST_CASE_METHOD(Fixture, "Blend2D presents the right way up in a flipped Retina CGContext", "[integration][blend2d]")
{
  g.SetScreenScale(2.f);
  g.FillRect(COLOR_RED, IRECT(0, 0, 100, 40));
  g.FillRect(COLOR_BLUE, IRECT(0, 40, 100, 80));
  CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGContextRef context = CGBitmapContextCreate(nullptr, 200, 160, 8, 800, space, kCGImageAlphaPremultipliedLast);
  CGColorSpaceRelease(space);
  REQUIRE(context);
  CGContextTranslateCTM(context, 0, 160);
  CGContextScaleCTM(context, 2, -2);
  g.SetPlatformContext(context);
  g.EndFrame();
  g.SetPlatformContext(nullptr);
  const auto* pPixels = static_cast<const uint8_t*>(CGBitmapContextGetData(context));
  CHECK(pPixels[0] == 255);
  CHECK(pPixels[2] == 0);
  CHECK(pPixels[159 * 800 + 199 * 4 + 2] == 255);
  CGContextRelease(context);
}
#endif

TEST_CASE_METHOD(Fixture, "Blend2D honors Porter-Duff factors for translucent pixels", "[integration][blend2d]")
{
  struct Sample { EBlend mMethod; int mA, mR, mG; };
  const Sample samples[] = {
    {EBlend::SrcOver, 160, 204, 51}, {EBlend::SrcIn, 32, 255, 0},
    {EBlend::SrcOut, 96, 255, 0},    {EBlend::SrcAtop, 64, 128, 128},
    {EBlend::DstOver, 160, 153, 102}, {EBlend::DstIn, 32, 0, 255},
    {EBlend::DstOut, 32, 0, 255},    {EBlend::DstAtop, 128, 191, 64},
    {EBlend::Add, 192, 170, 85},     {EBlend::XOR, 128, 191, 64}
  };

  for (const auto& sample : samples)
  {
    CAPTURE(sample.mMethod);
    const IBlend blend(sample.mMethod);
    g.StartLayer(nullptr, IRECT(10, 10, 30, 30));
    g.FillRect(IColor(64, 0, 255, 0), g.GetBounds());
    g.FillCircle(IColor(128, 255, 0, 0), 20, 20, 7, &blend);
    const auto pixel = g.GetPoint(10, 10);
    CHECK(pixel.A == Approx(sample.mA).margin(1));
    CHECK(pixel.R == Approx(sample.mR).margin(2));
    CHECK(pixel.G == Approx(sample.mG).margin(2));
    CHECK(g.GetPoint(1, 1).A == 64);
    g.EndLayer();
  }
}

TEST_CASE_METHOD(Fixture, "Blend2D renders SVG holes and transparent gradient boundaries", "[integration][blend2d]")
{
  const char svg[] = R"(<svg width="40" height="40" xmlns="http://www.w3.org/2000/svg">
    <path fill="#ff0000" d="M0 0H40V40H0Z M10 10H30V30H10Z"/></svg>)";
  auto shape = g.LoadSVG("hole.svg", static_cast<const void*>(svg), sizeof(svg) - 1);
  REQUIRE(shape.IsValid());
  g.DrawSVG(shape, IRECT(5, 5, 65, 65));
  CHECK((g.GetPoint(10, 10) == COLOR_RED));
  CHECK(g.GetPoint(35, 35).A == 0);

  auto gradient = IPattern::CreateLinearGradient(20, 70, 60, 70, {{COLOR_RED, 0.f}, {COLOR_BLUE, 1.f}});
  gradient.mExtend = EPatternExtend::None;
  g.PathRect(IRECT(0, 65, 100, 80));
  g.PathFill(gradient);
  CHECK(g.GetPoint(10, 70).A == 0);
  CHECK(g.GetPoint(35, 70).A == 255);
  CHECK(g.GetPoint(80, 70).A == 0);
}

TEST_CASE_METHOD(Fixture, "Blend2D handles tiny shadows, malformed images and fractional scale", "[integration][blend2d]")
{
  const uint8_t bad[] = {1, 2, 3};
  REQUIRE_FALSE(g.LoadBitmap("bad.png", bad, sizeof(bad)).IsValid());
  g.SetScreenScale(1.5f);
  BLArray<uint8_t> bytes;
  REQUIRE(BLFileSystem::read_file(TEST_RESOURCES "/img/smiley.png", bytes) == BL_SUCCESS);
  REQUIRE(g.LoadBitmap("scaled.png", bytes.data(), static_cast<int>(bytes.size())).IsValid());
  CHECK(g.GetScreenScale() == 1.5f);

  g.StartLayer(nullptr, IRECT(0, 0, 4, 4));
  g.FillRect(COLOR_RED, g.GetBounds());
  auto layer = g.EndLayer();
  g.ApplyLayerDropShadow(layer, IShadow(COLOR_BLACK, 10.f, 0.f, 0.f, 1.f, false));
  g.DrawLayer(layer);
  CHECK(g.GetPoint(2, 2).A > 0);
  CHECK(g.GetPoint(2, 2).A < 255);
  g.OnViewDestroyed();
  Open();
  CHECK(g.GetPoint(2, 2).A == 0);
}

TEST_CASE_METHOD(Fixture, "Blend2D fast shadows respect the active clip", "[integration][blend2d]")
{
  g.PathClipRegion(IRECT(0, 0, 40, 80));
  g.DrawFastDropShadow(IRECT(10, 10, 70, 70), g.GetBounds(), 0, 4, 8);
  CHECK(g.GetPoint(30, 40).A == 128);
  CHECK(g.GetPoint(10, 40).A > 0);
  CHECK(g.GetPoint(10, 40).A < 128);
  CHECK(g.GetPoint(50, 40).A == 0);
}
