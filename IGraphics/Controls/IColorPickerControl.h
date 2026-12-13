/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

/**
 * @file
 * @ingroup SpecialControls
 * @copydoc IColorPickerControl
 */

#include <algorithm>
#include <cmath>
#include <cstring>

#include "IControl.h"

// N.B. not used here, but this header has always included it, and code that includes IControls.h and draws with NanoVG may rely on it
#ifdef IGRAPHICS_NANOVG
#include "nanovg.h"
#endif

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

/** A color picker popover that is drawn by IGraphics, to optionally override the platform color picker.
 * This is a special control that lives outside the main IGraphics control stack, like ITextEntryControl and IPopupMenuControl.
 * It can be added with IGraphics::AttachColorPickerControl(), after which IGraphics::PromptForColor() opens it instead of the platform picker.
 * It should not be used in the main control stack.
 *
 * The popover has a saturation/brightness square, a hue bar, an optional alpha (opacity) bar, a preview of the original and the new color,
 * and a field that shows the color as a hex code. Clicking the hex field edits it with the text entry (ITextEntryControl, if attached, otherwise the platform's).
 * Clicking the original color in the preview goes back to it.
 *
 * The callback passed to IGraphics::PromptForColor() is called every time the color changes, as it does with the macOS and web platform pickers.
 * Return, or clicking outside the popover, closes it and keeps the color. Escape closes it and goes back to the original color, calling the callback with it.
 *
 * It can also be used with the keyboard: Tab moves between the parts, the arrow keys change the focused part (hold Shift for bigger steps),
 * and Cmd/Ctrl+C and Cmd/Ctrl+V copy and paste the hex code. While it is open it is modal, and it is exposed to assistive technology as a group of sliders.
 *
 * N.B. the callback usually captures the control that opened the picker. If that control can be removed while the picker is open (other than by
 * IGraphics::RemoveAllControls(), which closes the picker), call Close() first.
 * @ingroup SpecialControls */
class IColorPickerControl : public IControl
{
public:
  /** The parts of the picker that can take the keyboard focus. Each has an accessible node */
  enum EItem
  {
    kSaturation = 0,
    kBrightness,
    kHue,
    kAlpha,
    kHex,
    kNumItems
  };

  /** Create a new IColorPickerControl
   * @param text The text style for the title and the hex code. Its text entry colors are used when the hex code is edited
   * @param showAlpha If \c true there is a bar to choose the opacity. Otherwise the alpha of the color that the picker is opened with is kept */
  IColorPickerControl(const IText& text = DEFAULT_TEXT, bool showAlpha = true)
  : IControl(IRECT())
  , mShowAlpha(showAlpha)
  {
    mText = text;
    mHide = true;
    mDblAsSingleClick = true; // quick clicks and drags in the square or bars should all count
    SetTextEntryLength(9);
  }

  /** Open the picker. If it is already open, it is reused, and the previous callback is no longer called.
   * Usually called by IGraphics::PromptForColor()
   * @param color The color to start with
   * @param str A title for the popover, or an empty string for none
   * @param func Called whenever the color changes
   * @param anchorArea The popover is placed beside this area, with an arrow pointing to it. An empty IRECT means it is centered in the UI */
  void CreateColorPicker(const IColor& color, const char* str, IColorPickerHandlerFunc func, const IRECT& anchorArea = IRECT())
  {
    IGraphics* pUI = GetUI();

    if (!mOpen)
      mPrevFocus = pUI->GetKeyboardFocus(&mPrevFocusNodeIdx);

    mOriginal = mColor = color;
    mColor.Clamp();
    mOriginal.Clamp();
    mHue = mSat = 0.f;
    UpdateHSVFromColor(mColor);
    mFunc = func;
    mTitle.Set(str ? str : "");
    mDragItem = -1;
    mFocusItem = kSaturation;
    mShowFocus = false;
    mOpen = true;

    Layout(anchorArea);
    Hide(false);
    pUI->SetAllControlsDirty();
    pUI->UpdateTooltips(); // disables them while the picker is open
    UpdateFocus();
  }

  /** Close the picker
   * @param revert If \c true the color goes back to the one that the picker was opened with, and the callback is called with it if it had changed */
  void Close(bool revert = false)
  {
    if (!mOpen)
      return;

    IGraphics* pUI = GetUI();

    // The hex code may be being edited
    if (pUI->GetControlInTextEntry() == this)
    {
      pUI->ClearInTextEntryControl();
      pUI->ForceEndUserEdit();
    }

    const bool reverted = revert && mColor != mOriginal;
    const IColor original = mOriginal;
    IColorPickerHandlerFunc func = std::move(mFunc);

    mFunc = nullptr;
    mOpen = false;
    mDragItem = -1;

    if (reverted)
      mColor = mOriginal;

    Hide(true);
    SetTargetAndDrawRECTs(IRECT());

    if (pUI->GetKeyboardFocus() == this)
    {
      const bool prevFocusExists = mPrevFocus && pUI->GetControlIdx(mPrevFocus) >= 0;
      pUI->SetKeyboardFocus(prevFocusExists ? mPrevFocus : nullptr, prevFocusExists ? mPrevFocusNodeIdx : 0, prevFocusExists && mShowFocus);
    }

    mPrevFocus = nullptr;
    pUI->SetAllControlsDirty();
    pUI->UpdateTooltips();

    // N.B. the callback can open another picker or remove this control, so nothing should follow it
    if (reverted && func)
      func(original);
  }

  /** @return \c true if the picker is on screen */
  bool IsOpen() const { return mOpen; }

  /** @return The color that is currently chosen */
  IColor GetColor() const { return mColor; }

  /** @return The color that the picker was opened with */
  IColor GetOriginalColor() const { return mOriginal; }

  /** Set the color while the picker is open, as if the user had chosen it. The callback is called if it changes */
  void SetColor(const IColor& color) { SetColorFromUser(color); }

  /** @return The area of the popover's background (not including its arrow or shadow) */
  const IRECT& GetPanelBounds() const { return mPanel; }

  /** @return The area of a part of the picker. kSaturation and kBrightness are both the square. Empty if the part is not shown */
  IRECT GetItemBounds(EItem item) const
  {
    switch (item)
    {
      case kSaturation:
      case kBrightness: return mSVBounds;
      case kHue: return mHueBounds;
      case kAlpha: return mShowAlpha ? mAlphaBounds : IRECT();
      case kHex: return mHexBounds;
      default: return IRECT();
    }
  }

  /** @return The area of the preview of the original color, which goes back to it when clicked */
  IRECT GetOriginalPreviewBounds() const { return mPreviewBounds.FracRectHorizontal(0.5f); }

  /** @return The area of the preview of the new color */
  IRECT GetNewPreviewBounds() const { return mPreviewBounds.FracRectHorizontal(0.5f, true); }

  /** Set whether there is a bar to choose the opacity. Takes effect the next time the picker is opened */
  void SetShowAlpha(bool show) { mShowAlpha = show; }

  /** Call this to set the color of the popover's background */
  void SetPanelColor(const IColor& color) { mPanelColor = color; }
  /** Call this to set the color of the outline of the popover */
  void SetPanelBorderColor(const IColor& color) { mPanelBorderColor = color; }
  /** Call this to set the background color of the hex field */
  void SetFieldColor(const IColor& color) { mFieldColor = color; }
  /** Call this to set the color of the thin outlines of the square, the bars, the preview and the hex field */
  void SetFrameColor(const IColor& color) { mFrameColor = color; }
  /** Call this to set the color that shows which part has the keyboard focus */
  void SetFocusColor(const IColor& color) { mFocusColor = color; }

  //IControl
  void Draw(IGraphics& g) override
  {
    if (!mOpen)
      return;

    DrawPanel(g);

    if (mTitle.GetLength())
    {
      IText text = mText;
      text.mAlign = EAlign::Near;
      text.mVAlign = EVAlign::Middle;
      g.DrawText(text, mTitle.Get(), mTitleBounds);
    }

    DrawSaturationBrightness(g);
    DrawHueBar(g);

    if (mShowAlpha)
      DrawAlphaBar(g);

    DrawPreview(g);
    DrawHexField(g);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (!mOpen)
      return;

    if (!PanelContains(x, y))
    {
      Close();
      return;
    }

    mShowFocus = false;

    if (GetOriginalPreviewBounds().Contains(x, y))
    {
      SetColorFromUser(mOriginal);
      return;
    }

    const int item = GetItemAt(x, y);

    if (item < 0)
      return;

    mFocusItem = item;
    UpdateFocus();
    SetDirty(false);

    if (item == kHex)
    {
      OpenHexEntry();
    }
    else
    {
      mDragItem = item;
      SetFromPosition(item, x, y);
    }
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mOpen && mDragItem >= 0)
      SetFromPosition(mDragItem, x, y);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override
  {
    mDragItem = -1;
  }

  bool OnKeyDown(float x, float y, const IKeyPress& key) override
  {
    if (!mOpen)
      return false;

    if (key.C && !key.A && !key.S && key.VK == kVK_C)
    {
      WDL_String str;
      GetHexStr(str);
      GetUI()->SetTextInClipboard(str.Get());
      return true;
    }

    if (key.C && !key.A && !key.S && key.VK == kVK_V)
    {
      WDL_String str;
      IColor color;

      if (GetUI()->GetTextFromClipboard(str) && ParseHexStr(str.Get(), color))
        SetColorFromUser(color);

      return true;
    }

    // Other shortcuts go through, so that those of the host still work while the picker is open
    if (key.C || key.A)
      return false;

    const float step = key.S ? 10.f : 1.f;

    switch (key.VK)
    {
      case kVK_ESCAPE:
        Close(true);
        return true;
      case kVK_RETURN:
        if (mFocusItem == kHex)
          OpenHexEntry();
        else
          Close();
        return true;
      case kVK_SPACE:
        if (mFocusItem != kHex)
          return false;
        OpenHexEntry();
        return true;
      case kVK_TAB:
        MoveFocus(key.S ? -1 : 1);
        return true;
      case kVK_LEFT:
      case kVK_RIGHT:
      case kVK_UP:
      case kVK_DOWN:
      {
        if (mFocusItem == kHex)
          return false;

        const bool positive = key.VK == kVK_RIGHT || key.VK == kVK_UP;
        int item = mFocusItem;

        // In the square, left and right change the saturation, up and down the brightness
        if (item == kSaturation || item == kBrightness)
          item = (key.VK == kVK_LEFT || key.VK == kVK_RIGHT) ? kSaturation : kBrightness;

        ShowFocus();
        StepItem(item, positive ? step : -step);
        return true;
      }
      case kVK_HOME:
      case kVK_END:
        if (mFocusItem == kHex)
          return false;
        ShowFocus();
        SetItemValue(mFocusItem, key.VK == kVK_HOME ? 0. : GetItemMax(mFocusItem));
        return true;
      default:
        return false;
    }
  }

  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    IColor color;

    if (mOpen && ParseHexStr(str, color))
      SetColorFromUser(color);
    else
      SetDirty(false);
  }

  void GetAccessibleNodes(IAccessibleNodeList& nodes) override
  {
    if (!mOpen)
      return;

    WDL_String hexStr;
    GetHexStr(hexStr);

    IAccessibleNode group;
    group.role = EAccessibleRole::Group;
    group.label.Set(mTitle.GetLength() ? mTitle.Get() : "Color picker");
    group.valueText.Set(hexStr.Get());
    group.bounds = mPanel;
    nodes.push_back(group);

    for (int item = 0; item < kNumItems; item++)
    {
      if (!ItemIsShown(item))
        continue;

      IAccessibleNode node;
      node.bounds = GetItemBounds(static_cast<EItem>(item));
      node.focusable = true;

      if (item == kHex)
      {
        node.role = EAccessibleRole::TextInput;
        node.label.Set("Hex");
        node.valueText.Set(hexStr.Get());
      }
      else
      {
        static const char* labels[] = {"Saturation", "Brightness", "Hue", "Opacity"};
        node.role = EAccessibleRole::Slider;
        node.label.Set(labels[item]);
        node.hasNumericValue = true;
        node.min = 0.;
        node.max = GetItemMax(item);
        node.step = 1.;
        node.value = GetItemValue(item);
        node.valueText.SetFormatted(32, item == kHue ? "%d degrees" : "%d%%", static_cast<int>(std::lround(node.value)));
      }

      nodes.push_back(node);
    }
  }

  bool OnAccessibleAction(EAccessibleAction action, int nodeIdx = 0, double value = 1.) override
  {
    const int item = GetItemForNodeIdx(nodeIdx);

    if (!mOpen || item < 0)
      return false;

    switch (action)
    {
      case EAccessibleAction::Focus:
        mFocusItem = item;
        UpdateFocus();
        SetDirty(false);
        return true;
      case EAccessibleAction::Click:
        if (item != kHex)
          return false;
        OpenHexEntry();
        return true;
      case EAccessibleAction::Increment:
      case EAccessibleAction::Decrement:
        if (item == kHex)
          return false;
        StepItem(item, static_cast<float>(action == EAccessibleAction::Increment ? value : -value));
        return true;
      case EAccessibleAction::SetValue:
        if (item == kHex)
          return false;
        SetItemValue(item, value);
        return true;
      default:
        return false;
    }
  }

  /** Get the color as a hex code: "#RRGGBB", followed by the alpha if it is shown and the color isn't opaque */
  void GetHexStr(WDL_String& str) const
  {
    if (mShowAlpha && mColor.A != 255)
      str.SetFormatted(16, "#%02X%02X%02X%02X", mColor.R, mColor.G, mColor.B, mColor.A);
    else
      str.SetFormatted(16, "#%02X%02X%02X", mColor.R, mColor.G, mColor.B);
  }

  /** Parse a hex code. The # is optional, and it can have 3 (RGB), 4 (RGBA), 6 (RRGGBB) or 8 (RRGGBBAA) digits
   * @return \c false if the string isn't a hex code */
  static bool ParseHexStr(const char* str, IColor& color)
  {
    if (!str)
      return false;

    while (*str == ' ' || *str == '\t')
      str++;

    if (*str == '#')
      str++;

    int digits[8];
    int nDigits = 0;

    for (; *str && *str != ' ' && *str != '\t'; str++)
    {
      const char c = *str;
      int d;

      if (c >= '0' && c <= '9') d = c - '0';
      else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
      else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
      else return false;

      if (nDigits == 8)
        return false;

      digits[nDigits++] = d;
    }

    for (; *str; str++)
    {
      if (*str != ' ' && *str != '\t')
        return false;
    }

    switch (nDigits)
    {
      case 3:
      case 4:
        color = IColor(nDigits == 4 ? digits[3] * 17 : 255, digits[0] * 17, digits[1] * 17, digits[2] * 17);
        return true;
      case 6:
      case 8:
        color = IColor(nDigits == 8 ? digits[6] * 16 + digits[7] : 255, digits[0] * 16 + digits[1], digits[2] * 16 + digits[3], digits[4] * 16 + digits[5]);
        return true;
      default:
        return false;
    }
  }

protected:
  enum EArrowSide { kArrowNone, kArrowTop, kArrowBottom, kArrowLeft, kArrowRight };

  /** Override this method to change the background, outline and shadow of the popover */
  virtual void DrawPanel(IGraphics& g)
  {
    g.DrawFastDropShadow(mPanel, mRECT, 2.f, mRoundness, mDropShadowSize);
    PathPanel(g);
    g.PathFill(mPanelColor, IFillOptions(true));
    g.PathStroke(mPanelBorderColor, 1.f);
  }

  /** Override this method to change the way a thumb (the marker in the square or on a bar) is drawn
   * @param fill The color inside the thumb
   * @param focused \c true if the thumb has the keyboard focus and the focus should be shown */
  virtual void DrawThumb(IGraphics& g, float cx, float cy, float r, const IColor& fill, bool focused)
  {
    if (fill.A < 255)
      g.FillCircle(COLOR_WHITE, cx, cy, r);

    g.FillCircle(fill, cx, cy, r);
    g.DrawCircle(IColor(90, 0, 0, 0), cx, cy, r + 0.5f, nullptr, 1.f);
    g.DrawCircle(COLOR_WHITE, cx, cy, r - 1.f, nullptr, 2.f);

    if (focused)
      g.DrawCircle(mFocusColor, cx, cy, r + 2.5f, nullptr, 2.f);
  }

  /** Draw a checkerboard in a rounded rectangle, to show through colors that are not opaque */
  void DrawCheckerboard(IGraphics& g, const IRECT& r, float radius, float cellSize = 6.f)
  {
    g.PathClear();
    g.PathRoundRect(r, radius);
    g.PathFill(mCheckerLightColor);

    const int nCols = std::max(1, static_cast<int>(std::round(r.W() / cellSize)));
    const int nRows = std::max(1, static_cast<int>(std::round(r.H() / cellSize)));
    const float w = r.W() / nCols;
    const float h = r.H() / nRows;
    const float cr = std::min(radius, std::min(w, h));

    for (int row = 0; row < nRows; row++)
    {
      for (int col = (row + 1) % 2; col < nCols; col += 2)
      {
        const IRECT cell = IRECT::MakeXYWH(r.L + col * w, r.T + row * h, w, h);
        const bool left = col == 0, right = col == nCols - 1, top = row == 0, bottom = row == nRows - 1;
        g.PathClear();
        g.PathRoundRect(cell, top && left ? cr : 0.f, top && right ? cr : 0.f, bottom && left ? cr : 0.f, bottom && right ? cr : 0.f);
        g.PathFill(mCheckerDarkColor);
      }
    }
  }

  IRECT mPanel; // The popover's background, not including the arrow
  IRECT mTitleBounds;
  IRECT mSVBounds;
  IRECT mHueBounds;
  IRECT mAlphaBounds;
  IRECT mPreviewBounds;
  IRECT mHexBounds;
  EArrowSide mArrowSide = kArrowNone;
  float mArrowPos = 0.f; // The x (top/bottom) or y (left/right) position of the tip of the arrow

  IColor mPanelColor = IColor(255, 250, 250, 250);
  IColor mPanelBorderColor = IColor(50, 0, 0, 0);
  IColor mFieldColor = COLOR_WHITE;
  IColor mFrameColor = IColor(40, 0, 0, 0);
  IColor mFocusColor = IColor(255, 0, 122, 255);
  IColor mCheckerLightColor = COLOR_WHITE;
  IColor mCheckerDarkColor = IColor(255, 204, 204, 204);

  float mWidth = 232.f; // The width of the popover
  float mPadding = 12.f;
  float mSVHeight = 150.f; // The height of the saturation/brightness square, if there is room
  float mBarHeight = 12.f;
  float mRowHeight = 26.f; // The height of the preview and the hex field
  float mRoundness = 8.f;
  float mArrowSize = 8.f;
  float mDropShadowSize = 10.f;

private:
  static constexpr float kGap = 10.f; // The space between the parts
  static constexpr float kMargin = 4.f; // The space that is kept between the popover and the edge of the UI
  static constexpr float kMinSVHeight = 50.f;

  float GetThumbRadius() const { return mBarHeight * 0.5f + 2.f; }

  bool ItemIsShown(int item) const { return item >= 0 && item < kNumItems && (item != kAlpha || mShowAlpha); }

  int GetNodeIdx(int item) const
  {
    int nodeIdx = 1; // The first node is the group

    for (int i = 0; i < item; i++)
      nodeIdx += ItemIsShown(i);

    return nodeIdx;
  }

  int GetItemForNodeIdx(int nodeIdx) const
  {
    for (int item = 0; item < kNumItems; item++)
    {
      if (ItemIsShown(item) && GetNodeIdx(item) == nodeIdx)
        return item;
    }

    return -1;
  }

  void UpdateFocus()
  {
    // N.B. the focus is drawn by the picker, so there is no need for a focus ring
    GetUI()->SetKeyboardFocus(this, GetNodeIdx(mFocusItem), false);
  }

  void ShowFocus()
  {
    if (!mShowFocus)
    {
      mShowFocus = true;
      SetDirty(false);
    }
  }

  void MoveFocus(int direction)
  {
    // The square is one stop, though it has a node for each of its axes
    const int stops[] = {kSaturation, kHue, kAlpha, kHex};
    const int nStops = 4;
    int current = 0;

    for (int i = 0; i < nStops; i++)
    {
      if (stops[i] == (mFocusItem == kBrightness ? kSaturation : mFocusItem))
        current = i;
    }

    int next = current;

    do
    {
      next = (next + direction + nStops) % nStops;
    } while (!ItemIsShown(stops[next]));

    mFocusItem = stops[next];
    mShowFocus = true;
    UpdateFocus();
    SetDirty(false);
  }

  bool PanelContains(float x, float y) const
  {
    if (mPanel.Contains(x, y))
      return true;

    // The arrow
    const float s = mArrowSize;

    switch (mArrowSide)
    {
      case kArrowTop: return IRECT(mArrowPos - s, mPanel.T - s, mArrowPos + s, mPanel.T).Contains(x, y);
      case kArrowBottom: return IRECT(mArrowPos - s, mPanel.B, mArrowPos + s, mPanel.B + s).Contains(x, y);
      case kArrowLeft: return IRECT(mPanel.L - s, mArrowPos - s, mPanel.L, mArrowPos + s).Contains(x, y);
      case kArrowRight: return IRECT(mPanel.R, mArrowPos - s, mPanel.R + s, mArrowPos + s).Contains(x, y);
      default: return false;
    }
  }

  /** @return The part at a position, or -1. The thumbs overhang the square and the bars, so a little more than their area counts */
  int GetItemAt(float x, float y) const
  {
    const float overhang = GetThumbRadius() - mBarHeight * 0.5f + 2.f;

    if (mSVBounds.GetPadded(overhang).Contains(x, y))
      return kSaturation;

    if (mHueBounds.GetPadded(overhang).Contains(x, y))
      return kHue;

    if (mShowAlpha && mAlphaBounds.GetPadded(overhang).Contains(x, y))
      return kAlpha;

    if (mHexBounds.Contains(x, y))
      return kHex;

    return -1;
  }

  /** @return The range of x positions that the center of a bar's thumb travels along. The ends of the bar are under the thumb at its extremes */
  void GetBarTravel(const IRECT& bar, float& start, float& length) const
  {
    start = bar.L + bar.H() * 0.5f;
    length = std::max(1.f, bar.W() - bar.H());
  }

  void SetFromPosition(int item, float x, float y)
  {
    switch (item)
    {
      case kSaturation:
      case kBrightness:
      {
        mSat = Clip((x - mSVBounds.L) / std::max(1.f, mSVBounds.W()), 0.f, 1.f);
        mVal = 1.f - Clip((y - mSVBounds.T) / std::max(1.f, mSVBounds.H()), 0.f, 1.f);
        break;
      }
      case kHue:
      case kAlpha:
      {
        float start, length;
        GetBarTravel(item == kHue ? mHueBounds : mAlphaBounds, start, length);
        const float pos = Clip((x - start) / length, 0.f, 1.f);

        if (item == kHue)
          mHue = pos;
        else
          mAlpha = pos;
        break;
      }
      default:
        return;
    }

    ApplyHSV();
  }

  /** @return The value of a part in the units that are used for accessibility and keyboard steps: degrees for hue, otherwise percent */
  double GetItemValue(int item) const
  {
    switch (item)
    {
      case kSaturation: return mSat * 100.;
      case kBrightness: return mVal * 100.;
      case kHue: return mHue * 360.;
      case kAlpha: return mAlpha * 100.;
      default: return 0.;
    }
  }

  double GetItemMax(int item) const { return item == kHue ? 360. : 100.; }

  void StepItem(int item, float steps)
  {
    SetItemValue(item, std::round(GetItemValue(item)) + steps);
  }

  void SetItemValue(int item, double value)
  {
    const float v = static_cast<float>(Clip(value, 0., GetItemMax(item)) / GetItemMax(item));

    switch (item)
    {
      case kSaturation: mSat = v; break;
      case kBrightness: mVal = v; break;
      case kHue: mHue = v; break;
      case kAlpha: mAlpha = v; break;
      default: return;
    }

    ApplyHSV();
  }

  void OpenHexEntry()
  {
    WDL_String str;
    GetHexStr(str);
    GetUI()->CreateTextEntry(*this, mText, mHexBounds, str.Get());
  }

  /** Make the color from the hue, saturation, brightness and alpha, and tell the callback if it has changed */
  void ApplyHSV()
  {
    const int alpha = mShowAlpha ? static_cast<int>(std::lround(mAlpha * 255.f)) : mOriginal.A;
    SetDirty(false);
    UpdateColor(HSVToColor(mHue, mSat, mVal, alpha));
  }

  /** Set the color exactly, e.g. from a hex code, keeping the hue and saturation where the color doesn't define them */
  void SetColorFromUser(IColor color)
  {
    color.Clamp();

    if (!mShowAlpha)
      color.A = mOriginal.A;

    UpdateHSVFromColor(color);
    SetDirty(false);
    UpdateColor(color);
  }

  void UpdateColor(const IColor& color)
  {
    if (mColor == color)
      return;

    mColor = color;

    // N.B. the callback can open another picker or remove this control, so nothing should follow it
    if (mFunc)
    {
      IColorPickerHandlerFunc func = mFunc;
      func(color);
    }
  }

  void UpdateHSVFromColor(const IColor& color)
  {
    const float r = color.R / 255.f;
    const float g = color.G / 255.f;
    const float b = color.B / 255.f;
    const float max = std::max(r, std::max(g, b));
    const float min = std::min(r, std::min(g, b));
    const float delta = max - min;

    mAlpha = color.A / 255.f;
    mVal = max;

    // Black has no saturation and grays have no hue, so they are left as they were
    if (max <= 0.f)
      return;

    mSat = delta / max;

    if (delta <= 0.f)
      return;

    float h;

    if (max == r)
      h = (g - b) / delta;
    else if (max == g)
      h = 2.f + (b - r) / delta;
    else
      h = 4.f + (r - g) / delta;

    h /= 6.f;
    mHue = h < 0.f ? h + 1.f : h;
  }

  static IColor HSVToColor(float h, float s, float v, int alpha)
  {
    h = std::fmod(h, 1.f);

    if (h < 0.f)
      h += 1.f;

    const float hh = h * 6.f;
    const int sector = static_cast<int>(std::floor(hh)) % 6;
    const float f = hh - std::floor(hh);
    const float p = v * (1.f - s);
    const float q = v * (1.f - s * f);
    const float t = v * (1.f - s * (1.f - f));
    float r, g, b;

    switch (sector)
    {
      case 0: r = v; g = t; b = p; break;
      case 1: r = q; g = v; b = p; break;
      case 2: r = p; g = v; b = t; break;
      case 3: r = p; g = q; b = v; break;
      case 4: r = t; g = p; b = v; break;
      default: r = v; g = p; b = q; break;
    }

    auto toInt = [](float c) { return static_cast<int>(std::lround(Clip(c, 0.f, 1.f) * 255.f)); };
    return IColor(alpha, toInt(r), toInt(g), toInt(b));
  }

  /** Work out the size and position of the popover and its parts */
  void Layout(const IRECT& anchorArea)
  {
    const IRECT avail = GetUI()->GetBounds().GetPadded(-kMargin);
    const float titleHeight = mTitle.GetLength() ? mText.mSize + 4.f : 0.f;
    const float alphaHeight = mShowAlpha ? kGap + mBarHeight : 0.f;
    const float fixedHeight = 2.f * mPadding + (titleHeight > 0.f ? titleHeight + 6.f : 0.f) + kGap + mBarHeight + alphaHeight + 12.f + mRowHeight;
    const float svHeight = Clip(avail.H() - fixedHeight, kMinSVHeight, mSVHeight);
    const float w = mWidth;
    const float h = fixedHeight + svHeight;

    PlacePanel(anchorArea, avail, w, h);

    const IRECT inner = mPanel.GetPadded(-mPadding);
    float y = inner.T;

    mTitleBounds = IRECT();

    if (titleHeight > 0.f)
    {
      mTitleBounds = IRECT(inner.L, y, inner.R, y + titleHeight);
      y += titleHeight + 6.f;
    }

    mSVBounds = IRECT(inner.L, y, inner.R, y + svHeight);
    y = mSVBounds.B + kGap;
    mHueBounds = IRECT(inner.L, y, inner.R, y + mBarHeight);
    y = mHueBounds.B;
    mAlphaBounds = IRECT();

    if (mShowAlpha)
    {
      y += kGap;
      mAlphaBounds = IRECT(inner.L, y, inner.R, y + mBarHeight);
      y = mAlphaBounds.B;
    }

    y += 12.f;
    const IRECT row(inner.L, y, inner.R, y + mRowHeight);
    mPreviewBounds = row.GetFromLeft(56.f);
    mHexBounds = row.GetReducedFromLeft(64.f);

    // The drawing area includes the arrow and the shadow
    IRECT bounds = mPanel;

    switch (mArrowSide)
    {
      case kArrowTop: bounds.T -= mArrowSize; break;
      case kArrowBottom: bounds.B += mArrowSize; break;
      case kArrowLeft: bounds.L -= mArrowSize; break;
      case kArrowRight: bounds.R += mArrowSize; break;
      default: break;
    }

    SetTargetAndDrawRECTs(bounds.GetPadded(mDropShadowSize));
  }

  /** Put the popover beside the anchor area: below it if there is room, otherwise above, to the right or to the left. If none of those fit it is centered */
  void PlacePanel(const IRECT& anchorArea, const IRECT& avail, float w, float h)
  {
    const IRECT& a = anchorArea;
    const float gap = mArrowSize + 2.f;
    auto clampX = [&](float x) { return Clip(x, avail.L, std::max(avail.L, avail.R - w)); };
    auto clampY = [&](float y) { return Clip(y, avail.T, std::max(avail.T, avail.B - h)); };

    mArrowSide = kArrowNone;

    if (!a.Empty() && avail.ContainsEdge(a.MW(), a.MH()))
    {
      if (a.B + gap + h <= avail.B)
      {
        mPanel = IRECT::MakeXYWH(clampX(a.MW() - w * 0.5f), a.B + gap, w, h);
        mArrowSide = kArrowTop;
      }
      else if (a.T - gap - h >= avail.T)
      {
        mPanel = IRECT::MakeXYWH(clampX(a.MW() - w * 0.5f), a.T - gap - h, w, h);
        mArrowSide = kArrowBottom;
      }
      else if (a.R + gap + w <= avail.R)
      {
        mPanel = IRECT::MakeXYWH(a.R + gap, clampY(a.MH() - h * 0.5f), w, h);
        mArrowSide = kArrowLeft;
      }
      else if (a.L - gap - w >= avail.L)
      {
        mPanel = IRECT::MakeXYWH(a.L - gap - w, clampY(a.MH() - h * 0.5f), w, h);
        mArrowSide = kArrowRight;
      }
    }

    const float inset = mRoundness + mArrowSize;

    switch (mArrowSide)
    {
      case kArrowTop:
      case kArrowBottom:
        mArrowPos = Clip(a.MW(), mPanel.L + inset, mPanel.R - inset);
        break;
      case kArrowLeft:
      case kArrowRight:
        mArrowPos = Clip(a.MH(), mPanel.T + inset, mPanel.B - inset);
        break;
      default:
        mPanel = IRECT::MakeXYWH(clampX(avail.MW() - w * 0.5f), clampY(avail.MH() - h * 0.5f), w, h);
        break;
    }
  }

  /** Add the outline of the popover's background, including its arrow, to the path */
  void PathPanel(IGraphics& g)
  {
    const IRECT& r = mPanel;
    const float rad = mRoundness;
    const float s = mArrowSize;
    const float a = mArrowPos;

    g.PathClear();
    g.PathMoveTo(r.L + rad, r.T);

    if (mArrowSide == kArrowTop)
    {
      g.PathLineTo(a - s, r.T);
      g.PathLineTo(a, r.T - s);
      g.PathLineTo(a + s, r.T);
    }

    g.PathArc(r.R - rad, r.T + rad, rad, 0.f, 90.f);

    if (mArrowSide == kArrowRight)
    {
      g.PathLineTo(r.R, a - s);
      g.PathLineTo(r.R + s, a);
      g.PathLineTo(r.R, a + s);
    }

    g.PathArc(r.R - rad, r.B - rad, rad, 90.f, 180.f);

    if (mArrowSide == kArrowBottom)
    {
      g.PathLineTo(a + s, r.B);
      g.PathLineTo(a, r.B + s);
      g.PathLineTo(a - s, r.B);
    }

    g.PathArc(r.L + rad, r.B - rad, rad, 180.f, 270.f);

    if (mArrowSide == kArrowLeft)
    {
      g.PathLineTo(r.L, a + s);
      g.PathLineTo(r.L - s, a);
      g.PathLineTo(r.L, a - s);
    }

    g.PathArc(r.L + rad, r.T + rad, rad, 270.f, 360.f);
    g.PathClose();
  }

  bool ItemShowsFocus(int item) const
  {
    if (!mShowFocus)
      return false;

    if (item == kSaturation)
      return mFocusItem == kSaturation || mFocusItem == kBrightness;

    return mFocusItem == item;
  }

  void DrawSaturationBrightness(IGraphics& g)
  {
    const IRECT& r = mSVBounds;
    const float rad = 4.f;

    g.PathClear();
    g.PathRoundRect(r, rad);
    g.PathFill(IPattern::CreateLinearGradient(r, EDirection::Horizontal, {{COLOR_WHITE, 0.f}, {HSVToColor(mHue, 1.f, 1.f, 255), 1.f}}), IFillOptions(true));
    g.PathFill(IPattern::CreateLinearGradient(r, EDirection::Vertical, {{IColor(0, 0, 0, 0), 0.f}, {COLOR_BLACK, 1.f}}), IFillOptions(true));
    g.PathStroke(mFrameColor, 1.f);

    IColor opaque = mColor;
    opaque.A = 255;
    DrawThumb(g, r.L + mSat * r.W(), r.T + (1.f - mVal) * r.H(), GetThumbRadius() - 1.f, opaque, ItemShowsFocus(kSaturation));
  }

  void DrawHueBar(IGraphics& g)
  {
    const IRECT& r = mHueBounds;
    const float rad = r.H() * 0.5f;
    float start, length;
    GetBarTravel(r, start, length);

    // Six gradients between the primary and secondary colors. The ends of the bar are red, like the ends of the travel
    const int nSegs = 6;

    for (int i = 0; i < nSegs; i++)
    {
      const float x1 = start + length * i / nSegs;
      const float x2 = start + length * (i + 1) / nSegs;
      const bool first = i == 0, last = i == nSegs - 1;
      // Each segment overlaps the next a little, so that no seam shows between them
      const IRECT seg(first ? r.L : x1, r.T, last ? r.R : x2 + 1.f, r.B);
      const IColor c1 = HSVToColor(static_cast<float>(i) / nSegs, 1.f, 1.f, 255);
      const IColor c2 = HSVToColor(static_cast<float>(i + 1) / nSegs, 1.f, 1.f, 255);

      g.PathClear();
      g.PathRoundRect(seg, first ? rad : 0.f, last ? rad : 0.f, first ? rad : 0.f, last ? rad : 0.f);
      g.PathFill(IPattern::CreateLinearGradient(x1, r.MH(), x2, r.MH(), {{c1, 0.f}, {c2, 1.f}}));
    }

    g.PathClear();
    g.PathRoundRect(r, rad);
    g.PathStroke(mFrameColor, 1.f);

    DrawThumb(g, start + mHue * length, r.MH(), GetThumbRadius(), HSVToColor(mHue, 1.f, 1.f, 255), ItemShowsFocus(kHue));
  }

  void DrawAlphaBar(IGraphics& g)
  {
    const IRECT& r = mAlphaBounds;
    const float rad = r.H() * 0.5f;
    float start, length;
    GetBarTravel(r, start, length);

    DrawCheckerboard(g, r, rad, r.H() * 0.5f);

    IColor opaque = mColor;
    opaque.A = 255;
    g.PathClear();
    g.PathRoundRect(r, rad);
    g.PathFill(IPattern::CreateLinearGradient(start, r.MH(), start + length, r.MH(), {{opaque.WithOpacity(0.f), 0.f}, {opaque, 1.f}}), IFillOptions(true));
    g.PathStroke(mFrameColor, 1.f);

    DrawThumb(g, start + mAlpha * length, r.MH(), GetThumbRadius(), mColor, ItemShowsFocus(kAlpha));
  }

  void DrawPreview(IGraphics& g)
  {
    const float rad = 4.f;
    const IRECT original = GetOriginalPreviewBounds();
    const IRECT current = GetNewPreviewBounds();

    if (mOriginal.A < 255 || mColor.A < 255)
      DrawCheckerboard(g, mPreviewBounds, rad);

    g.PathClear();
    g.PathRoundRect(original, rad, 0.f, rad, 0.f);
    g.PathFill(mOriginal);
    g.PathClear();
    g.PathRoundRect(current, 0.f, rad, 0.f, rad);
    g.PathFill(mColor);
    g.PathClear();
    g.PathRoundRect(mPreviewBounds, rad);
    g.PathStroke(mFrameColor, 1.f);
  }

  void DrawHexField(IGraphics& g)
  {
    const float rad = 4.f;
    const bool focused = ItemShowsFocus(kHex);

    g.PathClear();
    g.PathRoundRect(mHexBounds, rad);
    g.PathFill(mFieldColor, IFillOptions(true));
    g.PathStroke(focused ? mFocusColor : mFrameColor, focused ? 2.f : 1.f);

    // While the hex code is edited, the text entry covers the field
    if (GetUI()->GetControlInTextEntry() == this)
      return;

    WDL_String str;
    GetHexStr(str);
    IText text = mText;
    text.mAlign = EAlign::Center;
    text.mVAlign = EVAlign::Middle;
    g.DrawText(text, str.Get(), mHexBounds);
  }

  IColor mOriginal; // The color that the picker was opened with
  IColor mColor; // The color that is chosen
  float mHue = 0.f; // 0-1. The hue, saturation and brightness are kept separately from mColor, so that e.g. the hue stays put when the color is gray
  float mSat = 0.f;
  float mVal = 0.f;
  float mAlpha = 1.f;
  IColorPickerHandlerFunc mFunc = nullptr;
  WDL_String mTitle;
  bool mOpen = false;
  bool mShowAlpha = true;
  int mDragItem = -1; // The part that the mouse is dragging, or -1
  int mFocusItem = kSaturation; // The part that has the keyboard focus
  bool mShowFocus = false; // Set when the keyboard is used, so that the focus is shown

  IControl* mPrevFocus = nullptr; // The control that had the keyboard focus before the picker opened
  int mPrevFocusNodeIdx = 0;
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
