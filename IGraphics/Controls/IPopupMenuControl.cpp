/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

/**
 * @file
 * @brief IPopupMenuControl implementation
 * @ingroup SpecialControls
 */

#include "IPopupMenuControl.h"

#include <algorithm>
#include <cctype>
#include <cmath>

using namespace iplug;
using namespace igraphics;

namespace
{
constexpr int FADE_IN_DURATION = 80; // ms
constexpr int FADE_OUT_DURATION = 120;
constexpr int HOVER_DURATION = 150; // How long the mouse rests on an item before the sub-menus change to match it
constexpr int SCROLL_INTERVAL = 50; // The time per item when the mouse is over a scroll arrow
constexpr int TYPE_AHEAD_TIMEOUT = 1000;
constexpr float MARGIN = 4.f; // The space that is kept between the menu and the edge of the area it can occupy
constexpr float CELL_VPAD = 4.f; // The space above and below the text of a cell
constexpr float SCROLL_ARROW_HEIGHT = 14.f;
constexpr float COLUMN_GAP = 9.f; // The space between columns, which has a line down the middle
constexpr float SUBMENU_OVERLAP = 3.f; // How far a sub-menu overlaps the panel it belongs to
constexpr float MIN_PANEL_WIDTH = 60.f;
constexpr float TITLE_TEXT_SCALE = 0.85f;

/** An item that can be highlighted. N.B. that includes items with a sub-menu, which can't be chosen */
bool IsSelectable(const IPopupMenu::Item* pItem)
{
  return pItem && pItem->GetEnabled() && !pItem->GetIsSeparator() && !pItem->GetIsTitle();
}

/** An item that is exposed to assistive technology */
bool IsExposed(const IPopupMenu::Item* pItem)
{
  return pItem && !pItem->GetIsSeparator();
}

/** Compares byte by byte, so case is ignored for ASCII only. Other characters have to match exactly */
bool StartsWithNoCase(const char* str, const char* prefix)
{
  for (; *prefix; str++, prefix++)
  {
    if (std::tolower(static_cast<unsigned char>(*str)) != std::tolower(static_cast<unsigned char>(*prefix)))
      return false;
  }

  return true;
}

/** Stroke a line through three points, which is all that the ticks and arrows of a menu need */
void StrokeLines(IGraphics& g, const IColor& color, float x1, float y1, float x2, float y2, float x3, float y3, const IBlend* pBlend)
{
  IStrokeOptions options;
  options.mCapOption = ELineCap::Round;
  options.mJoinOption = ELineJoin::Round;

  g.PathClear();
  g.PathMoveTo(x1, y1);
  g.PathLineTo(x2, y2);
  g.PathLineTo(x3, y3);
  g.PathStroke(color, 1.5f, options, pBlend);
}
} // namespace

#pragma mark - MenuPanel

IPopupMenuControl::MenuPanel::MenuPanel(IPopupMenu& menu, int parentItemIdx)
: mMenu(&menu)
, mPrefix(menu.GetPrefix())
, mParentItemIdx(parentItemIdx)
{
  mCellBounds.resize(menu.NItems());
  mCellHeights.resize(menu.NItems());
  mCellColumns.resize(menu.NItems());
}

const IPopupMenu::Item* IPopupMenuControl::MenuPanel::GetItem(int itemIdx) const
{
  if (itemIdx < 0 || itemIdx >= NItems())
    return nullptr;

  return mMenu ? mMenu->GetItem(itemIdx) : mDetachedItems[itemIdx].get();
}

void IPopupMenuControl::MenuPanel::GetItemText(int itemIdx, WDL_String& str) const
{
  const IPopupMenu::Item* pItem = GetItem(itemIdx);

  str.Set(pItem ? pItem->GetText() : "");

  // N.B. the same format as the platform menus. Titles are headings, so they aren't numbered
  if (pItem && mPrefix > 0 && !pItem->GetIsSeparator() && !pItem->GetIsTitle())
  {
    WDL_String prefix;
    prefix.SetFormatted(32, "%0*d: ", mPrefix, itemIdx + 1);
    str.Insert(prefix.Get(), 0);
  }
}

int IPopupMenuControl::MenuPanel::GetItemIdxAt(float x, float y) const
{
  for (int i = mFirstVisibleItem; i < NItems(); i++)
  {
    if (mCellBounds[i].Contains(x, y))
      return i;
  }

  return -1;
}

void IPopupMenuControl::MenuPanel::Detach()
{
  using Item = IPopupMenu::Item;

  mDetachedItems.clear();
  mDetachedItems.resize(NItems());

  for (int i = 0; mMenu && i < NItems(); i++)
  {
    const Item* pItem = mMenu->GetItem(i);

    if (!pItem || !IsItemVisible(i))
      continue;

    const int flags = (pItem->GetEnabled() ? 0 : Item::kDisabled) | (pItem->GetIsTitle() ? Item::kTitle : 0)
                    | (pItem->GetChecked() ? Item::kChecked : 0) | (pItem->GetIsSeparator() ? Item::kSeparator : 0);

    mDetachedItems[i] = std::make_unique<Item>(pItem->GetText(), flags);

    if (pItem->GetSubmenu())
      mDetachedItems[i]->SetSubmenu(new IPopupMenu()); // so that the arrow is still drawn
  }

  mMenu = nullptr;
}

#pragma mark - IPopupMenuControl

IPopupMenuControl::IPopupMenuControl(int paramIdx, IText text, IRECT collapsedBounds, IRECT expandedBounds)
: IControl(collapsedBounds, paramIdx)
, mSpecifiedCollapsedBounds(collapsedBounds)
, mSpecifiedExpandedBounds(expandedBounds)
{
  mText = text;
  mText.mAlign = EAlign::Near;
  mText.mVAlign = EVAlign::Middle;
  mHide = true;
}

IPopupMenuControl::~IPopupMenuControl()
{
}

void IPopupMenuControl::CreatePopupMenu(IPopupMenu& menu, const IRECT& anchorArea)
{
  mMenu = &menu;
  Expand(anchorArea);
}

void IPopupMenuControl::Dismiss()
{
  // N.B. the panels are only detached by Collapse(), after which the menu is no longer open
  if (!IsOpen())
    return;

  for (auto& pPanel : mMenuPanels)
    pPanel->mMenu->SetChosenItemIdx(-1);

  Collapse(mMenuPanels[0]->mMenu);
}

#pragma mark - opening and closing

void IPopupMenuControl::Expand(const IRECT& anchorArea)
{
  IGraphics* pUI = GetUI();

  // If a menu is still open, or fading out, this one takes its place
  SetAnimation(nullptr);
  mMenuPanels.clear();

  if (!IsOpen())
  {
    mPrevFocus = pUI->GetKeyboardFocus(&mPrevFocusNodeIdx);
    mUsedKeyboard = false;
  }

  mAnchorArea = anchorArea;
  mActivePanelIdx = 0;
  mPendingPanelIdx = mPendingItemIdx = mScrollPanelIdx = -1;
  mScrollDirection = 0;
  mTypeAheadStr.Set("");

  AddPanel(*mMenu, -1);

  mState = kExpanding;
  SetPanelsOpacity(0.f);

  // If a menu is still on screen, its bounds are kept, so that what it covered gets redrawn
  UpdateBounds(IsHidden());
  Hide(false);
  StartTimer(FADE_IN_DURATION);

  pUI->UpdateTooltips(); // disables them while the menu is open
  UpdateFocus();
}

void IPopupMenuControl::Collapse(IPopupMenu* pMenu)
{
  IGraphics* pUI = GetUI();

  // What is on screen is faded out, but from here on the menu belongs to its owner again, who is free to change it
  for (auto& pPanel : mMenuPanels)
    pPanel->Detach();

  mMenu = nullptr;
  mPendingPanelIdx = mPendingItemIdx = mScrollPanelIdx = -1;
  mScrollDirection = 0;
  mState = kCollapsing;
  StartTimer(FADE_OUT_DURATION);

  if (pUI->GetKeyboardFocus() == this)
  {
    const bool prevFocusExists = mPrevFocus && pUI->GetControlIdx(mPrevFocus) >= 0;
    pUI->SetKeyboardFocus(prevFocusExists ? mPrevFocus : nullptr, prevFocusExists ? mPrevFocusNodeIdx : 0, prevFocusExists && mUsedKeyboard);
  }

  mPrevFocus = nullptr;

  // N.B. either of these can open another menu, and the function can remove this control, so nothing should follow them.
  // The control that opened the menu is told first, because that clears the record of it in IGraphics
  IPopupFunction func = pMenu->GetFunction();
  pUI->SetControlValueAfterPopupMenu(pMenu);

  if (func)
    func(pMenu);
}

void IPopupMenuControl::ActivateItem(int panelIdx, int itemIdx, bool viaKeyboard)
{
  MenuPanel& panel = *mMenuPanels[panelIdx];
  const IPopupMenu::Item* pItem = panel.GetItem(itemIdx);

  if (!IsSelectable(pItem))
    return;

  if (pItem->GetSubmenu())
  {
    StopTimers();

    if (GetOpenSubMenuItemIdx(panelIdx) != itemIdx)
    {
      OpenSubMenu(panelIdx, itemIdx, viaKeyboard);
    }
    else if (viaKeyboard)
    {
      mActivePanelIdx = panelIdx + 1;
      SetHighlightedItem(mActivePanelIdx, FindSelectableItem(*mMenuPanels[mActivePanelIdx], 0, 1, false));
    }
  }
  else
  {
    panel.mHighlightedItem = itemIdx;
    panel.mMenu->SetChosenItemIdx(itemIdx);
    Collapse(panel.mMenu);
  }
}

bool IPopupMenuControl::OpenSubMenu(int panelIdx, int itemIdx, bool highlightFirstItem)
{
  const IPopupMenu::Item* pItem = mMenuPanels[panelIdx]->GetItem(itemIdx);
  IPopupMenu* pSubMenu = IsSelectable(pItem) ? pItem->GetSubmenu() : nullptr;

  if (!pSubMenu || !mMenuPanels[panelIdx]->IsItemVisible(itemIdx))
    return false;

  ClosePanelsAfter(panelIdx);

  mMenuPanels[panelIdx]->mHighlightedItem = itemIdx;
  AddPanel(*pSubMenu, itemIdx);
  UpdateBounds(false);

  if (highlightFirstItem)
  {
    mActivePanelIdx = panelIdx + 1;
    SetHighlightedItem(mActivePanelIdx, FindSelectableItem(*mMenuPanels[mActivePanelIdx], 0, 1, false));
  }
  else
  {
    SetDirty(false);
    UpdateFocus();
  }

  return true;
}

void IPopupMenuControl::AddPanel(IPopupMenu& menu, int parentItemIdx)
{
  const bool isMain = mMenuPanels.empty();
  const bool fixedBounds = isMain && mSpecifiedExpandedBounds.W() > 0.f;
  const float maxHeight = fixedBounds ? mSpecifiedExpandedBounds.H() : GetAvailableBounds().H();

  auto pPanel = std::make_unique<MenuPanel>(menu, parentItemIdx);
  float width, height;
  MeasurePanel(*pPanel, width, height);

  pPanel->mScrollable = height > maxHeight + 0.5f;

  const int maxColumnItems = menu.NItemsPerColumn() > 0 ? menu.NItemsPerColumn() : mMaxColumnItems;

  if (!fixedBounds && (maxColumnItems > 0 || (mWrapIntoColumns && pPanel->mScrollable)))
  {
    // Start a new column whenever one is full, or there is no more room below
    const float maxColumnHeight = maxHeight - (2.f * PAD);
    float columnHeight = 0.f;
    float tallestColumnHeight = 0.f;
    int column = 0;
    int nColumnItems = 0;

    for (int i = 0; i < pPanel->NItems(); i++)
    {
      const float cellHeight = pPanel->mCellHeights[i];

      if (nColumnItems > 0 && ((maxColumnItems > 0 && nColumnItems >= maxColumnItems) || columnHeight + cellHeight > maxColumnHeight))
      {
        column++;
        columnHeight = 0.f;
        nColumnItems = 0;
      }

      pPanel->mCellColumns[i] = column;
      columnHeight += cellHeight;
      nColumnItems++;
      tallestColumnHeight = std::max(tallestColumnHeight, columnHeight);
    }

    const int nColumns = column + 1;
    const float columnsWidth = (nColumns * (width - (2.f * PAD))) + ((nColumns - 1) * COLUMN_GAP) + (2.f * PAD);

    if (columnsWidth <= GetAvailableBounds().W())
    {
      pPanel->mNColumns = nColumns;
      pPanel->mScrollable = false;
      width = columnsWidth;
      height = tallestColumnHeight + (2.f * PAD);
    }
    else
    {
      // The columns don't fit, so it has to be a single column that scrolls
      std::fill(pPanel->mCellColumns.begin(), pPanel->mCellColumns.end(), 0);
    }
  }

  if (pPanel->mScrollable && !fixedBounds)
  {
    // Make the panel the height of the items that fit, so that there isn't part of an item's worth of space left over
    height = 2.f * (PAD + SCROLL_ARROW_HEIGHT);

    for (int i = 0; i < pPanel->NItems() && height + pPanel->mCellHeights[i] <= maxHeight; i++)
      height += pPanel->mCellHeights[i];
  }

  if (fixedBounds)
    pPanel->mTargetRECT = mSpecifiedExpandedBounds;
  else if (isMain)
    pPanel->mTargetRECT = PlaceMainPanel(*pPanel, width, height);
  else
    pPanel->mTargetRECT = PlaceSubPanel(*pPanel, *mMenuPanels.back(), width, height);

  pPanel->mRECT = pPanel->mTargetRECT.GetPadded(mDropShadowSize);
  pPanel->mBlend.mWeight = isMain ? 0.f : mMenuPanels.back()->mBlend.mWeight;
  LayoutPanel(*pPanel);
  mMenuPanels.push_back(std::move(pPanel));
}

void IPopupMenuControl::ClosePanelsAfter(int panelIdx)
{
  if (panelIdx >= LastPanelIdx())
    return;

  mMenuPanels.resize(panelIdx + 1);
  mActivePanelIdx = std::min(mActivePanelIdx, panelIdx);
  SetDirty(false);
  UpdateFocus();
}

#pragma mark - highlighting

void IPopupMenuControl::SetHighlightedItem(int panelIdx, int itemIdx)
{
  MenuPanel& panel = *mMenuPanels[panelIdx];
  panel.mHighlightedItem = itemIdx;

  if (itemIdx >= 0 && panel.mScrollable && !panel.IsItemVisible(itemIdx))
  {
    if (itemIdx < panel.mFirstVisibleItem)
    {
      panel.mFirstVisibleItem = itemIdx;
      LayoutPanel(panel);
    }
    else
    {
      while (!panel.IsItemVisible(itemIdx) && panel.mFirstVisibleItem < panel.mMaxFirstVisibleItem)
      {
        panel.mFirstVisibleItem++;
        LayoutPanel(panel);
      }
    }
  }

  SetDirty(false);
  UpdateFocus();
}

int IPopupMenuControl::FindSelectableItem(const MenuPanel& panel, int startIdx, int direction, bool wrap) const
{
  const int nItems = panel.NItems();

  for (int n = 0, i = startIdx; n < nItems; n++, i += direction)
  {
    if (i < 0 || i >= nItems)
    {
      if (!wrap)
        break;

      i = (i + nItems) % nItems;
    }

    if (IsSelectable(panel.GetItem(i)))
      return i;
  }

  return -1;
}

int IPopupMenuControl::FindItemInAdjacentColumn(const MenuPanel& panel, int itemIdx, int direction) const
{
  if (panel.mNColumns < 2 || !panel.IsItemVisible(itemIdx))
    return -1;

  const int column = panel.mCellColumns[itemIdx] + direction;
  const float y = panel.mCellBounds[itemIdx].MH();
  int closestItemIdx = -1;
  float closestDistance = 0.f;

  for (int i = 0; i < panel.NItems(); i++)
  {
    if (panel.mCellColumns[i] != column || !panel.IsItemVisible(i) || !IsSelectable(panel.GetItem(i)))
      continue;

    const float distance = std::fabs(panel.mCellBounds[i].MH() - y);

    if (closestItemIdx < 0 || distance < closestDistance)
    {
      closestItemIdx = i;
      closestDistance = distance;
    }
  }

  return closestItemIdx;
}

void IPopupMenuControl::TypeAhead(const char* utf8)
{
  const TimePoint now = std::chrono::steady_clock::now();

  if (now - mTypeAheadTime > std::chrono::milliseconds(TYPE_AHEAD_TIMEOUT))
    mTypeAheadStr.Set("");

  mTypeAheadTime = now;
  mTypeAheadStr.Append(utf8);

  const MenuPanel& panel = *mMenuPanels[mActivePanelIdx];
  const int nItems = panel.NItems();

  auto find = [&](int startIdx) {
    for (int n = 0; n < nItems; n++)
    {
      const int i = (startIdx + n) % nItems;
      const IPopupMenu::Item* pItem = panel.GetItem(i);

      if (IsSelectable(pItem) && StartsWithNoCase(pItem->GetText(), mTypeAheadStr.Get()))
        return i;
    }

    return -1;
  };

  // The first key goes to the next match, more keys narrow it down from where the highlight is
  const bool firstKey = !strcmp(mTypeAheadStr.Get(), utf8);
  int itemIdx = find(std::max(0, panel.mHighlightedItem + (firstKey ? 1 : 0)));

  if (itemIdx < 0 && !firstKey)
  {
    // Nothing matches what has been typed, so start again with this key
    mTypeAheadStr.Set(utf8);
    itemIdx = find(panel.mHighlightedItem + 1);
  }

  if (itemIdx >= 0)
  {
    ClosePanelsAfter(mActivePanelIdx);
    SetHighlightedItem(mActivePanelIdx, itemIdx);
  }
}

int IPopupMenuControl::GetOpenSubMenuItemIdx(int panelIdx) const
{
  return panelIdx < LastPanelIdx() ? mMenuPanels[panelIdx + 1]->mParentItemIdx : -1;
}

int IPopupMenuControl::GetPanelIdxAt(float x, float y) const
{
  for (int p = LastPanelIdx(); p >= 0; p--)
  {
    if (mMenuPanels[p]->mTargetRECT.Contains(x, y))
      return p;
  }

  return -1;
}

#pragma mark - mouse

void IPopupMenuControl::OnMouseDown(float x, float y, const IMouseMod& mod)
{
  if (!IsOpen())
    return;

  const int panelIdx = GetPanelIdxAt(x, y);

  if (panelIdx < 0)
  {
    Dismiss();
    return;
  }

  // N.B. on a touchscreen there is no mouse over, so the scroll arrows and sub-menus need to work with a tap
  MenuPanel& panel = *mMenuPanels[panelIdx];

  const int itemIdx = panel.GetItemIdxAt(x, y);

  if (panel.mScrollable && panel.mScrollUpBounds.Contains(x, y))
  {
    ScrollPanel(panelIdx, -1);
  }
  else if (panel.mScrollable && panel.mScrollDownBounds.Contains(x, y))
  {
    ScrollPanel(panelIdx, 1);
  }
  else if (IsSelectable(panel.GetItem(itemIdx)))
  {
    ActivateItem(panelIdx, itemIdx, false);
    return; // N.B. the control may have been removed by the menu's function
  }

  // IGraphics moves the keyboard focus to the first item of a control that is clicked, so put it back on the highlight
  UpdateFocus();
}

void IPopupMenuControl::OnMouseOver(float x, float y, const IMouseMod& mod)
{
  if (!IsOpen())
    return;

  const int panelIdx = GetPanelIdxAt(x, y);

  if (panelIdx < 0)
  {
    OnMouseOutsidePanels();
    return;
  }

  MenuPanel& panel = *mMenuPanels[panelIdx];

  if (panel.mScrollable)
  {
    const int direction = panel.mScrollUpBounds.Contains(x, y) ? -1 : (panel.mScrollDownBounds.Contains(x, y) ? 1 : 0);

    if (direction)
    {
      StartAutoScroll(panelIdx, direction);
      return;
    }
  }

  if (mScrollDirection)
    StopTimers();

  // In every other panel the highlight is on the item whose sub-menu is open
  for (int p = 0; p <= LastPanelIdx(); p++)
  {
    if (p != panelIdx)
      mMenuPanels[p]->mHighlightedItem = GetOpenSubMenuItemIdx(p);
  }

  const int itemIdx = panel.GetItemIdxAt(x, y);
  const IPopupMenu::Item* pItem = panel.GetItem(itemIdx);
  const int openSubMenuItemIdx = GetOpenSubMenuItemIdx(panelIdx);

  mActivePanelIdx = panelIdx;

  if (IsSelectable(pItem))
  {
    panel.mHighlightedItem = itemIdx;

    // The sub-menus only follow the mouse once it rests on an item, so that it can cross other items on its way to a sub-menu
    if (itemIdx != openSubMenuItemIdx && (openSubMenuItemIdx >= 0 || pItem->GetSubmenu()))
      StartHoverTimer(panelIdx, itemIdx);
    else if (mState == kSubMenuAppearing)
      StopTimers();
  }
  else
  {
    panel.mHighlightedItem = openSubMenuItemIdx;

    if (mState == kSubMenuAppearing)
      StopTimers();
  }

  SetDirty(false);
  UpdateFocus();
}

void IPopupMenuControl::OnMouseOut()
{
  if (IsOpen())
    OnMouseOutsidePanels();
}

void IPopupMenuControl::OnMouseOutsidePanels()
{
  if (mState == kSubMenuAppearing || mScrollDirection)
    StopTimers();

  for (int p = 0; p <= LastPanelIdx(); p++)
    mMenuPanels[p]->mHighlightedItem = GetOpenSubMenuItemIdx(p);

  mActivePanelIdx = LastPanelIdx();
  SetDirty(false);
  UpdateFocus();
}

void IPopupMenuControl::OnMouseWheel(float x, float y, const IMouseMod& mod, float d)
{
  const int panelIdx = IsOpen() ? GetPanelIdxAt(x, y) : -1;

  if (panelIdx < 0 || !mMenuPanels[panelIdx]->mScrollable || d == 0.f)
    return;

  const int nItems = Clip(static_cast<int>(std::round(std::fabs(d))), 1, 3);
  ScrollPanel(panelIdx, d > 0.f ? -nItems : nItems);
  OnMouseOver(x, y, mod); // a different item is under the mouse now
}

void IPopupMenuControl::ScrollPanel(int panelIdx, int nItems)
{
  MenuPanel& panel = *mMenuPanels[panelIdx];
  const int firstVisibleItem = Clip(panel.mFirstVisibleItem + nItems, 0, panel.mMaxFirstVisibleItem);

  if (firstVisibleItem == panel.mFirstVisibleItem)
    return;

  // A sub-menu would be left behind by the item that it belongs to
  ClosePanelsAfter(panelIdx);
  panel.mFirstVisibleItem = firstVisibleItem;
  LayoutPanel(panel);
  SetDirty(false);
}

#pragma mark - keyboard

bool IPopupMenuControl::OnKeyDown(float x, float y, const IKeyPress& key)
{
  if (!IsOpen())
    return false;

  // Shortcuts (Cmd on macOS, Ctrl elsewhere, and Alt) go through, so that those of the host still work while the menu is open
  if (key.C || key.A)
    return false;

  if (mState == kSubMenuAppearing || mScrollDirection)
    StopTimers();

  mUsedKeyboard = true;
  mActivePanelIdx = Clip(mActivePanelIdx, 0, LastPanelIdx());

  const int panelIdx = mActivePanelIdx;
  const MenuPanel& panel = *mMenuPanels[panelIdx];
  const int highlightedItem = panel.mHighlightedItem;

  // Moving within a panel closes its sub-menu
  auto moveTo = [&](int itemIdx) {
    if (itemIdx >= 0)
    {
      ClosePanelsAfter(panelIdx);
      SetHighlightedItem(panelIdx, itemIdx);
    }
  };

  switch (key.VK)
  {
    case kVK_DOWN:
      moveTo(FindSelectableItem(panel, highlightedItem + 1, 1));
      break;
    case kVK_UP:
      moveTo(FindSelectableItem(panel, highlightedItem < 0 ? panel.NItems() - 1 : highlightedItem - 1, -1));
      break;
    case kVK_HOME:
    case kVK_PRIOR:
      moveTo(FindSelectableItem(panel, 0, 1, false));
      break;
    case kVK_END:
    case kVK_NEXT:
      moveTo(FindSelectableItem(panel, panel.NItems() - 1, -1, false));
      break;
    case kVK_RIGHT:
    {
      const IPopupMenu::Item* pItem = panel.GetItem(highlightedItem);

      if (pItem && pItem->GetSubmenu())
        ActivateItem(panelIdx, highlightedItem, true);
      else
        moveTo(FindItemInAdjacentColumn(panel, highlightedItem, 1));
      break;
    }
    case kVK_LEFT:
    {
      const int itemIdx = FindItemInAdjacentColumn(panel, highlightedItem, -1);

      if (itemIdx >= 0)
        moveTo(itemIdx);
      else if (panelIdx > 0)
        ClosePanelsAfter(panelIdx - 1);
      break;
    }
    case kVK_RETURN:
    case kVK_SPACE:
      if (highlightedItem >= 0)
        ActivateItem(panelIdx, highlightedItem, true);
      break;
    case kVK_ESCAPE:
      if (panelIdx > 0)
        ClosePanelsAfter(panelIdx - 1);
      else
        Dismiss();
      break;
    case kVK_TAB:
      Dismiss();
      break;
    default:
    {
      // Control characters and delete are left out. N.B. matching ignores case for ASCII only
      const unsigned char c = static_cast<unsigned char>(key.utf8[0]);

      if (c > 32 && c != 127)
        TypeAhead(key.utf8);
      break;
    }
  }

  // The menu is modal, so no key should get through to anything else
  return true;
}

#pragma mark - timers

void IPopupMenuControl::StartTimer(int durationMs)
{
  SetAnimation([](IControl* pCaller) { static_cast<IPopupMenuControl*>(pCaller)->OnTimer(); }, durationMs);
}

void IPopupMenuControl::StopTimers()
{
  SetAnimation(nullptr);
  mPendingPanelIdx = mPendingItemIdx = mScrollPanelIdx = -1;
  mScrollDirection = 0;
  mState = kExpanded;
  SetPanelsOpacity(1.f);
  SetDirty(false);
}

void IPopupMenuControl::StartHoverTimer(int panelIdx, int itemIdx)
{
  if (mState == kSubMenuAppearing && mPendingPanelIdx == panelIdx && mPendingItemIdx == itemIdx)
    return;

  StopTimers();
  mPendingPanelIdx = panelIdx;
  mPendingItemIdx = itemIdx;
  mState = kSubMenuAppearing;
  StartTimer(HOVER_DURATION);
}

void IPopupMenuControl::StartAutoScroll(int panelIdx, int direction)
{
  if (mScrollDirection == direction && mScrollPanelIdx == panelIdx)
    return;

  StopTimers();
  mScrollPanelIdx = panelIdx;
  mScrollDirection = direction;
  StartTimer(SCROLL_INTERVAL);
}

void IPopupMenuControl::OnTimer()
{
  const double progress = GetAnimationProgress();

  if (progress > 1.)
    OnEndAnimation();
  else if (mState == kExpanding)
    SetPanelsOpacity(static_cast<float>(progress));
  else if (mState == kCollapsing)
    SetPanelsOpacity(1.f - static_cast<float>(progress));
}

void IPopupMenuControl::OnEndAnimation()
{
  const EPopupState state = mState;

  IControl::OnEndAnimation(); // frees the animation function

  switch (state)
  {
    case kExpanding:
      mState = kExpanded;
      SetPanelsOpacity(1.f);
      break;
    case kSubMenuAppearing:
      mState = kExpanded;
      ApplyPendingHover();
      break;
    case kExpanded:
      if (mScrollDirection && mScrollPanelIdx <= LastPanelIdx())
      {
        const MenuPanel& panel = *mMenuPanels[mScrollPanelIdx];
        ScrollPanel(mScrollPanelIdx, mScrollDirection);

        if (panel.mFirstVisibleItem > 0 && panel.mFirstVisibleItem < panel.mMaxFirstVisibleItem)
          StartTimer(SCROLL_INTERVAL);
        else
          mScrollDirection = 0;
      }
      break;
    case kCollapsing:
      // N.B. the bounds are left as they are, so that what the menu covered gets redrawn
      mMenuPanels.clear();
      mState = kCollapsed;
      SetTargetRECT(mSpecifiedCollapsedBounds);
      Hide(true);
      GetUI()->UpdateTooltips(); // enables them again
      break;
    default:
      break;
  }
}

void IPopupMenuControl::ApplyPendingHover()
{
  const int panelIdx = mPendingPanelIdx;
  const int itemIdx = mPendingItemIdx;

  mPendingPanelIdx = mPendingItemIdx = -1;

  if (panelIdx < 0 || panelIdx > LastPanelIdx())
    return;

  if (!OpenSubMenu(panelIdx, itemIdx, false))
    ClosePanelsAfter(panelIdx);
}

void IPopupMenuControl::SetPanelsOpacity(float opacity)
{
  for (auto& pPanel : mMenuPanels)
    pPanel->mBlend.mWeight = Clip(opacity, 0.f, 1.f) * mOpacity;
}

#pragma mark - layout

IRECT IPopupMenuControl::GetAvailableBounds() const
{
  const IRECT bounds = mMaxBounds.W() > 0.f ? mMaxBounds : GetUI()->GetBounds();
  return bounds.GetPadded(-MARGIN);
}

void IPopupMenuControl::MeasurePanel(MenuPanel& panel, float& width, float& height) const
{
  const IGraphics* pUI = GetUI();
  IRECT textBounds;

  pUI->MeasureText(mText, "Ay", textBounds);
  const float cellHeight = std::ceil(std::max(textBounds.H(), mText.mSize)) + (2.f * CELL_VPAD);
  float textWidth = 0.f;
  WDL_String str;

  height = 2.f * PAD;

  for (int i = 0; i < panel.NItems(); i++)
  {
    const IPopupMenu::Item* pItem = panel.GetItem(i);

    if (!pItem)
      continue;

    if (!pItem->GetIsSeparator())
    {
      panel.GetItemText(i, str);
      pUI->MeasureText(mText, str.Get(), textBounds);
      textWidth = std::max(textWidth, textBounds.W());
    }

    panel.mCellHeights[i] = pItem->GetIsSeparator() ? mSeparatorSize : cellHeight;
    height += panel.mCellHeights[i];
  }

  width = std::max(std::ceil(textWidth) + TICK_SIZE + ARROW_SIZE + (2.f * PAD), MIN_PANEL_WIDTH);
}

IRECT IPopupMenuControl::PlaceMainPanel(MenuPanel& panel, float width, float height)
{
  const IRECT available = GetAvailableBounds();
  const IRECT& anchor = mAnchorArea;
  const bool isPoint = anchor.W() <= 0.f && anchor.H() <= 0.f;
  const bool callout = mCallOut && !isPoint;
  const float gap = callout ? CALLOUT_SPACE : (isPoint ? 0.f : 2.f);
  const bool leftHalf = anchor.MW() <= available.MW();

  width = std::min(width, available.W());
  height = std::min(height, available.H());

  // A drop down menu is at least as wide as what it drops down from
  if (!isPoint && !callout && mForcedSouth)
    width = Clip(anchor.W(), width, available.W());

  auto fits = [&](EArrowDir dir) {
    switch (dir)
    {
      case kSouth: return anchor.B + gap + height <= available.B;
      case kNorth: return anchor.T - gap - height >= available.T;
      case kEast:  return anchor.R + gap + width <= available.R;
      default:     return anchor.L - gap - width >= available.L;
    }
  };

  const EArrowDir nearSide = leftHalf ? kEast : kWest;
  const EArrowDir farSide = leftHalf ? kWest : kEast;
  const EArrowDir below[4] = { kSouth, kNorth, nearSide, farSide };
  const EArrowDir beside[4] = { nearSide, farSide, kSouth, kNorth };
  const EArrowDir* order = (mForcedSouth || isPoint) ? below : beside;

  bool clear = false; // does the menu leave the anchor area uncovered
  mCalloutArrowDir = order[0];

  for (int i = 0; i < 4 && !clear; i++)
  {
    if (fits(order[i]))
    {
      mCalloutArrowDir = order[i];
      clear = true;
    }
  }

  const float c = CALLOUT_SPACE * 0.5f;
  float x, y;

  switch (mCalloutArrowDir)
  {
    case kSouth:
    case kNorth:
      x = callout ? anchor.MW() - (width * 0.5f) : anchor.L;
      y = mCalloutArrowDir == kSouth ? anchor.B + gap : anchor.T - gap - height;

      // Make room for sub-menus on the side that they are going to appear
      if (mMenu->HasSubMenus())
        x += leftHalf ? -mMenuShift : mMenuShift;

      panel.mCalloutArrowBounds = mCalloutArrowDir == kSouth ? IRECT(anchor.MW() - c, anchor.B, anchor.MW() + c, anchor.B + gap)
                                                             : IRECT(anchor.MW() - c, anchor.T - gap, anchor.MW() + c, anchor.T);
      break;
    default:
      x = mCalloutArrowDir == kEast ? anchor.R + gap : anchor.L - gap - width;
      y = callout ? anchor.MH() - (height * 0.5f) : anchor.T;

      panel.mCalloutArrowBounds = mCalloutArrowDir == kEast ? IRECT(anchor.R, anchor.MH() - c, anchor.R + gap, anchor.MH() + c)
                                                            : IRECT(anchor.L - gap, anchor.MH() - c, anchor.L, anchor.MH() + c);
      break;
  }

  if (!callout || !clear)
    panel.mCalloutArrowBounds = IRECT();

  x = Clip(x, available.L, available.R - width);
  y = Clip(y, available.T, available.B - height);

  return IRECT(x, y, x + width, y + height);
}

IRECT IPopupMenuControl::PlaceSubPanel(MenuPanel& panel, const MenuPanel& parentPanel, float width, float height) const
{
  const IRECT available = GetAvailableBounds();
  const IRECT& parentBounds = parentPanel.mTargetRECT;
  const IRECT& cellBounds = parentPanel.mCellBounds[panel.mParentItemIdx];
  const float gap = mCallOut ? CALLOUT_SPACE : -SUBMENU_OVERLAP;

  width = std::min(width, available.W());
  height = std::min(height, available.H());

  const bool fitsOnRight = parentBounds.R + gap + width <= available.R;
  const bool fitsOnLeft = parentBounds.L - gap - width >= available.L;

  // Sub-menus keep going in the same direction, until they run out of room
  panel.mOnRight = parentPanel.mOnRight ? (fitsOnRight || !fitsOnLeft) : !(fitsOnLeft || !fitsOnRight);

  float x = panel.mOnRight ? parentBounds.R + gap : parentBounds.L - gap - width;
  float y = cellBounds.T - PAD; // lines the first item up with the item that the sub-menu belongs to

  if (mCallOut)
  {
    const float c = CALLOUT_SPACE * 0.5f;
    panel.mCalloutArrowBounds = panel.mOnRight ? IRECT(parentBounds.R, cellBounds.MH() - c, parentBounds.R + gap, cellBounds.MH() + c)
                                               : IRECT(parentBounds.L - gap, cellBounds.MH() - c, parentBounds.L, cellBounds.MH() + c);
  }

  x = Clip(x, available.L, available.R - width);
  y = Clip(y, available.T, available.B - height);

  return IRECT(x, y, x + width, y + height);
}

void IPopupMenuControl::LayoutPanel(MenuPanel& panel) const
{
  const int nItems = panel.NItems();
  IRECT cells = panel.mTargetRECT.GetPadded(-PAD);

  panel.mScrollUpBounds = panel.mScrollDownBounds = IRECT();
  panel.mMaxFirstVisibleItem = 0;

  if (panel.mScrollable)
  {
    // N.B. the space for the arrows is always there, so that the cells stay where they are when scrolling starts
    panel.mScrollUpBounds = cells.ReduceFromTop(SCROLL_ARROW_HEIGHT);
    panel.mScrollDownBounds = cells.ReduceFromBottom(SCROLL_ARROW_HEIGHT);

    float height = 0.f;
    int i = nItems;

    while (i > 0 && height + panel.mCellHeights[i - 1] <= cells.H() + 0.5f)
      height += panel.mCellHeights[--i];

    panel.mMaxFirstVisibleItem = std::min(i, nItems - 1);
  }

  panel.mFirstVisibleItem = Clip(panel.mFirstVisibleItem, 0, panel.mMaxFirstVisibleItem);

  const float columnWidth = (cells.W() - ((panel.mNColumns - 1) * COLUMN_GAP)) / panel.mNColumns;
  float y = cells.T;
  int column = 0;

  for (int i = 0; i < nItems; i++)
  {
    const float height = panel.mCellHeights[i];

    if (panel.mCellColumns[i] != column)
    {
      column = panel.mCellColumns[i];
      y = cells.T;
    }

    if (i < panel.mFirstVisibleItem || y + height > cells.B + 0.5f)
    {
      panel.mCellBounds[i] = IRECT();
    }
    else
    {
      const float x = cells.L + (column * (columnWidth + COLUMN_GAP));
      panel.mCellBounds[i] = IRECT(x, y, x + columnWidth, y + height);
      y += height;
    }
  }
}

void IPopupMenuControl::UpdateBounds(bool reset)
{
  IRECT bounds = reset ? IRECT() : mRECT;

  for (auto& pPanel : mMenuPanels)
    bounds = bounds.Union(pPanel->mRECT).Union(pPanel->mCalloutArrowBounds);

  bounds = bounds.Intersect(GetUI()->GetBounds());

  SetTargetAndDrawRECTs(bounds);
}

#pragma mark - drawing

void IPopupMenuControl::Draw(IGraphics& g)
{
  for (auto& pPanel : mMenuPanels)
    DrawPanel(g, *pPanel);
}

void IPopupMenuControl::DrawPanel(IGraphics& g, MenuPanel& panel)
{
  IBlend* pBlend = &panel.mBlend;

  DrawPanelShadow(g, &panel);
  DrawPanelBackground(g, &panel);

  if (panel.mCalloutArrowBounds.W() > 0.f)
  {
    if (panel.mParentItemIdx < 0)
    {
      DrawCalloutArrow(g, panel.mCalloutArrowBounds, pBlend);
    }
    else
    {
      mSubmenuOnRight = panel.mOnRight;
      DrawSubMenuCalloutArrow(g, panel.mCalloutArrowBounds, pBlend);
    }
  }

  if (panel.mScrollable)
  {
    const bool isScrolling = mScrollDirection && &panel == mMenuPanels[std::min(mScrollPanelIdx, LastPanelIdx())].get();

    if (panel.mFirstVisibleItem > 0)
      DrawUpArrow(g, panel.mScrollUpBounds, isScrolling && mScrollDirection < 0, pBlend);

    if (panel.mFirstVisibleItem < panel.mMaxFirstVisibleItem)
      DrawDownArrow(g, panel.mScrollDownBounds, isScrolling && mScrollDirection > 0, pBlend);
  }

  if (panel.mNColumns > 1)
  {
    const IRECT cells = panel.mTargetRECT.GetPadded(-PAD);
    const float columnWidth = (cells.W() - ((panel.mNColumns - 1) * COLUMN_GAP)) / panel.mNColumns;

    for (int c = 1; c < panel.mNColumns; c++)
    {
      const float x = cells.L + (c * (columnWidth + COLUMN_GAP)) - (COLUMN_GAP * 0.5f);
      g.FillRect(mSeparatorColor, IRECT(x - 0.5f, cells.T + PAD, x + 0.5f, cells.B - PAD), pBlend);
    }
  }

  for (int i = panel.mFirstVisibleItem; i < panel.NItems(); i++)
  {
    const IPopupMenu::Item* pItem = panel.GetItem(i);
    const IRECT& bounds = panel.mCellBounds[i];

    if (!pItem || !panel.IsItemVisible(i))
      continue;

    if (pItem->GetIsSeparator())
    {
      DrawSeparator(g, bounds, pBlend);
      continue;
    }

    const bool sel = i == panel.mHighlightedItem;

    panel.GetItemText(i, mCellStr);
    DrawCellBackground(g, bounds, pItem, sel, pBlend);
    DrawCellText(g, bounds, pItem, sel, pBlend);

    if (pItem->GetChecked())
      DrawTick(g, bounds, pItem, sel, pBlend);

    if (pItem->GetSubmenu())
      DrawSubMenuArrow(g, bounds, pItem, sel, pBlend);
  }
}

void IPopupMenuControl::DrawCalloutArrow(IGraphics& g, const IRECT& bounds, IBlend* pBlend)
{
  // The arrow points from the menu to the area that it was opened for
  switch (mCalloutArrowDir)
  {
    case kNorth: g.FillTriangle(mPanelBackgroundColor, bounds.L, bounds.T, bounds.R, bounds.T, bounds.MW(), bounds.B, pBlend); break;
    case kSouth: g.FillTriangle(mPanelBackgroundColor, bounds.L, bounds.B, bounds.R, bounds.B, bounds.MW(), bounds.T, pBlend); break;
    case kEast:  g.FillTriangle(mPanelBackgroundColor, bounds.R, bounds.T, bounds.R, bounds.B, bounds.L, bounds.MH(), pBlend); break;
    case kWest:  g.FillTriangle(mPanelBackgroundColor, bounds.L, bounds.T, bounds.L, bounds.B, bounds.R, bounds.MH(), pBlend); break;
  }
}

void IPopupMenuControl::DrawSubMenuCalloutArrow(IGraphics& g, const IRECT& bounds, IBlend* pBlend)
{
  // The arrow points from the sub-menu to the item that it belongs to
  if (mSubmenuOnRight)
    g.FillTriangle(mPanelBackgroundColor, bounds.R, bounds.T, bounds.R, bounds.B, bounds.L, bounds.MH(), pBlend);
  else
    g.FillTriangle(mPanelBackgroundColor, bounds.L, bounds.T, bounds.L, bounds.B, bounds.R, bounds.MH(), pBlend);
}

void IPopupMenuControl::DrawPanelBackground(IGraphics& g, MenuPanel* panel)
{
  g.FillRoundRect(mPanelBackgroundColor, panel->mTargetRECT, mRoundness, &panel->mBlend);
  g.DrawRoundRect(mPanelBorderColor, panel->mTargetRECT, mRoundness, &panel->mBlend);
}

void IPopupMenuControl::DrawPanelShadow(IGraphics& g, MenuPanel* panel)
{
  g.DrawFastDropShadow(panel->mTargetRECT, panel->mRECT, 2.f, mRoundness, mDropShadowSize, &panel->mBlend);
}

void IPopupMenuControl::DrawCellBackground(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend)
{
  if (sel)
    g.FillRoundRect(mCellBackGroundColor, bounds, mCellRoundness, pBlend);
}

void IPopupMenuControl::DrawCellText(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend)
{
  IText text = mText;
  IRECT textBounds = GetCellTextBounds(bounds);

  if (pItem->GetIsTitle())
  {
    // A title is a heading for the items that follow it
    text.mSize *= TITLE_TEXT_SCALE;
    text.mFGColor = mDisabledItemColor;
    textBounds = bounds.GetHPadded(-TEXT_HPAD);
  }
  else if (sel)
    text.mFGColor = mItemMouseoverColor;
  else
    text.mFGColor = pItem->GetEnabled() ? mItemColor : mDisabledItemColor;

  g.DrawText(text, mCellStr.Get(), textBounds, pBlend);
}

void IPopupMenuControl::DrawTick(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend)
{
  const IColor& color = sel ? mItemMouseoverColor : (pItem->GetEnabled() ? mItemColor : mDisabledItemColor);
  const IRECT tickBounds = GetCellTickBounds(bounds);
  const float x = tickBounds.MW();
  const float y = tickBounds.MH();

  StrokeLines(g, color, x - 4.f, y + 0.5f, x - 1.5f, y + 3.f, x + 4.f, y - 3.5f, pBlend);
}

void IPopupMenuControl::DrawSubMenuArrow(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend)
{
  const IColor& color = sel ? mItemMouseoverColor : (pItem->GetEnabled() ? mItemColor : mDisabledItemColor);
  const IRECT arrowBounds = GetCellArrowBounds(bounds);
  const float x = arrowBounds.MW();
  const float y = arrowBounds.MH();

  StrokeLines(g, color, x - 2.f, y - 4.f, x + 2.f, y, x - 2.f, y + 4.f, pBlend);
}

void IPopupMenuControl::DrawUpArrow(IGraphics& g, const IRECT& bounds, bool sel, IBlend* pBlend)
{
  const float x = bounds.MW();
  const float y = bounds.MH();

  StrokeLines(g, sel ? mCellBackGroundColor : mItemColor, x - 4.f, y + 2.f, x, y - 2.f, x + 4.f, y + 2.f, pBlend);
}

void IPopupMenuControl::DrawDownArrow(IGraphics& g, const IRECT& bounds, bool sel, IBlend* pBlend)
{
  const float x = bounds.MW();
  const float y = bounds.MH();

  StrokeLines(g, sel ? mCellBackGroundColor : mItemColor, x - 4.f, y - 2.f, x, y + 2.f, x + 4.f, y - 2.f, pBlend);
}

void IPopupMenuControl::DrawSeparator(IGraphics& g, const IRECT& bounds, IBlend* pBlend)
{
  g.FillRect(mSeparatorColor, IRECT(bounds.L + TEXT_HPAD, bounds.MH() - 0.5f, bounds.R - TEXT_HPAD, bounds.MH() + 0.5f), pBlend);
}

#pragma mark - accessibility

void IPopupMenuControl::UpdateFocus()
{
  if (!IsOpen())
    return;

  const int panelIdx = Clip(mActivePanelIdx, 0, LastPanelIdx());

  // N.B. the highlight shows where the focus is, so there is no need for a focus ring
  GetUI()->SetKeyboardFocus(this, GetNodeIdx(panelIdx, mMenuPanels[panelIdx]->mHighlightedItem), false);
}

int IPopupMenuControl::GetNodeIdx(int panelIdx, int itemIdx) const
{
  // Each panel has a node, which is followed by a node for each of its items that is exposed. See GetAccessibleNodes()
  int nodeIdx = 0;

  for (int p = 0; p <= panelIdx && p <= LastPanelIdx(); p++)
  {
    const MenuPanel& panel = *mMenuPanels[p];
    const int panelNodeIdx = nodeIdx++;

    if (p < panelIdx)
    {
      for (int i = 0; i < panel.NItems(); i++)
        nodeIdx += IsExposed(panel.GetItem(i));

      continue;
    }

    if (itemIdx < 0 || !IsExposed(panel.GetItem(itemIdx)))
      return panelNodeIdx;

    for (int i = 0; i < itemIdx; i++)
      nodeIdx += IsExposed(panel.GetItem(i));

    return nodeIdx;
  }

  return 0;
}

bool IPopupMenuControl::GetItemForNodeIdx(int nodeIdx, int& panelIdx, int& itemIdx) const
{
  int n = 0;

  for (int p = 0; p <= LastPanelIdx(); p++)
  {
    const MenuPanel& panel = *mMenuPanels[p];

    if (n++ == nodeIdx)
    {
      panelIdx = p;
      itemIdx = -1;
      return true;
    }

    for (int i = 0; i < panel.NItems(); i++)
    {
      if (IsExposed(panel.GetItem(i)) && n++ == nodeIdx)
      {
        panelIdx = p;
        itemIdx = i;
        return true;
      }
    }
  }

  return false;
}

void IPopupMenuControl::GetAccessibleNodes(IAccessibleNodeList& nodes)
{
  // N.B. the order of the nodes has to match GetNodeIdx()
  mDescribedMenus.clear();

  if (!IsOpen())
    return;

  int parentNodeIdx = 0; // the node of the item that the panel is the sub-menu of

  for (int p = 0; p <= LastPanelIdx(); p++)
  {
    const MenuPanel& panel = *mMenuPanels[p];
    const int panelNodeIdx = static_cast<int>(nodes.size());
    const int openSubMenuItemIdx = GetOpenSubMenuItemIdx(p);
    const IPopupMenu::Item* pParentItem = p > 0 ? mMenuPanels[p - 1]->GetItem(panel.mParentItemIdx) : nullptr;
    const char* title = pParentItem ? pParentItem->GetText() : panel.mMenu->GetRootTitle();

    mDescribedMenus.push_back(panel.mMenu);

    nodes.emplace_back();
    IAccessibleNode& panelNode = nodes.back();
    panelNode.role = EAccessibleRole::Menu;
    panelNode.label.Set(CStringHasContents(title) ? title : "Menu");
    panelNode.bounds = panel.mTargetRECT;
    panelNode.parent = parentNodeIdx;

    for (int i = 0; i < panel.NItems(); i++)
    {
      const IPopupMenu::Item* pItem = panel.GetItem(i);

      if (!IsExposed(pItem))
        continue;

      if (i == openSubMenuItemIdx)
        parentNodeIdx = static_cast<int>(nodes.size());

      nodes.emplace_back();
      IAccessibleNode& node = nodes.back();
      node.role = pItem->GetIsTitle() ? EAccessibleRole::Label : EAccessibleRole::MenuItem;
      panel.GetItemText(i, node.label);
      node.bounds = panel.IsItemVisible(i) ? panel.mCellBounds[i] : panel.mTargetRECT;
      node.parent = panelNodeIdx;
      node.disabled = !pItem->GetEnabled();
      node.focusable = IsSelectable(pItem);

      if (pItem->GetChecked())
        node.toggled = 1;

      if (pItem->GetSubmenu())
        node.expanded = i == openSubMenuItemIdx ? 1 : 0;
    }
  }
}

bool IPopupMenuControl::OnAccessibleAction(EAccessibleAction action, int nodeIdx, double value)
{
  int panelIdx, itemIdx;

  if (!IsOpen() || !GetItemForNodeIdx(nodeIdx, panelIdx, itemIdx))
    return false;

  // The index is of a node as it was last described. If a sub-menu has opened in place of another since then, it could now
  // be a different item, so the menus up to the node's panel have to be the ones that were described. N.B. closing a
  // sub-menu doesn't change the nodes that come before it
  for (int p = 0; p <= panelIdx; p++)
  {
    if (p >= static_cast<int>(mDescribedMenus.size()) || mDescribedMenus[p] != mMenuPanels[p]->mMenu)
      return action == EAccessibleAction::Focus; // handled, so that the focus doesn't go to the node instead
  }

  switch (action)
  {
    case EAccessibleAction::Focus:
      // The focus is where the highlight is, so move the highlight rather than letting the focus go to the node
      if (itemIdx >= 0 && !IsSelectable(mMenuPanels[panelIdx]->GetItem(itemIdx)))
        return true;

      if (mState == kSubMenuAppearing || mScrollDirection)
        StopTimers();

      if (itemIdx != GetOpenSubMenuItemIdx(panelIdx))
        ClosePanelsAfter(panelIdx);

      mActivePanelIdx = panelIdx;
      SetHighlightedItem(panelIdx, itemIdx >= 0 ? itemIdx : GetOpenSubMenuItemIdx(panelIdx));
      return true;
    case EAccessibleAction::Click:
      if (itemIdx < 0)
        return false;

      mUsedKeyboard = true;
      mActivePanelIdx = panelIdx;
      ActivateItem(panelIdx, itemIdx, true);
      return true;
    default:
      return false;
  }
}
