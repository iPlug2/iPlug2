// This file is part of the iPlug 2 library. See LICENSE.txt for more info.
#include "IGraphicsD2D.h"
#include <d2d1_1.h>
#include <d2d1effects.h>
#include <d3d11.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <iterator>
#include <mutex>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

namespace d2d
{
using Microsoft::WRL::ComPtr;
using Matrix = D2D1::Matrix3x2F;

static Matrix Convert(const IMatrix& m)
{
  return Matrix(float(m.mXX), float(m.mYX), float(m.mXY), float(m.mYY), float(m.mTX), float(m.mTY));
}

static D2D1_COLOR_F Color(const IColor& c)
{
  return D2D1::ColorF(c.R / 255.f, c.G / 255.f, c.B / 255.f, c.A / 255.f);
}

static D2D1_RECT_F Rect(const IRECT& r)
{
  return D2D1::RectF(r.L, r.T, r.R, r.B);
}

// IGraphics shares cached bitmaps across editors. Keep them in one resource domain.
struct Device
{
  ComPtr<ID3D11Device> mD3D;
  ComPtr<ID2D1Factory1> mFactory;
  ComPtr<ID2D1Device> mDevice;
  ComPtr<IDXGIFactory> mDXGI;

  bool Init()
  {
    for (auto type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP})
    {
      if (SUCCEEDED(D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                     nullptr, 0, D3D11_SDK_VERSION, &mD3D, nullptr, nullptr)))
        break;
    }
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    return mD3D && SUCCEEDED(mD3D.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter))
      && SUCCEEDED(adapter->GetParent(IID_PPV_ARGS(&mDXGI)))
      && SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, mFactory.GetAddressOf()))
      && SUCCEEDED(mFactory->CreateDevice(dxgi.Get(), &mDevice));
  }

  static std::shared_ptr<Device> Acquire()
  {
    static std::mutex mutex;
    static std::weak_ptr<Device> shared;
    std::lock_guard<std::mutex> lock(mutex);
    auto device = shared.lock();
    if (!device || FAILED(device->mD3D->GetDeviceRemovedReason()))
    {
      device = std::make_shared<Device>();
      if (!device->Init())
        return {};
      shared = device;
    }
    return device;
  }
};

struct Bitmap : APIBitmap
{
  Bitmap(ID2D1Bitmap1* pBitmap, float scale, float drawScale, std::shared_ptr<Device> device)
  : mDevice(device), mImage(pBitmap)
  {
    if (pBitmap)
    {
      const auto size = pBitmap->GetPixelSize();
      SetBitmap(pBitmap, size.width, size.height, scale, drawScale);
    }
  }

  std::shared_ptr<Device> mDevice;
  ComPtr<ID2D1Bitmap1> mImage;
  mutable bool mNeedsClear = false;
};

struct Font
{
  WDL_String mID;
  WDL_TypedBuf<WCHAR> mFamily;
  ComPtr<IDWriteFontCollection1> mCollection;
  DWRITE_FONT_WEIGHT mWeight;
  DWRITE_FONT_STYLE mStyle;
  DWRITE_FONT_STRETCH mStretch;
  float mRatio;
};

struct Segment
{
  enum Type { Move, Line, Cubic, Quad, Close } mType;
  D2D1_POINT_2F mEnd, mC1, mC2;
};

static D2D1_BITMAP_PROPERTIES1 Properties(D2D1_BITMAP_OPTIONS options)
{
  return D2D1::BitmapProperties1(options, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
}
} // namespace d2d

using Microsoft::WRL::ComPtr;

struct IGraphicsD2D::State
{
  std::shared_ptr<d2d::Device> mDevice;
  ComPtr<ID2D1DeviceContext> mDC;
  ComPtr<ID2D1SolidColorBrush> mSolid;
  ComPtr<IDXGISwapChain> mSwap;
  ComPtr<ID2D1Bitmap1> mWindow;
  ComPtr<IDWriteFactory5> mWrite;
  ComPtr<IDWriteInMemoryFontFileLoader> mLoader;
  WDL_PtrList_DeleteOnDestroy<d2d::Font> mFonts;
  WDL_TypedBuf<d2d::Segment> mPath;

  // Single-line layouts use a fixed width and leading alignment. Placement,
  // rotation and color are applied by the caller and do not affect shaping.
  struct Label
  {
    const d2d::Font* mFont = nullptr;
    float mSize = 0.f;
    WDL_String mText;
    ComPtr<IDWriteTextLayout> mLayout;
  };
  mutable Label mLabels[64];
  mutable unsigned mNextLabel = 0;
  d2d::Matrix mMatrix = d2d::Matrix::Identity();
  d2d::Matrix mBase = d2d::Matrix::Identity();
  bool mClipped = false;
  bool mDrawing = false;
  bool mFrame = false;
  IRECT mClip;

  State()
  {
    if (SUCCEEDED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory5),
                                      reinterpret_cast<IUnknown**>(mWrite.GetAddressOf()))) &&
        SUCCEEDED(mWrite->CreateInMemoryFontFileLoader(&mLoader)))
      mWrite->RegisterFontFileLoader(mLoader.Get());
    InitDevice();
  }

  ~State()
  {
    if (mLoader)
      mWrite->UnregisterFontFileLoader(mLoader.Get());
  }

  void InitDevice()
  {
    mSolid.Reset();
    mDevice = d2d::Device::Acquire();
    if (mDevice && SUCCEEDED(mDevice->mDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &mDC)))
      mDC->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  }

  bool PrepareWindow(HWND hwnd)
  {
    RECT r {};
    if (!mDC || !GetClientRect(hwnd, &r) || !r.right || !r.bottom)
      return false;
    if (mWindow)
    {
      const auto size = mWindow->GetPixelSize();
      if (size.width == UINT(r.right) && size.height == UINT(r.bottom))
        return true;
      mDC->SetTarget(nullptr);
      mWindow.Reset();
      if (FAILED(mSwap->ResizeBuffers(0, r.right, r.bottom, DXGI_FORMAT_UNKNOWN, 0)))
        mSwap.Reset();
    }
    if (!mSwap)
    {
      DXGI_SWAP_CHAIN_DESC desc {};
      desc.BufferDesc.Width = r.right;
      desc.BufferDesc.Height = r.bottom;
      desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      desc.SampleDesc.Count = 1;
      desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      desc.BufferCount = 1;
      desc.OutputWindow = hwnd;
      desc.Windowed = TRUE;
      // Preserve unchanged pixels between IGraphics dirty region paints.
      desc.SwapEffect = DXGI_SWAP_EFFECT_SEQUENTIAL;
      if (FAILED(mDevice->mDXGI->CreateSwapChain(mDevice->mD3D.Get(), &desc, &mSwap)))
        return false;
      mDevice->mDXGI->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    }
    ComPtr<IDXGISurface> surface;
    auto props = d2d::Properties(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW);
    props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
    return SUCCEEDED(mSwap->GetBuffer(0, IID_PPV_ARGS(&surface)))
      && SUCCEEDED(mDC->CreateBitmapFromDxgiSurface(surface.Get(), &props, &mWindow));
  }

  void Unclip()
  {
    if (mClipped)
      mDC->PopAxisAlignedClip();
    mClipped = false;
  }

  void Target(ID2D1Bitmap1* pImage, float scale, float x = 0, float y = 0)
  {
    if (!mDC)
      return;
    Unclip();
    if (!pImage && mDrawing)
    {
      mDC->EndDraw();
      mDrawing = false;
    }
    mDC->SetTarget(pImage);
    if (pImage && !mDrawing)
    {
      mDC->BeginDraw();
      mDrawing = true;
    }
    mBase = d2d::Matrix::Translation(-x, -y) * d2d::Matrix::Scale(scale, scale);
    mDC->SetTransform(mBase);
  }

  // Direct2D exposes Porter-Duff modes on DrawImage. Record only non-default
  // draws and composite the resulting command list in target pixel coordinates.
  template <typename DrawFunc>
  void Draw(const IBlend* pBlend, DrawFunc draw)
  {
    if (!mDrawing)
      return;
    if (!pBlend || pBlend->mMethod == EBlend::SrcOver)
    {
      draw();
      return;
    }

    D2D1_COMPOSITE_MODE mode;
    switch (pBlend->mMethod)
    {
      case EBlend::SrcIn:   mode = D2D1_COMPOSITE_MODE_SOURCE_IN; break;
      case EBlend::SrcOut:  mode = D2D1_COMPOSITE_MODE_SOURCE_OUT; break;
      case EBlend::SrcAtop: mode = D2D1_COMPOSITE_MODE_SOURCE_ATOP; break;
      case EBlend::DstOver: mode = D2D1_COMPOSITE_MODE_DESTINATION_OVER; break;
      case EBlend::DstIn:   mode = D2D1_COMPOSITE_MODE_DESTINATION_IN; break;
      case EBlend::DstOut:  mode = D2D1_COMPOSITE_MODE_DESTINATION_OUT; break;
      case EBlend::DstAtop: mode = D2D1_COMPOSITE_MODE_DESTINATION_ATOP; break;
      case EBlend::Add:     mode = D2D1_COMPOSITE_MODE_PLUS; break;
      case EBlend::XOR:     mode = D2D1_COMPOSITE_MODE_XOR; break;
      default: return;
    }

    ComPtr<ID2D1CommandList> commands;
    ComPtr<ID2D1Image> target;
    if (FAILED(mDC->CreateCommandList(&commands)))
      return;
    mDC->GetTarget(&target);
    D2D1_MATRIX_3X2_F transform;
    mDC->GetTransform(&transform);
    const bool clipped = mClipped;
    Unclip();
    mDC->SetTarget(commands.Get());
    draw();
    mDC->SetTarget(target.Get());
    if (clipped)
    {
      mDC->SetTransform(mBase);
      mDC->PushAxisAlignedClip(d2d::Rect(mClip), D2D1_ANTIALIAS_MODE_ALIASED);
      mClipped = true;
    }
    mDC->SetTransform(d2d::Matrix::Identity());
    if (SUCCEEDED(commands->Close()))
      mDC->DrawImage(commands.Get(), nullptr, nullptr, D2D1_INTERPOLATION_MODE_LINEAR, mode);
    mDC->SetTransform(transform);
  }

  ComPtr<ID2D1Brush> Brush(const IPattern& pattern, const IBlend* pBlend);
  ComPtr<ID2D1PathGeometry> Geometry(EFillRule rule);
  ComPtr<IDWriteTextLayout> Layout(const IText& text, const char* str, IRECT& r, bool wrap) const;
  d2d::Font* FindFont(const char* id) const;
};

IGraphicsD2D::IGraphicsD2D(IGEditorDelegate& dlg, int w, int h, int fps, float scale)
: IGraphics(dlg, w, h, fps, scale), mState(std::make_unique<State>())
{}

IGraphicsD2D::~IGraphicsD2D() = default;

void* IGraphicsD2D::GetDrawContext()
{
  return mState->mDC.Get();
}

void IGraphicsD2D::OnViewInitialized(void*)
{
  mState->PrepareWindow(static_cast<HWND>(GetWindow()));
}

void IGraphicsD2D::OnViewDestroyed()
{
  mState->mFrame = false;
  mState->Target(nullptr, 1.f);
  mState->mWindow.Reset();
  mState->mSwap.Reset();
}

void IGraphicsD2D::BeginFrame()
{
  IGraphics::BeginFrame();
  mState->mFrame = mState->PrepareWindow(static_cast<HWND>(GetWindow()));
  if (mState->mFrame)
    UpdateLayer();
}

void IGraphicsD2D::EndFrame()
{
  auto& s = *mState;
  s.mFrame = false;
  if (!s.mDrawing)
    return;
  s.Unclip();
  s.mDrawing = false;
  if (FAILED(s.mDC->EndDraw()) || (s.mSwap && FAILED(s.mSwap->Present(0, 0))))
  {
    OnViewDestroyed();
    s.mDC.Reset();
    s.InitDevice();
    SetAllControlsDirty();
  }
}

void IGraphicsD2D::UpdateLayer()
{
  if (mLayers.empty())
    mState->Target(mState->mFrame ? mState->mWindow.Get() : nullptr, GetBackingPixelScale());
  else
  {
    auto* pLayer = mLayers.top();
    auto* pBitmap = static_cast<const d2d::Bitmap*>(pLayer->GetAPIBitmap());
    auto* pTarget = pBitmap->mDevice == mState->mDevice ? pBitmap->mImage.Get() : nullptr;
    mState->Target(pTarget, GetBackingPixelScale(), pLayer->Bounds().L, pLayer->Bounds().T);
    if (pTarget && pBitmap->mNeedsClear)
    {
      mState->mDC->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
      pBitmap->mNeedsClear = false;
    }
  }
}

void IGraphicsD2D::SetClipRegion(const IRECT& r)
{
  auto& s = *mState;
  if (!s.mDrawing)
    return;
  s.Unclip();
  s.mDC->SetTransform(s.mBase);
  s.mDC->PushAxisAlignedClip(d2d::Rect(r), D2D1_ANTIALIAS_MODE_ALIASED);
  s.mClipped = true;
  s.mClip = r;
  s.mDC->SetTransform(s.mMatrix * s.mBase);
}

void IGraphicsD2D::PathTransformSetMatrix(const IMatrix& matrix)
{
  mState->mMatrix = d2d::Convert(matrix);
  if (mState->mDC)
    mState->mDC->SetTransform(mState->mMatrix * mState->mBase);
}

void IGraphicsD2D::PathClear()
{
  mState->mPath.Resize(0, false);
}

void IGraphicsD2D::PathClose()
{
  mState->mPath.Add({d2d::Segment::Close});
}

void IGraphicsD2D::PathMoveTo(float x, float y)
{
  mState->mPath.Add({d2d::Segment::Move, mState->mMatrix.TransformPoint({x, y})});
}

void IGraphicsD2D::PathLineTo(float x, float y)
{
  mState->mPath.Add({d2d::Segment::Line, mState->mMatrix.TransformPoint({x, y})});
}

void IGraphicsD2D::PathCubicBezierTo(float c1x, float c1y, float c2x, float c2y, float x, float y)
{
  auto& m = mState->mMatrix;
  mState->mPath.Add({d2d::Segment::Cubic, m.TransformPoint({x, y}), m.TransformPoint({c1x, c1y}), m.TransformPoint({c2x, c2y})});
}

void IGraphicsD2D::PathQuadraticBezierTo(float cx, float cy, float x, float y)
{
  auto& m = mState->mMatrix;
  mState->mPath.Add({d2d::Segment::Quad, m.TransformPoint({x, y}), m.TransformPoint({cx, cy})});
}

void IGraphicsD2D::PathArc(float cx, float cy, float r, float a1, float a2, EWinding winding)
{
  float sweep = a2 - a1;
  const bool full = fabsf(sweep) >= 360.f;
  if (full)
    sweep = winding == EWinding::CW ? 360.f : -360.f;
  else if (winding == EWinding::CW && sweep < 0.f)
    sweep += 360.f;
  else if (winding == EWinding::CCW && sweep > 0.f)
    sweep -= 360.f;

  // Cubic segments support arbitrary affine transforms, including skew.
  const int count = std::max(1, int(ceilf(fabsf(sweep) / 90.f)));
  const float step = DegToRad(sweep / count);
  const float k = 4.f / 3.f * tanf(step / 4.f);
  float angle = DegToRad(a1);
  float x = r * sinf(angle), y = -r * cosf(angle);
  if (full || !mState->mPath.GetSize())
    PathMoveTo(cx + x, cy + y);
  else
    PathLineTo(cx + x, cy + y);
  for (int i = 0; i < count; ++i)
  {
    angle += step;
    const float u = r * sinf(angle), v = -r * cosf(angle);
    PathCubicBezierTo(cx + x - k*y, cy + y + k*x, cx + u + k*v, cy + v - k*u, cx + u, cy + v);
    x = u;
    y = v;
  }
  if (full)
    PathClose();
}

ComPtr<ID2D1PathGeometry> IGraphicsD2D::State::Geometry(EFillRule rule)
{
  ComPtr<ID2D1PathGeometry> path;
  ComPtr<ID2D1GeometrySink> sink;
  if (!mDrawing || !mPath.GetSize() || FAILED(mDevice->mFactory->CreatePathGeometry(&path)) || FAILED(path->Open(&sink)))
    return {};
  // NanoSVG uses Preserve for nested contours. Alternate fills their holes.
  sink->SetFillMode(rule == EFillRule::Winding ? D2D1_FILL_MODE_WINDING : D2D1_FILL_MODE_ALTERNATE);
  // Points were transformed as they were appended. Return them to the
  // current user space so Direct2D also transforms stroke widths and dashes.
  auto inverse = mMatrix;
  if (!inverse.Invert())
    return {};
  bool open = false;
  for (int i = 0; i < mPath.GetSize(); ++i)
  {
    auto seg = mPath.Get()[i];
    seg.mEnd = inverse.TransformPoint(seg.mEnd);
    seg.mC1 = inverse.TransformPoint(seg.mC1);
    seg.mC2 = inverse.TransformPoint(seg.mC2);
    if (seg.mType == d2d::Segment::Close)
    {
      if (open)
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
      open = false;
    }
    else if (!open || seg.mType == d2d::Segment::Move)
    {
      if (open)
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
      sink->BeginFigure(seg.mEnd, D2D1_FIGURE_BEGIN_FILLED);
      open = true;
    }
    else if (seg.mType == d2d::Segment::Cubic)
      sink->AddBezier({seg.mC1, seg.mC2, seg.mEnd});
    else if (seg.mType == d2d::Segment::Quad)
      sink->AddQuadraticBezier({seg.mC1, seg.mEnd});
    else
      sink->AddLine(seg.mEnd);
  }
  if (open)
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
  if (FAILED(sink->Close()))
    return {};
  return path;
}

ComPtr<ID2D1Brush> IGraphicsD2D::State::Brush(const IPattern& pattern, const IBlend* pBlend)
{
  ComPtr<ID2D1Brush> brush;
  if (!pattern.NStops() || !mDC)
    return {};
  if (pattern.mType == EPatternType::Solid || pattern.mType == EPatternType::Sweep || pattern.NStops() == 1)
  {
    const auto color = d2d::Color(pattern.GetStop(0).mColor);
    if (!mSolid)
      mDC->CreateSolidColorBrush(color, &mSolid);
    else
      mSolid->SetColor(color);
    brush = mSolid;
  }
  else
  {
    D2D1_GRADIENT_STOP stops[16];
    for (int i = 0; i < pattern.NStops(); ++i)
      stops[i] = {pattern.GetStop(i).mOffset, d2d::Color(pattern.GetStop(i).mColor)};
    auto extend = pattern.mExtend == EPatternExtend::Repeat ? D2D1_EXTEND_MODE_WRAP :
                  pattern.mExtend == EPatternExtend::Reflect ? D2D1_EXTEND_MODE_MIRROR : D2D1_EXTEND_MODE_CLAMP;
    ComPtr<ID2D1GradientStopCollection> collection;
    if (FAILED(mDC->CreateGradientStopCollection(stops, pattern.NStops(), D2D1_GAMMA_2_2, extend, &collection)))
      return {};
    if (pattern.mType == EPatternType::Linear)
    {
      ComPtr<ID2D1LinearGradientBrush> linear;
      mDC->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {0, 1}), collection.Get(), &linear);
      brush = linear;
    }
    else
    {
      ComPtr<ID2D1RadialGradientBrush> radial;
      mDC->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({0, 0}, {0, 0}, 1, 1), collection.Get(), &radial);
      brush = radial;
    }
    auto matrix = d2d::Convert(pattern.mTransform);
    if (brush && matrix.Invert())
      brush->SetTransform(matrix);
  }
  if (brush)
    brush->SetOpacity(BlendWeight(pBlend));
  return brush;
}

void IGraphicsD2D::PathFill(const IPattern& pattern, const IFillOptions& options, const IBlend* pBlend)
{
  auto& s = *mState;
  auto path = s.Geometry(options.mFillRule);
  auto brush = s.Brush(pattern, pBlend);
  if (path && brush)
  {
    s.Draw(pBlend, [&] { s.mDC->FillGeometry(path.Get(), brush.Get()); });
  }
  if (!options.mPreserve)
    PathClear();
}

void IGraphicsD2D::PathStroke(const IPattern& pattern, float thickness, const IStrokeOptions& options, const IBlend* pBlend)
{
  auto& s = *mState;
  auto path = s.Geometry(EFillRule::Winding);
  auto brush = s.Brush(pattern, pBlend);
  if (path && brush && thickness > 0)
  {
    auto cap = options.mCapOption == ELineCap::Round ? D2D1_CAP_STYLE_ROUND :
               options.mCapOption == ELineCap::Square ? D2D1_CAP_STYLE_SQUARE : D2D1_CAP_STYLE_FLAT;
    auto join = options.mJoinOption == ELineJoin::Round ? D2D1_LINE_JOIN_ROUND :
                options.mJoinOption == ELineJoin::Bevel ? D2D1_LINE_JOIN_BEVEL : D2D1_LINE_JOIN_MITER;
    auto& dash = options.mDash;
    float lengths[16];
    int count = dash.GetCount();
    if (count % 2)
      count *= 2;
    for (int i = 0; i < count; ++i)
      lengths[i] = dash.GetArray()[i % dash.GetCount()] / thickness;
    auto props = D2D1::StrokeStyleProperties(cap, cap, cap, join, options.mMiterLimit,
      count ? D2D1_DASH_STYLE_CUSTOM : D2D1_DASH_STYLE_SOLID, dash.GetOffset() / thickness);
    ComPtr<ID2D1StrokeStyle> style;
    // A null style selects Direct2D's flat caps, miter joins and miter limit of 10.
    if (count || cap != D2D1_CAP_STYLE_FLAT || join != D2D1_LINE_JOIN_MITER || options.mMiterLimit != 10.f)
      s.mDevice->mFactory->CreateStrokeStyle(props, count ? lengths : nullptr, count, &style);
    s.Draw(pBlend, [&] { s.mDC->DrawGeometry(path.Get(), brush.Get(), thickness, style.Get()); });
  }
  if (!options.mPreserve)
    PathClear();
}

d2d::Font* IGraphicsD2D::State::FindFont(const char* id) const
{
  for (int i = 0; i < mFonts.GetSize(); ++i)
    if (!strcmp(id, mFonts.Get(i)->mID.Get()))
      return mFonts.Get(i);
  return nullptr;
}

bool IGraphicsD2D::LoadAPIFont(const char* fontID, const PlatformFontPtr& font)
{
  auto& s = *mState;
  if (s.FindFont(fontID))
    return true;
  auto data = font->GetFontData();
  if (!s.mLoader || !data || !data->IsValid())
    return false;

  auto entry = std::make_unique<d2d::Font>();
  ComPtr<IDWriteFontFile> file;
  ComPtr<IDWriteFontFaceReference> face;
  ComPtr<IDWriteFontSetBuilder> builder;
  ComPtr<IDWriteFontSet> set;
  ComPtr<IDWriteFontFamily> family;
  ComPtr<IDWriteLocalizedStrings> names;
  ComPtr<IDWriteFont> match;
  UINT32 length = 0;
  if (FAILED(s.mLoader->CreateInMemoryFontFileReference(s.mWrite.Get(), data->Get(), data->GetSize(), nullptr, &file))
      || FAILED(s.mWrite->CreateFontFaceReference(file.Get(), data->GetFaceIdx(), DWRITE_FONT_SIMULATIONS_NONE, &face))
      || FAILED(s.mWrite->CreateFontSetBuilder(&builder))
      || FAILED(builder->AddFontFaceReference(face.Get()))
      || FAILED(builder->CreateFontSet(&set))
      || FAILED(s.mWrite->CreateFontCollectionFromFontSet(set.Get(), &entry->mCollection))
      || FAILED(entry->mCollection->GetFontFamily(0, &family))
      || FAILED(family->GetFont(0, &match))
      || FAILED(family->GetFamilyNames(&names))
      || FAILED(names->GetStringLength(0, &length))
      || FAILED(names->GetString(0, entry->mFamily.Resize(length + 1), length + 1)))
    return false;

  entry->mWeight = match->GetWeight();
  entry->mStyle = match->GetStyle();
  entry->mStretch = match->GetStretch();
  entry->mRatio = float(data->GetHeightEMRatio());
  entry->mID.Set(fontID);
  s.mFonts.Add(entry.release());
  return true;
}

ComPtr<IDWriteTextLayout> IGraphicsD2D::State::Layout(const IText& text, const char* str, IRECT& r, bool wrap) const
{
  auto* pFont = FindFont(text.mFont);
  ComPtr<IDWriteTextFormat> format;
  ComPtr<IDWriteTextLayout> layout;
  if (!pFont)
    return {};

  const bool cache = !wrap && strlen(str) <= 128;
  if (cache)
  {
    for (const auto& label : mLabels)
    {
      if (label.mFont == pFont && label.mSize == text.mSize && !strcmp(label.mText.Get(), str))
      {
        layout = label.mLayout;
        break;
      }
    }
  }

  if (!layout)
  {
    UTF8AsUTF16 wide(str);
    if (FAILED(mWrite->CreateTextFormat(pFont->mFamily.Get(), pFont->mCollection.Get(), pFont->mWeight,
        pFont->mStyle, pFont->mStretch, text.mSize * pFont->mRatio, L"", &format)))
      return {};
    format->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (wrap)
      format->SetTextAlignment(text.mAlign == EAlign::Center ? DWRITE_TEXT_ALIGNMENT_CENTER :
        text.mAlign == EAlign::Far ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    if (FAILED(mWrite->CreateTextLayout(wide.Get(), UINT32(wcslen(wide.Get())), format.Get(),
                                        wrap ? r.W() : 1.e6f, 1.e6f, &layout)))
      return {};
    if (cache)
    {
      auto& label = mLabels[mNextLabel++ % std::size(mLabels)];
      label.mFont = pFont;
      label.mSize = text.mSize;
      label.mText.Set(str);
      label.mLayout = layout;
    }
  }
  DWRITE_TEXT_METRICS metrics {};
  layout->GetMetrics(&metrics);
  const float w = wrap ? r.W() : metrics.widthIncludingTrailingWhitespace;
  const float h = wrap ? metrics.height : text.mSize;
  const float x = text.mAlign == EAlign::Near ? r.L : text.mAlign == EAlign::Center ? r.MW() - w / 2 : r.R - w;
  const float y = text.mVAlign == EVAlign::Top ? r.T : text.mVAlign == EVAlign::Middle ? r.MH() - h / 2 : r.B - h;
  r = IRECT(x, y, x + w, y + h);
  return layout;
}

float IGraphicsD2D::DoMeasureText(const IText& text, const char* str, IRECT& bounds) const
{
  const auto original = bounds;
  if (!mState->Layout(text, str, bounds, false))
    return 0.f;
  DoMeasureTextRotation(text, original, bounds);
  return bounds.W();
}

void IGraphicsD2D::DoDrawText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend)
{
  IRECT r = bounds;
  auto layout = mState->Layout(text, str, r, false);
  auto brush = mState->Brush(text.mFGColor, pBlend);
  if (layout && brush && mState->mDrawing)
  {
    PathTransformSave();
    DoTextRotation(text, bounds, r);
    mState->Draw(pBlend, [&] { mState->mDC->DrawTextLayout({r.L, r.T}, layout.Get(), brush.Get()); });
    PathTransformRestore();
  }
}

void IGraphicsD2D::DrawMultiLineText(const IText& text, const char* str, const IRECT& bounds, const IBlend* pBlend)
{
  IRECT r = bounds;
  auto layout = mState->Layout(text, str, r, true);
  auto brush = mState->Brush(text.mFGColor, pBlend);
  if (layout && brush && mState->mDrawing)
    mState->Draw(pBlend, [&] { mState->mDC->DrawTextLayout({r.L, r.T}, layout.Get(), brush.Get()); });
}


bool IGraphicsD2D::BitmapExtSupported(const char* ext)
{
  return !_stricmp(ext, "png") || !_stricmp(ext, "jpg") || !_stricmp(ext, "jpeg") || !_stricmp(ext, "bmp");
}

APIBitmap* IGraphicsD2D::LoadAPIBitmap(const char* name, int scale, EResourceLocation location, const char* ext)
{
  if (location == EResourceLocation::kWinBinary)
  {
    int size = 0;
    auto* pData = LoadWinResource(name, ext, size, GetWinModuleHandle());
    return pData ? LoadAPIBitmap(name, pData, size, scale) : nullptr;
  }
  return LoadAPIBitmap(name, nullptr, 0, scale);
}

APIBitmap* IGraphicsD2D::LoadAPIBitmap(const char* name, const void* pData, int size, int scale)
{
  struct Apartment
  {
    HRESULT mResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() { if (SUCCEEDED(mResult)) CoUninitialize(); }
  } apartment;

  ComPtr<IWICImagingFactory> factory;
  ComPtr<IWICStream> stream;
  ComPtr<IWICBitmapDecoder> decoder;
  ComPtr<IWICBitmapFrameDecode> frame;
  ComPtr<IWICFormatConverter> converter;
  ComPtr<ID2D1Bitmap1> bitmap;
  if (!mState->mDC || FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
    return nullptr;
  if (pData)
  {
    if (size <= 0 || FAILED(factory->CreateStream(&stream))
        || FAILED(stream->InitializeFromMemory(static_cast<BYTE*>(const_cast<void*>(pData)), size))
        || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)))
      return nullptr;
  }
  else if (FAILED(factory->CreateDecoderFromFilename(UTF8AsUTF16(name).Get(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)))
    return nullptr;

  auto props = d2d::Properties(D2D1_BITMAP_OPTIONS_NONE);
  if (FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateFormatConverter(&converter))
      || FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone,
                                      nullptr, 0, WICBitmapPaletteTypeCustom))
      || FAILED(mState->mDC->CreateBitmapFromWicBitmap(converter.Get(), &props, &bitmap)))
    return nullptr;
  return new d2d::Bitmap(bitmap.Get(), float(scale), 1.f, mState->mDevice);
}

APIBitmap* IGraphicsD2D::CreateAPIBitmap(int width, int height, float scale, double drawScale, bool)
{
  ComPtr<ID2D1Bitmap1> image;
  auto props = d2d::Properties(D2D1_BITMAP_OPTIONS_TARGET);
  if (mState->mDC && width > 0 && height > 0)
    mState->mDC->CreateBitmap(D2D1::SizeU(width, height), nullptr, 0, &props, &image);
  auto* pBitmap = new d2d::Bitmap(image.Get(), scale, float(drawScale), mState->mDevice);
  pBitmap->mNeedsClear = true;
  return pBitmap;
}

void IGraphicsD2D::DrawBitmap(const IBitmap& bitmap, const IRECT& dest, int srcX, int srcY, const IBlend* pBlend)
{
  auto* pBitmap = static_cast<d2d::Bitmap*>(bitmap.GetAPIBitmap());
  if (!mState->mDrawing || !pBitmap || !pBitmap->mImage || pBitmap->mDevice != mState->mDevice)
    return;
  const float scale = bitmap.GetScale() * bitmap.GetDrawScale();
  const auto src = D2D1::RectF(srcX * scale, srcY * scale, (srcX + dest.W()) * scale, (srcY + dest.H()) * scale);
  mState->Draw(pBlend, [&] {
    mState->mDC->DrawBitmap(pBitmap->mImage.Get(), d2d::Rect(dest), BlendWeight(pBlend),
                            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, src);
  });
}

static bool ReadD2DPixels(ID2D1DeviceContext* pDC, ID2D1Bitmap1* pImage, D2D1_RECT_U region, RawBitmapData& data)
{
  const auto size = D2D1::SizeU(region.right - region.left, region.bottom - region.top);
  auto props = d2d::Properties(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW);
  if (pImage)
    props.pixelFormat = pImage->GetPixelFormat();
  ComPtr<ID2D1Bitmap1> staging;
  D2D1_MAPPED_RECT mapped {};
  data.Resize(0);
  if (!pDC || !pImage || !size.width || !size.height || size.width > INT_MAX / 4 / size.height
      || FAILED(pDC->CreateBitmap(size, nullptr, 0, &props, &staging))
      || FAILED(staging->CopyFromBitmap(nullptr, pImage, &region))
      || FAILED(staging->Map(D2D1_MAP_OPTIONS_READ, &mapped)))
    return false;
  auto* pOut = data.Resize(size.width * size.height * 4);
  if (pOut)
  {
    for (UINT y = 0; y < size.height; ++y)
    {
      auto* pRow = mapped.bits + y * mapped.pitch;
      for (UINT x = 0; x < size.width; ++x, pRow += 4, pOut += 4)
      {
        pOut[0] = pRow[2];
        pOut[1] = pRow[1];
        pOut[2] = pRow[0];
        pOut[3] = pRow[3];
      }
    }
  }
  staging->Unmap();
  return data.GetSize() != 0;
}

void IGraphicsD2D::GetLayerBitmapData(const ILayerPtr& layer, RawBitmapData& data)
{
  auto* pBitmap = static_cast<const d2d::Bitmap*>(layer->GetAPIBitmap());
  ReadD2DPixels(mState->mDC.Get(), pBitmap->mImage.Get(), {0, 0, UINT(pBitmap->GetWidth()), UINT(pBitmap->GetHeight())}, data);
}

IColor IGraphicsD2D::GetPoint(int x, int y)
{
  if (mState->mDrawing)
    mState->mDC->Flush();
  auto* pImage = mLayers.empty() ? mState->mWindow.Get() :
    static_cast<const d2d::Bitmap*>(mLayers.top()->GetAPIBitmap())->mImage.Get();
  RawBitmapData data;
  if (x < 0 || y < 0 || !pImage || UINT(x) >= pImage->GetPixelSize().width || UINT(y) >= pImage->GetPixelSize().height
      || !ReadD2DPixels(mState->mDC.Get(), pImage, {UINT(x), UINT(y), UINT(x+1), UINT(y+1)}, data))
    return COLOR_TRANSPARENT;
  auto* p = data.Get();
  int a = pImage->GetPixelFormat().alphaMode == D2D1_ALPHA_MODE_IGNORE ? 255 : p[3];
  return a ? IColor(a, p[0]*255/a, p[1]*255/a, p[2]*255/a) : COLOR_TRANSPARENT;
}

void IGraphicsD2D::DrawFastDropShadow(const IRECT& innerBounds, const IRECT& outerBounds, float xyDrop,
                                       float roundness, float blur, IBlend* pBlend)
{
  auto& s = *mState;
  if (!s.mDrawing || outerBounds.Empty())
    return;

  ComPtr<ID2D1Effect> effect;
  if (FAILED(s.mDC->CreateEffect(CLSID_D2D1GaussianBlur, &effect)))
    return;

  PathTransformSave();
  const auto matrix = s.mMatrix;
  const auto clip = s.mClip;
  const bool clipped = s.mClipped;
  const float scale = GetBackingPixelScale();
  const auto bounds = outerBounds.GetPixelAligned(scale);
  StartLayer(nullptr, bounds);
  FillRoundRect(COLOR_BLACK_DROP_SHADOW, innerBounds.GetTranslated(xyDrop, xyDrop), roundness, pBlend);
  auto layer = EndLayer();
  PathTransformRestore();
  if (clipped)
    SetClipRegion(clip);
  else
    s.Unclip();

  auto* pBitmap = static_cast<const d2d::Bitmap*>(layer->GetAPIBitmap());
  if (!pBitmap->mImage)
    return;
  effect->SetInput(0, pBitmap->mImage.Get());
  effect->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, std::max(0.f, blur * scale / 3.f));
  s.mDC->PushAxisAlignedClip(d2d::Rect(bounds), D2D1_ANTIALIAS_MODE_ALIASED);
  s.mDC->SetTransform(d2d::Matrix::Scale(1.f / scale, 1.f / scale)
                      * d2d::Matrix::Translation(bounds.L, bounds.T) * matrix * s.mBase);
  s.mDC->DrawImage(effect.Get());
  s.mDC->SetTransform(matrix * s.mBase);
  s.mDC->PopAxisAlignedClip();
}

void IGraphicsD2D::ApplyShadowMask(ILayerPtr& layer, RawBitmapData& mask, const IShadow& shadow)
{
  auto& s = *mState;
  auto* pBitmap = static_cast<const d2d::Bitmap*>(layer->GetAPIBitmap());
  if (!s.mDC || !pBitmap->mImage || pBitmap->mDevice != s.mDevice)
    return;
  const auto size = pBitmap->mImage->GetPixelSize();
  const float scale = pBitmap->GetScale() * pBitmap->GetDrawScale();
  ComPtr<ID2D1Bitmap1> alpha, foreground;
  auto props = d2d::Properties(D2D1_BITMAP_OPTIONS_NONE);
  if (FAILED(s.mDC->CreateBitmap(size, mask.Get(), size.width * 4, &props, &alpha)))
    return;
  if (shadow.mDrawForeground &&
      (FAILED(s.mDC->CreateBitmap(size, nullptr, 0, &props, &foreground))
       || FAILED(foreground->CopyFromBitmap(nullptr, pBitmap->mImage.Get(), nullptr))))
    return;

  const bool clipped = s.mClipped;
  const auto matrix = s.mMatrix;
  const auto& bounds = layer->Bounds();
  s.Target(pBitmap->mImage.Get(), scale, bounds.L, bounds.T);
  s.mMatrix = d2d::Matrix::Identity();
  s.mDC->Clear(D2D1::ColorF(0.f, 0.f, 0.f, 0.f));
  IBlend blend(EBlend::Default, shadow.mOpacity);
  auto brush = s.Brush(shadow.mPattern, &blend);
  if (brush)
    s.mDC->FillRectangle(d2d::Rect(bounds), brush.Get());
  s.mDC->SetTransform(d2d::Matrix::Identity());
  auto offset = D2D1::Point2F(shadow.mXOffset * scale, shadow.mYOffset * scale);
  s.mDC->DrawImage(alpha.Get(), &offset, nullptr, D2D1_INTERPOLATION_MODE_LINEAR, D2D1_COMPOSITE_MODE_DESTINATION_IN);
  if (foreground)
    s.mDC->DrawImage(foreground.Get());
  UpdateLayer();
  s.mMatrix = matrix;
  if (clipped)
    SetClipRegion(s.mClip);
  else
    s.mDC->SetTransform(matrix * s.mBase);
}

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
