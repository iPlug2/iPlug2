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
#define GET_MENU() GetMenu(gHWND)
static bool SaveWindowScreenshot(HWND, const char*) { return false; }
#endif

using namespace iplug;

#if !defined NO_IGRAPHICS
#include "IGraphics.h"
using namespace igraphics;
#endif

#define IDT_SCREENSHOT_TIMER 1001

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
#else
static void CentreNextOwnedDialog(HWND) {}
#endif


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

// The plug-in's channels map to a contiguous block of device channels starting at chanL.
// Fills the first-channel menu with every valid start, shows the derived second channel in the
// (disabled) second menu, and makes chanL/chanR valid for the device
static void PopulateChannelMenus(HWND hwndDlg, int idL, int idR, int nDeviceChans, int nPlugChans, uint32_t& chanL, uint32_t& chanR)
{
  WDL_String buf;

  SendDlgItemMessage(hwndDlg, idL, CB_RESETCONTENT, 0, 0);
  SendDlgItemMessage(hwndDlg, idR, CB_RESETCONTENT, 0, 0);

  const int nUsed = std::min(nPlugChans, nDeviceChans); // device channels the stream opens
  const int nStarts = nDeviceChans - nUsed + 1; // possible first channels

  if (nDeviceChans <= 0 || nUsed <= 0)
  {
    EnableWindow(GetDlgItem(hwndDlg, idL), FALSE);
    EnableWindow(GetDlgItem(hwndDlg, idR), FALSE);
    return;
  }

  for (int i = 0; i < nStarts; i++)
  {
    buf.SetFormatted(20, "%i", i + 1);
    SendDlgItemMessage(hwndDlg, idL, CB_ADDSTRING, 0, (LPARAM) buf.Get());
  }

  for (int i = 0; i < nDeviceChans; i++)
  {
    buf.SetFormatted(20, "%i", i + 1);
    SendDlgItemMessage(hwndDlg, idR, CB_ADDSTRING, 0, (LPARAM) buf.Get());
  }

  if (chanL < 1 || chanL > static_cast<uint32_t>(nStarts))
    chanL = 1;

  chanR = nUsed > 1 ? chanL + 1 : chanL; // a mono device feeds both sides

  SendDlgItemMessage(hwndDlg, idL, CB_SETCURSEL, chanL - 1, 0);
  SendDlgItemMessage(hwndDlg, idR, CB_SETCURSEL, chanR - 1, 0);

  EnableWindow(GetDlgItem(hwndDlg, idL), nStarts > 1);
  EnableWindow(GetDlgItem(hwndDlg, idR), FALSE);
}

void IPlugAPPHost::PopulateAudioInputList(HWND hwndDlg, RtAudio::DeviceInfo* info)
{
  PopulateChannelMenus(hwndDlg, IDC_COMBO_AUDIO_IN_L, IDC_COMBO_AUDIO_IN_R, info->inputChannels,
                       GetPlug()->MaxNChannels(ERoute::kInput), mState.mAudioInChanL, mState.mAudioInChanR);
}

void IPlugAPPHost::PopulateAudioOutputList(HWND hwndDlg, RtAudio::DeviceInfo* info)
{
  PopulateChannelMenus(hwndDlg, IDC_COMBO_AUDIO_OUT_L, IDC_COMBO_AUDIO_OUT_R, info->outputChannels,
                       GetPlug()->MaxNChannels(ERoute::kOutput), mState.mAudioOutChanL, mState.mAudioOutChanR);
}

// This has to get called after any change to audio driver/in dev/out dev
void IPlugAPPHost::PopulateDriverSpecificControls(HWND hwndDlg)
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

  int indevidx = 0;
  int outdevidx = 0;

  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_IN_DEV,CB_RESETCONTENT,0,0);
  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_OUT_DEV,CB_RESETCONTENT,0,0);

  for (int i = 0; i<mAudioInputDevIDs.size(); i++)
  {
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_IN_DEV,CB_ADDSTRING,0,(LPARAM)GetAudioDeviceName(mAudioInputDevIDs[i]).c_str());

    if (std::string_view(GetAudioDeviceName(mAudioInputDevIDs[i])) == mState.mAudioInDev.Get())
      indevidx = i;
  }

  for (int i = 0; i<mAudioOutputDevIDs.size(); i++)
  {
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_OUT_DEV,CB_ADDSTRING,0,(LPARAM)GetAudioDeviceName(mAudioOutputDevIDs[i]).c_str());

    if (std::string_view(GetAudioDeviceName(mAudioOutputDevIDs[i])) == mState.mAudioOutDev.Get())
      outdevidx = i;
  }

  // If the stored device isn't in the list, the first one is shown, so make the state match
  if (mAudioInputDevIDs.size())
    mState.mAudioInDev.Set(GetAudioDeviceName(mAudioInputDevIDs[indevidx]).c_str());

  if (mAudioOutputDevIDs.size())
    mState.mAudioOutDev.Set(GetAudioDeviceName(mAudioOutputDevIDs[outdevidx]).c_str());

  bool inputIsOutputDevice = false;

#ifdef OS_WIN
  // ASIO uses one device for input and output (see TryToChangeAudio). The input menu used to
  // be indexed with the output device's position in the output list, and the input channels were
  // taken from a different device. Show the output device and use its input channels instead
  if (driverType == kDeviceASIO)
  {
    inputIsOutputDevice = true;
    SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_RESETCONTENT, 0, 0);

    if (mAudioOutputDevIDs.size())
      SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_ADDSTRING, 0, (LPARAM) mState.mAudioOutDev.Get());

    SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_SETCURSEL, 0, 0);
  }
  else
#endif
    SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_IN_DEV,CB_SETCURSEL, indevidx, 0);

  SendDlgItemMessage(hwndDlg,IDC_COMBO_AUDIO_OUT_DEV,CB_SETCURSEL, outdevidx, 0);

  RtAudio::DeviceInfo inputDevInfo;
  RtAudio::DeviceInfo outputDevInfo;

  if (inputIsOutputDevice)
  {
    if (mAudioOutputDevIDs.size())
    {
      inputDevInfo = mDAC->getDeviceInfo(mAudioOutputDevIDs[outdevidx]);
      PopulateAudioInputList(hwndDlg, &inputDevInfo);
    }
  }
  else if (mAudioInputDevIDs.size())
  {
    inputDevInfo = mDAC->getDeviceInfo(mAudioInputDevIDs[indevidx]);
    PopulateAudioInputList(hwndDlg, &inputDevInfo);
  }

  if (mAudioOutputDevIDs.size())
  {
    outputDevInfo = mDAC->getDeviceInfo(mAudioOutputDevIDs[outdevidx]);
    PopulateAudioOutputList(hwndDlg, &outputDevInfo);
  }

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
  else
  {
    for (int i=0; i<mMidiInputDevNames.size(); i++)
    {
      SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_IN_DEV,CB_ADDSTRING,0,(LPARAM)mMidiInputDevNames[i].c_str());
    }

    LRESULT indevidx = SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_IN_DEV,CB_FINDSTRINGEXACT, -1, (LPARAM)mState.mMidiInDev.Get());

    // if the midi port name wasn't found update the ini file, and set to off
    if (indevidx == -1)
    {
      mState.mMidiInDev.Set("off");
      UpdateINI();
      indevidx = 0;
    }

    SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_IN_DEV,CB_SETCURSEL, indevidx, 0);

    for (int i=0; i<mMidiOutputDevNames.size(); i++)
    {
      SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_OUT_DEV,CB_ADDSTRING,0,(LPARAM)mMidiOutputDevNames[i].c_str());
    }

    LRESULT outdevidx = SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_OUT_DEV,CB_FINDSTRINGEXACT, -1, (LPARAM)mState.mMidiOutDev.Get());

    // if the midi port name wasn't found update the ini file, and set to off
    if (outdevidx == -1)
    {
      mState.mMidiOutDev.Set("off");
      UpdateINI();
      outdevidx = 0;
    }

    SendDlgItemMessage(hwndDlg,IDC_COMBO_MIDI_OUT_DEV,CB_SETCURSEL, outdevidx, 0);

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
    std::string tempString;
    long len = (long) SendDlgItemMessage(hwndDlg, item, CB_GETLBTEXTLEN, idx, 0) + 1;
    tempString.reserve(len);
    SendDlgItemMessage(hwndDlg, item, CB_GETLBTEXT, idx, (LPARAM) tempString.data());
    str.Set(tempString.c_str());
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
      _this->PopulatePreferencesDialog(hwndDlg);
      mTempState = mState;
      
      return TRUE;

    case WM_COMMAND:
      switch (LOWORD(wParam))
      {
        case IDOK:
          if (mActiveState != mState || audioStopped())
            _this->TryToChangeAudio();

          EndDialog(hwndDlg, IDOK); // INI file will be changed see MainDialogProc
          break;
        case IDAPPLY:
          _this->TryToChangeAudio();
          break;
        case IDCANCEL:
          EndDialog(hwndDlg, IDCANCEL);

          // if state has been changed reset to previous state, INI file won't be changed
          if (!_this->AudioSettingsInStateAreEqual(mState, mTempState)
              || !_this->MIDISettingsInStateAreEqual(mState, mTempState)
              || audioStopped())
          {
            mState = mTempState;

            _this->TryToChangeAudioDriverType();
            _this->ProbeAudioIO();
            _this->TryToChangeAudio();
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

              // Reset IO
              mState.mAudioInChanL = 1; // inputs too
              mState.mAudioInChanR = 2;
              mState.mAudioOutChanL = 1;
              mState.mAudioOutChanR = 2;

              _this->PopulateAudioDialogs(hwndDlg);
            }
          }
          break;

        case IDC_COMBO_AUDIO_IN_DEV:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int idx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_DEV, CB_GETCURSEL, 0, 0);
            getComboString(mState.mAudioInDev, IDC_COMBO_AUDIO_IN_DEV, idx);

            // Reset IO
            mState.mAudioInChanL = 1;
            mState.mAudioInChanR = 2;

            _this->PopulateDriverSpecificControls(hwndDlg);
          }
          break;

        case IDC_COMBO_AUDIO_OUT_DEV:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            int idx = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_OUT_DEV, CB_GETCURSEL, 0, 0);
            getComboString(mState.mAudioOutDev, IDC_COMBO_AUDIO_OUT_DEV, idx);

            // Reset IO
            mState.mAudioOutChanL = 1;
            mState.mAudioOutChanR = 2;

            _this->PopulateDriverSpecificControls(hwndDlg);
          }
          break;

        // The second channel always follows the first (see PopulateChannelMenus), so its
        // menu is disabled and only the first-channel menus change the state
        case IDC_COMBO_AUDIO_IN_L:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            mState.mAudioInChanL = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_L, CB_GETCURSEL, 0, 0) + 1;
            const bool stereo = _this->GetPlug()->MaxNChannels(ERoute::kInput) > 1 &&
                                SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_R, CB_GETCOUNT, 0, 0) > (LRESULT) mState.mAudioInChanL;
            mState.mAudioInChanR = stereo ? mState.mAudioInChanL + 1 : mState.mAudioInChanL;
            SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_R, CB_SETCURSEL, mState.mAudioInChanR - 1, 0);
          }
          break;

        case IDC_COMBO_AUDIO_IN_R:
          if (HIWORD(wParam) == CBN_SELCHANGE)
            SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_IN_R, CB_SETCURSEL, mState.mAudioInChanR - 1, 0);
          break;

        case IDC_COMBO_AUDIO_OUT_L:
          if (HIWORD(wParam) == CBN_SELCHANGE)
          {
            mState.mAudioOutChanL = (int) SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_OUT_L, CB_GETCURSEL, 0, 0) + 1;
            const bool stereo = _this->GetPlug()->MaxNChannels(ERoute::kOutput) > 1 &&
                                SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_OUT_R, CB_GETCOUNT, 0, 0) > (LRESULT) mState.mAudioOutChanL;
            mState.mAudioOutChanR = stereo ? mState.mAudioOutChanL + 1 : mState.mAudioOutChanL;
            SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_OUT_R, CB_SETCURSEL, mState.mAudioOutChanR - 1, 0);
          }
          break;

        case IDC_COMBO_AUDIO_OUT_R:
          if (HIWORD(wParam) == CBN_SELCHANGE)
            SendDlgItemMessage(hwndDlg, IDC_COMBO_AUDIO_OUT_R, CB_SETCURSEL, mState.mAudioOutChanR - 1, 0);
          break;

//        case IDC_CB_MONO_INPUT:
//          if (SendDlgItemMessage(hwndDlg,IDC_CB_MONO_INPUT, BM_GETCHECK, 0, 0) == BST_CHECKED)
//            mState.mAudioInIsMono = 1;
//          else
//            mState.mAudioInIsMono = 0;
//          break;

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
            {
              // Double-fork so the launched process is reparented to init and the
              // intermediate child is reaped here — no zombie accumulation.
              pid_t pid = fork();
              if (pid == 0)
              {
                pid_t grandchild = fork();
                if (grandchild == 0)
                {
                  execlp("xdg-open", "xdg-open", "https://alsa-project.org", (char*)nullptr);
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
    case WM_DESTROY:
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
          #elif defined OS_MAC
          const char* tmpDir = getenv("TMPDIR");
          path.SetFormatted(512, "%s%s_screenshot_%s.png",
                            tmpDir ? tmpDir : "/tmp/",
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
