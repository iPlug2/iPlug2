/*
 ==============================================================================
 
 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers. 
 
 See LICENSE.txt for  more info.
 
 ==============================================================================
*/

#pragma once

/**
 
 IPlug plug-in -> Standalone app wrapper, using Cockos' SWELL
 
 Oli Larkin 2014-2025
 
 Notes:
 
 App settings are stored in a .ini (text) file. The location is as follows:
 
 Windows7: C:\Users\USERNAME\AppData\Local\BUNDLE_NAME\settings.ini
 Windows XP/Vista: C:\Documents and Settings\USERNAME\Local Settings\Application Data\BUNDLE_NAME\settings.ini
 macOS: /Users/USERNAME/Library/Application\ Support/BUNDLE_NAME/settings.ini
 OR
 /Users/USERNAME/Library/Containers/BUNDLE_ID/Data/Library/Application Support/BUNDLE_NAME/settings.ini
 
 */

#include <cstdlib>
#include <string>
#include <vector>
#include <limits>
#include <memory>
#include <optional>
#include <atomic>

#include "wdltypes.h"
#include "wdlstring.h"

#include "IPlugPlatform.h"
#include "IPlugConstants.h"

#include "IPlugAPP.h"

#include "config.h"

#ifdef OS_WIN
  #include <WindowsX.h>
  #include <commctrl.h>
  #include <shlobj.h>
  #define DEFAULT_INPUT_DEV "Default Device"
  #define DEFAULT_OUTPUT_DEV "Default Device"
#elif defined(OS_MAC)
  #include "IPlugSWELL.h"
  #define SLEEP( milliseconds ) usleep( (unsigned long) (milliseconds * 1000.0) )
  #define DEFAULT_INPUT_DEV "Built-in Input"
  #define DEFAULT_OUTPUT_DEV "Built-in Output"
#elif defined(OS_LINUX)
  #include "IPlugSWELL.h"
  #define SLEEP(milliseconds) usleep((unsigned long)(milliseconds * 1000.0))
  #define DEFAULT_INPUT_DEV "default"
  #define DEFAULT_OUTPUT_DEV "default"
#endif

#include "RtAudio.h"
#include "RtMidi.h"

#define OFF_TEXT "off"

extern HWND gHWND;
extern HINSTANCE gHINSTANCE;
#ifdef OS_LINUX
/** Posted to the main dialog once its menu is attached, to size the window and open the editor */
#define WM_USER_OPENWINDOW (WM_USER + 1)
extern int gStandaloneExitStatus;
extern bool gStandaloneCloseRequested;
#endif

BEGIN_IPLUG_NAMESPACE

const int kNumBufferSizeOptions = 11;
const std::string kBufferSizeOptions[kNumBufferSizeOptions] = {"32", "64", "96", "128", "192", "256", "512", "1024", "2048", "4096", "8192" };
const int kDeviceDS = 0; const int kDeviceCoreAudio = 0; const int kDeviceAlsa = 0;
const int kDeviceASIO = 1; const int kDeviceJack = 1;
extern UINT gSCROLLMSG;

class IPlugAPP;

/** A class that hosts an IPlug as a standalone app and provides Audio/Midi I/O */
class IPlugAPPHost
{
public:
  
  /** Used to manage changes to app I/O */
  struct AppState
  {
    WDL_String mAudioInDev;
    WDL_String mAudioOutDev;
    WDL_String mMidiInDev;
    WDL_String mMidiOutDev;
    uint32_t mAudioDriverType;
    uint32_t mAudioSR;
    uint32_t mBufferSize;
    uint32_t mMidiInChan;
    uint32_t mMidiOutChan;
    
    /** Per plug-in input channel: the 1-based device input channel that feeds it, or 0 for none */
    std::vector<int> mInputMap;
    /** Per plug-in output channel: the 1-based device output channel it plays on, or 0 for none.
     * Several plug-in outputs routed to the same device channel are summed */
    std::vector<int> mOutputMap;

    AppState()
    : mAudioInDev(DEFAULT_INPUT_DEV)
    , mAudioOutDev(DEFAULT_OUTPUT_DEV)
    , mMidiInDev(OFF_TEXT)
    , mMidiOutDev(OFF_TEXT)
    , mAudioDriverType(0) // DirectSound / CoreAudio by default
    , mAudioSR(44100)
    , mBufferSize(512)
    , mMidiInChan(0)
    , mMidiOutChan(0)
    {
    }

    AppState(const AppState&) = default;
    AppState& operator=(const AppState&) = default;

    bool operator==(const AppState& rhs) const {
      return (rhs.mAudioDriverType == mAudioDriverType &&
              rhs.mBufferSize == mBufferSize &&
              rhs.mAudioSR == mAudioSR &&
              rhs.mMidiInChan == mMidiInChan &&
              rhs.mMidiOutChan == mMidiOutChan &&
              (std::string_view(rhs.mAudioInDev.Get()) == mAudioInDev.Get()) &&
              (std::string_view(rhs.mAudioOutDev.Get()) == mAudioOutDev.Get()) &&
              (std::string_view(rhs.mMidiInDev.Get()) == mMidiInDev.Get()) &&
              (std::string_view(rhs.mMidiOutDev.Get()) == mMidiOutDev.Get()) &&
              rhs.mInputMap == mInputMap &&
              rhs.mOutputMap == mOutputMap
      );
    }
    bool operator!=(const AppState& rhs) const { return !operator==(rhs); }
  };
  
  static IPlugAPPHost* Create();
  static std::unique_ptr<IPlugAPPHost> sInstance;

  /** Set screenshot path for CLI screenshot mode
   * @param path Path to save the screenshot to (empty to disable) */
  void SetScreenshotPath(const char* path) { mScreenshotPath.Set(path); }

  /** Get screenshot path (empty if not in screenshot mode)
   * @return The screenshot path or empty string */
  const char* GetScreenshotPath() const { return mScreenshotPath.Get(); }

  /** Check if in screenshot mode
   * @return true if a screenshot should be taken and app should exit */
  bool IsScreenshotMode() const { return mScreenshotPath.GetLength() > 0; }

  /** Set no-I/O mode (disables audio and MIDI initialization)
   * @param noIO true to disable I/O */
  void SetNoIO(bool noIO) { mNoIO = noIO; }

  /** Check if I/O is disabled
   * @return true if audio and MIDI I/O is disabled */
  bool IsNoIO() const { return mNoIO; }

  void PopulateSampleRateList(HWND hwndDlg, RtAudio::DeviceInfo* pInputDevInfo, RtAudio::DeviceInfo* pOutputDevInfo);
  void PopulateAudioInputList(HWND hwndDlg, RtAudio::DeviceInfo* pInfo);
  void PopulateAudioOutputList(HWND hwndDlg, RtAudio::DeviceInfo* pInfo);
  /** @param keepMissingDevices If the selected devices aren't connected, keep them selected along with their routing, rather than selecting others */
  void PopulateDriverSpecificControls(HWND hwndDlg, bool keepMissingDevices = false);
  void PopulateAudioDialogs(HWND hwndDlg);
  bool PopulateMidiDialogs(HWND hwndDlg);
  void PopulatePreferencesDialog(HWND hwndDlg);
  
  IPlugAPPHost();
  ~IPlugAPPHost();
  
  bool OpenWindow(HWND pParent);
  void CloseWindow();

#ifdef OS_LINUX
  /** Saves the editor's contents, as drawn on screen, to a PNG file
   * @param path Where to write the PNG
   * @return true on success */
  bool SaveEditorScreenshot(const char* path);

  /** Resolves the editor's screen scale for the standalone window and exports it to IGraphicsLinux
   * via IPLUG2_SCREEN_SCALE. A value the user set in the environment before launch (e.g. 1.5) takes
   * priority over the monitor's integer scale factor (reported by SWELL in its HiDPI mode, or by
   * GDK's window scale otherwise).
   * @param pWnd The standalone container window
   * @return The factor converting editor units to container (GDK) units: editor scale / GDK scale */
  static float ResolveLinuxScreenScale(HWND pWnd);
#endif

  bool Init();
  bool InitState();
  void UpdateINI();
  
  /** Returns the name of the audio device with a given RTAudio device ID
   * @param deviceID The ID RTAudio has given the audio device
   * @return The device name. Core Audio device names are truncated. */
  std::string GetAudioDeviceName(uint32_t deviceID) const;
  
  /** Returns the a validated audio device ID linked to a particular name
  * @param name The name of the audio device to test
  * @return The ID RTAudio has given the audio device if found */
  std::optional<uint32_t> GetAudioDeviceID(const char* name) const;
  
  /** @param direction Either kInput or kOutput
   * @param name The name of the midi device
   * @return An integer specifying the output port number, where 0 means any */
  int GetMIDIPortNumber(ERoute direction, const char* name) const;
  
  void ProbeAudioIO();
  void ProbeMidiIO();
  bool InitMidi();
  void CloseAudio();
  bool InitAudio(uint32_t inId, uint32_t outId, uint32_t sr, uint32_t iovs);
  bool AudioSettingsInStateAreEqual(AppState& os, AppState& ns);
  bool MIDISettingsInStateAreEqual(AppState& os, AppState& ns);

  bool TryToChangeAudioDriverType();

  /** Starts audio with the devices in mState. If one of them isn't connected the system default is
   * used instead, without changing mState, so that the preferred device is used again when it returns
   * @param interactive If true, a message box is shown when no usable device is found
   * @return true if the stream started */
  bool TryToChangeAudio(bool interactive = true);

  /** Opens a MIDI port by name. If the port isn't connected it is left closed, but stays the preferred
   * port in mState and is opened when it is connected (see CheckDevices) */
  bool SelectMIDIDevice(ERoute direction, const char* portName);

  /** @return The default routing for a plug-in with nPlugChans channels on a device with nDeviceChans:
   * plug-in channel n -> device channel n. A mono input device feeds every plug-in input. Instruments
   * have no inputs routed by default */
  std::vector<int> DefaultChannelMap(ERoute direction, int nPlugChans, int nDeviceChans) const;

  /** Makes a routing map valid for the plug-in and a device with nDeviceChans channels, resetting it to
   * the default if it is the wrong size or uses channels the device doesn't have */
  void ValidateChannelMap(ERoute direction, std::vector<int>& map, int nDeviceChans) const;

  /** Applies a routing map to the running stream without restarting it. Every device channel is open
   * (see InitAudio), so any map is valid while the stream runs */
  void SetLiveChannelMap(ERoute direction, const std::vector<int>& map);

  /** @return The device channel (0-based) feeding/fed by a plug-in channel, or -1 if not routed. Realtime safe */
  int GetLiveRoute(ERoute direction, int plugChan) const
  {
    const auto& routes = direction == ERoute::kInput ? mInputRoutes : mOutputRoutes;
    return plugChan < static_cast<int>(routes.size()) ? routes[plugChan].load(std::memory_order_relaxed) : -1;
  }

  /** @return The peak level of a plug-in channel since the last call, and resets it. Called on the main thread */
  float GetAndResetPeak(ERoute direction, int plugChan)
  {
    auto& peaks = direction == ERoute::kInput ? mInputPeaks : mOutputPeaks;
    return plugChan < static_cast<int>(peaks.size()) ? peaks[plugChan].exchange(0.f, std::memory_order_relaxed) : 0.f;
  }

  /** @return The name of the input device to use. ASIO has one device, so it's the output device */
  const char* GetPreferredInputDevName() const
  {
#ifdef OS_WIN
    if (mState.mAudioDriverType == kDeviceASIO)
      return mState.mAudioOutDev.Get();
#endif
    return mState.mAudioInDev.Get();
  }

  /** @return The number of device channels open in the stream, from the device's first channel */
  int GetNStreamChannels(ERoute direction) const;

  /** @return true if the stream is open with the devices selected in mState, so routing changes can be heard immediately */
  bool StateDevicesAreActive() const;

  /** Called when the OS reports that audio or MIDI devices were added or removed */
  void NotifyDevicesChanged() { mAudioDevicesChanged = true; mMidiDevicesChanged = true; }

  /** Called periodically on the main thread (see MainDlgProc). Rescans audio and MIDI devices when they
   * change, recovers if the audio device was disconnected, and reopens preferred devices when they return */
  void CheckDevices();
  
  static int AudioCallback(void* pOutputBuffer, void* pInputBuffer, uint32_t nFrames, double streamTime, RtAudioStreamStatus status, void* pUserData);
  static void MIDICallback(double deltatime, std::vector<uint8_t>* pMsg, void* pUserData);
  static void ErrorCallback(RtAudioErrorType type, const std::string& errorText);

  static WDL_DLGRET PreferencesDlgProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam);
  static WDL_DLGRET MainDlgProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam);
  static WDL_DLGRET RoutingPanelProc(HWND hwndDlg, UINT uMsg, WPARAM wParam, LPARAM lParam);

  IPlugAPP* GetPlug() { return mIPlug.get(); }
private:
  std::unique_ptr<IPlugAPP> mIPlug = nullptr;
  std::unique_ptr<RtAudio> mDAC = nullptr;
  std::unique_ptr<RtMidiIn> mMidiIn = nullptr;
  std::unique_ptr<RtMidiOut> mMidiOut = nullptr;
  int mMidiOutChannel = -1;
  int mMidiInChannel = -1;

  AppState mState;
  /** When the preferences dialog is opened the existing state is cached here, and restored if cancel is pressed */
  AppState mTempState;
  /** When the audio driver is started the current state is copied here so that if OK is pressed after APPLY nothing is changed */
  AppState mActiveState;
  
  double mSampleRate = 44100.;
  uint32_t mSamplesElapsed = 0;
  uint32_t mVecWait = 0;
  uint32_t mBufferSize = 512;
  uint32_t mBufIndex = 0; // index for signal vector, loops from 0 to mSigVS
  bool mExiting = false;
  bool mAudioEnding = false;
  bool mAudioDone = false;
  bool mNoIO = false;

  /** The ID of the operating system's default input device if detected */
  std::optional<uint32_t> mDefaultInputDev;
  /** The ID of the operating system's default output device if detected */
  std::optional<uint32_t> mDefaultOutputDev;
    
  WDL_String mINIPath;
  WDL_String mScreenshotPath;
#ifdef OS_LINUX
  /** The editor's X11 window while it's open, 0 otherwise */
  unsigned long mEditorXWindow = 0;
#endif

  std::vector<uint32_t> mAudioInputDevIDs;
  std::vector<uint32_t> mAudioOutputDevIDs;
  std::vector<std::string> mMidiInputDevNames;
  std::vector<std::string> mMidiOutputDevNames;

  /** Names of the MIDI ports that are actually open, which can differ from mState if a port isn't connected */
  std::string mOpenMidiInDev;
  std::string mOpenMidiOutDev;

  WDL_PtrList<double> mInputBufPtrs;
  WDL_PtrList<double> mOutputBufPtrs;

  /** The live routing used by the audio callback, sized to the plug-in's channels, see GetLiveRoute */
  std::vector<std::atomic<int>> mInputRoutes;
  std::vector<std::atomic<int>> mOutputRoutes;

  /** Peak levels per plug-in channel, written by the audio callback and read by the meters */
  std::vector<std::atomic<float>> mInputPeaks;
  std::vector<std::atomic<float>> mOutputPeaks;

  /** Set from OS/driver threads when devices change, handled on the main thread by CheckDevices */
  std::atomic<bool> mAudioDevicesChanged {false};
  std::atomic<bool> mMidiDevicesChanged {false};
  std::atomic<bool> mAudioDeviceLost {false};
  /** Set when a MIDI input stops, so the plug-in is sent all notes off on the audio thread */
  std::atomic<bool> mSendAllNotesOff {false};

  /** Change detection for devices the OS doesn't notify about (see CheckDevices) */
  std::string mMidiDeviceSignature;
  std::optional<std::string> mAudioDeviceSignature; // empty until the first poll
  /** Main thread time (ms) when a pending device change will be handled; lets devices settle after they appear */
  uint32_t mDeviceRescanTime = 0;
  bool mDeviceRescanPending = false;
  /** true once audio has been requested, so a stopped stream is restarted when a device returns */
  bool mWantAudio = false;
  /** The preferences dialog while it's open, so that it can be refreshed when devices change */
  HWND mPrefsDlg = nullptr;
  
  friend class IPlugAPP;
};

END_IPLUG_NAMESPACE
