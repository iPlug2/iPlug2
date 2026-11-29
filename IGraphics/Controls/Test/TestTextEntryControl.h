/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

/**
 * @file
 * @copydoc TestTextEntryControl
 */

#include "IControl.h"

/** Control to test text entry, in particular the accessibility of the text entry drawn by IGraphics (ITextEntryControl).
 * It has three fields with different alignments, the last of which edits a parameter, and a button that switches between the IGraphics and the platform text entry.
 * The fields can be opened with the mouse, with the keyboard (Tab to a field, then Space/Return) or by assistive technology.
 *   @ingroup TestControls */
class TestTextEntryControl : public IControl
{
  static constexpr int kNumFields = 3;
  static constexpr int kToggleNode = kNumFields + 1;

public:
  TestTextEntryControl(const IRECT& bounds, int paramIdx)
  : IControl(bounds, {kNoParameter, kNoParameter, paramIdx})
  {
    SetTooltip("TestTextEntryControl");
    SetTextEntryLength(64);
    mAccessibleRole = EAccessibleRole::Group;
    mAccessibleLabel.Set("Text entry test");

    mStrs[0].Set("Hello world");
    mStrs[1].Set("caf\xC3\xA9 \xF0\x9D\x84\x9E na\xC3\xAFve"); // UTF-8, with characters outside ASCII and outside the BMP
  }

  void OnAttached() override
  {
    SetUseIGraphicsTextEntry(true);
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(COLOR_WHITE, mRECT);

    const IText infoText {14.f, COLOR_DARK_GRAY, nullptr, EAlign::Near, EVAlign::Top};
    g.DrawText(infoText, "Click a field to edit it, or Tab to it and press Return.\nReturn commits the edit, Escape cancels it.", mRECT.GetPadded(-10.f).GetFromTop(40.f));

    for (int i = 0; i < kNumFields; i++)
    {
      const IRECT fieldRect = GetFieldRect(i);
      const IText labelText {16.f, COLOR_BLACK, nullptr, EAlign::Far, EVAlign::Middle};

      g.DrawText(labelText, GetFieldName(i), GetRowRect(i).GetReducedFromRight(fieldRect.W() + 10.f));
      g.FillRect(COLOR_LIGHT_GRAY, fieldRect);
      g.DrawRect(COLOR_BLACK, fieldRect);

      WDL_String str;
      GetFieldStr(i, str, true);
      g.DrawText(GetFieldText(i), str.Get(), GetTextRect(i));
    }

    const IRECT toggleRect = GetToggleRect();
    g.FillRect(COLOR_DARK_GRAY, toggleRect);
    g.DrawText(IText(16.f, COLOR_WHITE), GetToggleStr(), toggleRect);

    WDL_String status;
    status.SetFormatted(256, "Last completed: %s", mLastCompleted.GetLength() ? mLastCompleted.Get() : "-");
    g.DrawText(infoText, status.Get(), mRECT.GetPadded(-10.f).GetFromBottom(20.f));
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (GetToggleRect().Contains(x, y))
    {
      SetUseIGraphicsTextEntry(!mUseIGraphicsTextEntry);
      return;
    }

    for (int i = 0; i < kNumFields; i++)
    {
      if (GetFieldRect(i).Contains(x, y))
      {
        OpenField(i);
        return;
      }
    }
  }

  void OnTextEntryCompletion(const char* str, int valIdx) override
  {
    if (valIdx >= 0 && valIdx < kNumFields - 1)
      mStrs[valIdx].Set(str);

    mLastCompleted.SetFormatted(256, "%s = \"%s\"", GetFieldName(valIdx), str);
    SetDirty(false);
  }

  void SetDirty(bool triggerAction = true, int valIdx = kNoValIdx) override
  {
    // The field that is linked to a parameter doesn't get OnTextEntryCompletion()
    if (triggerAction && valIdx == kNumFields - 1)
    {
      WDL_String str;
      GetFieldStr(valIdx, str, true);
      mLastCompleted.SetFormatted(256, "%s = \"%s\"", GetFieldName(valIdx), str.Get());
    }

    IControl::SetDirty(triggerAction, valIdx);
  }

  void GetAccessibleNodes(IAccessibleNodeList& nodes) override
  {
    if (mAccessibleRole == EAccessibleRole::None)
      return;

    nodes.emplace_back();
    InitAccessibleNode(nodes.back(), mAccessibleRole);

    // One node per value, so that the text entry is named after the field that it edits
    for (int i = 0; i < kNumFields; i++)
    {
      nodes.emplace_back();
      IAccessibleNode& node = nodes.back();
      InitAccessibleNode(node, EAccessibleRole::Button, i);
      node.label.Set(GetFieldName(i));
      node.description.Set("Opens a text entry");
      node.bounds = GetFieldRect(i);
      GetFieldStr(i, node.valueText, true);
    }

    nodes.emplace_back();
    IAccessibleNode& node = nodes.back();
    InitAccessibleNode(node, EAccessibleRole::Button);
    node.label.Set(GetToggleStr());
    node.description.Set("Switches between the IGraphics and the platform text entry");
    node.bounds = GetToggleRect();
  }

  bool OnAccessibleAction(EAccessibleAction action, int nodeIdx = 0, double value = 1.) override
  {
    if (action != EAccessibleAction::Click || IsDisabled())
      return false;

    if (nodeIdx == kToggleNode)
      SetUseIGraphicsTextEntry(!mUseIGraphicsTextEntry);
    else if (nodeIdx >= 1 && nodeIdx <= kNumFields)
      OpenField(nodeIdx - 1);
    else
      return false;

    return true;
  }

private:
  const char* GetFieldName(int idx) const
  {
    switch (idx)
    {
      case 0: return "Name";
      case 1: return "Centred";
      default: return GetParam(idx) ? GetParam(idx)->GetName() : "Value";
    }
  }

  const char* GetToggleStr() const
  {
    return mUseIGraphicsTextEntry ? "Using IGraphics text entry" : "Using platform text entry";
  }

  /** @param withUnits \c true to add the units of the parameter, as displayed. They are not part of the text that is edited */
  void GetFieldStr(int idx, WDL_String& str, bool withUnits) const
  {
    const IParam* pParam = GetParam(idx);

    if (!pParam)
    {
      str.Set(mStrs[idx].Get());
      return;
    }

    pParam->GetDisplay(GetValue(idx), true, str);

    if (withUnits && CStringHasContents(pParam->GetLabel()))
    {
      str.Append(" ");
      str.Append(pParam->GetLabel());
    }
  }

  IText GetFieldText(int idx) const
  {
    const EAlign align = idx == 0 ? EAlign::Near : idx == 1 ? EAlign::Center : EAlign::Far;

    return IText(20.f, COLOR_BLACK, nullptr, align, EVAlign::Middle, 0.f, COLOR_WHITE, COLOR_BLACK);
  }

  IRECT GetRowRect(int idx) const
  {
    return mRECT.GetPadded(-10.f).GetReducedFromTop(60.f).GetFromTop(40.f).GetVShifted(idx * 60.f);
  }

  IRECT GetFieldRect(int idx) const
  {
    return GetRowRect(idx).GetFromRight(280.f);
  }

  IRECT GetTextRect(int idx) const
  {
    return GetFieldRect(idx).GetPadded(-4.f);
  }

  IRECT GetToggleRect() const
  {
    return GetRowRect(kNumFields).GetFromRight(280.f);
  }

  void OpenField(int idx)
  {
    WDL_String str;
    GetFieldStr(idx, str, false);
    GetUI()->CreateTextEntry(*this, GetFieldText(idx), GetTextRect(idx), str.Get(), idx);
  }

  void SetUseIGraphicsTextEntry(bool useIGraphicsTextEntry)
  {
    mUseIGraphicsTextEntry = useIGraphicsTextEntry;

    if (useIGraphicsTextEntry)
      GetUI()->AttachTextEntryControl();
    else
      GetUI()->RemoveTextEntryControl();

    SetDirty(false);
  }

  bool mUseIGraphicsTextEntry = true;
  WDL_String mStrs[kNumFields - 1];
  WDL_String mLastCompleted;
};
