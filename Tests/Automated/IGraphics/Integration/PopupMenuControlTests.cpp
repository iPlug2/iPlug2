/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

// Tests IPopupMenuControl, the pop-up menu that is drawn by IGraphics instead of by the platform

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include "TestEditorDelegate.h"
#include "TestControls.h"
#include "IControls.h"
#include "IPopupMenuControl.h"

using namespace iplug;
using namespace igraphics;
using Catch::Approx;
using ParamEvent = TestEditorDelegate::ParamEvent;
using DrawOp = IGraphicsHeadless::DrawOp;

namespace
{
enum EParams { kMode = 0, kNumParams };

const IRECT kCaptionBounds = IRECT(50, 50, 150, 80);
const IRECT kProbeBounds = IRECT(400, 300, 480, 380);

struct Fixture
{
  Fixture()
  : mDlg(kNumParams, 600, 400)
  {
    mDlg.GetParam(kMode)->InitEnum("Mode", 0, {"Sine", "Saw", "Square", "Noise"});
    mUI = mDlg.OpenUI();
    mUI->AttachPanelBackground(COLOR_GRAY);
    mCaption = mUI->AttachControl(new ICaptionControl(kCaptionBounds, kMode, DEFAULT_TEXT, DEFAULT_BGCOLOR, false));
    mProbe = mUI->AttachControl(new ProbeControl(kProbeBounds))->As<ProbeControl>();
    mUI->AttachPopupMenuControl();
    mPopup = mUI->GetPopupMenuControl();
    mDlg.SendCurrentParamValuesFromDelegate();
    mUI->RenderUntilClean();
    mUI->ClearRecorded();
    mDlg.ClearRecorded();
  }

  /** Let the menu's current animation (appearing, sub-menu appearing, ...) finish */
  void FinishMenuAnimation()
  {
    FinishAnimation(mPopup);
  }

  /** Run the collapse animation sequence to its end */
  void FinishCollapse()
  {
    for (int i = 0; i < 8 && mPopup->GetState() != IPopupMenuControl::kCollapsed; i++)
      FinishAnimation(mPopup);
  }

  /** Draw the UI and return the centre of the menu item with the given text
   * @return false if no such item was drawn */
  bool FindItem(const char* text, float& x, float& y)
  {
    mUI->ClearRecorded();
    mUI->SetAllControlsDirty();
    mUI->RenderFrame();

    // The menu is drawn last, so take the last piece of text that matches
    for (auto itr = mUI->mDrawOps.rbegin(); itr != mUI->mDrawOps.rend(); ++itr)
    {
      if (itr->mType == DrawOp::EType::Text && itr->mText == text)
      {
        x = itr->mBounds.MW();
        y = itr->mBounds.MH();
        return true;
      }
    }

    return false;
  }

  void ClickItem(const char* text)
  {
    float x = 0.f, y = 0.f;
    REQUIRE(FindItem(text, x, y));
    mUI->MouseMove(x, y);
    mUI->Click(x, y);
  }

  TestEditorDelegate mDlg;
  IGraphicsHeadless* mUI = nullptr;
  IControl* mCaption = nullptr;
  ProbeControl* mProbe = nullptr;
  IPopupMenuControl* mPopup = nullptr;
};
} // namespace

TEST_CASE("IPopupMenuControl: is hidden and collapsed until a menu is requested", "[integration][controls][popupmenu]")
{
  Fixture f;

  REQUIRE(f.mPopup != nullptr);
  REQUIRE(f.mPopup->IsHidden());
  REQUIRE_FALSE(f.mPopup->GetExpanded());
  REQUIRE(f.mPopup->GetState() == IPopupMenuControl::kCollapsed);

  // Attaching a second time keeps the first
  f.mUI->AttachPopupMenuControl();
  REQUIRE(f.mUI->GetPopupMenuControl() == f.mPopup);
}

TEST_CASE("IPopupMenuControl: replaces the platform menu for parameter prompts", "[integration][controls][popupmenu][params]")
{
  Fixture f;

  f.mUI->Click(kCaptionBounds.MW(), kCaptionBounds.MH());

  REQUIRE(f.mUI->mNumPopupMenus == 0);
  REQUIRE_FALSE(f.mPopup->IsHidden());
  REQUIRE(f.mPopup->GetState() == IPopupMenuControl::kExpanding);
  REQUIRE(f.mUI->RenderFrame());

  f.FinishMenuAnimation();
  REQUIRE(f.mPopup->GetExpanded());

  // Every option is drawn, inside the menu, in order from top to bottom
  float x = 0.f, y = 0.f, previousY = 0.f;

  for (const char* item : {"Sine", "Saw", "Square", "Noise"})
  {
    REQUIRE(f.FindItem(item, x, y));
    REQUIRE(f.mPopup->GetRECT().Contains(x, y));
    REQUIRE(y > previousY);
    previousY = y;
  }

  // The menu is within the UI, near the control that opened it
  REQUIRE(f.mUI->GetBounds().Contains(f.mPopup->GetRECT()));
  REQUIRE(f.mPopup->GetRECT().MH() > kCaptionBounds.B);
  REQUIRE(f.mPopup->GetRECT().L < kCaptionBounds.R);
}

TEST_CASE("IPopupMenuControl: clicking an item delivers the choice to the control that opened the menu", "[integration][controls][popupmenu][params]")
{
  Fixture f;

  f.mUI->Click(kCaptionBounds.MW(), kCaptionBounds.MH());
  f.FinishMenuAnimation();
  f.ClickItem("Square");

  REQUIRE(f.mDlg.GetParam(kMode)->Int() == 2);
  REQUIRE(f.mCaption->GetValue() == Approx(2. / 3.));
  REQUIRE(f.mDlg.LastParamValue(kMode) == Approx(2. / 3.));
  REQUIRE(f.mDlg.CountParamEvents(ParamEvent::EType::Begin, kMode) == 1);
  REQUIRE(f.mDlg.CountParamEvents(ParamEvent::EType::Value, kMode) == 1);
  REQUIRE(f.mDlg.CountParamEvents(ParamEvent::EType::End, kMode) == 1);
  REQUIRE_FALSE(f.mPopup->GetExpanded());

  f.FinishCollapse();
  REQUIRE(f.mPopup->GetState() == IPopupMenuControl::kCollapsed);
  REQUIRE(f.mPopup->IsHidden());

  // Once collapsed the menu is no longer drawn, and the caption shows the choice
  float x = 0.f, y = 0.f;
  REQUIRE_FALSE(f.FindItem("Noise", x, y));
  REQUIRE(f.mUI->DidDrawText("Square"));

  // ... and the mouse goes to the controls again
  f.mUI->Click(kProbeBounds.MW(), kProbeBounds.MH());
  REQUIRE(f.mProbe->Count("down") == 1);
}

TEST_CASE("IPopupMenuControl: clicking outside the menu dismisses it without a choice", "[integration][controls][popupmenu][params]")
{
  Fixture f;

  f.mUI->Click(kCaptionBounds.MW(), kCaptionBounds.MH());
  f.FinishMenuAnimation();
  REQUIRE(f.mPopup->GetExpanded());

  // The click lands on the probe, but while the menu is open it belongs to the menu
  f.mUI->Click(kProbeBounds.MW(), kProbeBounds.MH());

  REQUIRE(f.mProbe->Count("down") == 0);
  REQUIRE(f.mDlg.GetParam(kMode)->Int() == 0);
  REQUIRE(f.mDlg.CountParamEvents(ParamEvent::EType::Value) == 0);
  REQUIRE(f.mDlg.CountParamEvents(ParamEvent::EType::Begin) == f.mDlg.CountParamEvents(ParamEvent::EType::End));
  REQUIRE_FALSE(f.mPopup->GetExpanded());

  f.FinishCollapse();
  REQUIRE(f.mPopup->IsHidden());
}

TEST_CASE("IPopupMenuControl: the menu can be opened again after it has collapsed", "[integration][controls][popupmenu]")
{
  Fixture f;

  for (const char* item : {"Noise", "Saw", "Sine"})
  {
    f.mUI->Click(kCaptionBounds.MW(), kCaptionBounds.MH());
    f.FinishMenuAnimation();
    REQUIRE(f.mPopup->GetExpanded());
    f.ClickItem(item);
    f.FinishCollapse();
    REQUIRE(std::string(f.mDlg.GetParam(kMode)->GetDisplayText(f.mDlg.GetParam(kMode)->Int())) == item);
  }
}

TEST_CASE("IPopupMenuControl: a menu created by a control reports the chosen item and runs the menu's function", "[integration][controls][popupmenu]")
{
  Fixture f;
  int functionChoice = -2;
  IPopupMenu menu {"Actions", {"Copy", "Paste", "Delete"}, [&](IPopupMenu* pMenu) { functionChoice = pMenu->GetChosenItemIdx(); }};
  menu.AddSeparator();
  menu.AddItem("Disabled", -1, IPopupMenu::Item::kDisabled);

  f.mUI->CreatePopupMenu(*f.mProbe, menu, kProbeBounds);
  f.FinishMenuAnimation();
  REQUIRE(f.mPopup->GetExpanded());

  SECTION("an ordinary item")
  {
    f.ClickItem("Paste");
    REQUIRE(f.mProbe->mNumPopupSelections == 1);
    REQUIRE(f.mProbe->mPopupSelectionMenu == &menu);
    REQUIRE(f.mProbe->mPopupSelection == 1);
    REQUIRE(f.mProbe->mPopupSelectionText == "Paste");
    REQUIRE(functionChoice == 1);
    REQUIRE(menu.GetChosenItemIdx() == 1);
  }

  SECTION("a disabled item cannot be chosen")
  {
    // Clicking it does nothing, as in a platform menu
    f.ClickItem("Disabled");
    REQUIRE(f.mPopup->IsOpen());
    REQUIRE(f.mProbe->mNumPopupSelections == 0);

    f.mPopup->Dismiss();
    REQUIRE(f.mProbe->mNumPopupSelections == 1);
    REQUIRE(f.mProbe->mPopupSelectionMenu == nullptr);
    REQUIRE(f.mProbe->mPopupSelection == -1);
    REQUIRE(functionChoice == -1);
    REQUIRE(menu.GetChosenItemIdx() == -1);
  }

  f.FinishCollapse();
  REQUIRE(f.mPopup->GetState() == IPopupMenuControl::kCollapsed);
}

TEST_CASE("IPopupMenuControl: hovering an item with a sub-menu opens it, and its items can be chosen", "[integration][controls][popupmenu][submenu]")
{
  Fixture f;
  IPopupMenu menu;
  IPopupMenu* pSubMenu = new IPopupMenu(); // owned by the item it is added to
  pSubMenu->AddItem("Small");
  pSubMenu->AddItem("Medium");
  pSubMenu->AddItem("Large");
  menu.AddItem("Plain");
  menu.AddItem("Size", pSubMenu);
  menu.AddItem("Other");

  f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
  f.FinishMenuAnimation();

  float x = 0.f, y = 0.f;
  REQUIRE_FALSE(f.FindItem("Medium", x, y));
  REQUIRE(f.FindItem("Size", x, y));

  f.mUI->MouseMove(x, y);
  f.FinishMenuAnimation();
  REQUIRE(f.mPopup->GetExpanded());

  REQUIRE(f.FindItem("Medium", x, y));
  f.mUI->MouseMove(x, y);
  f.mUI->Click(x, y);

  REQUIRE(f.mProbe->mNumPopupSelections == 1);
  REQUIRE(f.mProbe->mPopupSelectionMenu == pSubMenu);
  REQUIRE(f.mProbe->mPopupSelection == 1);
  REQUIRE(f.mProbe->mPopupSelectionText == "Medium");

  f.FinishCollapse();
  REQUIRE(f.mPopup->IsHidden());
}

TEST_CASE("IPopupMenuControl: checked items are drawn with a tick", "[integration][controls][popupmenu][drawing]")
{
  Fixture f;
  IPopupMenu plain {"", {"One", "Two"}};
  IPopupMenu checked {"", {"One", "Two"}};
  checked.CheckItem(1, true);

  auto countOps = [&](IPopupMenu& menu) {
    f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
    f.FinishMenuAnimation();
    float x = 0.f, y = 0.f;
    REQUIRE(f.FindItem("Two", x, y));
    const size_t n = f.mUI->mDrawOps.size();
    f.mUI->Click(590, 390);
    f.FinishCollapse();
    return n;
  };

  const size_t nPlain = countOps(plain);
  const size_t nChecked = countOps(checked);
  REQUIRE(nChecked > nPlain);
}

TEST_CASE("IPopupMenuControl: takes the mouse as soon as it opens, not only once it has faded in", "[integration][controls][popupmenu]")
{
  Fixture f;

  f.mUI->Click(kCaptionBounds.MW(), kCaptionBounds.MH());
  REQUIRE(f.mPopup->GetState() == IPopupMenuControl::kExpanding);
  REQUIRE(f.mPopup->IsOpen());

  f.mUI->Click(kProbeBounds.MW(), kProbeBounds.MH());
  REQUIRE(f.mProbe->Count("down") == 0);
  REQUIRE_FALSE(f.mPopup->IsOpen());
}

TEST_CASE("IPopupMenuControl: clicking an item with a sub-menu opens it straight away", "[integration][controls][popupmenu][submenu]")
{
  Fixture f;
  IPopupMenu menu;
  IPopupMenu* pSubMenu = new IPopupMenu();
  pSubMenu->AddItem("Small");
  menu.AddItem("Plain");
  menu.AddItem("Size", pSubMenu);

  f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
  f.FinishMenuAnimation();
  f.ClickItem("Size");

  REQUIRE(f.mPopup->GetExpanded());
  REQUIRE(f.mProbe->mNumPopupSelections == 0);

  float x = 0.f, y = 0.f;
  REQUIRE(f.FindItem("Small", x, y));

  // Resting on an item without a sub-menu closes it again
  REQUIRE(f.FindItem("Plain", x, y));
  f.mUI->MouseMove(x, y);
  REQUIRE(f.FindItem("Small", x, y));
  f.FinishMenuAnimation();
  REQUIRE_FALSE(f.FindItem("Small", x, y));
}

TEST_CASE("IPopupMenuControl: a menu function can open another menu", "[integration][controls][popupmenu]")
{
  Fixture f;
  IPopupMenu second {"Second", {"Red", "Green"}};
  IPopupMenu first {"First", {"More..."}, [&](IPopupMenu* pMenu) {
    if (pMenu->GetChosenItemIdx() == 0)
      f.mUI->CreatePopupMenu(*f.mProbe, second, kProbeBounds);
  }};

  f.mUI->CreatePopupMenu(*f.mProbe, first, kProbeBounds);
  f.FinishMenuAnimation();
  f.ClickItem("More...");

  REQUIRE(f.mProbe->mNumPopupSelections == 1);
  REQUIRE(f.mPopup->IsOpen());

  f.FinishMenuAnimation();
  f.ClickItem("Green");
  REQUIRE(f.mProbe->mNumPopupSelections == 2);
  REQUIRE(f.mProbe->mPopupSelectionMenu == &second);
  REQUIRE(f.mProbe->mPopupSelection == 1);

  f.FinishCollapse();
  REQUIRE(f.mPopup->IsHidden());
}

TEST_CASE("IPopupMenuControl: a menu can take the place of one that is still on screen", "[integration][controls][popupmenu][lifecycle]")
{
  Fixture f;
  IPopupMenu first {"First", {"One", "Two", "Three", "Four", "Five", "Six"}};
  IPopupMenu second {"Second", {"Red"}};

  f.mUI->CreatePopupMenu(*f.mProbe, first, kCaptionBounds);
  f.FinishMenuAnimation();
  const IRECT firstBounds = f.mPopup->GetRECT();

  SECTION("while it is open")
  {
    REQUIRE(f.mPopup->IsOpen());
  }

  SECTION("while it is fading out")
  {
    f.mPopup->Dismiss();
    REQUIRE(f.mPopup->GetState() == IPopupMenuControl::kCollapsing);
  }

  f.mUI->CreatePopupMenu(*f.mProbe, second, kProbeBounds);
  REQUIRE(f.mPopup->IsOpen());

  // What the first menu covered is redrawn
  REQUIRE(f.mPopup->GetRECT().Contains(firstBounds));

  float x = 0.f, y = 0.f;
  f.FinishMenuAnimation();
  REQUIRE_FALSE(f.FindItem("Two", x, y));
  f.ClickItem("Red");
  REQUIRE(f.mProbe->mPopupSelectionMenu == &second);
  REQUIRE(f.mProbe->mPopupSelection == 0);

  // Once it has gone, the next menu starts from its own bounds
  f.FinishCollapse();
  f.mUI->CreatePopupMenu(*f.mProbe, second, kProbeBounds);
  REQUIRE_FALSE(f.mPopup->GetRECT().Contains(firstBounds));
  f.mPopup->Dismiss();
  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: the menu can be changed by its owner as soon as something is chosen", "[integration][controls][popupmenu][lifecycle]")
{
  Fixture f;
  IPopupMenu menu {"", {"One", "Two"}};
  menu.SetFunction([](IPopupMenu* pMenu) { pMenu->Clear(); });

  f.mUI->CreatePopupMenu(*f.mProbe, menu, kProbeBounds);
  f.FinishMenuAnimation();
  f.ClickItem("Two");
  REQUIRE(menu.NItems() == 0);

  // It is still drawn while it fades out
  float x = 0.f, y = 0.f;
  REQUIRE(f.mPopup->GetState() == IPopupMenuControl::kCollapsing);
  REQUIRE(f.FindItem("Two", x, y));
  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: a menu that is too tall scrolls", "[integration][controls][popupmenu][scroll]")
{
  Fixture f;
  IPopupMenu menu;
  std::vector<std::string> names;

  for (int i = 0; i < 100; i++)
  {
    names.push_back("Item " + std::to_string(i));
    menu.AddItem(names.back().c_str());
  }

  f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
  f.FinishMenuAnimation();
  REQUIRE(f.mUI->GetBounds().Contains(f.mPopup->GetRECT()));

  float x = 0.f, y = 0.f;
  REQUIRE(f.FindItem("Item 0", x, y));
  REQUIRE_FALSE(f.FindItem("Item 99", x, y));

  SECTION("with the mouse wheel")
  {
    const IRECT r = f.mPopup->GetRECT();
    f.mUI->Wheel(r.MW(), r.MH(), -1.f);
    REQUIRE_FALSE(f.FindItem("Item 0", x, y));
    REQUIRE(f.FindItem("Item 1", x, y));
    f.mUI->Wheel(r.MW(), r.MH(), 1.f);
    REQUIRE(f.FindItem("Item 0", x, y));
  }

  SECTION("with the keyboard, and the item that is reached can be chosen")
  {
    f.mUI->KeyDown(kVK_END);
    REQUIRE(f.FindItem("Item 99", x, y));
    REQUIRE_FALSE(f.FindItem("Item 0", x, y));
    f.mUI->KeyDown(kVK_UP);
    f.mUI->KeyDown(kVK_RETURN);
    REQUIRE(f.mProbe->mPopupSelection == 98);
  }

  SECTION("while the mouse is over the arrow at the end")
  {
    const IRECT r = f.mPopup->GetRECT();
    REQUIRE(f.FindItem("Item 0", x, y));

    // The arrow is between the last item that is visible and the bottom of the panel
    float lastY = 0.f;
    for (auto& op : f.mUI->mDrawOps)
    {
      if (op.mType == DrawOp::EType::Text && r.Contains(op.mBounds))
        lastY = std::max(lastY, op.mBounds.B);
    }

    f.mUI->MouseMove(x, lastY + 10.f);
    f.FinishMenuAnimation();
    f.FinishMenuAnimation();
    REQUIRE_FALSE(f.FindItem("Item 1", x, y));
    REQUIRE(f.FindItem("Item 2", x, y));
  }

  f.mPopup->Dismiss();
  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: can be used with the keyboard", "[integration][controls][popupmenu][keyboard]")
{
  Fixture f;
  IPopupMenu menu;
  IPopupMenu* pSubMenu = new IPopupMenu();
  pSubMenu->AddItem("Small");
  pSubMenu->AddItem("Medium");
  menu.AddItem("Heading", -1, IPopupMenu::Item::kTitle);
  menu.AddItem("Apple");
  menu.AddSeparator();
  menu.AddItem("Disabled", -1, IPopupMenu::Item::kDisabled);
  menu.AddItem("Size", pSubMenu);
  menu.AddItem("Banana");
  menu.AddItem("Blueberry");

  f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
  f.FinishMenuAnimation();

  // N.B. the pointer is nowhere near the menu: the keys go to it because it is open
  f.mUI->MouseMove(kProbeBounds.MW(), kProbeBounds.MH());

  auto highlighted = [&]() -> std::string {
    int nodeIdx = 0;
    IAccessibleNodeList nodes;
    REQUIRE(f.mUI->GetKeyboardFocus(&nodeIdx) == f.mPopup);
    f.mPopup->GetAccessibleNodes(nodes);
    return nodes.at(nodeIdx).label.Get();
  };

  SECTION("up and down skip what can't be chosen, and wrap")
  {
    REQUIRE(f.mUI->KeyDown(kVK_DOWN));
    REQUIRE(highlighted() == "Apple");
    f.mUI->KeyDown(kVK_DOWN);
    REQUIRE(highlighted() == "Size");
    f.mUI->KeyDown(kVK_UP);
    f.mUI->KeyDown(kVK_UP);
    REQUIRE(highlighted() == "Blueberry");
    f.mUI->KeyDown(kVK_DOWN);
    REQUIRE(highlighted() == "Apple");
    f.mUI->KeyDown(kVK_END);
    REQUIRE(highlighted() == "Blueberry");
    f.mUI->KeyDown(kVK_HOME);
    REQUIRE(highlighted() == "Apple");

    f.mUI->KeyDown(kVK_RETURN);
    REQUIRE(f.mProbe->mNumPopupSelections == 1);
    REQUIRE(f.mProbe->mPopupSelectionText == "Apple");
    REQUIRE_FALSE(f.mPopup->IsOpen());
  }

  SECTION("right and left go in and out of a sub-menu")
  {
    f.mUI->KeyDown(kVK_DOWN);
    f.mUI->KeyDown(kVK_DOWN);
    f.mUI->KeyDown(kVK_RIGHT);
    REQUIRE(highlighted() == "Small");
    f.mUI->KeyDown(kVK_LEFT);
    REQUIRE(highlighted() == "Size");

    float x = 0.f, y = 0.f;
    REQUIRE_FALSE(f.FindItem("Small", x, y));

    f.mUI->KeyDown(kVK_RETURN);
    f.mUI->KeyDown(kVK_DOWN);
    REQUIRE(highlighted() == "Medium");
    f.mUI->KeyDown(kVK_SPACE);
    REQUIRE(f.mProbe->mPopupSelectionMenu == pSubMenu);
    REQUIRE(f.mProbe->mPopupSelectionText == "Medium");
  }

  SECTION("escape goes back a level, then dismisses the menu")
  {
    f.mUI->KeyDown(kVK_DOWN);
    f.mUI->KeyDown(kVK_DOWN);
    f.mUI->KeyDown(kVK_RIGHT);
    f.mUI->KeyDown(kVK_ESCAPE);
    REQUIRE(f.mPopup->IsOpen());
    REQUIRE(highlighted() == "Size");
    f.mUI->KeyDown(kVK_ESCAPE);
    REQUIRE_FALSE(f.mPopup->IsOpen());
    REQUIRE(f.mProbe->mNumPopupSelections == 1);
    REQUIRE(f.mProbe->mPopupSelection == -1);
  }

  SECTION("typing goes to the item that starts with what was typed")
  {
    f.mUI->KeyDown('B', "b");
    REQUIRE(highlighted() == "Banana");
    f.mUI->KeyDown('L', "l");
    REQUIRE(highlighted() == "Blueberry");
    f.mUI->KeyDown('S', "s");
    REQUIRE(highlighted() == "Size");
  }

  SECTION("no key gets through to the controls or the key handler")
  {
    int nHandlerKeys = 0;
    f.mProbe->mHandlesKeys = true;
    f.mUI->SetKeyHandlerFunc([&](const IKeyPress&, bool) { nHandlerKeys++; return true; });
    REQUIRE(f.mUI->KeyDown('Q', "q"));
    REQUIRE(f.mUI->KeyDown(kVK_TAB));
    REQUIRE(f.mProbe->Count("keydown") == 0);
    REQUIRE(nHandlerKeys == 0);
    REQUIRE_FALSE(f.mPopup->IsOpen()); // tab dismisses the menu
  }

  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: takes the keyboard focus while it is open and gives it back", "[integration][controls][popupmenu][keyboard][focus]")
{
  Fixture f;
  f.mUI->EnableKeyboardNavigation(true);
  f.mUI->SetKeyboardFocus(f.mCaption);

  IPopupMenu menu {"Shapes", {"Circle", "Square"}};
  f.mUI->CreatePopupMenu(*f.mProbe, menu, kProbeBounds);

  REQUIRE(f.mUI->GetKeyboardFocus() == f.mPopup);
  REQUIRE(f.mUI->GetModalControl() == f.mPopup);
  REQUIRE(f.mUI->ControlIsInModalScope(f.mPopup));
  REQUIRE_FALSE(f.mUI->ControlIsInModalScope(f.mCaption));

  SECTION("after using the mouse")
  {
    f.FinishMenuAnimation();
    f.ClickItem("Square");
  }

  SECTION("after using the keyboard")
  {
    f.mUI->KeyDown(kVK_DOWN);
    f.mUI->KeyDown(kVK_RETURN);
    REQUIRE(f.mProbe->mPopupSelectionText == "Circle");
  }

  REQUIRE(f.mUI->GetKeyboardFocus() == f.mCaption);
  REQUIRE(f.mUI->GetModalControl() == nullptr);
  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: is described to assistive technology as a menu", "[integration][controls][popupmenu][accessibility]")
{
  Fixture f;
  IPopupMenu menu {"Shapes"};
  IPopupMenu* pSubMenu = new IPopupMenu();
  pSubMenu->AddItem("Small");
  pSubMenu->AddItem("Large");
  menu.AddItem("Circle");
  menu.AddSeparator();
  menu.AddItem("Square", -1, IPopupMenu::Item::kChecked);
  menu.AddItem("Size", pSubMenu);
  menu.AddItem("Disabled", -1, IPopupMenu::Item::kDisabled);

  IAccessibleNodeList nodes;
  f.mPopup->GetAccessibleNodes(nodes);
  REQUIRE(nodes.empty());

  f.mUI->CreatePopupMenu(*f.mProbe, menu, kProbeBounds);
  f.FinishMenuAnimation();
  f.mPopup->GetAccessibleNodes(nodes);

  // The separator is left out
  REQUIRE(nodes.size() == 5);
  REQUIRE(nodes[0].role == EAccessibleRole::Menu);
  REQUIRE(std::string(nodes[0].label.Get()) == "Shapes");
  REQUIRE(nodes[1].role == EAccessibleRole::MenuItem);
  REQUIRE(std::string(nodes[1].label.Get()) == "Circle");
  REQUIRE(nodes[1].focusable);
  REQUIRE(nodes[1].toggled == -1);
  REQUIRE(f.mPopup->GetRECT().Contains(nodes[1].bounds));
  REQUIRE(nodes[2].toggled == 1);
  REQUIRE(nodes[3].expanded == 0);
  REQUIRE(nodes[4].disabled);
  REQUIRE_FALSE(nodes[4].focusable);

  SECTION("focusing a node highlights the item, and clicking it chooses it")
  {
    REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Focus, 2));

    int nodeIdx = 0;
    REQUIRE(f.mUI->GetKeyboardFocus(&nodeIdx) == f.mPopup);
    REQUIRE(nodeIdx == 2);

    // A disabled item does not take the focus
    REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Focus, 4));
    f.mUI->GetKeyboardFocus(&nodeIdx);
    REQUIRE(nodeIdx == 2);

    REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Click, 1));
    REQUIRE(f.mProbe->mPopupSelectionText == "Circle");
    REQUIRE_FALSE(f.mPopup->IsOpen());
  }

  SECTION("a sub-menu is nested under the item that it belongs to")
  {
    REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Click, 3));

    nodes.clear();
    f.mPopup->GetAccessibleNodes(nodes);
    REQUIRE(nodes.size() == 8);
    REQUIRE(nodes[3].expanded == 1);
    REQUIRE(nodes[5].role == EAccessibleRole::Menu);
    REQUIRE(std::string(nodes[5].label.Get()) == "Size");
    REQUIRE(nodes[5].parent == 3);
    REQUIRE(nodes[6].parent == 5);
    REQUIRE(std::string(nodes[7].label.Get()) == "Large");

    // The first item of the sub-menu has the focus
    int nodeIdx = 0;
    f.mUI->GetKeyboardFocus(&nodeIdx);
    REQUIRE(nodeIdx == 6);

    REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Click, 7));
    REQUIRE(f.mProbe->mPopupSelectionMenu == pSubMenu);
    REQUIRE(f.mProbe->mPopupSelectionText == "Large");
  }

  f.FinishCollapse();
  nodes.clear();
  f.mPopup->GetAccessibleNodes(nodes);
  REQUIRE(nodes.empty());
}

TEST_CASE("IPopupMenuControl: does not act on a node index that is out of date", "[integration][controls][popupmenu][accessibility]")
{
  Fixture f;
  IPopupMenu menu {"Options"};
  IPopupMenu* pSize = new IPopupMenu("Size", {"Small", "Large"});
  IPopupMenu* pColour = new IPopupMenu("Colour", {"Red", "Green", "Blue"});
  menu.AddItem("Size", pSize);
  menu.AddItem("Colour", pColour);

  f.mUI->CreatePopupMenu(*f.mProbe, menu, kProbeBounds);
  f.FinishMenuAnimation();

  IAccessibleNodeList nodes;
  f.mPopup->GetAccessibleNodes(nodes);
  REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Click, 1));

  nodes.clear();
  f.mPopup->GetAccessibleNodes(nodes);
  REQUIRE(nodes.size() == 6);
  REQUIRE(std::string(nodes[5].label.Get()) == "Large");

  // Another sub-menu takes the place of the one that was described, so node 5 would now be "Green"
  REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Click, 2));
  REQUIRE_FALSE(f.mPopup->OnAccessibleAction(EAccessibleAction::Click, 5));
  REQUIRE(f.mPopup->IsOpen());
  REQUIRE(f.mProbe->mNumPopupSelections == 0);

  // Focus is still reported as handled, so that it doesn't go to the node instead, but the highlight stays where it was
  int focusNodeIdx = 0;
  f.mUI->GetKeyboardFocus(&focusNodeIdx);
  REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Focus, 6));
  int nodeIdx = 0;
  REQUIRE(f.mUI->GetKeyboardFocus(&nodeIdx) == f.mPopup);
  REQUIRE(nodeIdx == focusNodeIdx);

  // Once the nodes have been described again, the index is current
  nodes.clear();
  f.mPopup->GetAccessibleNodes(nodes);
  REQUIRE(nodes.size() == 7);
  REQUIRE(std::string(nodes[5].label.Get()) == "Green");
  REQUIRE(f.mPopup->OnAccessibleAction(EAccessibleAction::Click, 5));
  REQUIRE(f.mProbe->mPopupSelectionMenu == pColour);
  REQUIRE(f.mProbe->mPopupSelectionText == "Green");

  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: numbers the items of a menu that has a prefix", "[integration][controls][popupmenu][drawing]")
{
  Fixture f;
  IPopupMenu menu {"", {"One", "Two"}};
  menu.AddSeparator();
  menu.AddItem("Three");
  menu.SetPrefix(2);

  f.mUI->CreatePopupMenu(*f.mProbe, menu, kProbeBounds);
  f.FinishMenuAnimation();

  float x = 0.f, y = 0.f;
  REQUIRE(f.FindItem("01: One", x, y));
  REQUIRE(f.FindItem("04: Three", x, y)); // as in the platform menus, a separator counts
  REQUIRE_FALSE(f.FindItem("Two", x, y));

  IAccessibleNodeList nodes;
  f.mPopup->GetAccessibleNodes(nodes);
  REQUIRE(std::string(nodes.at(2).label.Get()) == "02: Two");

  // Typing still goes by the text of the item
  f.mUI->KeyDown('T', "t");
  f.mUI->KeyDown(kVK_RETURN);
  REQUIRE(f.mProbe->mPopupSelectionText == "Two");
  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: lays a menu out in columns", "[integration][controls][popupmenu][columns]")
{
  Fixture f;
  IPopupMenu menu;
  std::vector<std::string> names;

  SECTION("when the menu says how many items go in a column")
  {
    for (const char* str : {"Apple", "Banana", "Cherry", "Damson", "Elderberry"})
      menu.AddItem(str);

    menu.SetNItemsPerColumn(2);
    f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
    f.FinishMenuAnimation();

    float ax = 0.f, ay = 0.f, bx = 0.f, by = 0.f, cx = 0.f, cy = 0.f, ex = 0.f, ey = 0.f;
    REQUIRE(f.FindItem("Apple", ax, ay));
    REQUIRE(f.FindItem("Banana", bx, by));
    REQUIRE(f.FindItem("Cherry", cx, cy));
    REQUIRE(f.FindItem("Elderberry", ex, ey));
    REQUIRE(bx == Approx(ax));
    REQUIRE(by > ay);
    REQUIRE(cx > ax);
    REQUIRE(cy == Approx(ay));
    REQUIRE(ex > cx);
    REQUIRE(f.mUI->GetBounds().Contains(f.mPopup->GetRECT()));

    // Left and right go from column to column, up and down go through all of the items
    f.mUI->KeyDown(kVK_DOWN);  // Apple
    f.mUI->KeyDown(kVK_DOWN);  // Banana
    f.mUI->KeyDown(kVK_RIGHT); // Damson, which is beside it
    f.mUI->KeyDown(kVK_RIGHT); // Elderberry, the only item in the last column
    f.mUI->KeyDown(kVK_RIGHT); // there is no column after that
    f.mUI->KeyDown(kVK_LEFT);  // Cherry
    f.mUI->KeyDown(kVK_UP);    // Banana
    f.mUI->KeyDown(kVK_RETURN);
    REQUIRE(f.mProbe->mPopupSelectionText == "Banana");
  }

  SECTION("when it is too tall, if asked to rather than scrolling")
  {
    for (int i = 0; i < 40; i++)
    {
      names.push_back("Item " + std::to_string(i));
      menu.AddItem(names.back().c_str());
    }

    f.mPopup->SetWrapIntoColumns(true);
    f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
    f.FinishMenuAnimation();

    float x0 = 0.f, y0 = 0.f, x = 0.f, y = 0.f;
    REQUIRE(f.FindItem("Item 0", x0, y0));
    REQUIRE(f.FindItem("Item 39", x, y));
    REQUIRE(x > x0);
    REQUIRE(f.mUI->GetBounds().Contains(f.mPopup->GetRECT()));

    f.ClickItem("Item 39");
    REQUIRE(f.mProbe->mPopupSelection == 39);
  }

  SECTION("unless the columns would be too wide, in which case it scrolls")
  {
    for (int i = 0; i < 400; i++)
    {
      names.push_back("Item " + std::to_string(i));
      menu.AddItem(names.back().c_str());
    }

    f.mPopup->SetWrapIntoColumns(true);
    f.mUI->CreatePopupMenu(*f.mProbe, menu, IRECT(100, 100, 200, 120));
    f.FinishMenuAnimation();

    float x = 0.f, y = 0.f;
    REQUIRE_FALSE(f.FindItem("Item 399", x, y));
    f.mUI->KeyDown(kVK_END);
    REQUIRE(f.FindItem("Item 399", x, y));
    f.mPopup->Dismiss();
  }

  f.FinishCollapse();
}

TEST_CASE("IPopupMenuControl: removing it goes back to platform menus", "[integration][controls][popupmenu]")
{
  Fixture f;

  f.mUI->RemovePopupMenuControl();
  REQUIRE(f.mUI->GetPopupMenuControl() == nullptr);

  f.mUI->mPopupMenuChoice = 3;
  f.mUI->Click(kCaptionBounds.MW(), kCaptionBounds.MH());
  REQUIRE(f.mUI->mNumPopupMenus == 1);
  REQUIRE(f.mDlg.GetParam(kMode)->Int() == 3);
}

TEST_CASE("IPopupMenuControl: closing the UI while the menu is open is safe", "[integration][controls][popupmenu][lifecycle]")
{
  Fixture f;

  f.mUI->Click(kCaptionBounds.MW(), kCaptionBounds.MH());
  f.FinishMenuAnimation();
  REQUIRE(f.mPopup->GetExpanded());

  f.mDlg.CloseUI();
  REQUIRE(f.mDlg.GetUI() == nullptr);
}
