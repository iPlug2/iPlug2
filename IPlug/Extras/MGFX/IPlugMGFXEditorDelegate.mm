/*
 ==============================================================================
 
 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.
 
 See LICENSE.txt for  more info.
 
 ==============================================================================
*/

#include <TargetConditionals.h>

#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#define PLATFORM_VIEW UIView
#else
#import <Cocoa/Cocoa.h>
#define PLATFORM_VIEW NSView
#endif

#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <mgfx/mgfx.h>
#include <mgfx/mgfx_canvas.h>
#include <mgfx/mgfx_controls.h>
#include <mgfx/mgfx_widget_context.h>

#include "IPlugMGFXEditorDelegate.h"
#include "config.h"

#if !__has_feature(objc_arc)
#error This file must be compiled with Arc. Use -fobjc-arc flag
#endif

// Objective-C classes share one namespace per process, so make the name unique to this plug-in
#define MGFX_CONCAT_IMPL(a, b) a##b
#define MGFX_CONCAT(a, b) MGFX_CONCAT_IMPL(a, b)
#define MGFX_CONTAINER_VIEW MGFX_CONCAT(MGFXContainerView_, PLUG_CLASS_NAME)

// AUv3 hosts don't let plug-ins resize themselves, and the standalone app's window has its own resize corner
#if TARGET_OS_IPHONE || defined AUv3_API || (defined APP_API && PLUG_HOST_RESIZE)
#define MGFX_CORNER_RESIZER 0
#else
#define MGFX_CORNER_RESIZER 1
#endif

/** Parent for the view that SDL creates. Reports when its size in pixels may have changed */
@interface MGFX_CONTAINER_VIEW : PLATFORM_VIEW
@property (nonatomic, copy) void (^onBackingChanged)(void);
@end

@implementation MGFX_CONTAINER_VIEW
#if TARGET_OS_IPHONE
- (void) didMoveToWindow
{
  [super didMoveToWindow];
  if (self.onBackingChanged) self.onBackingChanged();
}

- (void) layoutSubviews
{
  [super layoutSubviews];
  if (self.onBackingChanged) self.onBackingChanged();
}
#else
- (void) viewDidMoveToWindow
{
  [super viewDidMoveToWindow];
  if (self.onBackingChanged) self.onBackingChanged();
}

- (void) setFrameSize:(NSSize) newSize
{
  [super setFrameSize:newSize];
  if (self.onBackingChanged) self.onBackingChanged();
}

- (void) viewDidChangeBackingProperties
{
  [super viewDidChangeBackingProperties];
  if (self.onBackingChanged) self.onBackingChanged();
}
#endif
@end

// SDL is linked into MGFX, but the xcframework doesn't include its headers
extern "C" bool SDL_SetHint(const char* name, const char* value);

using namespace iplug;

namespace
{
/** Exposes an IParam to MGFX widgets */
class ParamAdapter final : public mgfx::IParameter
{
public:
  ParamAdapter(IEditorDelegate& delegate, mgfx::WidgetContext& widgets, int idx)
  : mDelegate(&delegate), mWidgets(widgets), mParam(*delegate.GetParam(idx)), mIdx(idx)
  {}

  /** Stop talking to the delegate, which may be about to be deleted
   *  @param notifyHost Finish any gesture first */
  void Detach(bool notifyHost)
  {
    if (notifyHost) endEdit();
    mDelegate = nullptr;
  }

  int index() const override { return mIdx; }
  std::string_view name() const override { return mParam.GetName(); }
  std::string_view label() const override { return mParam.GetLabel(); }
  double normalizedValue() const override { return mParam.GetNormalized(); }
  double normalizedDefault() const override { return mParam.GetDefault(true); }
  double displayValue() const override { return mParam.Value(); }
  void setDisplayValue(double value) override { setNormalizedValue(mParam.ToNormalized(value)); }
  double minValue() const override { return mParam.GetMin(); }
  double maxValue() const override { return mParam.GetMax(); }
  double defaultValue() const override { return mParam.GetDefault(); }
  double toNormalized(double value) const override { return mParam.ToNormalized(value); }
  double fromNormalized(double value) const override { return mParam.FromNormalized(value); }
  std::string displayString() const override { return displayString(mParam.GetNormalized()); }

  std::string displayString(double value) const override
  {
    WDL_String str;
    mParam.GetDisplay(value, true, str);
    if (mParam.GetLabel()[0]) str.AppendFormatted(64, " %s", mParam.GetLabel());
    return str.Get();
  }

  int numSteps() const override
  {
    const auto type = mParam.Type();
    const bool stepped = type == IParam::kTypeBool || type == IParam::kTypeInt || type == IParam::kTypeEnum;
    return stepped ? static_cast<int>(mParam.GetRange()) + 1 : 0;
  }

  bool isEnum() const override { return mParam.Type() == IParam::kTypeEnum; }

  std::vector<std::string> enumStrings() const override
  {
    std::vector<std::string> strs;
    for (int i = 0; i < mParam.NDisplayTexts(); i++)
      strs.emplace_back(mParam.GetDisplayText(i));
    return strs;
  }

  void setNormalizedValue(double value) override
  {
    if (!mDelegate) return;

    // Wheel and key edits arrive without a gesture, but hosts need one in order to record automation
    const bool needsGesture = !mInGesture;
    if (needsGesture) beginEdit();
    mDelegate->SendParameterValueFromUI(mIdx, value);
    mWidgets.setParameter(mIdx, value);
    if (needsGesture) endEdit();
  }

  void beginEdit() override
  {
    if (!mDelegate || mInGesture) return;
    mInGesture = true;
    mDelegate->BeginInformHostOfParamChangeFromUI(mIdx);
  }

  void endEdit() override
  {
    if (!mDelegate || !mInGesture) return;
    mInGesture = false;
    mDelegate->EndInformHostOfParamChangeFromUI(mIdx);
  }

private:
  IEditorDelegate* mDelegate;
  mgfx::WidgetContext& mWidgets;
  const IParam& mParam;
  const int mIdx;
  bool mInGesture = false;
};

mgfx::Modifiers CurrentModifiers()
{
  mgfx::Modifiers mods; // MGFX mouse events don't include modifiers
#if !TARGET_OS_IPHONE
  const NSEventModifierFlags flags = [NSEvent modifierFlags];
  mods.shift = flags & NSEventModifierFlagShift;
  mods.ctrl = flags & NSEventModifierFlagControl;
  mods.alt = flags & NSEventModifierFlagOption;
  mods.gui = flags & NSEventModifierFlagCommand;
#endif
  return mods;
}

#if MGFX_CORNER_RESIZER
/** A handle in the corner of the window, outside of the design's coordinates if the window has a different shape */
class CornerResizer final : public mgfx::Widget
{
public:
  static constexpr float kSize = 20.f;
  using ResizeFunc = std::function<void(float w, float h)>;

  CornerResizer(const mgfx::Rect& bounds, NSView* pView, ResizeFunc func)
  : Widget(bounds), mView(pView), mFunc(std::move(func))
  {}

  bool isFocusable() const override { return false; }
  void onMouseEnter() override { setCursor(mgfx::CursorType::ResizeNWSE); setDirty(); }
  void onMouseLeave() override { setCursor(mgfx::CursorType::Arrow); setDirty(); }

  bool onMouseDown(float, float, mgfx::MouseButton button, mgfx::Modifiers) override
  {
    if (button != mgfx::MouseButton::Left) return false;
    mStartSize = mView.bounds.size;
    mStartMouse = [NSEvent mouseLocation];
    return true;
  }

  bool onMouseUp(float, float, mgfx::MouseButton, mgfx::Modifiers) override { return true; }

  void onMouseDrag(float, float, float, float, mgfx::Modifiers) override
  {
    // In screen coordinates, because the view moves and changes scale during the drag
    const NSPoint mouse = [NSEvent mouseLocation];
    mFunc(mStartSize.width + mouse.x - mStartMouse.x, mStartSize.height - (mouse.y - mStartMouse.y));
  }

  void draw(mgfx::Canvas2D& canvas) override
  {
    const auto& r = bounds();
    canvas.setLineWidth(1.5f);
    canvas.setStrokeStyle(isMouseOver() ? 0xD0FFFFFFu : 0x70FFFFFFu);
    canvas.beginPath();
    for (float d : {5.f, 9.f, 13.f})
    {
      canvas.moveTo(r.right - 4.f - d, r.bottom - 4.f);
      canvas.lineTo(r.right - 4.f, r.bottom - 4.f - d);
    }
    canvas.stroke();
  }

private:
  __weak NSView* mView;
  ResizeFunc mFunc;
  NSSize mStartSize = NSZeroSize;
  NSPoint mStartMouse = NSZeroPoint;
};
#endif

mgfx::WidgetKey ToWidgetKey(int32_t sdlKeycode)
{
  switch (sdlKeycode) // SDL_Keycode values. The xcframework doesn't include the SDL headers
  {
    case 0x09: return mgfx::WidgetKey::Tab;
    case 0x4000004A: return mgfx::WidgetKey::Home;
    case 0x4000004F: return mgfx::WidgetKey::Right;
    case 0x40000050: return mgfx::WidgetKey::Left;
    case 0x40000051: return mgfx::WidgetKey::Down;
    case 0x40000052: return mgfx::WidgetKey::Up;
    default: return mgfx::WidgetKey::Unknown;
  }
}
} // namespace

struct MGFXEditorDelegate::Impl
{
  // Destroyed in reverse order: widgets and parameters go before the context that owns the window
  MGFX_CONTAINER_VIEW* mView = nil;
  NSTimer* mTimer = nil;
  std::unique_ptr<mgfx::Context> mContext;
  mgfx::Window* mWindow = nullptr;
  std::unique_ptr<mgfx::WidgetContext> mWidgets;
  std::vector<std::unique_ptr<ParamAdapter>> mParams;
  std::unique_ptr<MGFXEditorUI> mUI;
  MGFXEditorDelegate* mDelegate = nullptr;
  mgfx::Widget* mResizer = nullptr;
  std::optional<std::pair<int, int>> mRequestedSize;
  CFTimeInterval mLastFrameTime = 0.;
  float mDesignWidth = 0.f;
  float mDesignHeight = 0.f;
  bool mInFrame = false;
  bool mDetached = false;

  ~Impl() { Detach(false); }

  void Detach(bool notifyHost)
  {
    if (mDetached) return;
    mDetached = true;
    mDelegate = nullptr;

    [mTimer invalidate];
    mTimer = nil;

    for (auto& param : mParams)
      param->Detach(notifyHost);

    if (mWindow && mWindow->cursor() == mgfx::CursorType::Hidden) // closed during a drag
      mWindow->setCursor(mgfx::CursorType::Arrow);

    mView.onBackingChanged = nil;
    [mView removeFromSuperview];
  }

  void UpdateBackingSize()
  {
    if (mDetached || !mView.window) return;

#if TARGET_OS_IPHONE
    const CGFloat scale = mView.window.traitCollection.displayScale;
#else
    const CGFloat scale = mView.window.backingScaleFactor;
#endif
    const CGSize size = mView.bounds.size;

    // SDL's view doesn't follow its parent, and setSizePixels() leaves the size of embedded views to us
    for (PLATFORM_VIEW* pSubview in mView.subviews)
      pSubview.frame = mView.bounds;

    mWindow->setSizePixels(static_cast<int>(std::lround(size.width)), static_cast<int>(std::lround(size.height)),
                           static_cast<int>(std::lround(size.width * scale)), static_cast<int>(std::lround(size.height * scale)));

    if (mResizer)
    {
      const auto fit = Fit(mWindow->width(), mWindow->height());
      const float right = (mWindow->width() - fit.x) / fit.scale;
      const float bottom = (mWindow->height() - fit.y) / fit.scale;
      const float s = mResizer->bounds().width();
      mResizer->setBounds(mgfx::Rect::xywh(right - s, bottom - s, s, s));
    }

    mWindow->invalidate();
  }

  MGFXEditorFit Fit(int w, int h) const
  {
    return {static_cast<float>(w), static_cast<float>(h), mDesignWidth, mDesignHeight};
  }

  /** Done once per frame, however many mouse events there were. This can run host code that closes the editor */
  void ApplyRequestedSize()
  {
    if (mDetached || !mRequestedSize) return;

    const auto [w, h] = *mRequestedSize;
    mRequestedSize.reset();

    const CGSize size = mView.bounds.size;
    if (std::lround(size.width) == w && std::lround(size.height) == h) return;

#if !TARGET_OS_IPHONE
    [mView setFrameSize:NSMakeSize(w, h)]; // AUv2 hosts follow the view's size
#endif
    mDelegate->EditorResizeFromUI(w, h, true);

    if (!mDetached)
      mDelegate->SetEditorSize(w, h);
  }

  /** The caller must hold a reference, since polling events can run host code that closes the editor */
  void Frame()
  {
    if (mInFrame || mDetached || !mView.window) return;
    mInFrame = true;

    // Polling dequeues the app's events, so leave them alone while a menu or modal loop is tracking
    if ([[[NSRunLoop currentRunLoop] currentMode] isEqualToString:NSDefaultRunLoopMode])
      mContext->pollEvents();

    ApplyRequestedSize();

    if (!mDetached && (mUI || mWindow->isDirty() || mWidgets->hasDirtyAreas()))
    {
      if (mUI)
      {
        const CFTimeInterval now = CACurrentMediaTime();
        mUI->OnFrame(mLastFrameTime > 0. ? now - mLastFrameTime : 0.);
        mLastFrameTime = now;
      }

      mWindow->clearDirty();
      mContext->runFrame();
    }

    mInFrame = false;
  }

  void Draw(SkCanvas* pCanvas)
  {
    mgfx::Canvas2D canvas(pCanvas);
    canvas.clearRect(0.f, 0.f, static_cast<float>(mWindow->pixelWidth()), static_cast<float>(mWindow->pixelHeight()));
    canvas.save();
    const auto fit = Fit(mWindow->pixelWidth(), mWindow->pixelHeight());
    canvas.translate(fit.x, fit.y);
    canvas.scale(fit.scale, fit.scale);
    mWidgets->drawAll(canvas);
    canvas.restore();
  }

  void OnEvent(const mgfx::Event& event)
  {
    if (mDetached) return;

    using Type = mgfx::Event::Type;
    const auto fit = Fit(mWindow->width(), mWindow->height());
    auto toX = [&fit](float x) { return (x - fit.x) / fit.scale; };
    auto toY = [&fit](float y) { return (y - fit.y) / fit.scale; };
    const auto mods = CurrentModifiers();

    switch (event.type)
    {
      case Type::MouseMotion:
        mWidgets->dispatchMouseMove(toX(event.motion.x), toY(event.motion.y), mods);
        break;
      case Type::MouseButtonDown:
      {
        const float x = toX(event.button.x);
        const float y = toY(event.button.y);
        const auto button = static_cast<mgfx::MouseButton>(1u << (event.button.button - 1));
        mWidgets->dispatchMouseDown(x, y, button, mods);

        // MGFX knobs don't implement double click to reset
        if (button == mgfx::MouseButton::Left && event.button.clicks == 2)
        {
          auto* pWidget = dynamic_cast<mgfx::ParameterWidget*>(mWidgets->widgetAtPoint(x, y));
          for (int i = 0; pWidget && i < pWidget->numValues(); i++)
          {
            if (auto* pParam = pWidget->parameter(i))
              pWidget->setValue(pParam->normalizedDefault(), i);
          }
        }
        break;
      }
      case Type::MouseButtonUp:
        mWidgets->dispatchMouseUp(toX(event.button.x), toY(event.button.y),
                                  static_cast<mgfx::MouseButton>(1u << (event.button.button - 1)), mods);
        break;
      case Type::MouseWheel:
        mWidgets->dispatchMouseWheel(toX(event.wheel.mouseX), toY(event.wheel.mouseY), event.wheel.x, event.wheel.y, mods);
        break;
      case Type::KeyDown:
        mWidgets->dispatchKeyDown(ToWidgetKey(event.key.keycode), mods);
        break;
      case Type::KeyUp:
        mWidgets->dispatchKeyUp(ToWidgetKey(event.key.keycode), mods);
        break;
      default:
        break;
    }
  }
};

MGFXEditorDelegate::MGFXEditorDelegate(int nParams)
: IEditorDelegate(nParams)
{}

MGFXEditorDelegate::~MGFXEditorDelegate()
{
  // The classes that implement the calls to the host have already been destroyed
  if (auto impl = std::move(mImpl))
    impl->Detach(false);
}

void* MGFXEditorDelegate::OpenWindow(void* pParent)
{
  if (auto impl = std::move(mImpl))
    impl->Detach(true);

  constexpr int w = PLUG_WIDTH;
  constexpr int h = PLUG_HEIGHT;

  PLATFORM_VIEW* pParentView = (__bridge PLATFORM_VIEW*) pParent;
#if !TARGET_OS_IPHONE
  const CGRect frame = CGRectMake(0, 0, GetEditorWidth(), GetEditorHeight());
#else
  CGRect frame = CGRectMake(0, 0, w, h);
  // The design size may not fit the screen
  const CGSize available = pParentView.bounds.size;
  if (available.width > 0 && available.height > 0)
  {
#if PLUG_HOST_RESIZE
    frame.size = available; // the design is fitted when drawing
#else
    const CGFloat scale = std::min<CGFloat>(1., std::min(available.width / w, available.height / h));
    frame.size = CGSizeMake(std::floor(w * scale), std::floor(h * scale));
    frame.origin = CGPointMake((available.width - frame.size.width) / 2., (available.height - frame.size.height) / 2.);
#endif
  }
#endif

  auto impl = std::make_shared<Impl>();
  impl->mDelegate = this;
  impl->mDesignWidth = static_cast<float>(w);
  impl->mDesignHeight = static_cast<float>(h);
  impl->mView = [[MGFX_CONTAINER_VIEW alloc] initWithFrame:frame];

#if TARGET_OS_IPHONE
  impl->mView.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin |
                                 UIViewAutoresizingFlexibleTopMargin | UIViewAutoresizingFlexibleBottomMargin;
#endif

  // Otherwise the first click on a window that isn't active, as plug-in windows often aren't, only activates it
  SDL_SetHint("SDL_MOUSE_FOCUS_CLICKTHROUGH", "1");

  mgfx::Config config;
  config.title = PLUG_NAME;
  config.width = static_cast<int>(frame.size.width);
  config.height = static_cast<int>(frame.size.height);
  config.nativeView = (__bridge void*) impl->mView;

  impl->mContext = mgfx::Context::Create(config);

  if (!impl->mContext || !impl->mContext->isValid() || impl->mContext->windowCount() == 0)
    return nullptr;

  impl->mWindow = impl->mContext->windows()[0];
  impl->mWidgets = std::make_unique<mgfx::WidgetContext>(impl->mWindow);

  for (int i = 0; i < NParams(); i++)
    impl->mParams.push_back(std::make_unique<ParamAdapter>(*this, *impl->mWidgets, i));

  // The callbacks are owned by the window, which is owned by Impl, so a raw pointer is safe
  Impl* pImpl = impl.get();
  impl->mWidgets->setParameterProvider([pImpl](int idx) -> mgfx::IParameter* {
    return idx >= 0 && idx < static_cast<int>(pImpl->mParams.size()) ? pImpl->mParams[idx].get() : nullptr;
  });
  impl->mWidgets->root()->setBounds(mgfx::Rect::xywh(0.f, 0.f, impl->mDesignWidth, impl->mDesignHeight));
  if (mLayoutFunc)
    impl->mUI = mLayoutFunc(*impl->mWidgets, impl->mDesignWidth, impl->mDesignHeight);

#if MGFX_CORNER_RESIZER
  if (mCornerResizer)
  {
    constexpr float s = CornerResizer::kSize;
    impl->mResizer = impl->mWidgets->root()->createChild<CornerResizer>(
      mgfx::Rect::xywh(w - s, h - s, s, s), impl->mView, [pImpl](float newW, float newH) {
        // The closest size with the design's shape
        constexpr float dw = PLUG_WIDTH, dh = PLUG_HEIGHT;
        const float scale = (newW * dw + newH * dh) / (dw * dw + dh * dh);
        if (pImpl->mDelegate)
          pImpl->mDelegate->ResizeEditor(static_cast<int>(std::lround(dw * scale)), static_cast<int>(std::lround(dh * scale)));
      });
  }
#endif

  impl->mWindow->setSkiaRenderCallback([pImpl](SkCanvas* pCanvas) { pImpl->Draw(pCanvas); });
  impl->mWindow->setEventCallback([pImpl](const mgfx::Event& event) { pImpl->OnEvent(event); });

  std::weak_ptr<Impl> weakImpl = impl;
  impl->mView.onBackingChanged = ^{
    if (auto strongImpl = weakImpl.lock()) strongImpl->UpdateBackingSize();
  };
  impl->mTimer = [NSTimer timerWithTimeInterval:1. / PLUG_FPS repeats:YES block:^(NSTimer*) {
    if (auto strongImpl = weakImpl.lock()) strongImpl->Frame();
  }];
  [[NSRunLoop mainRunLoop] addTimer:impl->mTimer forMode:NSRunLoopCommonModes];

  mImpl = impl;
  [pParentView addSubview:impl->mView];

  OnUIOpen(); // sends the current parameter values to the widgets

  return (__bridge void*) impl->mView;
}

void MGFXEditorDelegate::CloseWindow()
{
  // If this was called from within Frame(), that still holds a reference and destroys the context when it returns
  if (auto impl = std::move(mImpl))
    impl->Detach(true);

  IEditorDelegate::CloseWindow();
}

void MGFXEditorDelegate::SendParameterValueFromDelegate(int paramIdx, double value, bool normalized)
{
  if (mImpl)
    mImpl->mWidgets->setParameter(paramIdx, normalized ? value : GetParam(paramIdx)->ToNormalized(value));

  IEditorDelegate::SendParameterValueFromDelegate(paramIdx, value, normalized);
}

MGFXEditorUI* MGFXEditorDelegate::GetMGFXEditorUI() const { return mImpl ? mImpl->mUI.get() : nullptr; }

void MGFXEditorDelegate::OnParentWindowResize(int width, int height)
{
  if (width <= 0 || height <= 0) return;

#if TARGET_OS_IPHONE
  if (mImpl)
    mImpl->mView.frame = CGRectMake(0, 0, width, height);
#else
  if (mImpl)
    [mImpl->mView setFrameSize:NSMakeSize(width, height)];

  SetEditorSize(width, height); // for hosts that ask, and for when the editor reopens
#endif

  EditorResizeFromUI(width, height, false);
}

bool MGFXEditorDelegate::ConstrainEditorResize(int& w, int& h) const
{
  // Keep the design's shape. This uses both dimensions, so that hosts can drag an edge or a corner
  constexpr double dw = PLUG_WIDTH, dh = PLUG_HEIGHT;
  const double minScale = std::max(GetMinWidth() / dw, GetMinHeight() / dh);
  const double maxScale = std::max(minScale, std::min(GetMaxWidth() / dw, GetMaxHeight() / dh));
  const double scale = std::clamp((w * dw + h * dh) / (dw * dw + dh * dh), minScale, maxScale);
  const int newW = static_cast<int>(std::lround(dw * scale));
  const int newH = static_cast<int>(std::lround(dh * scale));

  // Accept what's only a rounding error away, or hosts could keep asking
  if (std::abs(newW - w) <= 1 && std::abs(newH - h) <= 1)
    return true;

  w = newW;
  h = newH;
  return false;
}

void MGFXEditorDelegate::ResizeEditor(int width, int height)
{
  ConstrainEditorResize(width, height);

  if (mImpl)
    mImpl->mRequestedSize = {width, height};
#if !TARGET_OS_IPHONE
  else
    SetEditorSize(width, height);
#endif
}

bool MGFXEditorDelegate::SerializeEditorState(IByteChunk& chunk) const
{
  const int size[] = {GetEditorWidth(), GetEditorHeight()};
  return chunk.Put(&size[0]) > 0 && chunk.Put(&size[1]) > 0;
}

int MGFXEditorDelegate::UnserializeEditorState(const IByteChunk& chunk, int startPos)
{
  int width = 0, height = 0;
  int pos = chunk.Get(&width, startPos);
  if (pos >= 0) pos = chunk.Get(&height, pos);

  if (pos < 0)
    return startPos; // saved without an editor size

#if !TARGET_OS_IPHONE // where the editor always fills the parent
  if (width > 0 && height > 0)
    ResizeEditor(width, height);
#endif

  return pos;
}
