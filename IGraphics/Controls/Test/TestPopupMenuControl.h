/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

/**
 * @file
 * @copydoc TestPopupMenuControl
 */

#include "IControl.h"
#include "IControls.h"
#include "IPopupMenuControl.h"

/** Control to test IPopupMenuControl, the pop-up menu that is drawn by IGraphics.
 * There is a button in each corner, to check that the menus stay inside the UI, and each opens a different kind of menu.
 * Right-clicking the background opens a context menu where the mouse is. The toggles in the middle change how the menus are shown.
 * The buttons and toggles can be reached with the tab key, to try the menus with the keyboard or a screen reader.
 * @ingroup TestControls */
class TestPopupMenuControl : public IContainerBase
{
public:
  TestPopupMenuControl(const IRECT& bounds)
  : IContainerBase(bounds)
  {
    SetTooltip("TestPopupMenuControl");
    mIgnoreMouse = false;

    // A list of options, one of which is ticked. The menu asks for two items per column
    for (const char* str : {"Sine", "Triangle", "Sawtooth", "Square", "Noise", "Sample"})
      mSimpleMenu.AddItem(str);

    mSimpleMenu.SetNItemsPerColumn(2);

    mSimpleMenu.CheckItemAlone(1);

    // Sub-menus two levels deep, a title, separators, a disabled item, and a sub-menu where any number of items can be ticked
    IPopupMenu* pMoreBassMenu = new IPopupMenu("More Bass", {"Reese", "Wobble", "FM Bass"});
    IPopupMenu* pBassMenu = new IPopupMenu("Bass", {"Sub", "Acid", "Pluck"});
    pBassMenu->AddSeparator();
    pBassMenu->AddItem("More", pMoreBassMenu);
    IPopupMenu* pPadsMenu = new IPopupMenu("Pads", {"Warm", "Glass", "Choir", "Strings"});
    IPopupMenu* pOptionsMenu = new IPopupMenu("Options", 0, true, {"Oversample", "Limiter", "Mono"});
    pOptionsMenu->CheckItem(1, true);
    IPopupMenu* pEmptyMenu = new IPopupMenu("User");
    pEmptyMenu->AddItem("No presets", -1, IPopupMenu::Item::kDisabled);

    mSubMenusMenu.AddItem("Presets", -1, IPopupMenu::Item::kTitle);
    mSubMenusMenu.AddItem("Init Patch");
    mSubMenusMenu.AddItem("Bass", pBassMenu);
    mSubMenusMenu.AddItem("Pads", pPadsMenu);
    mSubMenusMenu.AddItem("User", pEmptyMenu);
    mSubMenusMenu.AddSeparator();
    mSubMenusMenu.AddItem("Options", pOptionsMenu);
    mSubMenusMenu.AddSeparator();
    mSubMenusMenu.AddItem("Paste", -1, IPopupMenu::Item::kDisabled);
    mSubMenusMenu.AddItem("Save Preset As...");

    // More items than fit, so that the menu scrolls, numbered with a prefix
    for (int i = 0; i < 200; i++)
    {
      WDL_String str;
      str.SetFormatted(32, "Preset %c%i", 'A' + (i / 25), (i % 25) + 1);
      mLongMenu.AddItem(str.Get());
    }

    mLongMenu.SetPrefix(3);
    mLongMenu.CheckItemAlone(120);

    // Wide items, in a corner where there is no room for them beside the button
    mWideMenu.AddItem("A menu item with a rather long piece of text in it");
    mWideMenu.AddItem("Short");
    mWideMenu.AddItem("Sub-menu that has to open on the left", new IPopupMenu("", {"One", "Two", "Three with some more text"}));

    for (const char* str : {"Cut", "Copy", "Paste"})
      mContextMenu.AddItem(str);

    mContextMenu.AddSeparator();
    mContextMenu.AddItem("Select All");
  }

  ~TestPopupMenuControl()
  {
    // The other tests expect platform menus
    if (GetUI())
      GetUI()->RemovePopupMenuControl();
  }

  void OnAttached() override
  {
    const IVStyle style = DEFAULT_STYLE.WithLabelText(IText(14.f, EVAlign::Middle));
    const IVStyle toggleStyle = DEFAULT_STYLE.WithLabelText(IText(12.f)).WithValueText(IText(12.f));

    auto addMenuButton = [&](const char* str, IPopupMenu& menu) {
      AddChildControl(new IVButtonControl(IRECT(), [this, &menu](IControl* pCaller) {
        SplashClickActionFunc(pCaller);
        GetUI()->CreatePopupMenu(*this, menu, pCaller->GetRECT());
      }, str, style, true, false));
    };

    auto addToggle = [&](const char* str, bool& option) {
      AddChildControl(new IVToggleControl(IRECT(), [this, &option](IControl* pCaller) {
        option = pCaller->GetValue() > 0.5;
        ApplyOptions();
      }, str, toggleStyle, "OFF", "ON", option));
    };

    // N.B. OnResize() relies on this order
    addMenuButton("Simple", mSimpleMenu);
    addMenuButton("Sub-menus", mSubMenusMenu);
    addMenuButton("Long, numbered", mLongMenu);
    addMenuButton("Wide", mWideMenu);
    addToggle("Callout", mCallout);
    addToggle("Beside", mBeside);
    addToggle("Dark", mDark);
    addToggle("Large font", mLargeFont);
    addToggle("Columns", mColumns);
    addToggle("Platform", mPlatform);

    ApplyOptions();
    OnResize();
  }

  void OnResize() override
  {
    if (NChildren() < kNumChildren)
      return;

    const IRECT bounds = mRECT.GetPadded(-10.f);
    const float w = 130.f;
    const float h = 30.f;

    GetChild(0)->SetTargetAndDrawRECTs(bounds.GetFromTLHC(w, h));
    GetChild(1)->SetTargetAndDrawRECTs(bounds.GetFromTRHC(w, h));
    GetChild(2)->SetTargetAndDrawRECTs(bounds.GetFromBLHC(w, h));
    GetChild(3)->SetTargetAndDrawRECTs(bounds.GetFromBRHC(w, h));

    const int nToggles = kNumChildren - 4;
    const IRECT toggles = bounds.GetCentredInside(nToggles * 90.f, 50.f);

    for (int i = 0; i < nToggles; i++)
      GetChild(4 + i)->SetTargetAndDrawRECTs(toggles.GetGridCell(0, i, 1, nToggles).GetPadded(-5.f));

    mResultRect = toggles.GetVShifted(-60.f);
    mHintRect = toggles.GetVShifted(60.f);
  }

  void Draw(IGraphics& g) override
  {
    g.DrawDottedRect(COLOR_BLACK, mRECT);
    g.DrawText(IText(16.f), mResult.Get(), mResultRect);
    g.DrawText(IText(12.f, COLOR_DARK_GRAY), "Right-click the background for a context menu. Tab reaches the buttons, to try the keyboard.", mHintRect);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (mod.R)
      GetUI()->CreatePopupMenu(*this, mContextMenu, x, y);
  }

  void OnPopupMenuSelection(IPopupMenu* pMenu, int valIdx) override
  {
    IPopupMenu::Item* pItem = pMenu ? pMenu->GetChosenItem() : nullptr;

    if (pItem)
    {
      if (pMenu->GetCanMultiCheck())
        pItem->SetChecked(!pItem->GetChecked());
      else if (pMenu == &mSimpleMenu || pMenu == &mLongMenu)
        pMenu->CheckItemAlone(pMenu->GetChosenItemIdx());

      mResult.SetFormatted(256, "Chose \"%s\" (item %i of \"%s\")", pItem->GetText(), pMenu->GetChosenItemIdx(), pMenu->GetRootTitle());
    }
    else
      mResult.Set("Dismissed");

    SetDirty(false);
  }

private:
  /** Make the pop-up menu control match the toggles */
  void ApplyOptions()
  {
    IGraphics* pUI = GetUI();

    // N.B. the control is made with its text, so changing the font means making a new one
    pUI->RemovePopupMenuControl();

    if (mPlatform)
      return;

    pUI->AttachPopupMenuControl(mLargeFont ? IText(22.f) : DEFAULT_TEXT);

    IPopupMenuControl* pMenuControl = pUI->GetPopupMenuControl();
    pMenuControl->SetCallout(mCallout);
    pMenuControl->SetMenuForcedSouth(!mBeside);
    pMenuControl->SetWrapIntoColumns(mColumns);

    if (mDark)
    {
      pMenuControl->SetPanelColor(IColor(255, 40, 40, 44));
      pMenuControl->SetPanelBorderColor(IColor(60, 255, 255, 255));
      pMenuControl->SetItemColor(IColor(255, 235, 235, 235));
      pMenuControl->SetDisabledItemColor(IColor(255, 120, 120, 125));
      pMenuControl->SetSeparatorColor(IColor(40, 255, 255, 255));
      pMenuControl->SetCellBackgroundColor(IColor(255, 10, 132, 255));
    }
  }

  enum { kNumChildren = 10 };

  IPopupMenu mSimpleMenu {"Waveform"};
  IPopupMenu mSubMenusMenu {"Presets"};
  IPopupMenu mLongMenu {"All Presets"};
  IPopupMenu mWideMenu {"Wide"};
  IPopupMenu mContextMenu {"Edit"};
  WDL_String mResult {"Nothing chosen yet"};
  IRECT mResultRect;
  IRECT mHintRect;
  bool mCallout = false;
  bool mBeside = false;
  bool mDark = false;
  bool mLargeFont = false;
  bool mColumns = false; // menus that are too tall continue in another column, instead of scrolling
  bool mPlatform = false;
};
