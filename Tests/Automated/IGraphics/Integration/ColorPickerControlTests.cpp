/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

// Tests IColorPickerControl, the color picker popover that is drawn by IGraphics instead of by the platform

#include <catch2/catch_test_macros.hpp>

#include <vector>

#include "TestEditorDelegate.h"
#include "TestControls.h"
#include "IControls.h"
#include "IColorPickerControl.h"
#include "ITextEntryControl.h"

using namespace iplug;
using namespace igraphics;
using Item = IColorPickerControl::EItem;

namespace
{
const IRECT kAnchor = IRECT(50, 40, 110, 70);
const IRECT kProbeBounds = IRECT(500, 20, 580, 60);
const IColor kRed = IColor(255, 255, 0, 0);

bool SameColor(const IColor& a, const IColor& b)
{
  return a.A == b.A && a.R == b.R && a.G == b.G && a.B == b.B;
}

struct Fixture
{
  Fixture(bool showAlpha = true)
  : mDlg(0, 600, 500)
  {
    mUI = mDlg.OpenUI();
    mUI->AttachPanelBackground(COLOR_GRAY);
    mProbe = mUI->AttachControl(new ProbeControl(kProbeBounds))->As<ProbeControl>();
    mUI->AttachColorPickerControl(DEFAULT_TEXT, showAlpha);
    mPicker = mUI->GetColorPickerControl();
    mUI->RenderUntilClean();
    mUI->ClearRecorded();
  }

  void Open(const IColor& start = kRed, const IRECT& anchor = kAnchor, const char* title = "Color")
  {
    IColor color = start;
    REQUIRE(mUI->PromptForColor(color, title, [this](const IColor& result) { mResults.push_back(result); }, anchor));
    REQUIRE(mPicker->IsOpen());
  }

  IRECT Bounds(Item item) const { return mPicker->GetItemBounds(item); }

  void ClickIn(const IRECT& r, float fx, float fy) { mUI->Click(r.L + r.W() * fx, r.T + r.H() * fy); }

  TestEditorDelegate mDlg;
  IGraphicsHeadless* mUI = nullptr;
  ProbeControl* mProbe = nullptr;
  IColorPickerControl* mPicker = nullptr;
  std::vector<IColor> mResults;
};
} // namespace

TEST_CASE("IColorPickerControl: replaces the platform color picker, and opens beside the area it was asked for", "[integration][controls][colorpicker]")
{
  Fixture f;
  f.Open();

  REQUIRE(f.mUI->mNumPlatformColorPickers == 0);
  REQUIRE(f.mResults.empty());
  REQUIRE(SameColor(f.mPicker->GetColor(), kRed));

  const IRECT panel = f.mPicker->GetPanelBounds();
  REQUIRE(panel.T > kAnchor.B);
  REQUIRE(f.mUI->GetBounds().Contains(panel));
  REQUIRE(f.mPicker->GetRECT().Contains(panel));

  // It is modal, and it has the keyboard focus
  REQUIRE(f.mUI->GetModalControl() == f.mPicker);
  REQUIRE(f.mUI->GetKeyboardFocus() == f.mPicker);

  // It is drawn, on top of the other controls
  f.mUI->RenderFrame();
  REQUIRE(f.mUI->DidDrawText("Color"));
  REQUIRE(f.mUI->DidDrawText("#FF0000"));

  // Attaching a second time keeps the first
  f.mUI->AttachColorPickerControl();
  REQUIRE(f.mUI->GetColorPickerControl() == f.mPicker);
}

TEST_CASE("IColorPickerControl: stays inside the UI", "[integration][controls][colorpicker][layout]")
{
  Fixture f;

  SECTION("no room below: it goes above")
  {
    const IRECT anchor(300, 440, 340, 470);
    f.Open(kRed, anchor);
    REQUIRE(f.mPicker->GetPanelBounds().B < anchor.T);
  }

  SECTION("at the right edge: it is pushed back in")
  {
    const IRECT anchor(560, 40, 595, 70);
    f.Open(kRed, anchor);
    REQUIRE(f.mPicker->GetPanelBounds().R <= 600.f);
    REQUIRE(f.mPicker->GetPanelBounds().T > anchor.B);
  }

  SECTION("no area: it goes where the mouse was last pressed")
  {
    f.mUI->Click(200, 100);
    f.Open(kRed, IRECT());
    REQUIRE(f.mPicker->GetPanelBounds().T > 100.f);
    REQUIRE(f.mPicker->GetPanelBounds().L < 200.f);
    REQUIRE(f.mPicker->GetPanelBounds().R > 200.f);
  }

  REQUIRE(f.mUI->GetBounds().Contains(f.mPicker->GetPanelBounds()));
}

TEST_CASE("IColorPickerControl: the square sets the saturation and brightness", "[integration][controls][colorpicker][mouse]")
{
  Fixture f;
  f.Open(IColor(255, 0, 0, 255)); // blue
  const IRECT sv = f.Bounds(Item::kSaturation);

  f.ClickIn(sv, 0.f, 0.f);
  REQUIRE(SameColor(f.mResults.back(), COLOR_WHITE));

  f.ClickIn(sv, 0.5f, 1.f);
  REQUIRE(SameColor(f.mResults.back(), COLOR_BLACK));

  f.mUI->Click(sv.R, sv.T);
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 0, 0, 255)));

  // Grays have no hue, but the hue is remembered
  f.ClickIn(sv, 0.f, 0.5f);
  REQUIRE(f.mResults.back().R == f.mResults.back().B);
  f.mUI->Click(sv.R, sv.T);
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 0, 0, 255)));
}

TEST_CASE("IColorPickerControl: dragging along the hue bar changes the color as it goes", "[integration][controls][colorpicker][mouse]")
{
  Fixture f;
  f.Open();
  const IRECT hue = f.Bounds(Item::kHue);

  f.mUI->Drag(hue.L, hue.MH(), hue.MW(), hue.MH(), 4);

  REQUIRE(f.mResults.size() >= 3);
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 0, 255, 255))); // cyan, half way round
  REQUIRE(SameColor(f.mPicker->GetColor(), IColor(255, 0, 255, 255)));
  REQUIRE(f.mPicker->IsOpen());

  // The drag doesn't stop at the ends of the bar
  f.mUI->Drag(hue.MW(), hue.MH(), hue.R + 50.f, hue.B + 50.f, 4);
  REQUIRE(SameColor(f.mResults.back(), kRed));
}

TEST_CASE("IColorPickerControl: the alpha bar sets the opacity", "[integration][controls][colorpicker][mouse]")
{
  Fixture f;
  f.Open();
  const IRECT alpha = f.Bounds(Item::kAlpha);

  f.mUI->Click(alpha.L, alpha.MH());
  REQUIRE(f.mResults.back().A == 0);
  REQUIRE(f.mResults.back().R == 255);

  f.mUI->RenderFrame();
  REQUIRE(f.mUI->DidDrawText("#FF000000"));
}

TEST_CASE("IColorPickerControl: escape goes back to the original color, return keeps the new one", "[integration][controls][colorpicker][keyboard]")
{
  Fixture f;
  f.Open();
  f.ClickIn(f.Bounds(Item::kHue), 0.5f, 0.5f);
  const size_t nResults = f.mResults.size();
  REQUIRE(nResults > 0);

  SECTION("escape")
  {
    REQUIRE(f.mUI->KeyDown(kVK_ESCAPE));
    REQUIRE_FALSE(f.mPicker->IsOpen());
    REQUIRE(f.mResults.size() == nResults + 1);
    REQUIRE(SameColor(f.mResults.back(), kRed));
    REQUIRE(SameColor(f.mPicker->GetColor(), kRed));
  }

  SECTION("return")
  {
    const IColor chosen = f.mPicker->GetColor();
    REQUIRE(f.mUI->KeyDown(kVK_RETURN));
    REQUIRE_FALSE(f.mPicker->IsOpen());
    REQUIRE(f.mResults.size() == nResults);
    REQUIRE(SameColor(f.mPicker->GetColor(), chosen));
  }

  // Once it is closed it isn't modal and it isn't drawn
  REQUIRE(f.mUI->GetModalControl() == nullptr);
  REQUIRE(f.mUI->GetKeyboardFocus() == nullptr);
  f.mUI->ClearRecorded();
  f.mUI->RenderFrame();
  REQUIRE_FALSE(f.mUI->DidDrawText("#FF0000"));
}

TEST_CASE("IColorPickerControl: escape without a change doesn't call back", "[integration][controls][colorpicker][keyboard]")
{
  Fixture f;
  f.Open();
  f.mUI->KeyDown(kVK_ESCAPE);
  REQUIRE_FALSE(f.mPicker->IsOpen());
  REQUIRE(f.mResults.empty());
}

TEST_CASE("IColorPickerControl: clicking outside keeps the color, and the click goes no further", "[integration][controls][colorpicker][mouse]")
{
  Fixture f;
  f.Open();
  f.ClickIn(f.Bounds(Item::kSaturation), 0.5f, 0.5f);
  const IColor chosen = f.mResults.back();
  const size_t nResults = f.mResults.size();

  f.mUI->Click(kProbeBounds.MW(), kProbeBounds.MH());

  REQUIRE_FALSE(f.mPicker->IsOpen());
  REQUIRE(f.mResults.size() == nResults);
  REQUIRE(SameColor(f.mPicker->GetColor(), chosen));
  REQUIRE(f.mProbe->Count("down") == 0);

  // The next click does go through
  f.mUI->Click(kProbeBounds.MW(), kProbeBounds.MH());
  REQUIRE(f.mProbe->Count("down") == 1);
}

TEST_CASE("IColorPickerControl: clicking the original color goes back to it", "[integration][controls][colorpicker][mouse]")
{
  Fixture f;
  f.Open();
  f.ClickIn(f.Bounds(Item::kSaturation), 0.5f, 0.5f);
  REQUIRE_FALSE(SameColor(f.mPicker->GetColor(), kRed));

  const IRECT original = f.mPicker->GetOriginalPreviewBounds();
  f.mUI->Click(original.MW(), original.MH());

  REQUIRE(f.mPicker->IsOpen());
  REQUIRE(SameColor(f.mResults.back(), kRed));

  // Clicking the new color does nothing
  const size_t nResults = f.mResults.size();
  const IRECT current = f.mPicker->GetNewPreviewBounds();
  f.mUI->Click(current.MW(), current.MH());
  REQUIRE(f.mResults.size() == nResults);
  REQUIRE(f.mPicker->IsOpen());
}

TEST_CASE("IColorPickerControl: the hex code can be edited with the platform text entry", "[integration][controls][colorpicker][textentry]")
{
  Fixture f;
  f.Open();
  const IRECT hex = f.Bounds(Item::kHex);
  f.mUI->Click(hex.MW(), hex.MH());

  REQUIRE(f.mUI->mNumTextEntries == 1);
  REQUIRE(f.mUI->mTextEntryStr == "#FF0000");
  REQUIRE(f.mUI->mTextEntryBounds == hex);
  REQUIRE(f.mUI->GetControlInTextEntry() == f.mPicker);

  SECTION("a valid code")
  {
    f.mUI->SetControlValueAfterTextEdit(" 00ff0080 ");
    REQUIRE(SameColor(f.mResults.back(), IColor(128, 0, 255, 0)));
  }

  SECTION("a short code")
  {
    f.mUI->SetControlValueAfterTextEdit("#0F8");
    REQUIRE(SameColor(f.mResults.back(), IColor(255, 0, 255, 136)));
  }

  SECTION("not a code: nothing changes")
  {
    f.mUI->SetControlValueAfterTextEdit("#12345");
    f.mUI->SetControlValueAfterTextEdit("blue");
    REQUIRE(f.mResults.empty());
  }

  REQUIRE(f.mPicker->IsOpen());
  REQUIRE(f.mUI->GetControlInTextEntry() == nullptr);
}

TEST_CASE("IColorPickerControl: the hex code can be edited with the IGraphics text entry", "[integration][controls][colorpicker][textentry]")
{
  Fixture f;
  f.mUI->AttachTextEntryControl();
  ITextEntryControl* pEntry = f.mUI->GetTextEntryControl();
  f.Open();
  const IRECT hex = f.Bounds(Item::kHex);
  f.mUI->Click(hex.MW(), hex.MH());

  REQUIRE(pEntry->EditInProgress());
  REQUIRE(pEntry->GetRECT() == hex);

  // The text entry is drawn over the field, and the picker doesn't draw the code itself while it is being edited
  f.mUI->ClearRecorded();
  f.mUI->SetAllControlsDirty();
  f.mUI->RenderFrame();
  int nCodesDrawn = 0;

  for (auto& op : f.mUI->mDrawOps)
  {
    if (op.mType == IGraphicsHeadless::DrawOp::EType::Text && op.mText == "#FF0000")
    {
      REQUIRE(op.mBounds == pEntry->GetRECT());
      nCodesDrawn++;
    }
  }

  REQUIRE(nCodesDrawn == 1);

  f.mUI->TypeText("0000FF");
  f.mUI->KeyDown(kVK_RETURN);

  REQUIRE_FALSE(pEntry->EditInProgress());
  REQUIRE(f.mPicker->IsOpen());
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 0, 0, 255)));

  // Escape in the text entry only ends the edit
  f.mUI->Click(hex.MW(), hex.MH());
  f.mUI->KeyDown(kVK_ESCAPE);
  REQUIRE_FALSE(pEntry->EditInProgress());
  REQUIRE(f.mPicker->IsOpen());
}

TEST_CASE("IColorPickerControl: the keyboard moves between the parts and changes them", "[integration][controls][colorpicker][keyboard]")
{
  Fixture f;
  f.Open();

  // The square: up and down change the brightness, left and right the saturation
  REQUIRE(f.mUI->KeyDown(kVK_DOWN));
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 252, 0, 0)));
  REQUIRE(f.mUI->KeyDown(kVK_UP));
  REQUIRE(SameColor(f.mResults.back(), kRed));
  REQUIRE(f.mUI->KeyDown(kVK_LEFT));
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 255, 3, 3)));
  REQUIRE(f.mUI->KeyDown(kVK_RIGHT));
  REQUIRE(SameColor(f.mResults.back(), kRed));

  // Shift takes bigger steps
  REQUIRE(f.mUI->KeyDown(kVK_DOWN, "", true));
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 230, 0, 0)));
  REQUIRE(f.mUI->KeyDown(kVK_UP, "", true));
  REQUIRE(SameColor(f.mResults.back(), kRed));

  // The hue, in degrees
  REQUIRE(f.mUI->KeyDown(kVK_TAB));
  int nodeIdx = 0;
  REQUIRE(f.mUI->GetKeyboardFocus(&nodeIdx) == f.mPicker);
  REQUIRE(nodeIdx == 3);
  REQUIRE(f.mUI->KeyDown(kVK_RIGHT));
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 255, 4, 0)));
  REQUIRE(f.mUI->KeyDown(kVK_LEFT));
  REQUIRE(SameColor(f.mResults.back(), kRed));

  // The alpha
  REQUIRE(f.mUI->KeyDown(kVK_TAB));
  REQUIRE(f.mUI->KeyDown(kVK_HOME));
  REQUIRE(f.mResults.back().A == 0);
  REQUIRE(f.mUI->KeyDown(kVK_END));
  REQUIRE(f.mResults.back().A == 255);

  // The hex field: return edits it, and the arrow keys go through
  REQUIRE(f.mUI->KeyDown(kVK_TAB));
  REQUIRE_FALSE(f.mUI->KeyDown(kVK_LEFT));
  REQUIRE(f.mUI->KeyDown(kVK_RETURN));
  REQUIRE(f.mUI->mNumTextEntries == 1);
  f.mUI->SetControlValueAfterTextEdit("#FF0000");

  // Tab wraps around, and shift+tab goes back
  REQUIRE(f.mUI->KeyDown(kVK_TAB));
  f.mUI->GetKeyboardFocus(&nodeIdx);
  REQUIRE(nodeIdx == 1);
  REQUIRE(f.mUI->KeyDown(kVK_TAB, "", true));
  f.mUI->GetKeyboardFocus(&nodeIdx);
  REQUIRE(nodeIdx == 5);

  // Other keys go to the host, e.g. space for the transport
  REQUIRE(f.mUI->KeyDown(kVK_TAB, "", true));
  REQUIRE_FALSE(f.mUI->KeyDown(kVK_SPACE, " "));
  REQUIRE(f.mPicker->IsOpen());
}

TEST_CASE("IColorPickerControl: the hex code can be copied and pasted", "[integration][controls][colorpicker][keyboard][clipboard]")
{
  Fixture f;
  f.Open();

  REQUIRE(f.mUI->KeyDown(kVK_C, "c", false, true));
  REQUIRE(f.mUI->mClipboard == "#FF0000");

  f.mUI->mClipboard = "#123456";
  REQUIRE(f.mUI->KeyDown(kVK_V, "v", false, true));
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 0x12, 0x34, 0x56)));

  // Other shortcuts go to the host
  REQUIRE_FALSE(f.mUI->KeyDown(kVK_S, "s", false, true));
  REQUIRE(f.mPicker->IsOpen());
}

TEST_CASE("IColorPickerControl: without the alpha bar the opacity of the original color is kept", "[integration][controls][colorpicker]")
{
  Fixture f(false);
  f.Open(IColor(128, 255, 0, 0));

  REQUIRE(f.Bounds(Item::kAlpha).Empty());
  f.ClickIn(f.Bounds(Item::kSaturation), 0.f, 0.f);
  REQUIRE(SameColor(f.mResults.back(), IColor(128, 255, 255, 255)));

  f.mUI->SetControlValueAfterTextEdit("#00000000"); // not in text entry: ignored
  f.mPicker->SetColor(IColor(0, 1, 2, 3));
  REQUIRE(SameColor(f.mResults.back(), IColor(128, 1, 2, 3)));

  f.mUI->RenderFrame();
  REQUIRE(f.mUI->DidDrawText("#010203"));
}

TEST_CASE("IColorPickerControl: is exposed to assistive technology as a group of sliders", "[integration][controls][colorpicker][accessibility]")
{
  Fixture f;
  IAccessibleNodeList nodes;
  f.mPicker->GetAccessibleNodes(nodes);
  REQUIRE(nodes.empty()); // not while it is closed

  f.Open(kRed, kAnchor, "");
  f.mPicker->GetAccessibleNodes(nodes);

  REQUIRE(nodes.size() == 6);
  REQUIRE(nodes[0].role == EAccessibleRole::Group);
  REQUIRE(std::string(nodes[0].label.Get()) == "Color picker");
  REQUIRE(std::string(nodes[0].valueText.Get()) == "#FF0000");
  REQUIRE(std::string(nodes[1].label.Get()) == "Saturation");
  REQUIRE(nodes[1].value == 100.);
  REQUIRE(std::string(nodes[3].label.Get()) == "Hue");
  REQUIRE(nodes[3].role == EAccessibleRole::Slider);
  REQUIRE(nodes[3].max == 360.);
  REQUIRE(std::string(nodes[3].valueText.Get()) == "0 degrees");
  REQUIRE(nodes[5].role == EAccessibleRole::TextInput);

  for (size_t i = 1; i < nodes.size(); i++)
    REQUIRE(nodes[i].focusable);

  REQUIRE(f.mPicker->OnAccessibleAction(EAccessibleAction::SetValue, 3, 120.));
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 0, 255, 0)));
  REQUIRE(f.mPicker->OnAccessibleAction(EAccessibleAction::Decrement, 2, 50.));
  REQUIRE(SameColor(f.mResults.back(), IColor(255, 0, 128, 0)));

  REQUIRE(f.mPicker->OnAccessibleAction(EAccessibleAction::Focus, 4));
  int nodeIdx = 0;
  REQUIRE(f.mUI->GetKeyboardFocus(&nodeIdx) == f.mPicker);
  REQUIRE(nodeIdx == 4);

  REQUIRE(f.mPicker->OnAccessibleAction(EAccessibleAction::Click, 5));
  REQUIRE(f.mUI->mNumTextEntries == 1);
}

TEST_CASE("IColorPickerControl: IVColorSwatchControl opens it over the cell that was clicked", "[integration][controls][colorpicker][colorswatch]")
{
  Fixture f;
  int chosenCell = -1;
  IColor chosenColor;
  auto* pSwatch = f.mUI->AttachControl(new IVColorSwatchControl(IRECT(100, 100, 400, 130), "", [&](int cell, IColor color) { chosenCell = cell; chosenColor = color; },
                                                                DEFAULT_STYLE, IVColorSwatchControl::ECellLayout::kHorizontal, {kBG, kFG, kPR}, {"", "", ""}))->As<IVColorSwatchControl>();
  const IRECT cell = pSwatch->GetWidgetBounds().GetGridCell(1, 1, 3);
  f.mUI->Click(cell.MW(), cell.MH());

  REQUIRE(f.mPicker->IsOpen());
  REQUIRE(f.mUI->mNumPlatformColorPickers == 0);
  REQUIRE(SameColor(f.mPicker->GetColor(), pSwatch->GetColor(kFG)));
  REQUIRE(f.mPicker->GetPanelBounds().T > cell.B);
  REQUIRE(f.mPicker->GetPanelBounds().L < cell.MW());
  REQUIRE(f.mPicker->GetPanelBounds().R > cell.MW());

  f.mPicker->SetColor(IColor(255, 1, 2, 3));
  REQUIRE(chosenCell == 1);
  REQUIRE(SameColor(chosenColor, IColor(255, 1, 2, 3)));
  REQUIRE(SameColor(pSwatch->GetColor(kFG), IColor(255, 1, 2, 3)));
}

TEST_CASE("IColorPickerControl: closing, removing and resizing while it is open are safe", "[integration][controls][colorpicker][lifecycle]")
{
  Fixture f;
  f.Open();

  SECTION("removed: the platform picker is used again")
  {
    f.mUI->RemoveColorPickerControl();
    REQUIRE(f.mUI->GetColorPickerControl() == nullptr);
    REQUIRE(f.mUI->GetModalControl() == nullptr);
    REQUIRE(f.mUI->GetKeyboardFocus() == nullptr);

    IColor color = kRed;
    f.mUI->PromptForColor(color, "", nullptr);
    REQUIRE(f.mUI->mNumPlatformColorPickers == 1);
  }

  SECTION("removed while the hex code is being edited")
  {
    f.ClickIn(f.Bounds(Item::kHex), 0.5f, 0.5f);
    REQUIRE(f.mUI->GetControlInTextEntry() == f.mPicker);
    f.mUI->RemoveColorPickerControl();
    REQUIRE(f.mUI->GetControlInTextEntry() == nullptr);
  }

  SECTION("all of the controls are removed")
  {
    f.mUI->RemoveAllControls();
    REQUIRE(f.mUI->GetColorPickerControl() == nullptr);
    REQUIRE(f.mUI->GetModalControl() == nullptr);
  }

  SECTION("the UI is resized")
  {
    f.mUI->Resize(700, 500, 1.f);
    REQUIRE_FALSE(f.mPicker->IsOpen());
  }

  SECTION("the callback removes the picker")
  {
    IColor color = kRed;
    f.mUI->PromptForColor(color, "", [&f](const IColor&) { f.mUI->RemoveColorPickerControl(); }, kAnchor);
    const IRECT hue = f.Bounds(Item::kHue);
    f.mUI->Drag(hue.L, hue.MH(), hue.MW(), hue.MH());
    REQUIRE(f.mUI->GetColorPickerControl() == nullptr);
  }

  SECTION("the callback opens it again")
  {
    int nCalls = 0;
    IColor color = kRed;
    f.mUI->PromptForColor(color, "", [&](const IColor& result) {
      nCalls++;
      IColor again = result;
      f.mUI->PromptForColor(again, "Again", nullptr, kAnchor);
    }, kAnchor);
    f.ClickIn(f.Bounds(Item::kSaturation), 0.5f, 0.5f);
    REQUIRE(nCalls == 1);
    REQUIRE(f.mPicker->IsOpen());
    f.mUI->KeyDown(kVK_ESCAPE);
    REQUIRE(nCalls == 1);
  }

  f.mUI->RenderUntilClean();
  f.mUI->Click(kProbeBounds.MW(), kProbeBounds.MH());
}
