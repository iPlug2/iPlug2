#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <mgfx/mgfx_canvas.h>
#include <mgfx/mgfx_controls_meters.h>
#include <mgfx/mgfx_controls_vector.h>
#include <mgfx/mgfx_postprocess_effects.h>
#include <mgfx/mgfx_widget_context.h>

#include "MGFX/IPlugMGFXEditorDelegate.h"
#include "SVF.h"
#include "ShowcaseScene.h"

namespace showcase
{
constexpr uint32_t kText = 0xFFD8D5CE;
constexpr uint32_t kMuted = 0xFF8F93A3;
constexpr uint32_t kIce = 0xFF6FD3DF;
constexpr uint32_t kEmber = 0xFFFF6B45;

inline uint32_t WithAlpha(uint32_t color, float alpha)
{
  return (color & 0x00FFFFFF) | (static_cast<uint32_t>(std::clamp(alpha, 0.f, 1.f) * 255.f) << 24);
}

inline void DrawText(mgfx::Canvas2D& canvas, const std::string& str, float x, float y, int size, uint32_t color,
                     mgfx::TextAlign align = mgfx::TextAlign::Left)
{
  canvas.setFont((std::to_string(size) + "px Roboto").c_str());
  canvas.setFillStyle(color);
  canvas.setTextAlign(align);
  canvas.setTextBaseline(mgfx::TextBaseline::Middle);
  canvas.fillText(str.c_str(), x, y);
}

/** What the DSP sends to the UI, with ballistics applied on the main thread */
struct Analysis
{
  static constexpr int kNumBins = 2048; // half the FFT size
  std::array<std::array<float, kNumBins>, 2> mags {};
  std::array<float, 2> peak {}, rms {}, held {};
  double sampleRate = 44100.;

  /** @return The level in dB at a frequency, interpolated between bins at the bottom and the loudest of several at the top */
  float DB(int channel, float hz, float ratio) const
  {
    const auto& m = mags[channel];
    const float binsPerHz = static_cast<float>(2 * kNumBins / sampleRate);
    const float lo = hz * binsPerHz;
    const float hi = hz * ratio * binsPerHz;
    if (lo >= kNumBins - 2) return -100.f;
    const int i = static_cast<int>(lo);
    float v = m[i] + (m[i + 1] - m[i]) * (lo - i);
    for (int b = i + 1; b < std::min<int>(static_cast<int>(hi), kNumBins); b++) v = std::max(v, m[b]);
    return 20.f * std::log10(v + 1.e-6f) + Tilt(hz);
  }

  /** @return The level in dB around a frequency, for drawing a smooth curve: the average power under a window that is an
   *  eighth of an octave either side, or a few bins wide at the bottom, where the bins are further apart than that */
  float SmoothDB(int channel, float hz) const
  {
    const auto& m = mags[channel];
    const float centre = hz * static_cast<float>(2 * kNumBins / sampleRate);
    const float halfWidth = std::max(centre * 0.0905f, 2.25f); // 2^(1/8) - 1
    const int first = std::max(0, static_cast<int>(std::ceil(centre - halfWidth)));
    const int last = std::min(kNumBins - 1, static_cast<int>(centre + halfWidth));
    float power = 0.f, total = 0.f;
    for (int b = first; b <= last; b++)
    {
      const float x = (b - centre) / halfWidth;
      const float weight = (1.f - x * x) * (1.f - x * x);
      power += weight * m[b] * m[b];
      total += weight;
    }
    return total > 0.f ? 10.f * std::log10(power / total + 1.e-12f) + Tilt(hz) : -100.f;
  }

  /** 3 dB per octave, so that music looks level */
  static float Tilt(float hz) { return 3.f * std::log2(std::max(hz, 20.f) / 1000.f); }
};

class Knob final : public mgfx::VectorMixin<mgfx::KnobBase>
{
public:
  Knob(const mgfx::Rect& bounds, int paramIdx, uint32_t color, bool bipolar = false)
  : VectorMixin(bounds, paramIdx), mColor(color), mBipolar(bipolar)
  {}

  void onMouseEnter() override { KnobBase::onMouseEnter(); setCursor(mgfx::CursorType::Hand); }
  void onMouseLeave() override { KnobBase::onMouseLeave(); setCursor(mgfx::CursorType::Arrow); }

  void draw(mgfx::Canvas2D& canvas) override
  {
    constexpr float kStart = 0.75f * 3.14159265f, kSweep = 1.5f * 3.14159265f;
    const auto& r = bounds();
    const float cx = r.midX(), cy = r.top + 58.f, radius = 29.f;
    const float angle = kStart + kSweep * static_cast<float>(value());
    const float origin = mBipolar ? kStart + kSweep * static_cast<float>(parameter() ? parameter()->normalizedDefault() : 0.5) : kStart;
    const bool active = isMouseOver() || isEditing();
    mHover += ((active ? 1.f : 0.f) - mHover) * 0.2f;

    canvas.setLineCap(mgfx::LineCap::Round);
    canvas.setLineWidth(4.f);
    canvas.setStrokeStyle(0x2EFFFFFF);
    canvas.beginPath();
    canvas.arc(cx, cy, radius, kStart, kStart + kSweep);
    canvas.stroke();

    if (std::abs(angle - origin) > 0.01f)
    {
      canvas.save();
      canvas.setShadowColor(WithAlpha(mColor, 0.55f + 0.4f * mHover));
      canvas.setShadowBlur(8.f + 8.f * mHover);
      canvas.setStrokeStyle(mColor);
      canvas.beginPath();
      canvas.arc(cx, cy, radius, std::min(origin, angle), std::max(origin, angle));
      canvas.stroke();
      canvas.restore();
    }

    auto body = canvas.createLinearGradient(cx, cy - 22.f, cx, cy + 22.f);
    body.addColorStop(0.f, mHover > 0.5f ? 0xFF4A4F63u : 0xFF3D4255u);
    body.addColorStop(1.f, 0xFF181B27u);
    canvas.setFillStyle(body);
    canvas.beginPath();
    canvas.arc(cx, cy, 22.f, 0.f, 6.2831853f);
    canvas.fill();
    canvas.setLineWidth(1.f);
    canvas.setStrokeStyle(0x30FFFFFF);
    canvas.stroke();

    canvas.setLineWidth(2.5f);
    canvas.setStrokeStyle(kText);
    canvas.beginPath();
    canvas.moveTo(cx + std::cos(angle) * 11.f, cy + std::sin(angle) * 11.f);
    canvas.lineTo(cx + std::cos(angle) * 18.f, cy + std::sin(angle) * 18.f);
    canvas.stroke();

    if (parameter()) DrawText(canvas, std::string(parameter()->name()), cx, r.top + 12.f, 13, isFocused() ? mColor : kMuted, mgfx::TextAlign::Center);
    DrawText(canvas, displayString(), cx, r.top + 103.f, 13, kText, mgfx::TextAlign::Center);
  }

private:
  uint32_t mColor;
  bool mBipolar;
  float mHover = 0.f;
};

/** Reuses VectorTabSwitch's behaviour, with a selection that slides */
class Tabs final : public mgfx::VectorTabSwitch
{
public:
  using VectorTabSwitch::VectorTabSwitch;

  void draw(mgfx::Canvas2D& canvas) override
  {
    const auto& r = bounds();
    const float w = r.width() / labels().size();
    const int selected = selectedState();
    mPos = mPos < 0.f ? selected : mPos + (selected - mPos) * 0.25f;

    canvas.setFillStyle(0x40000000);
    canvas.beginPath();
    canvas.roundRect(r.left, r.top, r.width(), r.height(), r.height() * 0.5f);
    canvas.fill();
    canvas.setFillStyle(0xFFD8D5CE);
    canvas.beginPath();
    canvas.roundRect(r.left + mPos * w + 2.f, r.top + 2.f, w - 4.f, r.height() - 4.f, r.height() * 0.5f - 2.f);
    canvas.fill();

    for (size_t i = 0; i < labels().size(); i++)
      DrawText(canvas, labels()[i], r.left + (i + 0.5f) * w, r.midY(), 12, static_cast<int>(i) == selected ? 0xFF14161F : kText, mgfx::TextAlign::Center);
  }

private:
  float mPos = -1.f;
};

/** Spectrum with the filter's response on top. Drag the handle for cutoff and resonance, or use the wheel for resonance */
class FilterView final : public mgfx::ParameterWidget
{
public:
  static constexpr float kMinHz = 20.f, kMaxHz = 20000.f, kMinDB = -42.f, kMaxDB = 30.f;

  FilterView(const mgfx::Rect& bounds, int cutoffIdx, int resonanceIdx, int modeIdx, const Analysis& analysis)
  : ParameterWidget(bounds, cutoffIdx), mModeIdx(modeIdx), mAnalysis(analysis)
  {
    addParamIndex(resonanceIdx);
  }

  bool onMouseDown(float x, float y, mgfx::MouseButton button, mgfx::Modifiers) override
  {
    if (button != mgfx::MouseButton::Left) return false;
    const float dx = NodeX() - x, dy = NodeY() - y;
    const bool grabbed = dx * dx + dy * dy < 20.f * 20.f; // otherwise jump to the pointer
    mOffsetX = grabbed ? dx : 0.f;
    mOffsetY = grabbed ? dy : 0.f;
    beginEdit(0);
    beginEdit(1);
    if (!grabbed) MoveTo(x, y);
    return true;
  }

  void onMouseDrag(float x, float y, float, float, mgfx::Modifiers) override { MoveTo(x + mOffsetX, y + mOffsetY); }

  bool onMouseUp(float, float, mgfx::MouseButton button, mgfx::Modifiers) override
  {
    if (button != mgfx::MouseButton::Left) return false;
    endEdit(0);
    endEdit(1);
    return true;
  }

  bool onMouseWheel(float, float, float, float deltaY, mgfx::Modifiers) override
  {
    setValue(value(1) + deltaY * 0.02, 1);
    return true;
  }

  void draw(mgfx::Canvas2D& canvas) override
  {
    if (!parameter(0) || !parameter(1)) return;
    const auto& r = bounds();

    canvas.save();
    canvas.beginPath();
    canvas.roundRect(r.left, r.top, r.width(), r.height(), 8.f);
    canvas.clip();
    canvas.setFillStyle(0x59060810);
    canvas.fillRect(r.left, r.top, r.width(), r.height());

    canvas.setLineWidth(1.f);
    canvas.setStrokeStyle(0x14FFFFFF);
    canvas.beginPath();
    for (float hz : {50.f, 100.f, 200.f, 500.f, 1000.f, 2000.f, 5000.f, 10000.f})
    {
      canvas.moveTo(XForHz(hz), r.top);
      canvas.lineTo(XForHz(hz), r.bottom);
    }
    for (float db = kMinDB + 12.f; db < kMaxDB; db += 12.f)
    {
      canvas.moveTo(r.left, YForDB(db));
      canvas.lineTo(r.right, YForDB(db));
    }
    canvas.stroke();
    DrawText(canvas, "100 Hz", XForHz(100.f) + 5.f, r.bottom - 10.f, 11, kMuted);
    DrawText(canvas, "1 kHz", XForHz(1000.f) + 5.f, r.bottom - 10.f, 11, kMuted);
    DrawText(canvas, "10 kHz", XForHz(10000.f) + 5.f, r.bottom - 10.f, 11, kMuted);

    DrawSpectrum(canvas, 0, kIce);
    DrawSpectrum(canvas, 1, kEmber);
    DrawResponse(canvas);

    const float x = NodeX(), y = NodeY();
    const bool active = isEditing() || isMouseOver();
    canvas.setFillStyle(WithAlpha(kText, active ? 0.22f : 0.12f));
    canvas.beginPath();
    canvas.arc(x, y, active ? 17.f : 13.f, 0.f, 6.2831853f);
    canvas.fill();
    canvas.setFillStyle(kText);
    canvas.beginPath();
    canvas.arc(x, y, 6.f, 0.f, 6.2831853f);
    canvas.fill();

    const bool flip = x > r.right - 130.f;
    const float ty = std::clamp(flip ? y - 44.f : y - 8.f, r.top + 14.f, r.bottom - 42.f);
    const auto align = flip ? mgfx::TextAlign::Right : mgfx::TextAlign::Left;
    DrawText(canvas, displayString(0), x + (flip ? -22.f : 22.f), ty, 13, kText, align);
    DrawText(canvas, displayString(1), x + (flip ? -22.f : 22.f), ty + 16.f, 12, kMuted, align);
    canvas.restore();
  }

private:
  float XForHz(float hz) const { return bounds().left + bounds().width() * std::log(hz / kMinHz) / std::log(kMaxHz / kMinHz); }
  float HzForX(float x) const { return kMinHz * std::pow(kMaxHz / kMinHz, (x - bounds().left) / bounds().width()); }
  float YForDB(float db) const { return bounds().top + bounds().height() * (kMaxDB - db) / (kMaxDB - kMinDB); }
  float NodeX() const { return parameter(0) ? XForHz(static_cast<float>(parameter(0)->displayValue())) : 0.f; }
  float NodeY() const { return parameter(1) ? YForDB(static_cast<float>(parameter(1)->displayValue())) : 0.f; }

  void MoveTo(float x, float y)
  {
    if (!parameter(0) || !parameter(1)) return;
    const double hz = std::clamp<double>(HzForX(x), parameter(0)->minValue(), parameter(0)->maxValue());
    const double db = kMaxDB - (y - bounds().top) / bounds().height() * (kMaxDB - kMinDB);
    setValue(parameter(0)->toNormalized(hz), 0);
    setValue(parameter(1)->toNormalized(std::clamp(db, parameter(1)->minValue(), parameter(1)->maxValue())), 1);
  }

  void DrawSpectrum(mgfx::Canvas2D& canvas, int channel, uint32_t color)
  {
    const auto& r = bounds();
    const int kPoints = static_cast<int>(r.width() / 1.5f);
    mCurve.resize(kPoints + 1);
    for (int i = 0; i <= kPoints; i++)
      mCurve[i] = mAnalysis.SmoothDB(channel, HzForX(r.left + r.width() * i / kPoints));

    // Round off the points that the dB scale gives to narrow dips
    for (int pass = 0; pass < 3; pass++)
    {
      float prev = mCurve[0];
      for (int i = 1; i < kPoints; i++)
      {
        const float current = mCurve[i];
        mCurve[i] = 0.25f * prev + 0.5f * current + 0.25f * mCurve[i + 1];
        prev = current;
      }
    }

    mgfx::Path2D line, fill;
    fill.moveTo(r.left, r.bottom + 2.f);
    for (int i = 0; i <= kPoints; i++)
    {
      const float x = r.left + r.width() * i / kPoints;
      const float y = r.bottom + 2.f - r.height() * std::clamp((mCurve[i] + 80.f) / 85.f, 0.f, 1.f); // -80 to 5 dB
      if (i) line.lineTo(x, y);
      else line.moveTo(x, y);
      fill.lineTo(x, y);
    }
    fill.lineTo(r.right, r.bottom + 2.f);
    fill.closePath();

    auto gradient = canvas.createLinearGradient(0.f, r.top, 0.f, r.bottom);
    gradient.addColorStop(0.f, WithAlpha(color, 0.5f));
    gradient.addColorStop(1.f, WithAlpha(color, 0.03f));
    canvas.setFillStyle(gradient);
    canvas.fill(fill);
    canvas.setStrokeStyle(WithAlpha(color, 0.75f));
    canvas.setLineWidth(1.5f);
    canvas.setLineJoin(mgfx::LineJoin::Round);
    canvas.stroke(line);
  }

  void DrawResponse(mgfx::Canvas2D& canvas)
  {
    using Filter = iplug::SVF<double, 2>;
    static constexpr Filter::EMode kModes[] = {Filter::kLowPass, Filter::kBandPass, Filter::kHighPass};
    auto* pMode = context() ? context()->parameterForIndex(mModeIdx) : nullptr;
    const auto mode = kModes[std::clamp(pMode ? static_cast<int>(pMode->displayValue()) : 0, 0, 2)];
    const auto& r = bounds();

    canvas.setStrokeStyle(kText);
    canvas.setLineWidth(2.f);
    canvas.beginPath();
    for (int i = 0; i <= 200; i++)
    {
      const double q = std::pow(10., parameter(1)->displayValue() / 20.);
      const double db = Filter::PlotResponse(parameter(0)->displayValue(), q, mode, i / 200., 0., kMinHz, kMaxHz);
      const float x = r.left + r.width() * i / 200.f;
      const float y = YForDB(static_cast<float>(std::max<double>(db, kMinDB - 10.f)));
      if (i) canvas.lineTo(x, y);
      else canvas.moveTo(x, y);
    }
    canvas.stroke();
  }

  int mModeIdx;
  const Analysis& mAnalysis;
  float mOffsetX = 0.f, mOffsetY = 0.f;
  std::vector<float> mCurve;
};

class Meters final : public mgfx::Widget
{
public:
  Meters(const mgfx::Rect& bounds, const Analysis& analysis) : Widget(bounds), mAnalysis(analysis) {}

  void draw(mgfx::Canvas2D& canvas) override
  {
    const auto& r = bounds();
    const float left = r.left + 16.f, width = r.width() - 16.f;
    auto X = [&](float amp) { return left + width * std::clamp((20.f * std::log10(amp + 1.e-6f) + 48.f) / 54.f, 0.f, 1.f); };

    for (int c = 0; c < 2; c++)
    {
      const float y = r.top + 4.f + c * 20.f;
      DrawText(canvas, c ? "R" : "L", r.left, y + 5.f, 12, kMuted);
      canvas.setFillStyle(0x59060810);
      canvas.fillRect(left, y, width, 10.f);
      auto gradient = canvas.createLinearGradient(left, 0.f, r.right, 0.f);
      gradient.addColorStop(0.f, kIce);
      gradient.addColorStop(0.75f, kIce);
      gradient.addColorStop(0.95f, kEmber);
      canvas.setFillStyle(gradient);
      canvas.setGlobalAlpha(0.45f);
      canvas.fillRect(left, y, X(mAnalysis.peak[c]) - left, 10.f);
      canvas.setGlobalAlpha(1.f);
      canvas.fillRect(left, y, X(mAnalysis.rms[c]) - left, 10.f);
      if (mAnalysis.held[c] > 0.004f)
      {
        canvas.setFillStyle(mAnalysis.held[c] >= 1.f ? kEmber : kText);
        canvas.fillRect(X(mAnalysis.held[c]) - 1.f, y, 2.f, 10.f);
      }
    }
    for (int db : {-36, -18, 0})
      DrawText(canvas, std::to_string(db), X(std::pow(10.f, db / 20.f)), r.top + 48.f, 11, kMuted, mgfx::TextAlign::Center);
  }

private:
  const Analysis& mAnalysis;
};

/** The open area above the panels, which orbits the scene */
class OrbitArea final : public mgfx::Widget
{
public:
  float yaw = 0.f, pitch = 0.42f, zoom = 1.f;

  using Widget::Widget;
  bool isFocusable() const override { return false; }

  bool onMouseDown(float, float, mgfx::MouseButton button, mgfx::Modifiers) override
  {
    if (button != mgfx::MouseButton::Left) return false;
    mUsed = true;
    return true;
  }

  bool onMouseUp(float, float, mgfx::MouseButton, mgfx::Modifiers) override { return true; }

  void onMouseDrag(float, float, float dx, float dy, mgfx::Modifiers) override
  {
    yaw = std::clamp(yaw + dx * 0.004f, -0.8f, 0.8f);
    pitch = std::clamp(pitch + dy * 0.004f, 0.16f, 0.95f);
  }

  bool onMouseWheel(float, float, float, float deltaY, mgfx::Modifiers) override
  {
    zoom = std::clamp(zoom * std::exp(deltaY * 0.03f), 0.8f, 1.6f);
    return true;
  }

  void draw(mgfx::Canvas2D& canvas) override
  {
    mHint += ((mUsed ? 0.f : 1.f) - mHint) * 0.05f;
    if (mHint > 0.01f)
      DrawText(canvas, "Drag to orbit, scroll to zoom", bounds().midX(), bounds().top + 14.f, 13, WithAlpha(kText, 0.7f * mHint), mgfx::TextAlign::Center);
  }

private:
  bool mUsed = false;
  float mHint = 1.f;
};

/** Draws with a function, for static text */
class Painter final : public mgfx::Widget
{
public:
  using DrawFunc = std::function<void(mgfx::Canvas2D&, const mgfx::Rect&)>;
  Painter(const mgfx::Rect& bounds, DrawFunc func) : Widget(bounds), mFunc(std::move(func)) {}
  bool isFocusable() const override { return false; }
  bool hitTest(float, float) const override { return false; }
  void draw(mgfx::Canvas2D& canvas) override { mFunc(canvas, bounds()); }

private:
  DrawFunc mFunc;
};

struct ParamIndices
{
  int gain, source, mode, cutoff, resonance, drive, width, time, feedback, mix;
};

class UI final : public iplug::MGFXEditorUI
{
public:
  UI(mgfx::WidgetContext& ctx, float w, float h, const ParamIndices& params, const std::string& buildInfo)
  : mContext(ctx), mDriveIdx(params.drive), mDesignWidth(w), mDesignHeight(h)
  {
    using mgfx::Rect;
    auto* pRoot = ctx.root();

    mOrbit = pRoot->createChild<OrbitArea>(Rect::xywh(0.f, 56.f, w, 274.f));

    const Rect filter = Rect::xywh(24.f, 338.f, 520.f, 298.f);
    const Rect knobs = Rect::xywh(560.f, 338.f, 304.f, 298.f);
    const Rect meters = Rect::xywh(880.f, 338.f, 136.f, 298.f);

    pRoot->createChild<Painter>(Rect::xywh(0.f, 0.f, w, 56.f), [this, buildInfo](mgfx::Canvas2D& canvas, const Rect& r) {
      DrawText(canvas, "MGFX", r.left + 24.f, 30.f, 24, kText);
      DrawText(canvas, "in iPlug 2", r.left + 98.f, 32.f, 14, kMuted);
      char fps[32];
      std::snprintf(fps, sizeof(fps), "%.0f fps", mFPS);
      DrawText(canvas, fps, r.right - 24.f, 22.f, 12, kText, mgfx::TextAlign::Right);
      DrawText(canvas, buildInfo, r.right - 24.f, 39.f, 11, kMuted, mgfx::TextAlign::Right);
    });
    pRoot->createChild<Tabs>(Rect::xywh(w * 0.5f - 95.f, 16.f, 190.f, 28.f), params.source, std::vector<std::string> {"Input", "Demo synth"});

    pRoot->createChild<Painter>(filter, [](mgfx::Canvas2D& canvas, const Rect& r) { DrawText(canvas, "Filter", r.left + 16.f, r.top + 25.f, 15, kText); });
    pRoot->createChild<Tabs>(Rect::xywh(filter.right - 214.f, filter.top + 12.f, 198.f, 26.f), params.mode, std::vector<std::string> {"Low", "Band", "High"});
    pRoot->createChild<FilterView>(Rect::xywh(filter.left + 16.f, filter.top + 50.f, filter.width() - 32.f, filter.height() - 66.f),
                                   params.cutoff, params.resonance, params.mode, mAnalysis);

    struct Spec { int param; uint32_t color; bool bipolar; };
    const Spec specs[] = {{params.drive, kEmber, false}, {params.width, kEmber, true}, {params.gain, kEmber, true},
                          {params.time, kIce, false}, {params.feedback, kIce, false}, {params.mix, kIce, false}};
    for (int i = 0; i < 6; i++)
      pRoot->createChild<Knob>(Rect::xywh(knobs.left + 8.f + (i % 3) * 96.f, knobs.top + 18.f + (i / 3) * 136.f, 96.f, 116.f),
                               specs[i].param, specs[i].color, specs[i].bipolar);

    mScope = pRoot->createChild<mgfx::VectorScope>(Rect::xywh(meters.left + 12.f, meters.top + 50.f, 112.f, 112.f), 512);
    mScope->setMode(mgfx::VectorScope::Mode::Lissajous);
    mScope->setLineColor(WithAlpha(kIce, 0.8f));
    mScope->style().bgColor = 0x59060810;
    mScope->style().frameColor = 0x22FFFFFF;
    mScope->style().drawFrame = false;
    pRoot->createChild<Painter>(meters, [](mgfx::Canvas2D& canvas, const Rect& r) { DrawText(canvas, "Stereo", r.left + 12.f, r.top + 25.f, 15, kText); });
    pRoot->createChild<Meters>(Rect::xywh(meters.left + 12.f, meters.top + 196.f, 112.f, 60.f), mAnalysis);

    auto* pWindow = ctx.window();
    mPipeline = mgfx::PostProcessPipeline::Create(pWindow->device(), pWindow->queue(), std::max(1, pWindow->pixelWidth()),
                                                  std::max(1, pWindow->pixelHeight()), pWindow->surfaceFormat());
    if (!mPipeline) return;

    auto scene = std::make_unique<ShowcaseScene>();
    mPanels = {filter, knobs, meters};
    mScene = scene.get();
    mPipeline->addEffect(std::move(scene));
    if (!mPipeline->getEffect("showcase")) mScene = nullptr; // addEffect() deletes effects that fail

    auto bloom = std::make_unique<mgfx::BloomPostEffect>();
    bloom->threshold = 0.72f;
    bloom->intensity = 0.45f;
    mPipeline->addEffect(std::move(bloom));
    pWindow->setPostProcessPipeline(mPipeline.get());
  }

  ~UI() override
  {
    if (mContext.window()) mContext.window()->setPostProcessPipeline(nullptr);
  }

  void SetSpectrum(int channel, const float* pMags, double sampleRate)
  {
    mAnalysis.sampleRate = sampleRate;
    std::copy(pMags, pMags + Analysis::kNumBins, mLatestMags[channel].begin());
  }

  void SetLevel(int channel, float peak, float rms)
  {
    mAnalysis.peak[channel] = std::max(peak, mAnalysis.peak[channel]);
    mAnalysis.rms[channel] += (rms - mAnalysis.rms[channel]) * 0.4f;
    mAnalysis.held[channel] = std::max(peak, mAnalysis.held[channel]);
  }

  void PushScope(const float* pLeft, const float* pRight, int n)
  {
    mMid.resize(n);
    mSide.resize(n);
    for (int i = 0; i < n; i++) // rotated, so that mono is vertical
    {
      mSide[i] = std::clamp((pRight[i] - pLeft[i]) * 1.1f, -1.f, 1.f);
      mMid[i] = std::clamp((pLeft[i] + pRight[i]) * 1.1f, -1.f, 1.f);
    }
    mScope->pushSamplesStereo(mSide.data(), mMid.data(), n);
  }

  void OnFrame(double dt) override
  {
    if (dt > 0.) mFPS += (1. / dt - mFPS) * 0.05;
    const float step = static_cast<float>(std::min(dt, 0.1));
    mTime += step;

    for (int c = 0; c < 2; c++)
    {
      mAnalysis.peak[c] *= std::exp(-step * 5.f);
      mAnalysis.rms[c] *= std::exp(-step * 2.f);
      mAnalysis.held[c] *= std::exp(-step * 0.8f);

      // Spectra arrive less often than frames, so ease towards the latest
      const float attack = 1.f - std::exp(-step * 40.f);
      const float release = 1.f - std::exp(-step * 9.f);
      auto& mags = mAnalysis.mags[c];
      for (int i = 0; i < Analysis::kNumBins; i++)
      {
        const float diff = mLatestMags[c][i] - mags[i];
        mags[i] += diff * (diff > 0.f ? attack : release);
      }
    }

    if (!mScene) return;

    constexpr float kRowsPerSecond = 24.f;
    mScroll += step * kRowsPerSecond;
    while (mScroll >= 1.f)
    {
      mScroll -= 1.f;
      PushRow();
    }

    auto& u = mScene->uniforms;
    auto ease = [step](float& value, float goal, float speed) { value += (goal - value) * (1.f - std::exp(-step * speed)); };
    ease(u.yaw, mOrbit->yaw + 0.05f * std::sin(mTime * 0.23f), 8.f);
    ease(u.pitch, mOrbit->pitch, 8.f);
    ease(u.zoom, mOrbit->zoom, 8.f);
    ease(u.level, std::min(1.f, (mAnalysis.rms[0] + mAnalysis.rms[1]) * 2.f), 6.f);
    auto* pDrive = mContext.parameterForIndex(mDriveIdx);
    ease(u.heat, pDrive ? static_cast<float>(pDrive->normalizedValue()) : 0.f, 6.f);
    u.scroll = mScroll;
    u.time = mTime;

    const iplug::MGFXEditorFit fit(mContext.window()->pixelWidth(), mContext.window()->pixelHeight(), mDesignWidth, mDesignHeight);
    u.scale = fit.scale;
    for (size_t i = 0; i < mPanels.size(); i++) // measured from the window's corner
    {
      const auto& r = mPanels[i];
      const float box[] = {r.left + fit.x / fit.scale, r.top + fit.y / fit.scale, r.width(), r.height()};
      std::copy(box, box + 4, u.panels[i]);
    }
  }

private:
  void PushRow()
  {
    constexpr int kCols = ShowcaseScene::kCols;
    constexpr float kLow = FilterView::kMinHz, kHigh = FilterView::kMaxHz; // low to high, like the filter view
    const float ratio = std::pow(kHigh / kLow, 1.f / kCols);
    std::array<float, kCols> row;

    for (int i = 0; i < kCols; i++)
    {
      const float x = 2.f * i / (kCols - 1) - 1.f;
      const float hz = kLow * std::pow(kHigh / kLow, static_cast<float>(i) / (kCols - 1));
      const float db = std::max(mAnalysis.DB(0, hz, ratio), mAnalysis.DB(1, hz, ratio));
      const float h = std::clamp((db + 66.f) / 62.f, 0.f, 1.f);
      const float edge = 1.f - std::pow(std::abs(x), 10.f);
      // a slow swell, so that the landscape is never flat
      const float swell = 0.035f + 0.03f * std::sin(x * 7.f + mTime * 0.9f) * std::sin(x * 3.1f - mTime * 0.5f);
      row[i] = (std::pow(h, 1.6f) * 0.95f + swell) * edge;
    }

    const auto raw = row; // soften single-bin steps
    for (int i = 1; i < kCols - 1; i++) row[i] = 0.25f * raw[i - 1] + 0.5f * raw[i] + 0.25f * raw[i + 1];
    mScene->PushRow(row);
  }

  mgfx::WidgetContext& mContext;
  const int mDriveIdx;
  const float mDesignWidth;
  const float mDesignHeight;
  std::array<mgfx::Rect, 3> mPanels;
  Analysis mAnalysis;
  std::array<std::array<float, Analysis::kNumBins>, 2> mLatestMags {};
  OrbitArea* mOrbit = nullptr;
  mgfx::VectorScope* mScope = nullptr;
  std::unique_ptr<mgfx::PostProcessPipeline> mPipeline;
  ShowcaseScene* mScene = nullptr; // owned by mPipeline
  std::vector<float> mMid, mSide;
  float mTime = 0.f;
  float mScroll = 0.f;
  double mFPS = 60.;
};
} // namespace showcase
