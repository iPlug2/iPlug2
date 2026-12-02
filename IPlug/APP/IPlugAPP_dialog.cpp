/*
 ==============================================================================
 
 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers. 
 
 See LICENSE.txt for  more info.
 
 ==============================================================================
*/

#include <cmath>
#include <algorithm>
#include "IPlugAPP_host.h"
#include "config.h"
#include "resource.h"

#include <ctime>

#ifdef OS_WIN
#include "asio.h"
#include "win32_utf8.h"
extern float GetScaleForHWND(HWND hWnd);
#define GET_MENU() GetMenu(gHWND)
extern bool SaveWindowScreenshot(HWND hwnd, const char* path);
#elif defined OS_MAC
#define GET_MENU() SWELL_GetCurrentMenu()
extern "C" bool SaveWindowScreenshot(void* hwnd, const char* path);
#elif defined OS_LINUX
#include <unistd.h>
#include <sys/wait.h>
#include <cerrno>
#include <strings.h>
#define GET_MENU() GetMenu(gHWND)
static bool SaveWindowScreenshot(HWND, const char* path)
{
  iplug::IPlugAPPHost* pAppHost = iplug::IPlugAPPHost::sInstance.get();
  return pAppHost && pAppHost->SaveEditorScreenshot(path);
}
#endif

using namespace iplug;

#if !defined NO_IGRAPHICS
#include "IGraphics.h"
using namespace igraphics;
#endif

#define IDT_SCREENSHOT_TIMER 1001
#define IDT_DEVICE_TIMER 1004
// How often the main window checks for audio and MIDI devices being connected or disconnected
#define DEVICE_TIMER_RATE_MS 250
// Shown after an audio device or MIDI port that's selected but not connected. It's used when it's connected again
#define DEVICE_UNAVAILABLE_SUFFIX " (not connected)"

// Guards WM_SIZE before the plugin window is open and the dialog has been sized to it. Until then the dialog's
// client area is the size of its resource template, not the editor's, and passing that to OnParentWindowResize()
// would make a plug-in that scales its UI to fit the window (PLUG_HOST_RESIZE) shrink it
static bool sPlugWindowOpen = false;

#ifdef OS_LINUX
#define IDT_OPENWINDOW_TIMER 1002

// SWELL does not position the modal dialogs it creates, and window managers
// that do not place transient windows themselves leave them at the screen
// origin. Call this before opening a modal dialog owned by pOwner: once the
// modal loop is running, a one-shot timer centres the dialog over its owner.
#define IDT_CENTRE_DIALOG_TIMER 1003
static void CALLBACK CentreOwnedDialogs(HWND pOwner, UINT, UINT_PTR timerID, DWORD)
{
  KillTimer(pOwner, timerID);
  EnumWindows([](HWND pWnd, LPARAM lParam) -> BOOL {
    HWND pOwner = reinterpret_cast<HWND>(lParam);
    if (pWnd != pOwner && GetWindow(pWnd, GW_OWNER) == pOwner && IsWindowVisible(pWnd))
    {
      RECT owner, dialog;
      GetWindowRect(pOwner, &owner);
      GetWindowRect(pWnd, &dialog);
      const int x = owner.left + ((owner.right - owner.left) - (dialog.right - dialog.left)) / 2;
      const int y = owner.top + ((owner.bottom - owner.top) - (dialog.bottom - dialog.top)) / 2;
      SetWindowPos(pWnd, 0, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    return TRUE;
  }, reinterpret_cast<LPARAM>(pOwner));
}

static void CentreNextOwnedDialog(HWND pOwner)
{
  SetTimer(pOwner, IDT_CENTRE_DIALOG_TIMER, 1, CentreOwnedDialogs);
}

// Opens a file or URL with the desktop's default application
static void OpenWithDefaultApp(const char* pFileOrURL)
{
  // Double-fork so the launched process is reparented to init and the
  // intermediate child is reaped here — no zombie accumulation.
  pid_t pid = fork();
  if (pid == 0)
  {
    pid_t grandchild = fork();
    if (grandchild == 0)
    {
      execlp("xdg-open", "xdg-open", pFileOrURL, (char*)nullptr);
      _exit(127);
    }
    _exit(grandchild > 0 ? 0 : 1);
  }
  if (pid > 0)
  {
    int status;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  }
}

// Whether a menu item's shortcut text, e.g. "Ctrl+Shift+S", is the key pressed
static bool ShortcutMatches(const char* pShortcut, const IKeyPress& key)
{
  bool ctrl = false, shift = false, alt = false;
  const char* pKey = pShortcut;

  for (const char* pPlus = strchr(pKey, '+'); pPlus && pPlus != pKey; pPlus = strchr(pKey, '+'))
  {
    const size_t len = pPlus - pKey;
    if (len == 4 && !strncasecmp(pKey, "Ctrl", len)) ctrl = true;
    else if (len == 5 && !strncasecmp(pKey, "Shift", len)) shift = true;
    else if (len == 3 && !strncasecmp(pKey, "Alt", len)) alt = true;
    else return false;
    pKey = pPlus + 1;
  }

  // Keys without Ctrl or Alt are left to the editor
  if ((!ctrl && !alt) || strlen(pKey) != 1)
    return false;

  char pressed = 0;
  if (key.VK >= kVK_A && key.VK <= kVK_Z)
    pressed = static_cast<char>('A' + (key.VK - kVK_A));
  else if (key.VK >= kVK_0 && key.VK <= kVK_9)
    pressed = static_cast<char>('0' + (key.VK - kVK_0));
  else if (key.utf8[0] && !key.utf8[1])
    pressed = key.utf8[0];

  return pressed && toupper(pressed) == toupper(*pKey) && key.C == ctrl && key.S == shift && key.A == alt;
}

// Returns the command ID of the enabled menu item whose shortcut is the key pressed, or 0
static int FindMenuShortcut(HMENU pMenu, const IKeyPress& key)
{
  const int count = GetMenuItemCount(pMenu);

  for (int i = 0; i < count; i++)
  {
    char text[256] = {};
    MENUITEMINFO mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_ID | MIIM_STATE | MIIM_SUBMENU | MIIM_TYPE;
    mii.dwTypeData = text;
    mii.cch = sizeof(text);

    if (!GetMenuItemInfo(pMenu, i, TRUE, &mii))
      continue;

    if (mii.hSubMenu)
    {
      if (const int id = FindMenuShortcut(mii.hSubMenu, key))
        return id;
    }
    else if (mii.fType != MFT_SEPARATOR && !(mii.fState & MFS_GRAYED))
    {
      if (const char* pTab = strchr(text, '\t'); pTab && ShortcutMatches(pTab + 1, key))
        return static_cast<int>(mii.wID);
    }
  }

  return 0;
}
#else
static void CentreNextOwnedDialog(HWND) {}
#endif

#ifdef OS_LINUX
// SWELL's generic backend has no keyboard accelerators, and key presses go to the
// editor's X11 window rather than the SWELL window, so IGraphicsLinux calls this
// in APP builds before passing a key press to the editor. It carries out the menu
// item whose shortcut, written after a tab in its text (e.g. "Live Edit Mode\tCtrl+E"),
// is the key pressed, like accelerators on Windows and key equivalents on macOS
bool IPlugAPPHandleKeyboardShortcut(const IKeyPress& key)
{
  // Not while a modal dialog such as the preferences is open
  if (!gHWND || !IsWindowEnabled(gHWND))
    return false;

  HMENU pMenu = GetMenu(gHWND);
  const int id = pMenu ? FindMenuShortcut(pMenu, key) : 0;

  // Posted, so the command runs from the SWELL message loop rather than while
  // the editor is dispatching its X11 events
  return id && PostMessage(gHWND, WM_COMMAND, id, 0);
}
#endif


#pragma mark - Channel routing panel

// The preferences dialog is defined in each project's resources, so the per-channel routing and the level
// meters are added to it at runtime: the dialog is widened and this panel fills the new space. It has a
// column for the plug-in's inputs and one for its outputs. Each row picks the device channel for a plug-in
// channel and shows its level. Plug-ins with more channels than fit are paged
namespace
{
  // Layout, in dialog units
  constexpr int kPanelWidth = 250;
  constexpr int kColumnX[2] = { 8, 128 };
  constexpr int kHeaderY = 8;
  constexpr int kPageComboY = 22;
  constexpr int kRowsY = 24;
  constexpr int kPagedRowsY = 40;
  constexpr int kRowHeight = 17;
  constexpr int kLabelWidth = 26;
  constexpr int kComboX = 28;
  constexpr int kComboWidth = 40;
  constexpr int kMeterX = 72;
  constexpr int kMeterWidth = 40;
  constexpr int kMeterHeight = 6;

  // Control IDs within the panel
  constexpr int kPageComboID = 1000; // + column
  constexpr int kRowComboID = 1100; // + column * kMaxRows + row
  constexpr int kMaxRows = 64;

  constexpr int kMeterTimerID = 1;
  constexpr int kMeterTimerMs = 33;
  constexpr float kMeterFloorDB = -60.f;
  constexpr float kMeterDecay = 0.92f; // per tick, about 20 dB/s
  constexpr uint32_t kClipHoldMs = 2000;

  struct RoutingColumn
  {
    ERoute mDirection = ERoute::kInput;
    int mNPlugChans = 0;
    int mNDeviceChans = 0;
    int mPage = 0;
    HWND mHeader = nullptr;
    HWND mPageCombo = nullptr;
    std::vector<HWND> mLabels;
    std::vector<HWND> mCombos;
    std::vector<float> mLevels;       // per plug-in channel, with decay
    std::vector<uint32_t> mClipUntil; // per plug-in channel, GetTickCount() time the clip indicator turns off
  };

  struct RoutingPanel
  {
    HWND mDlg = nullptr;   // the preferences dialog
    HWND mPanel = nullptr;
    HWND mStatus = nullptr; // in the dialog, where the old stereo channel menus were
    float mScaleX = 1.5f;  // pixels per dialog unit
    float mScaleY = 1.5f;
    int mRowsY = kRowsY;
    int mRowsPerPage = 1;
    RoutingColumn mColumns[2];
    WDL_String mStatusText;
  };

  RoutingPanel sPanel;

  // IGraphics undefines FillRect, which SWELL defines as a macro
  void FillRectWithBrush(HDC dc, const RECT* pRect, HBRUSH brush)
  {
  #ifdef OS_WIN
    ::FillRect(dc, pRect, brush);
  #else
    SWELL_FillRect(dc, pRect, brush);
  #endif
  }

  bool RectIsEmpty(const RECT& r) { return r.right <= r.left || r.bottom <= r.top; }

  // Adds a control's rect, in the dialog's client coordinates, to area
  void AddControlRect(HWND hwndDlg, HWND hwnd, RECT& area)
  {
    RECT r;
    GetWindowRect(hwnd, &r);
    ScreenToClient(hwndDlg, (POINT*) &r.left);
    ScreenToClient(hwndDlg, (POINT*) &r.right);
    // SWELL on macOS can return rects with top > bottom
    if (r.top > r.bottom)
      std::swap(r.top, r.bottom);

    if (RectIsEmpty(area))
      area = r;
    else
    {
      area.left = std::min(area.left, r.left);
      area.top = std::min(area.top, r.top);
      area.right = std::max(area.right, r.right);
      area.bottom = std::max(area.bottom, r.bottom);
    }
  }

  int ToPixelsX(int du) { return static_cast<int>(std::lround(du * sPanel.mScaleX)); }
  int ToPixelsY(int du) { return static_cast<int>(std::lround(du * sPanel.mScaleY)); }

  // Creates a control in a window, positioned in dialog units
  HWND MakeControl(HWND parent, bool combo, const char* label, int id, int x, int y, int w, int h)
  {
  #ifdef OS_WIN
    HWND hwnd = CreateWindowExA(0, combo ? "COMBOBOX" : "STATIC", combo ? "" : label,
                                WS_CHILD | WS_VISIBLE | (combo ? (WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | CBS_HASSTRINGS) : SS_LEFT),
                                ToPixelsX(x), ToPixelsY(y), ToPixelsX(w), ToPixelsY(combo ? 200 : h),
                                parent, (HMENU)(INT_PTR) id, gHINSTANCE, nullptr);
    SendMessage(hwnd, WM_SETFONT, SendMessage(sPanel.mDlg, WM_GETFONT, 0, 0), FALSE);
    return hwnd;
  #else
    SWELL_MakeSetCurParms(sPanel.mScaleX, sPanel.mScaleY, 0, 0, parent, false, false);
    HWND hwnd = combo ? SWELL_MakeCombo(id, x, y, w, 200, CBS_DROPDOWNLIST) : SWELL_MakeLabel(-1, label, id, x, y, w, h, 0);
    SWELL_MakeSetCurParms(1, 1, 0, 0, nullptr, false, false);
    return hwnd;
  #endif
  }

  RECT MeterRect(int col, int row)
  {
    const int x = kColumnX[col] + kMeterX;
    const int y = sPanel.mRowsY + row * kRowHeight + 4;
    return { ToPixelsX(x), ToPixelsY(y), ToPixelsX(x + kMeterWidth), ToPixelsY(y + kMeterHeight) };
  }

  // Shows the rows of a column's current page
  void UpdateRoutingRows(int col, const std::vector<int>& map)
  {
    RoutingColumn& column = sPanel.mColumns[col];
    const bool isInput = column.mDirection == ERoute::kInput;

    for (int row = 0; row < sPanel.mRowsPerPage; row++)
    {
      const int chan = column.mPage * sPanel.mRowsPerPage + row;
      const bool visible = chan < column.mNPlugChans;
      ShowWindow(column.mLabels[row], visible ? SW_SHOW : SW_HIDE);
      ShowWindow(column.mCombos[row], visible ? SW_SHOW : SW_HIDE);

      if (!visible)
        continue;

      WDL_String str;
      str.SetFormatted(32, "%s %i", isInput ? "In" : "Out", chan + 1);
      SetWindowText(column.mLabels[row], str.Get());

      HWND combo = column.mCombos[row];
      SendMessage(combo, CB_RESETCONTENT, 0, 0);
      SendMessage(combo, CB_ADDSTRING, 0, (LPARAM) "-");

      for (int i = 0; i < column.mNDeviceChans; i++)
      {
        str.SetFormatted(32, "%i", i + 1);
        SendMessage(combo, CB_ADDSTRING, 0, (LPARAM) str.Get());
      }

      const int deviceChan = chan < static_cast<int>(map.size()) ? map[chan] : 0;
      SendMessage(combo, CB_SETCURSEL, std::clamp(deviceChan, 0, column.mNDeviceChans), 0);
      EnableWindow(combo, column.mNDeviceChans > 0);
    }

    if (sPanel.mPanel)
      InvalidateRect(sPanel.mPanel, nullptr, TRUE);
  }

  // Called when the device (and so its channel count) or the routing changes
  void PopulateRoutingColumn(ERoute direction, int nPlugChans, int nDeviceChans, const std::vector<int>& map)
  {
    if (!sPanel.mPanel)
      return;

    const int col = direction == ERoute::kInput ? 0 : 1;
    RoutingColumn& column = sPanel.mColumns[col];
    column.mNPlugChans = nPlugChans;
    column.mNDeviceChans = nDeviceChans;

    const int nPages = std::max(1, (nPlugChans + sPanel.mRowsPerPage - 1) / sPanel.mRowsPerPage);
    column.mPage = std::min(column.mPage, nPages - 1);

    SendMessage(column.mPageCombo, CB_RESETCONTENT, 0, 0);

    for (int page = 0; page < nPages; page++)
    {
      WDL_String str;
      const int first = page * sPanel.mRowsPerPage + 1;
      str.SetFormatted(32, "%i-%i", first, std::min(nPlugChans, first + sPanel.mRowsPerPage - 1));
      SendMessage(column.mPageCombo, CB_ADDSTRING, 0, (LPARAM) str.Get());
    }

    SendMessage(column.mPageCombo, CB_SETCURSEL, column.mPage, 0);
    ShowWindow(column.mPageCombo, nPages > 1 ? SW_SHOW : SW_HIDE);

    WDL_String header;
    if (nPlugChans == 0)
      header.Set(direction == ERoute::kInput ? "No inputs" : "No outputs");
    else
      header.Set(direction == ERoute::kInput ? "Plug-in in  <  Device" : "Plug-in out  >  Device");
    SetWindowText(column.mHeader, header.Get());

    UpdateRoutingRows(col, map);
  }

  // Hides the dialog's old stereo channel menus, which the panel replaces
  void HideLegacyChannelControls(HWND hwndDlg, RECT& area)
  {
    const int ids[] = { IDC_COMBO_AUDIO_IN_L, IDC_COMBO_AUDIO_IN_R, IDC_COMBO_AUDIO_OUT_L, IDC_COMBO_AUDIO_OUT_R };
    area = {};

    for (int id : ids)
    {
      if (HWND hwnd = GetDlgItem(hwndDlg, id))
      {
        AddControlRect(hwndDlg, hwnd, area);
        ShowWindow(hwnd, SW_HIDE);
      }
    }

    // Their labels have no IDs, so find them by text
    for (HWND hwnd = GetWindow(hwndDlg, GW_CHILD); hwnd; hwnd = GetWindow(hwnd, GW_HWNDNEXT))
    {
      char text[64] = {};
      GetWindowText(hwnd, text, sizeof(text));
      const char* prefixes[] = { "Input 1", "Input 2", "Output 1", "Output 2" };

      for (const char* prefix : prefixes)
      {
        if (!strncmp(text, prefix, strlen(prefix)))
        {
          AddControlRect(hwndDlg, hwnd, area);
          ShowWindow(hwnd, SW_HIDE);
        }
      }
    }
  }

  void CreateRoutingPanel(HWND hwndDlg, int nPlugIns, int nPlugOuts, DLGPROC proc)
  {
    sPanel = RoutingPanel();
    sPanel.mDlg = hwndDlg;

    // Pixels per dialog unit, so that the panel matches the dialog's scale on every platform
  #ifdef OS_WIN
    RECT du = { 0, 0, 1000, 1000 };
    MapDialogRect(hwndDlg, &du);
    sPanel.mScaleX = du.right / 1000.f;
    sPanel.mScaleY = du.bottom / 1000.f;
  #else
    if (HWND ok = GetDlgItem(hwndDlg, IDOK))
    {
      RECT r;
      GetWindowRect(ok, &r);
      if (r.right - r.left > 0)
        sPanel.mScaleX = sPanel.mScaleY = (r.right - r.left) / 50.f; // OK is 50 dialog units wide in the template
    }
  #endif

    RECT legacyArea;
    HideLegacyChannelControls(hwndDlg, legacyArea);

    RECT client;
    GetClientRect(hwndDlg, &client);
    const int panelX = client.right;
    const int panelW = ToPixelsX(kPanelWidth);
    const int panelH = client.bottom;

    // Widen the dialog, keeping it centred
    RECT wr;
    GetWindowRect(hwndDlg, &wr);
    SetWindowPos(hwndDlg, nullptr, wr.left - panelW / 2, wr.top, (wr.right - wr.left) + panelW, std::abs(wr.bottom - wr.top), SWP_NOZORDER | SWP_NOACTIVATE);

  #ifdef OS_WIN
    // An empty child dialog, so that the panel gets a DLGPROC as it does with SWELL below
    struct alignas(4) { DLGTEMPLATE mTemplate; WORD mMenu, mClass, mTitle; } dlgTemplate = {};
    dlgTemplate.mTemplate.style = WS_CHILD | WS_VISIBLE | DS_CONTROL;
    sPanel.mPanel = CreateDialogIndirectParamA(gHINSTANCE, &dlgTemplate.mTemplate, hwndDlg, proc, 0);
  #else
    sPanel.mPanel = CreateDialogParam(gHINSTANCE, nullptr, hwndDlg, proc, 0);
  #endif

    if (!sPanel.mPanel)
      return;

    SetWindowPos(sPanel.mPanel, nullptr, panelX, 0, panelW, panelH, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(sPanel.mPanel, SW_SHOW);

    const int panelHeightDU = static_cast<int>(panelH / sPanel.mScaleY);
    const int maxChans = std::max(nPlugIns, nPlugOuts);
    const int unpagedRows = std::max(1, (panelHeightDU - kRowsY - 8) / kRowHeight);
    const bool paged = maxChans > unpagedRows;
    sPanel.mRowsY = paged ? kPagedRowsY : kRowsY;
    sPanel.mRowsPerPage = std::clamp(paged ? (panelHeightDU - kPagedRowsY - 8) / kRowHeight : unpagedRows, 1, kMaxRows);

    for (int col = 0; col < 2; col++)
    {
      RoutingColumn& column = sPanel.mColumns[col];
      column.mDirection = col == 0 ? ERoute::kInput : ERoute::kOutput;
      const int nChans = col == 0 ? nPlugIns : nPlugOuts;
      column.mLevels.assign(nChans, 0.f);
      column.mClipUntil.assign(nChans, 0);

      const int x = kColumnX[col];
      column.mHeader = MakeControl(sPanel.mPanel, false, "", 0, x, kHeaderY, kMeterX + kMeterWidth, 10);
      column.mPageCombo = MakeControl(sPanel.mPanel, true, "", kPageComboID + col, x + kComboX, kPageComboY, kComboWidth + 20, 14);
      ShowWindow(column.mPageCombo, SW_HIDE);

      for (int row = 0; row < sPanel.mRowsPerPage; row++)
      {
        const int y = sPanel.mRowsY + row * kRowHeight;
        column.mLabels.push_back(MakeControl(sPanel.mPanel, false, "", 0, x, y + 2, kLabelWidth, 10));
        column.mCombos.push_back(MakeControl(sPanel.mPanel, true, "", kRowComboID + col * kMaxRows + row, x + kComboX, y, kComboWidth, 14));
      }
    }

    // Where the old stereo menus were, say what's actually running, which may not be what's selected
    if (!RectIsEmpty(legacyArea))
    {
      const int x = static_cast<int>(legacyArea.left / sPanel.mScaleX);
      const int y = static_cast<int>(legacyArea.top / sPanel.mScaleY);
      const int w = static_cast<int>((legacyArea.right - legacyArea.left) / sPanel.mScaleX);
      const int h = static_cast<int>((legacyArea.bottom - legacyArea.top) / sPanel.mScaleY);
      sPanel.mStatus = MakeControl(hwndDlg, false, "", 0, x, y, std::max(w, 100), std::max(h, 30));
    }

    SetTimer(sPanel.mPanel, kMeterTimerID, kMeterTimerMs, nullptr);
  }

  void PaintMeters(HWND hwnd)
  {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);

    HBRUSH background = CreateSolidBrush(RGB(32, 32, 32));
    HBRUSH green = CreateSolidBrush(RGB(64, 200, 80));
    HBRUSH yellow = CreateSolidBrush(RGB(230, 200, 40));
    HBRUSH red = CreateSolidBrush(RGB(230, 50, 40));
    HBRUSH clipOff = CreateSolidBrush(RGB(80, 24, 24));

    const uint32_t now = GetTickCount();

    for (int col = 0; col < 2; col++)
    {
      const RoutingColumn& column = sPanel.mColumns[col];

      for (int row = 0; row < sPanel.mRowsPerPage; row++)
      {
        const int chan = column.mPage * sPanel.mRowsPerPage + row;

        if (chan >= column.mNPlugChans)
          break;

        const RECT r = MeterRect(col, row);
        const int clipW = std::max(3, ToPixelsX(3));
        RECT bar = { r.left, r.top, r.right - clipW - 1, r.bottom };
        RECT clip = { r.right - clipW, r.top, r.right, r.bottom };

        FillRectWithBrush(dc, &bar, background);

        const float level = column.mLevels[chan];
        const float db = level > 0.f ? 20.f * std::log10(level) : kMeterFloorDB;
        const float frac = std::clamp((db - kMeterFloorDB) / -kMeterFloorDB, 0.f, 1.f);
        const int width = bar.right - bar.left;
        const int lit = static_cast<int>(frac * width);

        // green to -18 dB, yellow to -6 dB, red above
        const int segments[3] = { static_cast<int>(width * (42.f / 60.f)), static_cast<int>(width * (54.f / 60.f)), width };
        HBRUSH brushes[3] = { green, yellow, red };
        int start = 0;

        for (int i = 0; i < 3 && start < lit; i++)
        {
          RECT seg = { bar.left + start, bar.top, bar.left + std::min(lit, segments[i]), bar.bottom };
          FillRectWithBrush(dc, &seg, brushes[i]);
          start = segments[i];
        }

        FillRectWithBrush(dc, &clip, static_cast<int32_t>(column.mClipUntil[chan] - now) > 0 ? red : clipOff);
      }
    }

    DeleteObject(background);
    DeleteObject(green);
    DeleteObject(yellow);
    DeleteObject(red);
    DeleteObject(clipOff);

    EndPaint(hwnd, &ps);
  }
}

//static
WDL_DLGRET IPlugAPPHost::RoutingPanelProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
  IPlugAPPHost* _this = sInstance.get();

  switch (uMsg)
  {
    case WM_INITDIALOG:
      return TRUE;

    case WM_PAINT:
      PaintMeters(hwndDlg);
      return TRUE;

    case WM_TIMER:
    {
      if (wParam != kMeterTimerID || !_this)
        return 0;

      const uint32_t now = GetTickCount();

      for (int col = 0; col < 2; col++)
      {
        RoutingColumn& column = sPanel.mColumns[col];

        for (int chan = 0; chan < static_cast<int>(column.mLevels.size()); chan++)
        {
          const float peak = _this->GetAndResetPeak(column.mDirection, chan);
          column.mLevels[chan] = std::max(peak, column.mLevels[chan] * kMeterDecay);

          if (peak >= 1.f)
            column.mClipUntil[chan] = now + kClipHoldMs;
        }

        for (int row = 0; row < sPanel.mRowsPerPage && column.mPage * sPanel.mRowsPerPage + row < column.mNPlugChans; row++)
        {
          RECT r = MeterRect(col, row);
          InvalidateRect(hwndDlg, &r, FALSE);
        }
      }

      // What's actually running
      if (sPanel.mStatus)
      {
        WDL_String status;
        const AppState& active = _this->mActiveState;

        if (_this->mDAC && _this->mDAC->isStreamRunning())
        {
          status.SetFormatted(512, "Running: %u Hz, %u samples\n%s", active.mAudioSR, _this->mBufferSize, active.mAudioOutDev.Get());

          if (!_this->StateDevicesAreActive())
            status.Append("\n(selected device not active)");
        }
        else if (_this->mNoIO || _this->IsScreenshotMode())
          status.Set("Audio disabled");
        else
          status.Set("Audio stopped");

        if (strcmp(status.Get(), sPanel.mStatusText.Get()))
        {
          sPanel.mStatusText.Set(status.Get());
          SetWindowText(sPanel.mStatus, status.Get());
        }
      }

      return 0;
    }

    case WM_COMMAND:
    {
      if (HIWORD(wParam) != CBN_SELCHANGE || !_this)
        return 0;

      const int id = LOWORD(wParam);

      if (id == kPageComboID || id == kPageComboID + 1)
      {
        const int col = id - kPageComboID;
        sPanel.mColumns[col].mPage = std::max(0, (int) SendMessage((HWND) lParam, CB_GETCURSEL, 0, 0));
        UpdateRoutingRows(col, col == 0 ? _this->mState.mInputMap : _this->mState.mOutputMap);
      }
      else if (id >= kRowComboID && id < kRowComboID + 2 * kMaxRows)
      {
        const int col = (id - kRowComboID) / kMaxRows;
        const int row = (id - kRowComboID) % kMaxRows;
        RoutingColumn& column = sPanel.mColumns[col];
        const int chan = column.mPage * sPanel.mRowsPerPage + row;
        std::vector<int>& map = col == 0 ? _this->mState.mInputMap : _this->mState.mOutputMap;

        if (chan >= static_cast<int>(map.size()))
          return 0;

        map[chan] = std::max(0, (int) SendMessage((HWND) lParam, CB_GETCURSEL, 0, 0));

        // Make the change heard straight away if it's for the devices that are running. The stream has the
        // channels the plug-in uses open, so a channel above those needs a restart
        if (_this->StateDevicesAreActive())
        {
          const int nOpen = _this->GetNStreamChannels(column.mDirection);

          if (map[chan] <= nOpen)
            _this->SetLiveChannelMap(column.mDirection, map);
          else
            _this->TryToChangeAudio(false);
        }
      }

      return 0;
    }

    case WM_DESTROY:
      KillTimer(hwndDlg, kMeterTimerID);
      sPanel = RoutingPanel();
      return 0;
  }

  return 0;
}

// check the input and output devices, find matching srs
void IPlugAPPHost::PopulateSampleRateList(HWND hwndDlg, RtAudio::DeviceInfo* inputDevInfo, RtAudio::DeviceInfo* outputDevInfo)
{
  WDL_String buf;

  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_SR,CB_RESETCONTENT,0,0);

  std::vector<int> matchedSRs;

  for (int i=0; i<inputDevInfo->sampleRates.size(); i++)
  {
    for (int j=0; j<outputDevInfo->sampleRates.size(); j++)
    {
      if (inputDevInfo->sampleRates[i] == outputDevInfo->sampleRates[j])
        matchedSRs.push_back(inputDevInfo->sampleRates[i]);
    }
  }

  for (int k=0; k<matchedSRs.size(); k++)
  {
    buf.SetFormatted(20, "%i", matchedSRs[k]);
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_SR,CB_ADDSTRING,0,(LPARAM)buf.Get());
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_SR,CB_SETITEMDATA,k,(LPARAM)matchedSRs[k]);
  }
  
  WDL_String str;
  str.SetFormatted(32, "%i", mState.mAudioSR);

  LRESULT sridx = SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_SR, CB_FINDSTRINGEXACT, -1, (LPARAM) str.Get());

  // The current rate may not be available on a new driver/device. Pick one that is, so the
  // menu isn't blank and the state matches what's shown
  if (sridx == CB_ERR && !matchedSRs.empty())
  {
    sridx = 0;

    for (int k = 0; k < matchedSRs.size(); k++)
    {
      if (matchedSRs[k] == 48000 || (matchedSRs[k] == 44100 && matchedSRs[sridx] != 48000))
        sridx = k;
    }

    mState.mAudioSR = matchedSRs[sridx];
  }

  SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_SR, CB_SETCURSEL, sridx, 0);
}

void IPlugAPPHost::PopulateAudioInputList(HWND hwndDlg, RtAudio::DeviceInfo* info)
{
  const int nDeviceChans = info ? static_cast<int>(info->inputChannels) : 0;
  ValidateChannelMap(ERoute::kInput, mState.mInputMap, nDeviceChans);
  PopulateRoutingColumn(ERoute::kInput, GetPlug()->MaxNChannels(ERoute::kInput), nDeviceChans, mState.mInputMap);
}

void IPlugAPPHost::PopulateAudioOutputList(HWND hwndDlg, RtAudio::DeviceInfo* info)
{
  const int nDeviceChans = info ? static_cast<int>(info->outputChannels) : 0;
  ValidateChannelMap(ERoute::kOutput, mState.mOutputMap, nDeviceChans);
  PopulateRoutingColumn(ERoute::kOutput, GetPlug()->MaxNChannels(ERoute::kOutput), nDeviceChans, mState.mOutputMap);
}

// This has to get called after any change to audio driver/in dev/out dev
void IPlugAPPHost::PopulateDriverSpecificControls(HWND hwndDlg, bool keepMissingDevices)
{
#ifdef OS_WIN
  int driverType = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_DRIVER, CB_GETCURSEL, 0, 0);
  if (driverType == kDeviceASIO)
  {
    ComboBox_Enable(GetDlgItem(hwndDlg, IDC_COMBO_AUDIO_IN_DEV), FALSE);
    Button_Enable(GetDlgItem(hwndDlg, IDC_BUTTON_OS_DEV_SETTINGS), TRUE);
  }
  else
  {
    ComboBox_Enable(GetDlgItem(hwndDlg, IDC_COMBO_AUDIO_IN_DEV), TRUE);
    Button_Enable(GetDlgItem(hwndDlg, IDC_BUTTON_OS_DEV_SETTINGS), FALSE);
  }
#endif

  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_IN_DEV,CB_RESETCONTENT,0,0);
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_OUT_DEV,CB_RESETCONTENT,0,0);

  // Selects the device in mState. If it isn't connected, the one that's running instead, or the default
  auto findDevice = [&](const std::vector<uint32_t>& ids, const WDL_String& selected, const WDL_String& active, const std::optional<uint32_t>& defaultID) {
    int selectedIdx = -1, activeIdx = -1, defaultIdx = -1;

    for (int i = 0; i < static_cast<int>(ids.size()); i++)
    {
      const std::string name = GetAudioDeviceName(ids[i]);
      if (selectedIdx < 0 && name == selected.Get()) selectedIdx = i;
      if (activeIdx < 0 && name == active.Get()) activeIdx = i;
      if (defaultID && ids[i] == *defaultID) defaultIdx = i;
    }

    return selectedIdx >= 0 ? selectedIdx : activeIdx >= 0 ? activeIdx : std::max(defaultIdx, 0);
  };

  // When the device list is refreshed because devices were connected or disconnected, a selected device
  // that isn't connected stays selected, with its routing, so that it's used again when it's reconnected.
  // Otherwise another device is shown, and the state is made to match
  auto isMissing = [&](const std::vector<uint32_t>& ids, const WDL_String& name) {
    return keepMissingDevices && name.GetLength() &&
           std::none_of(ids.begin(), ids.end(), [&](uint32_t id) { return GetAudioDeviceName(id) == name.Get(); });
  };

  bool keepInput = isMissing(mAudioInputDevIDs, mState.mAudioInDev);
  const bool keepOutput = isMissing(mAudioOutputDevIDs, mState.mAudioOutDev);

  const int indevidx = findDevice(mAudioInputDevIDs, mState.mAudioInDev, mActiveState.mAudioInDev, mDefaultInputDev);
  const int outdevidx = findDevice(mAudioOutputDevIDs, mState.mAudioOutDev, mActiveState.mAudioOutDev, mDefaultOutputDev);

  auto addMissingDevice = [&](int item, const WDL_String& name) {
    WDL_String str(name.Get());
    str.Append(DEVICE_UNAVAILABLE_SUFFIX);
    SendDlgItemMessage(hwndDlg, item, CB_ADDSTRING, 0, (LPARAM) str.Get());
  };

  for (auto id : mAudioInputDevIDs)
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_IN_DEV,CB_ADDSTRING,0,(LPARAM)GetAudioDeviceName(id).c_str());

  for (auto id : mAudioOutputDevIDs)
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_OUT_DEV,CB_ADDSTRING,0,(LPARAM)GetAudioDeviceName(id).c_str());

  // A device that isn't connected is listed last
  if (keepInput)
    addMissingDevice(IDC_COMBO_AUDIO_IN_DEV, mState.mAudioInDev);

  if (keepOutput)
    addMissingDevice(IDC_COMBO_AUDIO_OUT_DEV, mState.mAudioOutDev);

  // If the stored device isn't in the list, another one is shown, so make the state match
  if (mAudioInputDevIDs.size() && !keepInput)
    mState.mAudioInDev.Set(GetAudioDeviceName(mAudioInputDevIDs[indevidx]).c_str());

  if (mAudioOutputDevIDs.size() && !keepOutput)
    mState.mAudioOutDev.Set(GetAudioDeviceName(mAudioOutputDevIDs[outdevidx]).c_str());

  bool inputIsOutputDevice = false;

#ifdef OS_WIN
  // ASIO uses one device for input and output (see TryToChangeAudio). The input menu used to
  // be indexed with the output device's position in the output list, and the input channels were
  // taken from a different device. Show the output device and use its input channels instead
  if (driverType == kDeviceASIO)
  {
    inputIsOutputDevice = true;
    keepInput = keepOutput;
    mState.mAudioInDev.Set(mState.mAudioOutDev.Get());
    SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_RESETCONTENT, 0, 0);

    if (keepOutput)
      addMissingDevice(IDC_COMBO_AUDIO_IN_DEV, mState.mAudioOutDev);
    else if (mAudioOutputDevIDs.size())
      SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_ADDSTRING, 0, (LPARAM) mState.mAudioOutDev.Get());

    SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_SETCURSEL, 0, 0);
  }
  else
#endif
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_IN_DEV,CB_SETCURSEL, keepInput ? mAudioInputDevIDs.size() : indevidx, 0);

  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_OUT_DEV,CB_SETCURSEL, keepOutput ? mAudioOutputDevIDs.size() : outdevidx, 0);

  // For a device that isn't connected, enough channels for its routing to be shown unchanged, and
  // only the selected sample rate, which then stays selected if the other device supports it
  auto missingDeviceInfo = [&]() {
    auto highest = [](const std::vector<int>& map) { return map.empty() ? 0 : std::max(0, *std::max_element(map.begin(), map.end())); };
    RtAudio::DeviceInfo info;
    info.inputChannels = highest(mState.mInputMap);
    info.outputChannels = highest(mState.mOutputMap);
    info.sampleRates = { mState.mAudioSR };
    return info;
  };

  RtAudio::DeviceInfo inputDevInfo;
  RtAudio::DeviceInfo outputDevInfo;

  // With no device, the routing shows no device channels
  if (keepInput)
    inputDevInfo = missingDeviceInfo();
  else if (inputIsOutputDevice && mAudioOutputDevIDs.size())
    inputDevInfo = mDAC->getDeviceInfo(mAudioOutputDevIDs[outdevidx]);
  else if (!inputIsOutputDevice && mAudioInputDevIDs.size())
    inputDevInfo = mDAC->getDeviceInfo(mAudioInputDevIDs[indevidx]);

  if (keepOutput)
    outputDevInfo = missingDeviceInfo();
  else if (mAudioOutputDevIDs.size())
    outputDevInfo = mDAC->getDeviceInfo(mAudioOutputDevIDs[outdevidx]);

  PopulateAudioInputList(hwndDlg, &inputDevInfo);
  PopulateAudioOutputList(hwndDlg, &outputDevInfo);

  PopulateSampleRateList(hwndDlg, &inputDevInfo, &outputDevInfo);
}

void IPlugAPPHost::PopulateAudioDialogs(HWND hwndDlg)
{
  PopulateDriverSpecificControls(hwndDlg);

//  if (mState.mAudioInIsMono)
//  {
//    SendDlgItemMessage(hwndDlg,IDC_CB_MONO_INPUT,BM_SETCHECK, BST_CHECKED,0);
//  }
//  else
//  {
//    SendDlgItemMessage(hwndDlg,IDC_CB_MONO_INPUT,BM_SETCHECK, BST_UNCHECKED,0);
//  }

//  Populate buffer size combobox
  // Clear it first: this is called again on every driver change, and the list kept growing.
  // Picking an entry from the repeated part then indexed past the end of kBufferSizeOptions
  SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_BUF_SIZE, CB_RESETCONTENT, 0, 0);

  for (int i = 0; i< kNumBufferSizeOptions; i++)
  {
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_BUF_SIZE,CB_ADDSTRING,0,(LPARAM)kBufferSizeOptions[i].c_str());
  }
  
  WDL_String str;
  str.SetFormatted(32, "%i", mState.mBufferSize);

  LRESULT iovsidx = SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_BUF_SIZE, CB_FINDSTRINGEXACT, -1, (LPARAM) str.Get());
  SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_BUF_SIZE, CB_SETCURSEL, iovsidx, 0);
}

bool IPlugAPPHost::PopulateMidiDialogs(HWND hwndDlg)
{
  if ( !mMidiIn || !mMidiOut )
    return false;

  // Called again when ports are connected or disconnected, so start from empty menus
  const int combos[] = { IDC_COMBO_MIDI_IN_DEV, IDC_COMBO_MIDI_OUT_DEV, IDC_COMBO_MIDI_IN_CHAN, IDC_COMBO_MIDI_OUT_CHAN };
  for (int combo : combos)
    SendDlgItemMessage(hwndDlg, combo, CB_RESETCONTENT, 0, 0);

  auto populate = [&](int combo, const std::vector<std::string>& names, const WDL_String& selected) {
    for (const auto& name : names)
      SendDlgItemMessage(hwndDlg, combo, CB_ADDSTRING, 0, (LPARAM) name.c_str());

    LRESULT idx = SendDlgItemMessage(hwndDlg, combo, CB_FINDSTRINGEXACT, -1, (LPARAM) selected.Get());

    // A port that isn't connected stays selected, so it can be used when it is
    if (idx < 0)
    {
      WDL_String str(selected.Get());
      str.Append(DEVICE_UNAVAILABLE_SUFFIX);
      idx = SendDlgItemMessage(hwndDlg, combo, CB_ADDSTRING, 0, (LPARAM) str.Get());
    }

    SendDlgItemMessage(hwndDlg, combo, CB_SETCURSEL, idx, 0);
  };

  populate(IDC_COMBO_MIDI_IN_DEV, mMidiInputDevNames, mState.mMidiInDev);
  populate(IDC_COMBO_MIDI_OUT_DEV, mMidiOutputDevNames, mState.mMidiOutDev);

  // Populate MIDI channel dialogs

  SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_IN_CHAN,CB_ADDSTRING,0,(LPARAM)"all");
  SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_OUT_CHAN,CB_ADDSTRING,0,(LPARAM)"all");

  WDL_String buf;

  for (int i=0; i<16; i++)
  {
    buf.SetFormatted(20, "%i", i+1);
    SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_IN_CHAN,CB_ADDSTRING,0,(LPARAM)buf.Get());
    SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_OUT_CHAN,CB_ADDSTRING,0,(LPARAM)buf.Get());
  }

  SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_IN_CHAN,CB_SETCURSEL, (LPARAM)mState.mMidiInChan, 0);
  SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_OUT_CHAN,CB_SETCURSEL, (LPARAM)mState.mMidiOutChan, 0);

  return true;
}

#ifdef OS_WIN
void IPlugAPPHost::PopulatePreferencesDialog(HWND hwndDlg)
{
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_ADDSTRING,0,(LPARAM)"DirectSound");
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_ADDSTRING,0,(LPARAM)"ASIO");
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_SETCURSEL, mState.mAudioDriverType, 0);

  PopulateAudioDialogs(hwndDlg);
  PopulateMidiDialogs(hwndDlg);
}

#elif defined OS_MAC
void IPlugAPPHost::PopulatePreferencesDialog(HWND hwndDlg)
{
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_ADDSTRING,0,(LPARAM)"CoreAudio");
  //SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_ADDSTRING,0,(LPARAM)"Jack");
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_SETCURSEL, mState.mAudioDriverType, 0);

  PopulateAudioDialogs(hwndDlg);
  PopulateMidiDialogs(hwndDlg);
}
#elif defined OS_LINUX
void IPlugAPPHost::PopulatePreferencesDialog(HWND hwndDlg)
{
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_ADDSTRING,0,(LPARAM)"ALSA");
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_ADDSTRING,0,(LPARAM)"JACK");
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_DRIVER,CB_SETCURSEL, mState.mAudioDriverType, 0);

  PopulateAudioDialogs(hwndDlg);
  PopulateMidiDialogs(hwndDlg);
}
#endif

WDL_DLGRET IPlugAPPHost::PreferencesDlgProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
  IPlugAPPHost* _this = sInstance.get();
  AppState& mState = _this->mState;
  AppState& mTempState = _this->mTempState;
  AppState& mActiveState = _this->mActiveState;

  auto getComboString = [&](WDL_String& str, int item, WPARAM idx) {
    long len = (long) SendDlgItemMessage(hwndDlg, item, CB_GETLBTEXTLEN, idx, 0) + 1;
    std::string tempString(std::max(len, 1L), '\0');
    SendDlgItemMessage(hwndDlg, item, CB_GETLBTEXT, idx, (LPARAM) tempString.data());
    str.Set(tempString.c_str());

    const int suffixLen = (int) strlen(DEVICE_UNAVAILABLE_SUFFIX);
    if (str.GetLength() > suffixLen && !strcmp(str.Get() + str.GetLength() - suffixLen, DEVICE_UNAVAILABLE_SUFFIX))
      str.SetLen(str.GetLength() - suffixLen);
  };
  
  // Switching driver type in the dialog closes the stream. If the user then switches back,
  // the state equals the active state again but nothing is running, so check for that too
  auto audioStopped = [&]() {
    return !_this->mNoIO && !_this->IsScreenshotMode() && !(_this->mDAC && _this->mDAC->isStreamRunning());
  };

  int v = 0;
  switch(uMsg)
  {
    case WM_INITDIALOG:
#ifdef OS_WIN
      WDL_UTF8_HookComboBox(GetDlgItem(hwndDlg, IDC_COMBO_AUDIO_IN_DEV));
      WDL_UTF8_HookComboBox(GetDlgItem(hwndDlg, IDC_COMBO_AUDIO_OUT_DEV));
      WDL_UTF8_HookComboBox(GetDlgItem(hwndDlg, IDC_COMBO_MIDI_IN_DEV));
      WDL_UTF8_HookComboBox(GetDlgItem(hwndDlg, IDC_COMBO_MIDI_OUT_DEV));
#endif
      _this->mPrefsDlg = hwndDlg;
      CreateRoutingPanel(hwndDlg, _this->GetPlug()->MaxNChannels(ERoute::kInput), _this->GetPlug()->MaxNChannels(ERoute::kOutput), RoutingPanelProc);
      _this->PopulatePreferencesDialog(hwndDlg);
      mTempState = mState;

      return TRUE;

    case WM_DESTROY:
      _this->mPrefsDlg = nullptr;
      return 0;

    case WM_COMMAND:
      switch (LOWORD(wParam))
      {
        case IDOK:
          if (!_this->AudioSettingsInStateAreEqual(mActiveState, mState) || audioStopped())
            _this->TryToChangeAudio();

          _this->mPrefsDlg = nullptr;
          EndDialog(hwndDlg, IDOK); // INI file will be changed see MainDialogProc
          break;
        case IDAPPLY:
          _this->TryToChangeAudio();
          break;
        case IDCANCEL:
          _this->mPrefsDlg = nullptr;
          EndDialog(hwndDlg, IDCANCEL);

          // if state has been changed reset to previous state, INI file won't be changed
          if (!_this->AudioSettingsInStateAreEqual(mState, mTempState)
              || !_this->MIDISettingsInStateAreEqual(mState, mTempState)
              || audioStopped())
          {
            const bool midiChanged = !_this->MIDISettingsInStateAreEqual(mState, mTempState);
            mState = mTempState;

            _this->TryToChangeAudioDriverType();
            _this->ProbeAudioIO();
            _this->TryToChangeAudio();

            if (midiChanged)
            {
              _this->SelectMIDIDevice(ERoute::kInput, mState.mMidiInDev.Get());
              _this->SelectMIDIDevice(ERoute::kOutput, mState.mMidiOutDev.Get());
            }
          }

          break;

        case IDC_COMBO_AUDIO_DRIVER:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            v = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_DRIVER, CB_GETCURSEL, 0, 0);

            if (v != mState.mAudioDriverType)
            {
              mState.mAudioDriverType = v;

              _this->TryToChangeAudioDriverType();
              _this->ProbeAudioIO();

              if (_this->mAudioInputDevIDs.size())
                mState.mAudioInDev.Set(_this->GetAudioDeviceName(_this->mAudioInputDevIDs[0]).c_str());

              if (_this->mAudioOutputDevIDs.size())
                mState.mAudioOutDev.Set(_this->GetAudioDeviceName(_this->mAudioOutputDevIDs[0]).c_str());

              // Reset the routing to the default for the new devices
              mState.mInputMap.clear();
              mState.mOutputMap.clear();

              _this->PopulateAudioDialogs(hwndDlg);
            }
          }
          break;

        case IDC_COMBO_AUDIO_IN_DEV:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int idx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_GETCURSEL, 0, 0);
            WDL_String name;
            getComboString(name, IDC_COMBO_AUDIO_IN_DEV, idx);

            if (strcmp(name.Get(), mState.mAudioInDev.Get()))
            {
              mState.mAudioInDev.Set(name.Get());

              // Reset the routing to the default for the new device
              mState.mInputMap.clear();

              // A device that isn't connected (the other one, or this one if it was reselected) stays selected
              _this->PopulateDriverSpecificControls(hwndDlg, true);
            }
          }
          break;

        case IDC_COMBO_AUDIO_OUT_DEV:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int idx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_OUT_DEV, CB_GETCURSEL, 0, 0);
            WDL_String name;
            getComboString(name, IDC_COMBO_AUDIO_OUT_DEV, idx);

            if (strcmp(name.Get(), mState.mAudioOutDev.Get()))
            {
              mState.mAudioOutDev.Set(name.Get());

              // Reset the routing to the default for the new device
              mState.mOutputMap.clear();

              // A device that isn't connected (the other one, or this one if it was reselected) stays selected
              _this->PopulateDriverSpecificControls(hwndDlg, true);
            }
          }
          break;

        // Channel routing is in the routing panel, see RoutingPanelProc

        case IDC_COMBO_AUDIO_BUF_SIZE: // follow through
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int iovsidx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_BUF_SIZE, CB_GETCURSEL, 0, 0);
            if (iovsidx >= 0 && iovsidx < kNumBufferSizeOptions)
              mState.mBufferSize = atoi(kBufferSizeOptions[iovsidx].c_str());
          }
          break;
        case IDC_COMBO_AUDIO_SR:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int idx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_SR, CB_GETCURSEL, 0, 0);
            if (idx != CB_ERR) // CB_GETITEMDATA would return CB_ERR, i.e. a sample rate of 0xFFFFFFFF
              mState.mAudioSR = (uint32_t) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_SR, CB_GETITEMDATA, idx, 0);
          }
          break;

        case IDC_BUTTON_OS_DEV_SETTINGS:
          if (HIWORD(wParam) == BN_CLICKED)
          {
            #ifdef OS_WIN
            if ( (_this->mState.mAudioDriverType == kDeviceASIO) && _this->mDAC && (_this->mDAC->isStreamRunning() == true)) // TODO: still not right
              ASIOControlPanel();
            #elif defined OS_MAC
            if (SWELL_GetOSXVersion() >= 0x1200)
            {
              system("open \"/System/Applications/Utilities/Audio MIDI Setup.app\"");
            }
            else
            {
              system("open \"/Applications/Utilities/Audio MIDI Setup.app\"");
            }
            #elif defined OS_LINUX
            OpenWithDefaultApp("https://alsa-project.org");
            #endif
          }
          break;

        case IDC_COMBO_MIDI_IN_DEV:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int idx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_MIDI_IN_DEV, CB_GETCURSEL, 0, 0);
            getComboString(mState.mMidiInDev, IDC_COMBO_MIDI_IN_DEV, idx);
            _this->SelectMIDIDevice(ERoute::kInput, mState.mMidiInDev.Get());
          }
          break;

        case IDC_COMBO_MIDI_OUT_DEV:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int idx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_MIDI_OUT_DEV, CB_GETCURSEL, 0, 0);
            getComboString(mState.mMidiOutDev, IDC_COMBO_MIDI_OUT_DEV, idx);
            _this->SelectMIDIDevice(ERoute::kOutput, mState.mMidiOutDev.Get());
          }
          break;

        case IDC_COMBO_MIDI_IN_CHAN:
          if (HIWORD(wParam) == CBN_SELCHANGE)
            mState.mMidiInChan = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_MIDI_IN_CHAN, CB_GETCURSEL, 0, 0);
          break;

        case IDC_COMBO_MIDI_OUT_CHAN:
          if (HIWORD(wParam) == CBN_SELCHANGE)
            mState.mMidiOutChan = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_MIDI_OUT_CHAN, CB_GETCURSEL, 0, 0);
          break;

        default:
          break;
      }
      break;
    default:
      return FALSE;
  }
  return TRUE;
}

static void ClientResize(HWND hWnd, int width, int height)
{
  RECT rcClient, rcWindow;
  POINT ptDiff;
  int screenwidth, screenheight;
  int x, y;
  
#ifdef OS_LINUX
  // The container is sized in GDK units; convert from editor units, which
  // differ when IPLUG2_SCREEN_SCALE overrides GDK's integer scale factor.
  const float containerScale = IPlugAPPHost::ResolveLinuxScreenScale(hWnd);
  width = static_cast<int>(std::lround(width * containerScale));
  height = static_cast<int>(std::lround(height * containerScale));
#endif

  screenwidth  = GetSystemMetrics(SM_CXSCREEN);
  screenheight = GetSystemMetrics(SM_CYSCREEN);
  x = (screenwidth / 2) - (width / 2);
  y = (screenheight / 2) - (height / 2);
  
  GetClientRect(hWnd, &rcClient);
  GetWindowRect(hWnd, &rcWindow);

  ptDiff.x = (rcWindow.right - rcWindow.left) - rcClient.right;
  ptDiff.y = (rcWindow.bottom - rcWindow.top) - rcClient.bottom;
  
  SetWindowPos(hWnd, 0, x, y, width + ptDiff.x, height + ptDiff.y, 0);
}

//static
WDL_DLGRET IPlugAPPHost::MainDlgProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
  IPlugAPPHost* pAppHost = IPlugAPPHost::sInstance.get();

  switch (uMsg)
  {
    case WM_INITDIALOG:
    {
      gHWND = hwndDlg;
      IPlugAPP* pPlug = pAppHost->GetPlug();

#ifdef OS_LINUX
      // On Linux, show the dialog but don't resize or open the window yet.
      // main() attaches any menu first, then posts WM_USER_OPENWINDOW which
      // triggers ClientResize + OpenWindow so the SWELL layout includes
      // the menu bar before the plugin window is created.
      ShowWindow(hwndDlg, SW_SHOW);
#else
      if (!pAppHost->OpenWindow(gHWND))
      {
        DBGMSG("couldn't attach gui\n");
      }

      ClientResize(hwndDlg, pPlug->GetEditorWidth(), pPlug->GetEditorHeight());
      sPlugWindowOpen = true;

      ShowWindow(hwndDlg, SW_SHOW);
#endif

      // If in screenshot mode, start timer to take screenshot after UI initializes
      if (pAppHost->IsScreenshotMode())
      {
        SetTimer(hwndDlg, IDT_SCREENSHOT_TIMER, 500, nullptr); // 500ms delay
      }
      else if (!pAppHost->IsNoIO())
      {
        // Notices audio and MIDI devices being connected and disconnected, see CheckDevices
        SetTimer(hwndDlg, IDT_DEVICE_TIMER, DEVICE_TIMER_RATE_MS, nullptr);
      }

      return 1;
    }
#ifdef OS_LINUX
    case WM_USER_OPENWINDOW:
    {
      // Posted from main() after SetMenu. Use a short timer to let the
      // GDK event loop process the SetMenu resize before we size and
      // open the plugin window.
      if (!sPlugWindowOpen && !SetTimer(hwndDlg, IDT_OPENWINDOW_TIMER, 50, nullptr))
      {
        fprintf(stderr, "Could not schedule standalone editor initialization\n");
        gStandaloneExitStatus = EXIT_FAILURE;
        DestroyWindow(hwndDlg);
      }
      return 0;
    }
#endif
    case WM_TIMER:
    {
#ifdef OS_LINUX
      if (wParam == IDT_OPENWINDOW_TIMER)
      {
        KillTimer(hwndDlg, IDT_OPENWINDOW_TIMER);
        if (sPlugWindowOpen)
          return 0;
        IPlugAPP* pPlug = pAppHost->GetPlug();
        ClientResize(hwndDlg, pPlug->GetEditorWidth(), pPlug->GetEditorHeight());
        if (!pAppHost->OpenWindow(gHWND))
        {
          fprintf(stderr, "Could not attach the standalone editor\n");
          gStandaloneExitStatus = EXIT_FAILURE;
          DestroyWindow(hwndDlg);
          return 0;
        }
        sPlugWindowOpen = true;
        return 0;
      }
#endif
      if (wParam == IDT_DEVICE_TIMER)
      {
        if (pAppHost)
          pAppHost->CheckDevices();
        return 0;
      }
      if (wParam == IDT_SCREENSHOT_TIMER)
      {
        KillTimer(hwndDlg, IDT_SCREENSHOT_TIMER);

        SaveWindowScreenshot(gHWND, pAppHost->GetScreenshotPath());

        // Exit the application
#ifdef OS_LINUX
        gStandaloneCloseRequested = true;
#else
        DestroyWindow(hwndDlg);
#endif
        return 0;
      }
      break;
    }
#ifdef OS_WIN
    case WM_DEVICECHANGE:
      // Sent to top level windows when devices are added or removed (DBT_DEVNODES_CHANGED)
      if (pAppHost)
        pAppHost->NotifyDevicesChanged();
      return TRUE;
#endif
    case WM_DESTROY:
      KillTimer(hwndDlg, IDT_DEVICE_TIMER);
      pAppHost->CloseWindow();
      gHWND = NULL;
      sPlugWindowOpen = false;
      IPlugAPPHost::sInstance = nullptr;
      
      #ifdef OS_WIN
      PostQuitMessage(0);
      #elif defined OS_MAC
      SWELL_PostQuitMessage(hwndDlg);
      #endif
      // Linux: main loop exits when gHWND->m_hashaddestroy is set by DestroyWindow

      return 0;
    case WM_CLOSE:
#ifdef OS_LINUX
      gStandaloneCloseRequested = true;
#else
      DestroyWindow(hwndDlg);
#endif
      return 0;
    case WM_COMMAND:
      switch (LOWORD(wParam))
      {
        case ID_QUIT:
        {
#ifdef OS_LINUX
          gStandaloneCloseRequested = true;
#else
          DestroyWindow(hwndDlg);
#endif
          return 0;
        }
        case ID_ABOUT:
        {
          IPlugAPP* pPlug = pAppHost->GetPlug();
          
          bool pluginOpensAboutBox = pPlug->OnHostRequestingAboutBox();
          
          if (pluginOpensAboutBox == false)
          {
            WDL_String info;
            info.Append(PLUG_COPYRIGHT_STR"\nBuilt on " __DATE__);
            CentreNextOwnedDialog(hwndDlg);
            MessageBox(hwndDlg, info.Get(), PLUG_NAME, MB_OK);
          }

          return 0;
        }
        case ID_HELP:
        {
          IPlugAPP* pPlug = pAppHost->GetPlug();

          bool pluginOpensHelp = pPlug->OnHostRequestingProductHelp();

          if (pluginOpensHelp == false)
          {
            CentreNextOwnedDialog(hwndDlg);
            MessageBox(hwndDlg, "See the manual", PLUG_NAME, MB_OK);
          }
          return 0;
        }
        case ID_PREFERENCES:
        {
          CentreNextOwnedDialog(hwndDlg);
          INT_PTR ret = DialogBox(gHINSTANCE, MAKEINTRESOURCE(IDD_DIALOG_PREF), hwndDlg, IPlugAPPHost::PreferencesDlgProc);

          if (ret == IDOK)
            pAppHost->UpdateINI();

          return 0;
        }
#ifdef ID_SCREENSHOT
        case ID_SCREENSHOT:
        {
          // Generate filename with timestamp
          WDL_String path;
          char timestamp[32];
          time_t now = time(nullptr);
          strftime(timestamp, sizeof(timestamp), "%Y%m%d_%H%M%S", localtime(&now));

          // Get temp directory
          #ifdef OS_WIN
          char tempPath[MAX_PATH];
          GetTempPathA(MAX_PATH, tempPath);
          path.SetFormatted(512, "%s%s_screenshot_%s.png",
                            tempPath,
                            PLUG_NAME,
                            timestamp);
          #else
          // TMPDIR ends with a separator on macOS but usually not on Linux
          const char* tmpDir = getenv("TMPDIR");
          if (!tmpDir || !*tmpDir)
            tmpDir = "/tmp/";
          const size_t tmpDirLen = strlen(tmpDir);
          path.SetFormatted(512, "%s%s%s_screenshot_%s.png",
                            tmpDir,
                            tmpDir[tmpDirLen - 1] == '/' ? "" : "/",
                            PLUG_NAME,
                            timestamp);
          #endif

          if (SaveWindowScreenshot(gHWND, path.Get()))
          {
            WDL_String msg;
            msg.SetFormatted(512, "Screenshot saved to:\n%s\n\nOpen it?", path.Get());
            int result = MessageBox(hwndDlg, msg.Get(), "Screenshot Saved", MB_YESNO);

            if (result == IDYES)
            {
              #ifdef OS_WIN
              ShellExecuteA(NULL, "open", path.Get(), NULL, NULL, SW_SHOWNORMAL);
              #elif defined OS_MAC
              WDL_String cmd;
              cmd.SetFormatted(1024, "open \"%s\"", path.Get());
              system(cmd.Get());
              #elif defined OS_LINUX
              OpenWithDefaultApp(path.Get());
              #endif
            }
          }
          else
          {
            MessageBox(hwndDlg, "Failed to save screenshot", "Error", MB_OK);
          }

          return 0;
        }
#endif
#if defined _DEBUG && !defined NO_IGRAPHICS
        case ID_LIVE_EDIT:
        {
          IGEditorDelegate* pPlug = dynamic_cast<IGEditorDelegate*>(pAppHost->GetPlug());
        
          if (pPlug)
          {
            IGraphics* pGraphics = pPlug->GetUI();
            
            if (pGraphics)
            {
              bool enabled = pGraphics->LiveEditEnabled();
              pGraphics->EnableLiveEdit(!enabled);
              CheckMenuItem(GET_MENU(), ID_LIVE_EDIT, (MF_BYCOMMAND | enabled) ? MF_UNCHECKED : MF_CHECKED);
            }
          }
          
          return 0;
        }
        case ID_SHOW_DRAWN:
        {
          IGEditorDelegate* pPlug = dynamic_cast<IGEditorDelegate*>(pAppHost->GetPlug());
          
          if (pPlug)
          {
            IGraphics* pGraphics = pPlug->GetUI();
            
            if (pGraphics)
            {
              bool enabled = pGraphics->ShowAreaDrawnEnabled();
              pGraphics->ShowAreaDrawn(!enabled);
              CheckMenuItem(GET_MENU(), ID_SHOW_DRAWN, (MF_BYCOMMAND | enabled) ? MF_UNCHECKED : MF_CHECKED);
            }
          }
          
          return 0;
        }
        case ID_SHOW_BOUNDS:
        {
          IGEditorDelegate* pPlug = dynamic_cast<IGEditorDelegate*>(pAppHost->GetPlug());
          
          if (pPlug)
          {
            IGraphics* pGraphics = pPlug->GetUI();
            
            if (pGraphics)
            {
              bool enabled = pGraphics->ShowControlBoundsEnabled();
              pGraphics->ShowControlBounds(!enabled);
              CheckMenuItem(GET_MENU(), ID_SHOW_BOUNDS, (MF_BYCOMMAND | enabled) ? MF_UNCHECKED : MF_CHECKED);
            }
          }
          
          return 0;
        }
        case ID_SHOW_FPS:
        {
          IGEditorDelegate* pPlug = dynamic_cast<IGEditorDelegate*>(pAppHost->GetPlug());
          
          if (pPlug)
          {
            IGraphics* pGraphics = pPlug->GetUI();
            
            if (pGraphics)
            {
              bool enabled = pGraphics->ShowingFPSDisplay();
              pGraphics->ShowFPSDisplay(!enabled);
              CheckMenuItem(GET_MENU(), ID_SHOW_FPS, (MF_BYCOMMAND | enabled) ? MF_UNCHECKED : MF_CHECKED);
            }
          }
          
          return 0;
        }
#endif
      }
      return 0;
    case WM_GETMINMAXINFO:
    {
      if (!pAppHost)
        return 1;
      
      IPlugAPP* pPlug = pAppHost->GetPlug();

      MINMAXINFO* mmi = (MINMAXINFO*) lParam;
      mmi->ptMinTrackSize.x = pPlug->GetMinWidth();
      mmi->ptMinTrackSize.y = pPlug->GetMinHeight();
      mmi->ptMaxTrackSize.x = pPlug->GetMaxWidth();
      mmi->ptMaxTrackSize.y = pPlug->GetMaxHeight();

#ifdef OS_WIN 
      float scale = GetScaleForHWND(hwndDlg);
      mmi->ptMinTrackSize.x = static_cast<LONG>(static_cast<float>(mmi->ptMinTrackSize.x) * scale);
      mmi->ptMinTrackSize.y = static_cast<LONG>(static_cast<float>(mmi->ptMinTrackSize.y) * scale);
      mmi->ptMaxTrackSize.x = static_cast<LONG>(static_cast<float>(mmi->ptMaxTrackSize.x) * scale);
      mmi->ptMaxTrackSize.y = static_cast<LONG>(static_cast<float>(mmi->ptMaxTrackSize.y) * scale);
#endif
      
      return 0;
    }
#ifdef OS_WIN
    case WM_DPICHANGED:
    {
      WORD dpi = HIWORD(wParam);
      RECT* rect = (RECT*)lParam;
      float scale = GetScaleForHWND(hwndDlg);

      POINT ptDiff;
      RECT rcClient;
      RECT rcWindow;

      GetClientRect(hwndDlg, &rcClient);
      GetWindowRect(hwndDlg, &rcWindow);

      ptDiff.x = (rcWindow.right - rcWindow.left) - rcClient.right;
      ptDiff.y = (rcWindow.bottom - rcWindow.top) - rcClient.bottom;

#ifndef NO_IGRAPHICS
      IGEditorDelegate* pPlug = dynamic_cast<IGEditorDelegate*>(pAppHost->GetPlug());

      if (pPlug)
      {
        IGraphics* pGraphics = pPlug->GetUI();

        if (pGraphics)
        {
          pGraphics->SetScreenScale(scale);
        }
      }
#else
      IEditorDelegate* pPlug = dynamic_cast<IEditorDelegate*>(pAppHost->GetPlug());
#endif

      int w = pPlug->GetEditorWidth(); 
      int h = pPlug->GetEditorHeight();

      SetWindowPos(hwndDlg, 0, rect->left, rect->top, w + ptDiff.x, h + ptDiff.y, 0);

      return 0;
    }
#endif
    case WM_SIZE:
    {
      IPlugAPP* pPlug = pAppHost->GetPlug();

      switch (LOWORD(wParam))
      {
      case SIZE_RESTORED:
      case SIZE_MAXIMIZED:
      {
        // Ignore WM_SIZE events that fire before the plugin window opens and the dialog is sized to it: they have
        // the dialog template's size. e.g. a plug-in that changes the window's frame in OnUIOpen() (SWP_FRAMECHANGED)
        // gets one, and on Linux ShowWindow + ClientResize generate them, which would recreate the FBO multiple times
        if (!sPlugWindowOpen)
          return 0;
        if (pPlug->GetHostResizeEnabled())
        {
          RECT r;
          GetClientRect(hwndDlg, &r);
          pPlug->OnParentWindowResize(static_cast<int>(r.right), static_cast<int>(r.bottom));
        }
        return 1;
      }
      default:
        return 0;
      }
    }
  }
  return 0;
}
