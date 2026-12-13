/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

// Tests marks (ticks) and labels drawn along knobs and sliders: IMarkStyle, IRadialMarksControl, ILinearMarksControl,
// IVKnobControlWithMarks and IVSliderControlWithMarks

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "TestEditorDelegate.h"
#include "IControls.h"

using namespace iplug;
using namespace igraphics;
using Catch::Approx;
using DrawOp = IGraphicsHeadless::DrawOp;

namespace
{
enum EParams { kGain = 0, kNumParams };

const IVStyle kPlainStyle = DEFAULT_STYLE.WithShowLabel(false).WithShowValue(false);
const IMarkStyle kRedMarks = DEFAULT_MARK_STYLE.WithColor(COLOR_RED);

struct Fixture
{
  Fixture()
  : mDlg(kNumParams, 600, 400)
  {
    mDlg.GetParam(kGain)->InitDouble("Gain", 50., 0., 100., 0.01, "%");
    mUI = mDlg.OpenUI();
    mUI->AttachPanelBackground(COLOR_GRAY);
  }

  template <class T>
  T* Attach(T* pControl)
  {
    mUI->AttachControl(pControl);
    mDlg.SendCurrentParamValuesFromDelegate();
    mUI->RenderUntilClean(4);
    Redraw();
    return pControl;
  }

  void Redraw()
  {
    mUI->ClearRecorded();
    mUI->SetAllControlsDirty();
    mUI->RenderFrame();
  }

  /** @return the strokes drawn in the colour of the marks */
  std::vector<DrawOp> Marks(const IColor& color = COLOR_RED) const
  {
    std::vector<DrawOp> ops;
    for (auto& op : mUI->mDrawOps)
    {
      if (op.mType == DrawOp::EType::Stroke && op.mColor == color)
        ops.push_back(op);
    }
    return ops;
  }

  TestEditorDelegate mDlg;
  IGraphicsHeadless* mUI = nullptr;
};

IRECT BoundsOf(const std::vector<DrawOp>& ops)
{
  IRECT r = ops.front().mBounds;
  for (auto& op : ops)
    r = r.Union(op.mBounds);
  return r;
}

/** @return the distance of the middle of a (radial) mark from the centre of r */
float DistanceFromCentre(const DrawOp& op, const IRECT& r)
{
  return std::hypot(op.mBounds.MW() - r.MW(), op.mBounds.MH() - r.MH());
}
} // namespace

#pragma mark - IMarkStyle

TEST_CASE("IMarkStyle: counts major and minor marks and spaces them evenly", "[unit][controls][marks]")
{
  IMarkStyle style;
  REQUIRE(style.numMajor == 11);
  REQUIRE(style.numMinor == 1);
  REQUIRE(style.NMarks() == 21);
  REQUIRE(style.IsMajor(0));
  REQUIRE_FALSE(style.IsMajor(1));
  REQUIRE(style.IsMajor(20));
  REQUIRE(style.MarkPosition(0) == Approx(0.f));
  REQUIRE(style.MarkPosition(10) == Approx(0.5f));
  REQUIRE(style.MarkPosition(20) == Approx(1.f));

  REQUIRE(style.WithNumMajor(5).WithNumMinor(0).NMarks() == 5);
  REQUIRE(style.WithNumMajor(2).WithNumMinor(3).NMarks() == 5);
  REQUIRE(style.WithNumMajor(1).NMarks() == 0);
  REQUIRE(style.WithNumMajor(0).NMarks() == 0);
  REQUIRE(style.WithNumMinor(-1).NMarks() == 11);
}

#pragma mark - IRadialMarksControl

TEST_CASE("IRadialMarksControl: draws marks and labels around a knob, inside its bounds, and ignores the mouse", "[integration][controls][marks][drawing]")
{
  Fixture f;
  const IRECT bounds(100, 100, 220, 220);
  auto* pMarks = f.Attach(new IRadialMarksControl(bounds, {"0", "5", "10"}, kRedMarks));

  REQUIRE(pMarks->GetIgnoreMouse());

  auto marks = f.Marks();
  REQUIRE(marks.size() == 21);
  REQUIRE(f.mUI->DidDrawText("0"));
  REQUIRE(f.mUI->DidDrawText("5"));
  REQUIRE(f.mUI->DidDrawText("10"));
  REQUIRE(bounds.Contains(BoundsOf(marks)));
  REQUIRE(bounds.Contains(f.mUI->FindText("0")->mBounds));
  REQUIRE(bounds.Contains(f.mUI->FindText("10")->mBounds));

  // The knob in the middle is left clear
  const IRECT track = pMarks->GetTrackBounds();
  REQUIRE(track.W() > 0.f);
  for (auto& op : marks)
    REQUIRE(DistanceFromCentre(op, track) > track.W() / 2.f + DEFAULT_MARK_STYLE.gap);

  SECTION("the marks follow an explicit track")
  {
    const IRECT knob = bounds.GetCentredInside(40.f);
    pMarks->SetTrackBounds(knob);
    REQUIRE(pMarks->GetTrackBounds() == knob);
    f.Redraw();
    REQUIRE(knob.GetPadded(DEFAULT_MARK_STYLE.gap + DEFAULT_MARK_STYLE.majorLength + 2.f).Contains(BoundsOf(f.Marks())));
  }

  SECTION("at the default angles the first label is lower left and the last lower right")
  {
    const IRECT r0 = f.mUI->FindText("0")->mBounds;
    const IRECT r10 = f.mUI->FindText("10")->mBounds;
    const IRECT r5 = f.mUI->FindText("5")->mBounds;
    REQUIRE(r0.MW() < bounds.MW());
    REQUIRE(r0.MH() > bounds.MH());
    REQUIRE(r10.MW() > bounds.MW());
    REQUIRE(r10.MH() > bounds.MH());
    REQUIRE(r5.MW() == Approx(bounds.MW()).margin(0.01));
    REQUIRE(r5.B <= track.T);
  }
}

#pragma mark - ILinearMarksControl

TEST_CASE("ILinearMarksControl: fits a track, its marks and labels inside its bounds", "[integration][controls][marks][drawing]")
{
  Fixture f;
  const IRECT bounds(100, 50, 160, 350);

  SECTION("vertical, labels on the left")
  {
    auto* pMarks = f.Attach(new ILinearMarksControl(bounds, EDirection::Vertical, {"0", "10"}, kRedMarks));
    const IRECT track = pMarks->GetTrackBounds();
    auto marks = f.Marks();

    REQUIRE(marks.size() == 42);
    REQUIRE(bounds.Contains(BoundsOf(marks)));
    REQUIRE(bounds.Contains(f.mUI->FindText("0")->mBounds));
    REQUIRE(f.mUI->FindText("0")->mBounds.R <= track.L);
    REQUIRE(f.mUI->FindText("0")->mBounds.MH() == Approx(track.B));
    REQUIRE(f.mUI->FindText("10")->mBounds.MH() == Approx(track.T));
  }

  SECTION("horizontal, labels below")
  {
    const IRECT hBounds(100, 50, 400, 110);
    auto* pMarks = f.Attach(new ILinearMarksControl(hBounds, EDirection::Horizontal, {"L", "R"}, kRedMarks.WithBothSides(false)));
    const IRECT track = pMarks->GetTrackBounds();
    auto marks = f.Marks();

    REQUIRE(marks.size() == 21);
    REQUIRE(hBounds.Contains(BoundsOf(marks)));
    for (auto& op : marks)
      REQUIRE(op.mBounds.T >= track.B);
    REQUIRE(f.mUI->FindText("L")->mBounds.T >= track.B);
    REQUIRE(f.mUI->FindText("L")->mBounds.MW() == Approx(track.L));
    REQUIRE(f.mUI->FindText("R")->mBounds.MW() == Approx(track.R));
  }
}

#pragma mark - IVKnobControlWithMarks

TEST_CASE("IVKnobControlWithMarks: draws marks around a smaller knob, and still works as a knob", "[integration][controls][marks][knob]")
{
  Fixture f;
  const IRECT bounds(100, 50, 220, 170);
  auto* pPlain = f.Attach(new IVKnobControl(bounds.GetTranslated(200, 0), kGain, "", kPlainStyle));
  auto* pKnob = f.Attach(new IVKnobControlWithMarks(bounds, kGain, "", kPlainStyle, false, false, -135.f, 135.f, -135.f,
                                                    EDirection::Vertical, DEFAULT_GEARING, 2.f, {"0", "10"}, kRedMarks));

  auto marks = f.Marks();
  REQUIRE(marks.size() == 21);
  REQUIRE(f.mUI->DidDrawText("0"));
  REQUIRE(f.mUI->DidDrawText("10"));
  REQUIRE(bounds.Contains(BoundsOf(marks)));
  REQUIRE(bounds.Contains(f.mUI->FindText("0")->mBounds));

  // The knob shrinks to leave room for the marks, which are outside its track
  const IRECT track = pKnob->GetTrackBounds();
  REQUIRE(track.W() < pPlain->GetTrackBounds().W());
  REQUIRE(pKnob->GetMarksBounds().Contains(track));
  for (auto& op : marks)
    REQUIRE(DistanceFromCentre(op, track) > track.W() / 2.f + DEFAULT_MARK_STYLE.gap);

  SECTION("dragging changes the parameter, including from the marks")
  {
    const float x = pKnob->GetMarksBounds().L + 2.f, y = bounds.MH();
    REQUIRE(pKnob->IsHit(x, y));
    f.mUI->Drag(x, y, x, y - 50.f);
    REQUIRE(pKnob->GetValue() > 0.5);
    REQUIRE(f.mDlg.GetParam(kGain)->Value() > 50.);
  }

  SECTION("removing the labels makes the knob bigger again")
  {
    pKnob->SetMarkLabels({});
    REQUIRE(pKnob->NMarkLabels() == 0);
    REQUIRE(pKnob->GetTrackBounds().W() > track.W());
    f.Redraw();
    REQUIRE_FALSE(f.mUI->DidDrawText("10"));
    REQUIRE(f.Marks().size() == 21);
  }

  SECTION("the mark style can be changed")
  {
    pKnob->SetMarkStyle(kRedMarks.WithNumMajor(5).WithNumMinor(0));
    f.Redraw();
    REQUIRE(f.Marks().size() == 5);
  }
}

TEST_CASE("IVKnobControlWithMarks: a knob too small for its labels is not shrunk away", "[integration][controls][marks][knob]")
{
  Fixture f;
  auto* pKnob = f.Attach(new IVKnobControlWithMarks(IRECT(100, 100, 130, 130), kGain, "", kPlainStyle, false, false, -135.f, 135.f, -135.f,
                                                    EDirection::Vertical, DEFAULT_GEARING, 2.f, {"Minimum", "Maximum"}, kRedMarks));
  REQUIRE(pKnob->GetTrackBounds().W() >= 8.f);
}

#pragma mark - IVSliderControlWithMarks

TEST_CASE("IVSliderControlWithMarks: draws marks that line up with the handle positions", "[integration][controls][marks][slider]")
{
  Fixture f;

  SECTION("vertical")
  {
    const IRECT bounds(100, 50, 180, 350);
    auto* pSlider = f.Attach(new IVSliderControlWithMarks(bounds, kGain, "", kPlainStyle, false, EDirection::Vertical, DEFAULT_GEARING, 8.f, 2.f, false, 0.f, 0.f,
                                                          {"0", "5", "10"}, kRedMarks));
    const IRECT track = pSlider->GetMarksTrackBounds();
    auto marks = f.Marks();

    REQUIRE(marks.size() == 42); // both sides
    REQUIRE(bounds.Contains(BoundsOf(marks)));
    REQUIRE(BoundsOf(marks).B == Approx(track.B));
    REQUIRE(BoundsOf(marks).T == Approx(track.T));

    // Labels on the left, lined up with the ends and middle of the track
    const IRECT r0 = f.mUI->FindText("0")->mBounds;
    REQUIRE(bounds.Contains(r0));
    REQUIRE(r0.R <= track.L);
    REQUIRE(r0.MH() == Approx(track.B));
    REQUIRE(f.mUI->FindText("5")->mBounds.MH() == Approx(track.MH()));
    REQUIRE(f.mUI->FindText("10")->mBounds.MH() == Approx(track.T));

    // The track is moved right, to make room for the labels
    REQUIRE(track.MW() > bounds.MW());

    // Clicking the top or bottom of the track still sets the extremes
    f.mUI->Click(track.MW(), bounds.T + 1.f);
    REQUIRE(pSlider->GetValue() == Approx(1.));
    f.mUI->Click(track.MW(), bounds.B - 1.f);
    REQUIRE(pSlider->GetValue() == Approx(0.));

    SECTION("marks on one side only")
    {
      pSlider->SetMarkStyle(kRedMarks.WithBothSides(false));
      f.Redraw();
      REQUIRE(f.Marks().size() == 21);
      for (auto& op : f.Marks())
        REQUIRE(op.mBounds.R <= pSlider->GetMarksTrackBounds().L);
    }
  }

  SECTION("horizontal")
  {
    const IRECT bounds(100, 50, 400, 110);
    auto* pSlider = f.Attach(new IVSliderControlWithMarks(bounds, kGain, "", kPlainStyle, false, EDirection::Horizontal, DEFAULT_GEARING, 8.f, 2.f, false, 0.f, 0.f,
                                                          {"L", "R"}, kRedMarks));
    const IRECT track = pSlider->GetMarksTrackBounds();
    auto marks = f.Marks();

    REQUIRE(marks.size() == 42);
    REQUIRE(bounds.Contains(BoundsOf(marks)));
    REQUIRE(BoundsOf(marks).L == Approx(track.L));
    REQUIRE(BoundsOf(marks).R == Approx(track.R));

    const IRECT rL = f.mUI->FindText("L")->mBounds;
    REQUIRE(bounds.Contains(rL));
    REQUIRE(rL.T >= track.B);
    REQUIRE(rL.MW() == Approx(track.L));
    REQUIRE(f.mUI->FindText("R")->mBounds.MW() == Approx(track.R));

    // The track is moved up, to make room for the labels
    REQUIRE(track.MH() < bounds.MH());
  }
}

TEST_CASE("IVSliderControlWithMarks: wide end labels shorten the track so they are not clipped", "[integration][controls][marks][slider]")
{
  Fixture f;
  const IRECT bounds(100, 50, 400, 110);
  auto* pSlider = f.Attach(new IVSliderControlWithMarks(bounds, kGain, "", kPlainStyle, false, EDirection::Horizontal, DEFAULT_GEARING, 8.f, 2.f, false, 0.f, 0.f,
                                                        {"Minimum", "Maximum"}, kRedMarks));
  const IRECT track = pSlider->GetMarksTrackBounds();
  const IRECT rMin = f.mUI->FindText("Minimum")->mBounds;
  const IRECT rMax = f.mUI->FindText("Maximum")->mBounds;

  REQUIRE(rMin.W() > 16.f); // wider than the handle
  REQUIRE(bounds.Contains(rMin));
  REQUIRE(bounds.Contains(rMax));
  REQUIRE(rMin.MW() == Approx(track.L));
  REQUIRE(rMax.MW() == Approx(track.R));
  REQUIRE(BoundsOf(f.Marks()).L == Approx(track.L));
  REQUIRE(BoundsOf(f.Marks()).R == Approx(track.R));

  // The handle still reaches both ends of the marks
  f.mUI->Click(bounds.L + 1.f, track.MH());
  REQUIRE(pSlider->GetValue() == Approx(0.));
  f.mUI->Click(bounds.R - 1.f, track.MH());
  REQUIRE(pSlider->GetValue() == Approx(1.));
}

TEST_CASE("IVSliderControlWithMarks: marks clear a thick track with no handle", "[integration][controls][marks][slider]")
{
  Fixture f;
  const IRECT bounds(100, 50, 180, 350);
  auto* pSlider = f.Attach(new IVSliderControlWithMarks(bounds, kGain, "", kPlainStyle, false, EDirection::Vertical, DEFAULT_GEARING, 0.f, 8.f, false, 0.f, 0.f,
                                                        {}, kRedMarks));
  // The track is drawn mTrackSize either side of its centre line
  const float cx = pSlider->GetMarksTrackBounds().MW();
  for (auto& op : f.Marks())
    REQUIRE((op.mBounds.R <= cx - 8.f || op.mBounds.L >= cx + 8.f));
}

TEST_CASE("IVSliderControlWithMarks: an action function overload works without a parameter", "[integration][controls][marks][slider]")
{
  Fixture f;
  int nActions = 0;
  const IRECT bounds(100, 50, 180, 350);
  auto* pSlider = f.Attach(new IVSliderControlWithMarks(bounds, [&](IControl*) { nActions++; }, "", kPlainStyle));
  f.mUI->Click(pSlider->GetMarksTrackBounds().MW(), bounds.T + 1.f);
  REQUIRE(nActions > 0);
  REQUIRE(pSlider->GetValue() == Approx(1.));
}
