/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

/**
 * @file
 * @ingroup Controls
 * @brief Marks (ticks) and labels drawn along the track of a knob or slider
 */

#include "IControl.h"

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

/** Describes how marks (ticks) and their labels are drawn along the track of a control */
struct IMarkStyle
{
  int numMajor = 11;           // Number of major marks, including both ends of the track. Less than 2 draws no marks
  int numMinor = 1;            // Number of minor marks between each pair of major marks
  float gap = 3.f;             // Distance between the track and the inner end of the marks
  float majorLength = 6.f;     // Length of the major marks
  float minorLength = 3.f;     // Length of the minor marks
  float majorThickness = 1.5f; // Stroke thickness of the major marks
  float minorThickness = 1.f;  // Stroke thickness of the minor marks
  float labelGap = 2.f;        // Distance between the outer end of the major marks and the labels
  bool bothSides = true;       // Linear marks only: draw marks on both sides of the track, not only on the side of the labels
  IColor color = DEFAULT_FRCOLOR; // Colour of the marks
  IText labelText = IText(11.f);  // Text used for the labels (alignment is ignored, labels are centred on their mark)

  IMarkStyle WithNumMajor(int n) const { IMarkStyle s = *this; s.numMajor = n; return s; }
  IMarkStyle WithNumMinor(int n) const { IMarkStyle s = *this; s.numMinor = n; return s; }
  IMarkStyle WithGap(float v) const { IMarkStyle s = *this; s.gap = v; return s; }
  IMarkStyle WithLengths(float major, float minor) const { IMarkStyle s = *this; s.majorLength = major; s.minorLength = minor; return s; }
  IMarkStyle WithThicknesses(float major, float minor) const { IMarkStyle s = *this; s.majorThickness = major; s.minorThickness = minor; return s; }
  IMarkStyle WithLabelGap(float v) const { IMarkStyle s = *this; s.labelGap = v; return s; }
  IMarkStyle WithBothSides(bool v) const { IMarkStyle s = *this; s.bothSides = v; return s; }
  IMarkStyle WithColor(const IColor& c) const { IMarkStyle s = *this; s.color = c; return s; }
  IMarkStyle WithLabelText(const IText& t) const { IMarkStyle s = *this; s.labelText = t; return s; }

  /** @return The total number of marks, major and minor */
  int NMarks() const { return numMajor < 2 ? 0 : (numMajor - 1) * (std::max(numMinor, 0) + 1) + 1; }

  /** @return true if the mark at markIdx (0 to NMarks()-1) is a major mark */
  bool IsMajor(int markIdx) const { return (markIdx % (std::max(numMinor, 0) + 1)) == 0; }

  /** @return The position of the mark at markIdx along the track, from 0. to 1. */
  float MarkPosition(int markIdx) const { const int n = NMarks(); return n > 1 ? float(markIdx) / float(n - 1) : 0.f; }
};

const IMarkStyle DEFAULT_MARK_STYLE = IMarkStyle();

/** A base interface to be combined with IControl, for controls that draw marks and labels along a track.
 * Radial marks follow an arc (e.g. around a knob), linear marks follow a straight track (e.g. beside a slider).
 * Marks are evenly spaced in normalized (0-1) value space. Labels are spread evenly from the start to the end of the track,
 * so with numMajor == number of labels each label lines up with a major mark. */
class IMarksBase
{
public:
  IMarksBase(const IMarkStyle& style = DEFAULT_MARK_STYLE, const std::initializer_list<const char*>& labels = {})
  : mMarkStyle(style)
  {
    for (auto& label : labels)
      mMarkLabels.Add(new WDL_String(label));
  }

  virtual ~IMarksBase()
  {
    mMarkLabels.Empty(true);
  }

  IMarksBase(const IMarksBase&) = delete;
  IMarksBase& operator=(const IMarksBase&) = delete;

  /** Call in the constructor of your control to link the IMarksBase and IControl
   * @param pControl Ptr to the control */
  void AttachMarksControl(IControl* pControl) { mMarksControl = pControl; }

  /** Set the style of the marks. Resizes and redraws the control. */
  void SetMarkStyle(const IMarkStyle& style)
  {
    mMarkStyle = style;
    OnMarksChanged();
  }

  const IMarkStyle& GetMarkStyle() const { return mMarkStyle; }

  /** Set the labels, spread evenly from the start to the end of the track. Pass {} for no labels. Resizes and redraws the control. */
  void SetMarkLabels(const std::initializer_list<const char*>& labels)
  {
    mMarkLabels.Empty(true);

    for (auto& label : labels)
      mMarkLabels.Add(new WDL_String(label));

    OnMarksChanged();
  }

  int NMarkLabels() const { return mMarkLabels.GetSize(); }

  const char* GetMarkLabel(int labelIdx) const
  {
    const WDL_String* pStr = mMarkLabels.Get(labelIdx);
    return pStr ? pStr->Get() : "";
  }

  /** @return The position of the label at labelIdx along the track, from 0. to 1. */
  float GetMarkLabelPosition(int labelIdx) const
  {
    const int n = NMarkLabels();
    return n > 1 ? float(labelIdx) / float(n - 1) : 0.f;
  }

  /** @return The width and height of the largest label, measured with the label text */
  void GetMaxMarkLabelSize(const IGraphics& g, float& w, float& h) const
  {
    w = h = 0.f;

    for (int i = 0; i < NMarkLabels(); i++)
    {
      IRECT r;
      g.MeasureText(mMarkStyle.labelText, GetMarkLabel(i), r);
      w = std::max(w, r.W());
      h = std::max(h, r.H());
    }
  }

  /** @return How far the marks (and labels, if any) reach out from the edge of a radial track */
  float GetRadialMarksExtent(const IGraphics& g) const
  {
    float extent = mMarkStyle.NMarks() ? mMarkStyle.gap + std::max(mMarkStyle.majorLength, mMarkStyle.minorLength) : 0.f;

    if (NMarkLabels())
    {
      float w, h;
      GetMaxMarkLabelSize(g, w, h);
      extent = std::max(extent, mMarkStyle.gap + mMarkStyle.majorLength) + mMarkStyle.labelGap + std::max(w, h);
    }

    return extent;
  }

  /** @return How far the marks (and labels, if any) reach out from the edge of a linear track
   * @param dir The direction of the track
   * @param labelSide true for the side that has the labels (left of a vertical track, below a horizontal one), false for the other side */
  float GetLinearMarksExtent(const IGraphics& g, EDirection dir, bool labelSide) const
  {
    const bool hasMarks = mMarkStyle.NMarks() > 0 && (labelSide || mMarkStyle.bothSides);
    float extent = hasMarks ? mMarkStyle.gap + std::max(mMarkStyle.majorLength, mMarkStyle.minorLength) : 0.f;

    if (labelSide && NMarkLabels())
    {
      float w, h;
      GetMaxMarkLabelSize(g, w, h);
      extent = std::max(extent, mMarkStyle.gap + mMarkStyle.majorLength) + mMarkStyle.labelGap + (dir == EDirection::Vertical ? w : h);
    }

    return extent;
  }

  /** Draw marks around an arc. Angles are in degrees, clockwise from 12 o'clock, as IVKnobControl
   * @param cx, cy The centre of the arc
   * @param r The radius of the outer edge of the track, marks start mMarkStyle.gap outside it
   * @param a1, a2 The start and end angles of the track */
  void DrawRadialMarks(IGraphics& g, float cx, float cy, float r, float a1, float a2, const IBlend* pBlend = nullptr) const
  {
    const float rMin = r + mMarkStyle.gap;

    for (int i = 0; i < mMarkStyle.NMarks(); i++)
    {
      const bool major = mMarkStyle.IsMajor(i);
      const float angle = a1 + mMarkStyle.MarkPosition(i) * (a2 - a1);
      g.DrawRadialLine(mMarkStyle.color, cx, cy, angle, rMin, rMin + (major ? mMarkStyle.majorLength : mMarkStyle.minorLength), pBlend, major ? mMarkStyle.majorThickness : mMarkStyle.minorThickness);
    }
  }

  /** Draw the labels around an arc, outside the major marks. Arguments as DrawRadialMarks() */
  void DrawRadialLabels(IGraphics& g, float cx, float cy, float r, float a1, float a2, const IBlend* pBlend = nullptr) const
  {
    const IText text = mMarkStyle.labelText.WithAlign(EAlign::Center).WithVAlign(EVAlign::Middle);
    const float rLabels = r + mMarkStyle.gap + (mMarkStyle.NMarks() ? mMarkStyle.majorLength : 0.f) + mMarkStyle.labelGap;

    for (int i = 0; i < NMarkLabels(); i++)
    {
      const char* str = GetMarkLabel(i);
      IRECT textRect;
      g.MeasureText(text, str, textRect);
      const float hw = textRect.W() / 2.f, hh = textRect.H() / 2.f;

      const float angleRadians = DegToRad(a1 + GetMarkLabelPosition(i) * (a2 - a1) - 90.f);
      const float dx = std::cos(angleRadians), dy = std::sin(angleRadians);
      // Move the label out until the nearest point of its rectangle is at rLabels
      const float d = rLabels + hw * std::fabs(dx) + hh * std::fabs(dy);
      const float x = cx + d * dx, y = cy + d * dy;

      g.DrawText(text, str, IRECT(x - hw, y - hh, x + hw, y + hh), pBlend);
    }
  }

  /** Draw marks beside a straight track. A vertical track runs from its bottom (0.) to its top (1.), a horizontal track from its left (0.) to its right (1.)
   * The label side is left of a vertical track and below a horizontal one. Marks are drawn on the other side as well if mMarkStyle.bothSides is set
   * @param track The track; marks start mMarkStyle.gap outside its edges in the cross axis
   * @param dir The direction of the track */
  void DrawLinearMarks(IGraphics& g, const IRECT& track, EDirection dir, const IBlend* pBlend = nullptr) const
  {
    for (int i = 0; i < mMarkStyle.NMarks(); i++)
    {
      const bool major = mMarkStyle.IsMajor(i);
      const float length = major ? mMarkStyle.majorLength : mMarkStyle.minorLength;
      const float thickness = major ? mMarkStyle.majorThickness : mMarkStyle.minorThickness;
      const float pos = mMarkStyle.MarkPosition(i);

      if (dir == EDirection::Vertical)
      {
        const float y = track.B - pos * track.H();
        const float x1 = track.L - mMarkStyle.gap;
        g.DrawLine(mMarkStyle.color, x1 - length, y, x1, y, pBlend, thickness);

        if (mMarkStyle.bothSides)
        {
          const float x2 = track.R + mMarkStyle.gap;
          g.DrawLine(mMarkStyle.color, x2, y, x2 + length, y, pBlend, thickness);
        }
      }
      else
      {
        const float x = track.L + pos * track.W();
        const float y1 = track.B + mMarkStyle.gap;
        g.DrawLine(mMarkStyle.color, x, y1, x, y1 + length, pBlend, thickness);

        if (mMarkStyle.bothSides)
        {
          const float y2 = track.T - mMarkStyle.gap;
          g.DrawLine(mMarkStyle.color, x, y2 - length, x, y2, pBlend, thickness);
        }
      }
    }
  }

  /** Draw the labels beside a straight track, outside the major marks on the label side. Arguments as DrawLinearMarks() */
  void DrawLinearLabels(IGraphics& g, const IRECT& track, EDirection dir, const IBlend* pBlend = nullptr) const
  {
    const IText text = mMarkStyle.labelText.WithAlign(EAlign::Center).WithVAlign(EVAlign::Middle);
    const float offset = mMarkStyle.gap + (mMarkStyle.NMarks() ? mMarkStyle.majorLength : 0.f) + mMarkStyle.labelGap;

    for (int i = 0; i < NMarkLabels(); i++)
    {
      const char* str = GetMarkLabel(i);
      IRECT textRect;
      g.MeasureText(text, str, textRect);
      const float w = textRect.W(), h = textRect.H();
      const float pos = GetMarkLabelPosition(i);

      IRECT r;

      if (dir == EDirection::Vertical)
      {
        const float y = track.B - pos * track.H();
        const float x = track.L - offset;
        r = IRECT(x - w, y - h / 2.f, x, y + h / 2.f);
      }
      else
      {
        const float x = track.L + pos * track.W();
        const float y = track.B + offset;
        r = IRECT(x - w / 2.f, y, x + w / 2.f, y + h);
      }

      g.DrawText(text, str, r, pBlend);
    }
  }

protected:
  /** Called when the marks or labels change, so the control can update its layout */
  void OnMarksChanged()
  {
    if (mMarksControl && mMarksControl->GetUI())
    {
      mMarksControl->OnResize();
      mMarksControl->SetDirty(false);
    }
  }

  IControl* mMarksControl = nullptr;
  IMarkStyle mMarkStyle;
  WDL_PtrList<WDL_String> mMarkLabels;
};

/** A control that only draws marks and labels around an arc, for example behind a bitmap or SVG knob. It ignores the mouse.
 * Attach it before the knob, so that it is drawn underneath */
class IRadialMarksControl : public IControl
                          , public IMarksBase
{
public:
  /** Constructs an IRadialMarksControl
   * @param bounds The control's bounds. Labels must fit inside it
   * @param labels Labels, spread evenly from a1 to a2. Pass {} for no labels
   * @param style The style of the marks
   * @param a1, a2 The start and end angles, in degrees clockwise from 12 o'clock
   * @param trackBounds The bounds of the knob that the marks surround. If empty, the largest circle that leaves room for the marks inside bounds is used */
  IRadialMarksControl(const IRECT& bounds, const std::initializer_list<const char*>& labels = {}, const IMarkStyle& style = DEFAULT_MARK_STYLE,
                      float a1 = -135.f, float a2 = 135.f, const IRECT& trackBounds = IRECT())
  : IControl(bounds)
  , IMarksBase(style, labels)
  , mAngle1(a1)
  , mAngle2(a2)
  , mTrackBounds(trackBounds)
  {
    mIgnoreMouse = true;
    AttachMarksControl(this);
  }

  void Draw(IGraphics& g) override
  {
    const IRECT track = GetTrackBounds();
    const float r = std::min(track.W(), track.H()) / 2.f;
    DrawRadialMarks(g, track.MW(), track.MH(), r, mAngle1, mAngle2, &mBlend);
    DrawRadialLabels(g, track.MW(), track.MH(), r, mAngle1, mAngle2, &mBlend);
  }

  /** Set the bounds of the knob that the marks surround. Pass an empty IRECT to fit the marks inside the control's bounds */
  void SetTrackBounds(const IRECT& r)
  {
    mTrackBounds = r;
    SetDirty(false);
  }

  /** @return The bounds of the knob that the marks surround */
  IRECT GetTrackBounds() const
  {
    if (!mTrackBounds.Empty() || !GetUI())
      return mTrackBounds;

    const float size = std::min(mRECT.W(), mRECT.H()) - 2.f * GetRadialMarksExtent(*GetUI());
    return mRECT.GetCentredInside(std::max(size, 0.f));
  }

  void SetAngles(float a1, float a2)
  {
    mAngle1 = a1;
    mAngle2 = a2;
    SetDirty(false);
  }

protected:
  float mAngle1, mAngle2;
  IRECT mTrackBounds;
};

/** A control that only draws marks and labels beside a straight track, for example beside a bitmap slider. It ignores the mouse.
 * Attach it before the slider, so that it is drawn underneath */
class ILinearMarksControl : public IControl
                          , public IMarksBase
{
public:
  /** Constructs an ILinearMarksControl
   * @param bounds The control's bounds. Labels must fit inside it
   * @param dir The direction of the track
   * @param labels Labels, spread evenly from the start to the end of the track. Pass {} for no labels
   * @param style The style of the marks
   * @param trackBounds The bounds of the track the marks follow. If empty, a track that leaves room for the marks and labels inside bounds is used */
  ILinearMarksControl(const IRECT& bounds, EDirection dir = EDirection::Vertical, const std::initializer_list<const char*>& labels = {},
                      const IMarkStyle& style = DEFAULT_MARK_STYLE, const IRECT& trackBounds = IRECT())
  : IControl(bounds)
  , IMarksBase(style, labels)
  , mDirection(dir)
  , mTrackBounds(trackBounds)
  {
    mIgnoreMouse = true;
    AttachMarksControl(this);
  }

  void Draw(IGraphics& g) override
  {
    const IRECT track = GetTrackBounds();
    DrawLinearMarks(g, track, mDirection, &mBlend);
    DrawLinearLabels(g, track, mDirection, &mBlend);
  }

  /** Set the bounds of the track the marks follow. Pass an empty IRECT to fit the marks inside the control's bounds */
  void SetTrackBounds(const IRECT& r)
  {
    mTrackBounds = r;
    SetDirty(false);
  }

  /** @return The bounds of the track the marks follow */
  IRECT GetTrackBounds() const
  {
    if (!mTrackBounds.Empty() || !GetUI())
      return mTrackBounds;

    const IGraphics& g = *GetUI();
    const float labelSide = GetLinearMarksExtent(g, mDirection, true);
    const float otherSide = GetLinearMarksExtent(g, mDirection, false);
    float w, h;
    GetMaxMarkLabelSize(g, w, h);

    // Labels are centred on the ends of the track, so leave room for half a label at each end
    if (mDirection == EDirection::Vertical)
      return IRECT(mRECT.L + labelSide, mRECT.T + h / 2.f, mRECT.R - otherSide, mRECT.B - h / 2.f);
    else
      return IRECT(mRECT.L + w / 2.f, mRECT.T + otherSide, mRECT.R - w / 2.f, mRECT.B - labelSide);
  }

protected:
  EDirection mDirection;
  IRECT mTrackBounds;
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
