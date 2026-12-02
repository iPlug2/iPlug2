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
 * @copydoc IPopupMenuControl
 */

#include <memory>
#include <vector>

#include "IControl.h"

BEGIN_IPLUG_NAMESPACE
BEGIN_IGRAPHICS_NAMESPACE

/** A base control for a pop-up menu/drop-down list that stays within the bounds of the IGraphics context.
 * This is mainly used as a special control that lives outside the main IGraphics control stack.
 * For replacing generic menus this can be added with IGraphics::AttachPopupMenuControl().
 * If used in the main IControl stack, you probably want it to be the very last control that is added, so that it gets drawn on top.
 *
 * The menu can be used with the mouse, or with the keyboard: the arrow keys move through the items and in and out of sub-menus,
 * return/space choose an item, escape goes back a level, and typing jumps to the item that starts with what was typed.
 * While it is open the menu is modal, and it is exposed to assistive technology as a menu \see IControl::GetAccessibleNodes()
 * @ingroup SpecialControls */
class IPopupMenuControl : public IControl
{
public:
  /** An enumerated list, that is used to determine the state of the menu */
  enum EPopupState
  {
    kCollapsed = 0,
    kExpanding, // fading in
    kExpanded,
    kCollapsing, // fading out, after an item was chosen or the menu was dismissed
    kFlickering, // no longer used
    kSubMenuAppearing, // the mouse is resting on an item, and the sub-menus are about to change to match it
    kIdling, // no longer used
  };

  enum EArrowDir
  {
    kNorth,
    kEast,
    kSouth,
    kWest
  };

  /** Create a new IPopupMenuControl
  * @param paramIdx Whether this control should be linked to a parameter
  * @param text An IText specifying properties of the menu text
  * @param collapsedBounds If this control, when collapsed should occupy an area of the graphics context, specify this, otherwise the collapsed area is empty
  * @param expandedBounds If you want to explicitly specify the size of the expanded pop-up, you can specify an area here */
  IPopupMenuControl(int paramIdx = kNoParameter, IText text = IText(16), IRECT collapsedBounds = IRECT(), IRECT expandedBounds = IRECT());
  virtual ~IPopupMenuControl();

  //IControl
  void Draw(IGraphics& g) override;
  void OnMouseDown(float x, float y, const IMouseMod& mod) override;
  void OnMouseOver(float x, float y, const IMouseMod& mod) override;
  void OnMouseOut() override;
  void OnMouseWheel(float x, float y, const IMouseMod& mod, float d) override;
  bool OnKeyDown(float x, float y, const IKeyPress& key) override;
  void OnEndAnimation() override;
  void GetAccessibleNodes(IAccessibleNodeList& nodes) override;
  bool OnAccessibleAction(EAccessibleAction action, int nodeIdx = 0, double value = 1.) override;

  //IPopupMenuControl

  /** Call this to set the Panel color */
  void SetPanelColor(IColor color) { mPanelBackgroundColor = color; }
  /** Call this to set the color of the outline of the panels */
  void SetPanelBorderColor(IColor color) { mPanelBorderColor = color; }
  /** Call this to set the Cell color when mouse is over it */
  void SetCellBackgroundColor(IColor color) { mCellBackGroundColor = color; }
  /** Call this to set the mouseover color for text, tick, and arrows on menu panels*/
  void SetItemMouseoverColor(IColor color) { mItemMouseoverColor = color; }
  /** Call this to set the color of enabled text items, ticks and arrows on menu panels*/
  void SetItemColor(IColor color) { mItemColor = color; }
  /** Call this to set the text color of disabled items and titles on menu panels */
  void SetDisabledItemColor(IColor color) { mDisabledItemColor = color; }
  /** Call this to set the Separator color on menu panels */
  void SetSeparatorColor(IColor color) { mSeparatorColor = color; }
  /** Sets the amount the main menu is shifted to make room for submenus. This helps on small GUI's where submenus will intrude upon the main menu.
   * This does not affect the positioning of menus that do not contain submenus.
   * @param distance The distance in pixels to shift the main menu. Use only positive numbers. It will shift left if the center of the control that
   * opens it is left of center of UI and to the right if otherwise. */
  void SetShiftForSubmenus(float distance) { mMenuShift = distance; }
  /** If set true (the default), the menu appears below the area it was opened for, if there is room for it. Otherwise it appears beside it. */
  void SetMenuForcedSouth(bool isForcedSouth) { mForcedSouth = isForcedSouth;}

  /** Call this to create a pop-up menu. If a menu is already open it is replaced.
   * @param menu Reference to a menu from which to populate this user interface control. NOTE: this object should not be a temporary, otherwise when the menu returns asynchronously, it may not exist.
   * @param anchorArea The pop-up menu opens adjacent to this area, and avoids covering it if it can. An empty area (a point) is where the corner of a context menu goes */
  void CreatePopupMenu(IPopupMenu& menu, const IRECT& anchorArea);

  /** Close the menu, without anything being chosen. The control that opened the menu is told */
  void Dismiss();

  /** @return \true if the pop-up is fully expanded */
  bool GetExpanded() const { return mState == kExpanded; }

  /** @return \true if the menu is on screen and can be used, i.e. from the moment that it is created until something is chosen or it is dismissed */
  bool IsOpen() const { return mState == kExpanding || mState == kExpanded || mState == kSubMenuAppearing; }

  /** @return EPopupState indicating the state of the pop-up */
  EPopupState GetState() const { return mState; }

  /** Force the menu to open with a specific bounds - useful on small screens for making it modal.*/
  void SetExpandedBounds(const IRECT& bounds) { mSpecifiedExpandedBounds = bounds; }

  /** Set if the menu is shifted away from where the control is created with a callout arrow (for fat fingers on touchscreens) */
  void SetCallout(bool callout) { mCallOut = callout; }

  /** Lay menus out in columns, starting a new column whenever one has this many items. A menu's own setting takes precedence \see IPopupMenu::SetNItemsPerColumn()
   * @param nItems The maximum number of items in a column, or 0 for a single column (the default) */
  void SetMaxColumnItems(int nItems) { mMaxColumnItems = nItems; }

  /** Set what happens to a menu that is too tall to fit
   * @param wrap If \c true its items continue in further columns, otherwise (the default) the menu scrolls. A menu that is too wide when in columns scrolls regardless */
  void SetWrapIntoColumns(bool wrap) { mWrapIntoColumns = wrap; }

  /** Set the bounds that the menu can potentially occupy, if not the full graphics context */
  void SetMaxBounds(const IRECT& bounds) { mMaxBounds = bounds; }

protected:
  /** MenuPanel manages the rectangle of a single menu, and the rectangles of the cells for each of its items.
   * The panels that are open form a chain: the first is the main menu, and every other panel is a sub-menu of the one before it */
  class MenuPanel
  {
  public:
    MenuPanel(IPopupMenu& menu, int parentItemIdx);

    MenuPanel(const MenuPanel&) = delete;
    MenuPanel& operator=(const MenuPanel&) = delete;

    /** @return The number of items that the panel was laid out for */
    int NItems() const { return static_cast<int>(mCellBounds.size()); }

    /** @return The item at an index, or nullptr if there isn't one (the menu can be changed while it is open) */
    const IPopupMenu::Item* GetItem(int itemIdx) const;

    /** Get the text of an item as it is displayed, which includes its number if the menu has a prefix \see IPopupMenu::SetPrefix() */
    void GetItemText(int itemIdx, WDL_String& str) const;

    /** @return The index of the item whose cell is at a position, or -1 */
    int GetItemIdxAt(float x, float y) const;

    /** @return \c true if the item has a cell at the moment, which is not the case if it is scrolled out of view */
    bool IsItemVisible(int itemIdx) const { return itemIdx >= 0 && itemIdx < NItems() && mCellBounds[itemIdx].W() > 0.f; }

    /** Take copies of the visible items, so that the panel can still be drawn once the menu has been handed back to its owner */
    void Detach();

    IPopupMenu* mMenu; // The IPopupMenu that this panel is displaying, nullptr once detached
    IRECT mRECT; // The drawing bounds for this panel, including its shadow
    IRECT mTargetRECT; // The bounds of the panel's background
    IRECT mScrollUpBounds; // Where the arrows go if the panel can scroll
    IRECT mScrollDownBounds;
    IRECT mCalloutArrowBounds; // Where the arrow goes that links the panel to what it belongs to, if there is one
    IBlend mBlend = { EBlend::Default, 0.f }; // For fading the panel in and out
    std::vector<IRECT> mCellBounds; // One per item in the menu. Empty for items that are scrolled out of view
    std::vector<float> mCellHeights; // One per item in the menu
    std::vector<int> mCellColumns; // One per item in the menu: the column that it is in
    int mNColumns = 1;
    int mPrefix = 0; // The menu's prefix: 0 for none, otherwise the items are numbered with at least this many digits
    int mParentItemIdx = -1; // The item in the previous panel that this is the sub-menu of
    int mHighlightedItem = -1; // The item that the mouse is over or that was reached with the keyboard, or whose sub-menu is open
    int mFirstVisibleItem = 0; // Greater than 0 when scrolled
    int mMaxFirstVisibleItem = 0; // The value of mFirstVisibleItem when scrolled to the end
    bool mScrollable = false; // The items don't all fit
    bool mOnRight = true; // For a sub-menu: is it on the right of the panel it belongs to

  private:
    std::vector<std::unique_ptr<IPopupMenu::Item>> mDetachedItems;
  };

  /** Override this method to change the way Callout arrows are drawn*/
  virtual void DrawCalloutArrow(IGraphics& g, const IRECT& bounds, IBlend* pBlend);
  /** Override this method to change the way Callout arrows for Submenus are drawn*/
  virtual void DrawSubMenuCalloutArrow(IGraphics& g, const IRECT& bounds, IBlend* pBlend);
  /** Override this method to change the background of the pop-up menu panel */
  virtual void DrawPanelBackground(IGraphics& g, MenuPanel* panel);
  /** Override this method to change the shadow of the pop-up menu panel */
  virtual void DrawPanelShadow(IGraphics& g, MenuPanel* panel);
  /** Override this method to change the way a cell's background is drawn */
  virtual void DrawCellBackground(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend);
  /** Override this method to change the way a cell's text is drawn. The text to draw is in mCellStr, which is the item's text with its number in front if the menu has a prefix */
  virtual void DrawCellText(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend);
  /** Override this method to change the way a checked cell's "tick" is drawn */
  virtual void DrawTick(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend);
  /** Override this method to change the way a submenu cell's arrow is drawn */
  virtual void DrawSubMenuArrow(IGraphics& g, const IRECT& bounds, const IPopupMenu::Item* pItem, bool sel, IBlend* pBlend);
  /** Override this method to change the way a scroll up cell's arrow is drawn */
  virtual void DrawUpArrow(IGraphics& g, const IRECT& bounds, bool sel, IBlend* pBlend);
  /** Override this method to change the way a scroll Down cell's arrow is drawn */
  virtual void DrawDownArrow(IGraphics& g, const IRECT& bounds, bool sel, IBlend* pBlend);
  /** Override this method to change the way a cell separator is drawn  */
  virtual void DrawSeparator(IGraphics& g, const IRECT& bounds, IBlend* pBlend);

  /** @return The area that the text of an item is drawn in, given the bounds of its cell */
  IRECT GetCellTextBounds(const IRECT& bounds) const { return bounds.GetPadded(-TICK_SIZE, 0.f, -ARROW_SIZE, 0.f); }

  /** @return The area on the left of a cell where the tick of a checked item is drawn */
  IRECT GetCellTickBounds(const IRECT& bounds) const { return bounds.GetFromLeft(TICK_SIZE); }

  /** @return The area on the right of a cell where the arrow of an item with a sub-menu is drawn */
  IRECT GetCellArrowBounds(const IRECT& bounds) const { return bounds.GetFromRight(ARROW_SIZE); }

  static constexpr float TEXT_HPAD = 6.f; // The horizontal padding of text that isn't indented by the tick area, i.e. titles
  static constexpr float TICK_SIZE = 20.f; // The width of the area on the left of the cell where a tick mark appears on checked items
  static constexpr float ARROW_SIZE = 18.f; // The width of the area on the right of the cell where an arrow appears for sub-menus
  static constexpr float PAD = 4.f; // How much space between the edge of the panel and the cells
  static constexpr float CALLOUT_SPACE = 8.f; // The space between the anchor area and the menu, when there is a callout arrow

  IRECT mSpecifiedCollapsedBounds;
  IRECT mSpecifiedExpandedBounds;

  IColor mPanelBackgroundColor = IColor(255, 250, 250, 250);
  IColor mPanelBorderColor = IColor(50, 0, 0, 0);
  IColor mCellBackGroundColor = IColor(255, 0, 122, 255);
  IColor mItemMouseoverColor = COLOR_WHITE;
  IColor mItemColor = IColor(255, 30, 30, 30);
  IColor mDisabledItemColor = IColor(255, 160, 160, 160);
  IColor mSeparatorColor = IColor(40, 0, 0, 0);

  float mSeparatorSize = 9.f; // The height of a separator, which is drawn as a line in the middle
  float mRoundness = 6.f; // The roundness of the corners of the menu panel backgrounds
  float mCellRoundness = 4.f; // The roundness of the corners of the highlight of a cell
  float mDropShadowSize = 10.f; // The size in pixels of the drop shadow
  float mOpacity = 1.f; // The opacity of the menu panels when fully faded in

  WDL_String mCellStr; // While the Draw... methods for a cell are called: the text of the item as it should be displayed
  EArrowDir mCalloutArrowDir = kSouth; // The side of the anchor area that the menu is on
  bool mSubmenuOnRight = true; // While DrawSubMenuCalloutArrow() is called: is that sub-menu on the right of the panel it belongs to

private:
  using TimePoint = std::chrono::time_point<std::chrono::steady_clock>;

  /** Open the menu set by CreatePopupMenu() */
  void Expand(const IRECT& anchorArea);

  /** Start to close the menu and tell the control that opened it what was chosen
   * @param pMenu The menu or sub-menu that the choice was made in, which should have its chosen item set */
  void Collapse(IPopupMenu* pMenu);

  /** Choose the item, or open its sub-menu if it has one
   * @param viaKeyboard If \c true the first item of a sub-menu is highlighted, so that the arrow keys continue from there */
  void ActivateItem(int panelIdx, int itemIdx, bool viaKeyboard);

  /** Open the sub-menu of an item, closing any other sub-menu of that panel
   * @return \c false if the item has no sub-menu, or it can't be opened */
  bool OpenSubMenu(int panelIdx, int itemIdx, bool highlightFirstItem);

  /** Add a panel for a menu to the end of the chain: measure it, and work out where it goes */
  void AddPanel(IPopupMenu& menu, int parentItemIdx);

  /** Close the sub-menus of a panel */
  void ClosePanelsAfter(int panelIdx);

  /** Highlight an item, scrolling it into view, and move the keyboard focus to it */
  void SetHighlightedItem(int panelIdx, int itemIdx);

  /** Find an item that can be highlighted
   * @param startIdx Where to start looking
   * @param direction 1 or -1
   * @return The index of the item, or -1 if nothing can be highlighted */
  int FindSelectableItem(const MenuPanel& panel, int startIdx, int direction, bool wrap = true) const;

  /** Find the item that is beside an item, in the next or the previous column
   * @param direction 1 or -1
   * @return The index of the item, or -1 if there is no such column, or nothing in it can be highlighted */
  int FindItemInAdjacentColumn(const MenuPanel& panel, int itemIdx, int direction) const;

  /** Highlight the next item whose text starts with what has been typed recently */
  void TypeAhead(const char* utf8);

  /** Called when the mouse is over none of the panels */
  void OnMouseOutsidePanels();

  /** Called when the mouse has rested on an item for a moment: make the sub-menus match it */
  void ApplyPendingHover();

  void StartHoverTimer(int panelIdx, int itemIdx);
  void StartAutoScroll(int panelIdx, int direction);
  void StartTimer(int durationMs);
  /** Cancel whatever is in progress (a hover or auto scroll timer, or the fade in), leaving the menu expanded */
  void StopTimers();
  void OnTimer();

  void ScrollPanel(int panelIdx, int nItems);
  void SetPanelsOpacity(float opacity);

  /** Fill in the heights of a panel's cells
   * @param width On return, the width of the panel
   * @param height On return, the height of the panel if all of its items are to fit */
  void MeasurePanel(MenuPanel& panel, float& width, float& height) const;

  /** Work out where the main menu's panel should go
   * @return The bounds of the panel's background */
  IRECT PlaceMainPanel(MenuPanel& panel, float width, float height);

  /** Work out where a sub-menu's panel should go
   * @return The bounds of the panel's background */
  IRECT PlaceSubPanel(MenuPanel& panel, const MenuPanel& parentPanel, float width, float height) const;

  /** Position the cells of a panel within its bounds, for the current scroll position */
  void LayoutPanel(MenuPanel& panel) const;

  /** Set the bounds of the control to cover all of the panels
   * @param reset If \c false the bounds only grow, so that what was covered before gets redrawn */
  void UpdateBounds(bool reset);

  /** @return The area that the menu can occupy */
  IRECT GetAvailableBounds() const;

  /** @return The index of the front-most panel at a position, or -1 */
  int GetPanelIdxAt(float x, float y) const;

  /** @return The index of the last panel */
  int LastPanelIdx() const { return static_cast<int>(mMenuPanels.size()) - 1; }

  /** @return The item of a panel whose sub-menu is open, or -1 */
  int GetOpenSubMenuItemIdx(int panelIdx) const;

  /** Move the keyboard focus to the node of the highlighted item, which tells assistive technology about it */
  void UpdateFocus();

  /** @return The index of the accessible node for an item, or for the panel if itemIdx is -1 */
  int GetNodeIdx(int panelIdx, int itemIdx) const;

  /** The inverse of GetNodeIdx()
   * @return \c false if there is no such node */
  bool GetItemForNodeIdx(int nodeIdx, int& panelIdx, int& itemIdx) const;

  void DrawPanel(IGraphics& g, MenuPanel& panel);

  std::vector<std::unique_ptr<MenuPanel>> mMenuPanels; // The main menu, followed by the chain of sub-menus that are open
  EPopupState mState = kCollapsed;
  IPopupMenu* mMenu = nullptr; // Pointer to the main IPopupMenu, that this control is visualising. This control does not own the menu.
  int mActivePanelIdx = 0; // The panel that the mouse is over or that the keyboard is being used in
  int mPendingPanelIdx = -1; // While in kSubMenuAppearing, the item that the mouse is resting on
  int mPendingItemIdx = -1;
  int mScrollPanelIdx = -1; // While the mouse is over a scroll arrow, the panel and direction
  int mScrollDirection = 0;

  IControl* mPrevFocus = nullptr; // The control that had the keyboard focus before the menu opened
  int mPrevFocusNodeIdx = 0;
  bool mUsedKeyboard = false; // \c true once a key has been used in the menu, in which case the focus ring is shown when the focus goes back

  std::vector<const IPopupMenu*> mDescribedMenus; // The menu of each panel when GetAccessibleNodes() was last called, to check that node indices are current
  WDL_String mTypeAheadStr; // What has been typed recently, for jumping to an item
  TimePoint mTypeAheadTime;

  int mMaxColumnItems = 0; // How many items go in a column before a new one is started, 0 for no limit
  bool mWrapIntoColumns = false; // What to do with a menu that is too tall: continue in another column, or scroll
  bool mCallOut = false; // set true if popup should be outside of bounds (i.e. on a tablet touchscreen interface)
  bool mForcedSouth = true; // if set true the menu will appear below its control if there is enough room for it.
  float mMenuShift = 0.f; // The distance in pixels the main menu is shifted to make room for submenus (only if one exist). Set by SetShiftForSubmenus()

  IRECT mAnchorArea; // The area where the menu was triggered; menu will be adjacent, but won't occupy it.
  IRECT mMaxBounds; // if view is only showing a part of the graphics context, we need to know because menus can't go there
};

END_IGRAPHICS_NAMESPACE
END_IPLUG_NAMESPACE
