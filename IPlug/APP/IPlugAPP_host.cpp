/*
 ==============================================================================
 
 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers. 
 
 See LICENSE.txt for  more info.
 
 ==============================================================================
*/

#include <cmath>
#include <algorithm>
#include "IPlugAPP_host.h"
#include "heapbuf.h"

#ifdef OS_WIN
#include <sys/stat.h>
#include "win32_utf8.h"
#endif

#ifdef OS_LINUX
#include <gdk/gdkx.h>  // GDK_WINDOW_XID
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <alsa/asoundlib.h> // snd_card_next, to notice ALSA devices being connected
#endif

#ifdef OS_MAC
#include <CoreAudio/CoreAudio.h>
#include <CoreMIDI/CoreMIDI.h>
#endif

#include "IPlugLogger.h"
#include "IPlugPaths.h" // IsSafeAbsoluteDir

using namespace iplug;

#ifndef MAX_PATH_LEN
#define MAX_PATH_LEN 2048
#endif

#define STRBUFSZ 100

std::unique_ptr<IPlugAPPHost> IPlugAPPHost::sInstance;
UINT gSCROLLMSG;

// State for routing between the device's channels and the plug-in's. There is only ever one IPlugAPPHost
static int sNStreamInputChans = 0;     // input channels opened on the device, starting at its first channel
static int sNStreamOutputChans = 0;    // output channels opened on the device, starting at its first channel

// The plug-in processes APP_SIGNAL_VECTOR_SIZE samples at a time, in these buffers (one vector per
// plug-in channel). Device channels are copied in and mixed out according to the routing, so any
// plug-in channel can use any device channel. When the stream's buffer size is a multiple of
// APP_SIGNAL_VECTOR_SIZE this happens a vector at a time, with no extra latency. Otherwise (ASIO
// drivers often impose sizes such as 48 or 144, and the dialog offers 32, 96 and 192) the buffers
// are used as FIFOs, a sample at a time, adding one vector of latency
static bool sUseFifo = false;
static WDL_TypedBuf<double> sInFifo;   // nPlugInputs * APP_SIGNAL_VECTOR_SIZE
static WDL_TypedBuf<double> sOutFifo;  // nPlugOutputs * APP_SIGNAL_VECTOR_SIZE
static WDL_TypedBuf<int> sInRoutes;    // per callback copy of the live routing, bounded by the stream's channels
static WDL_TypedBuf<int> sOutRoutes;
static WDL_TypedBuf<float> sInPeaks;   // per callback peak levels, published to mInputPeaks/mOutputPeaks
static WDL_TypedBuf<float> sOutPeaks;

// The longest CloseAudio waits for the callback to fade out before stopping the stream anyway
static const int kCloseAudioTimeoutMs = 1000;
// How long to wait after devices change before rescanning them, as USB devices appear in stages
static const uint32_t kDeviceSettleTimeMs = 500;

static std::string JoinChannelMap(const std::vector<int>& map)
{
  std::string str;
  for (size_t i = 0; i < map.size(); i++)
  {
    if (i)
      str += ",";
    str += std::to_string(map[i]);
  }
  return str;
}

static std::vector<int> SplitChannelMap(const char* str)
{
  std::vector<int> map;
  while (str && *str)
  {
    char* pEnd = nullptr;
    const long chan = strtol(str, &pEnd, 10);
    if (pEnd == str)
      break;
    map.push_back(static_cast<int>(std::clamp(chan, 0L, 1024L)));
    str = *pEnd == ',' ? pEnd + 1 : pEnd;
  }
  return map;
}

#ifdef OS_MAC
// Called by Core Audio on its own thread when audio devices are added or removed
static OSStatus AudioDevicesChangedListener(AudioObjectID, UInt32, const AudioObjectPropertyAddress*, void* pUserData)
{
  static_cast<IPlugAPPHost*>(pUserData)->NotifyDevicesChanged();
  return noErr;
}

static const AudioObjectPropertyAddress kDevicesProperty = { kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, 0 /* main element */ };
#endif

IPlugAPPHost::IPlugAPPHost()
: mIPlug(MakePlug(InstanceInfo{this}))
, mInputRoutes(mIPlug->MaxNChannels(ERoute::kInput))
, mOutputRoutes(mIPlug->MaxNChannels(ERoute::kOutput))
, mInputPeaks(mIPlug->MaxNChannels(ERoute::kInput))
, mOutputPeaks(mIPlug->MaxNChannels(ERoute::kOutput))
{
  for (auto& route : mInputRoutes) route = -1;
  for (auto& route : mOutputRoutes) route = -1;
  for (auto& peak : mInputPeaks) peak = 0.f;
  for (auto& peak : mOutputPeaks) peak = 0.f;
}

IPlugAPPHost::~IPlugAPPHost()
{
  mExiting = true;

#ifdef OS_MAC
  if (!mNoIO && !IsScreenshotMode())
    AudioObjectRemovePropertyListener(kAudioObjectSystemObject, &kDevicesProperty, AudioDevicesChangedListener, this);
#endif

  CloseAudio();
  
  if (mMidiIn)
    mMidiIn->cancelCallback();

  if (mMidiOut)
    mMidiOut->closePort();
}

//static
IPlugAPPHost* IPlugAPPHost::Create()
{
  sInstance = std::make_unique<IPlugAPPHost>();
  return sInstance.get();
}

bool IPlugAPPHost::Init()
{
  mIPlug->SetHost("standalone", mIPlug->GetPluginVersion(false));
    
  if (!InitState())
    return false;
  
#ifdef OS_LINUX
  // Giving SWELL an ini file enables its native HiDPI mode: it draws menus and
  // dialogs at the monitor's scale and sets GDK's window scale to 1, instead
  // of GDK stretching 1x drawing (which is blurry). SWELL keeps its own
  // settings in a [.swell] section of this file.
  SWELL_ExtendedAPI("INIFILE", (void*) mINIPath.Get());

  if (!mIPlug->MainThreadTimerIsRunning())
  {
    fprintf(stderr, "Standalone main-thread dispatch is unavailable\n");
    return false;
  }
  if (!TryToChangeAudioDriverType())
  {
    fprintf(stderr, "Could not initialize audio driver %u\n", mState.mAudioDriverType);
    return false;
  }
#else
  TryToChangeAudioDriverType(); // will init RTAudio with an API type based on gState->mAudioDriverType
#endif
  ProbeAudioIO(); // find out what audio IO devs are available and put their IDs in the global variables gAudioInputDevs / gAudioOutputDevs
  InitMidi(); // creates RTMidiIn and RTMidiOut objects
  ProbeMidiIO(); // find out what midi IO devs are available and put their names in the global variables gMidiInputDevs / gMidiOutputDevs
  SelectMIDIDevice(ERoute::kInput, mState.mMidiInDev.Get());
  SelectMIDIDevice(ERoute::kOutput, mState.mMidiOutDev.Get());

#ifdef OS_MAC
  // Other platforms notice device changes in CheckDevices (Windows via WM_DEVICECHANGE, see MainDlgProc)
  if (!mNoIO && !IsScreenshotMode())
    AudioObjectAddPropertyListener(kAudioObjectSystemObject, &kDevicesProperty, AudioDevicesChangedListener, this);
#endif
  
  mIPlug->OnParamReset(kReset);
  mIPlug->OnActivate(true);
  
  return true;
}

#ifdef OS_LINUX
float IPlugAPPHost::ResolveLinuxScreenScale(HWND pWnd)
{
  // Read the user's override once, before this function replaces the variable.
  // GDK only reports integer factors, so this is the way to get e.g. 1.5.
  static const float sUserScale = []() {
    const char* str = getenv("IPLUG2_SCREEN_SCALE");
    char* pEnd = nullptr;
    const float parsed = str ? strtof(str, &pEnd) : 0.f;
    const bool valid = str && pEnd != str && *pEnd == '\0' && parsed >= 1.f && parsed <= 8.f;
    return valid ? parsed : 0.f;
  }();

  float gdkScale = 1.f;
  if (pWnd)
  {
    if (auto* pGdkWnd = static_cast<GdkWindow*>(SWELL_GetOSWindow(pWnd, "GdkWindow")))
      gdkScale = static_cast<float>(std::max(1, gdk_window_get_scale_factor(pGdkWnd)));
  }

  // In SWELL's HiDPI mode GDK's window scale is 1 and SWELL carries the
  // monitor scale; otherwise GDK's window scale is the monitor scale.
  const float swellScale = static_cast<float>(SWELL_GetScaling256()) / 256.f;
  const float scale = sUserScale > 0.f ? sUserScale : std::max(gdkScale, swellScale);
  char buf[16];
  snprintf(buf, sizeof(buf), "%g", scale);
  setenv("IPLUG2_SCREEN_SCALE", buf, 1 /* overwrite */);
  return scale / gdkScale;
}
#endif

bool IPlugAPPHost::OpenWindow(HWND pParent)
{
#ifdef OS_LINUX
  // pParent is a SWELL HWND (heap pointer, not an X11 Window).
  // Extract the underlying X11 window so IGraphicsLinux can embed into it.
  void* pX11Parent = nullptr;
  if (pParent)
  {
    GdkWindow* pGdkWnd = static_cast<GdkWindow*>(SWELL_GetOSWindow(pParent, "GdkWindow"));
    if (pGdkWnd)
    {
      pX11Parent = (void*)(uintptr_t)GDK_WINDOW_XID(pGdkWnd);

      // Export the screen scale so IGraphicsLinux can create its X11 window
      // at the correct physical-pixel size for HiDPI (Xwayland 200% etc.).
      ResolveLinuxScreenScale(pParent);

      // If the dialog has a menu bar, export its height so IGraphicsLinux
      // can offset the plugin window below it. The GDK window includes the
      // non-client area but XGetWindowAttributes may return stale geometry
      // on a separate Display connection, so we pass the value explicitly.
      if (GetMenu(pParent))
      {
        // SM_CYMENU is in GDK units; IGraphicsLinux positions its X11 window in physical pixels.
        int menuH = GetSystemMetrics(SM_CYMENU) * std::max(1, gdk_window_get_scale_factor(pGdkWnd));
        if (menuH > 0)
        {
          char buf[16];
          snprintf(buf, sizeof(buf), "%d", menuH);
          setenv("IPLUG2_MENU_OFFSET", buf, 1 /* overwrite */);
        }
      }
    }
  }
  void* pEditorWindow = mIPlug->OpenWindow(pX11Parent);
  mEditorXWindow = static_cast<unsigned long>(reinterpret_cast<uintptr_t>(pEditorWindow));
  return pEditorWindow != nullptr;
#else
  return mIPlug->OpenWindow(pParent) != nullptr;
#endif
}

void IPlugAPPHost::CloseWindow()
{
  mIPlug->CloseWindow();
#ifdef OS_LINUX
  mEditorXWindow = 0;
#endif
}

#ifdef OS_LINUX
bool IPlugAPPHost::SaveEditorScreenshot(const char* path)
{
  if (!path || !*path || !mEditorXWindow)
    return false;

  GdkDisplay* pDisplay = gdk_display_get_default();
  if (!pDisplay || !GDK_IS_X11_DISPLAY(pDisplay))
    return false;

  // The editor is an X11 window of IGraphicsLinux's own, a child of the SWELL window.
  // Reading it rather than the SWELL window leaves out the menu bar.
  GdkWindow* pEditorWnd = gdk_x11_window_foreign_new_for_display(pDisplay, mEditorXWindow);
  if (!pEditorWnd)
    return false;

  bool saved = false;
  const int width = gdk_window_get_width(pEditorWnd);
  const int height = gdk_window_get_height(pEditorWnd);

  if (width > 0 && height > 0)
  {
    if (GdkPixbuf* pPixbuf = gdk_pixbuf_get_from_window(pEditorWnd, 0, 0, width, height))
    {
      GError* pError = nullptr;
      saved = gdk_pixbuf_save(pPixbuf, path, "png", &pError, nullptr);
      if (!saved)
        fprintf(stderr, "Could not save the screenshot to %s: %s\n", path, pError ? pError->message : "unknown error");
      if (pError)
        g_error_free(pError);
      g_object_unref(pPixbuf);
    }
    else
      fprintf(stderr, "Could not read the editor window for the screenshot\n");
  }

  g_object_unref(pEditorWnd);
  return saved;
}
#endif

bool IPlugAPPHost::InitState()
{
#if defined OS_WIN
  char strPath[MAX_PATH_LEN];
  SHGetSpecialFolderPathUTF8(NULL, strPath, MAX_PATH_LEN, CSIDL_LOCAL_APPDATA, FALSE);
  mINIPath.SetFormatted(MAX_PATH_LEN, "%s\\%s\\", strPath, BUNDLE_NAME);
#elif defined OS_MAC
  mINIPath.SetFormatted(MAX_PATH_LEN, "%s/Library/Application Support/%s/", getenv("HOME"), BUNDLE_NAME);
#elif defined OS_LINUX
  const char* xdgConfig = getenv("XDG_CONFIG_HOME");
  const char* home = getenv("HOME");
  std::filesystem::path directory;
  if (IsSafeAbsoluteDir(xdgConfig))
    directory = std::filesystem::path(xdgConfig) / BUNDLE_NAME;
  else if (IsSafeAbsoluteDir(home))
    directory = std::filesystem::path(home) / ".config" / BUNDLE_NAME;
  else
  {
    fprintf(stderr, "Cannot resolve settings directory: a safe absolute XDG_CONFIG_HOME or HOME is required\n");
    return false;
  }

  // mkdir preserves private permissions on every newly created ancestor.
  std::filesystem::path current;
  for (const auto& part : directory)
  {
    current /= part;
    if (mkdir(current.c_str(), S_IRWXU) != 0)
    {
      int error = errno;
      struct stat info;
      if (error == EEXIST)
      {
        if (stat(current.c_str(), &info) == 0)
        {
          if (S_ISDIR(info.st_mode))
            continue;
          error = ENOTDIR;
        }
        else
          error = errno;
      }
      fprintf(stderr, "Cannot create settings directory '%s' at '%s': %s\n",
              directory.c_str(), current.c_str(), strerror(error));
      return false;
    }
  }
  mINIPath.Set(directory.c_str());
  mINIPath.Append("/");
#endif

  struct stat st;

  if (stat(mINIPath.Get(), &st) == 0) // if directory exists
  {
    mINIPath.Append("settings.ini"); // add file name to path

    char buf[STRBUFSZ];
    
    if (stat(mINIPath.Get(), &st) == 0) // if settings file exists read values into state
    {
      DBGMSG("Reading ini file from %s\n", mINIPath.Get());
      
      mState.mAudioDriverType = GetPrivateProfileInt("audio", "driver", 0, mINIPath.Get());

      GetPrivateProfileString("audio", "indev", "Built-in Input", buf, STRBUFSZ, mINIPath.Get()); mState.mAudioInDev.Set(buf);
      GetPrivateProfileString("audio", "outdev", "Built-in Output", buf, STRBUFSZ, mINIPath.Get()); mState.mAudioOutDev.Set(buf);

      //audio routing, one 1-based device channel per plug-in channel (0 = not routed)
      char mapBuf[4096];
      GetPrivateProfileString("audio", "inmap", "", mapBuf, sizeof(mapBuf), mINIPath.Get());
      mState.mInputMap = SplitChannelMap(mapBuf);
      GetPrivateProfileString("audio", "outmap", "", mapBuf, sizeof(mapBuf), mINIPath.Get());
      mState.mOutputMap = SplitChannelMap(mapBuf);

      // Settings from before per-channel routing: a block of channels starting at in1/out1
      auto legacyMap = [&](const char* key, int nPlugChans) {
        std::vector<int> map;
        const int first = GetPrivateProfileInt("audio", key, 0, mINIPath.Get());
        if (first > 0)
        {
          for (int i = 0; i < nPlugChans; i++)
            map.push_back(first + i);
        }
        return map;
      };

      if (mState.mInputMap.empty())
        mState.mInputMap = legacyMap("in1", GetPlug()->MaxNChannels(ERoute::kInput));
      if (mState.mOutputMap.empty())
        mState.mOutputMap = legacyMap("out1", GetPlug()->MaxNChannels(ERoute::kOutput));

      mState.mBufferSize = GetPrivateProfileInt("audio", "buffer", 512, mINIPath.Get());
      mState.mAudioSR = GetPrivateProfileInt("audio", "sr", 44100, mINIPath.Get());

      //midi
      GetPrivateProfileString("midi", "indev", "no input", buf, STRBUFSZ, mINIPath.Get()); mState.mMidiInDev.Set(buf);
      GetPrivateProfileString("midi", "outdev", "no output", buf, STRBUFSZ, mINIPath.Get()); mState.mMidiOutDev.Set(buf);

      mState.mMidiInChan = GetPrivateProfileInt("midi", "inchan", 0, mINIPath.Get()); // 0 is any
      mState.mMidiOutChan = GetPrivateProfileInt("midi", "outchan", 0, mINIPath.Get()); // 1 is first chan
    }

    // if settings file doesn't exist, populate with default values, otherwise overwrite
    UpdateINI();
  }
  else // folder doesn't exist - make folder and make file
  {
#if defined OS_WIN
    // folder doesn't exist - make folder and make file
    CreateDirectory(mINIPath.Get(), NULL);
    mINIPath.Append("settings.ini");
    UpdateINI(); // will write file if doesn't exist
#elif defined OS_MAC
    mode_t process_mask = umask(0);
    int result_code = mkdir(mINIPath.Get(), S_IRWXU | S_IRWXG | S_IRWXO);
    umask(process_mask);

    if (!result_code)
    {
      mINIPath.Append("settings.ini");
      UpdateINI(); // will write file if doesn't exist
    }
    else
    {
      return false;
    }
#elif defined OS_LINUX
    return false; // the settings directory was created above, so it cannot be missing
#endif
  }

  return true;
}

void IPlugAPPHost::UpdateINI()
{
  char buf[STRBUFSZ]; // temp buffer for writing integers to profile strings
  const char* ini = mINIPath.Get();

  sprintf(buf, "%u", mState.mAudioDriverType);
  WritePrivateProfileString("audio", "driver", buf, ini);

  WritePrivateProfileString("audio", "indev", mState.mAudioInDev.Get(), ini);
  WritePrivateProfileString("audio", "outdev", mState.mAudioOutDev.Get(), ini);

  WritePrivateProfileString("audio", "inmap", JoinChannelMap(mState.mInputMap).c_str(), ini);
  WritePrivateProfileString("audio", "outmap", JoinChannelMap(mState.mOutputMap).c_str(), ini);

  WDL_String str;
  str.SetFormatted(32, "%i", mState.mBufferSize);
  WritePrivateProfileString("audio", "buffer", str.Get(), ini);

  str.SetFormatted(32, "%i", mState.mAudioSR);
  WritePrivateProfileString("audio", "sr", str.Get(), ini);

  WritePrivateProfileString("midi", "indev", mState.mMidiInDev.Get(), ini);
  WritePrivateProfileString("midi", "outdev", mState.mMidiOutDev.Get(), ini);

  sprintf(buf, "%u", mState.mMidiInChan);
  WritePrivateProfileString("midi", "inchan", buf, ini);
  sprintf(buf, "%u", mState.mMidiOutChan);
  WritePrivateProfileString("midi", "outchan", buf, ini);
}

std::string IPlugAPPHost::GetAudioDeviceName(uint32_t deviceID) const
{
  auto str = mDAC->getDeviceInfo(deviceID).name;
  std::size_t pos = str.find(':');

  if (pos != std::string::npos)
    str = str.substr(pos + 1);

  // Core Audio names are "Manufacturer: Name". Without the space, the name matches the one read back
  // from the ini file, where leading spaces are lost
  const std::size_t first = str.find_first_not_of(' ');
  return first == std::string::npos ? str : str.substr(first);
}

std::optional<uint32_t> IPlugAPPHost::GetAudioDeviceID(const char* deviceNameToTest) const
{
#ifdef OS_LINUX
  if (!mDAC)
  {
    fprintf(stderr, "Cannot look up audio device '%s': audio driver is not initialized\n", deviceNameToTest);
    return std::nullopt;
  }
#endif
  auto deviceIDs = mDAC->getDeviceIds();

  for (auto deviceID : deviceIDs)
  {
    auto name = GetAudioDeviceName(deviceID);

    if (std::string_view(deviceNameToTest) == name)
    {
      return deviceID;
    }
  }
  
  return std::nullopt;
}

int IPlugAPPHost::GetMIDIPortNumber(ERoute direction, const char* nameToTest) const
{
  int start = 1;
  
  auto nameStrView = std::string_view(nameToTest);
  
  if (direction == ERoute::kInput)
  {
    if (nameStrView == OFF_TEXT) return 0;
    
  #ifdef OS_MAC
    start = 2;
    if (nameStrView == "virtual input") return 1;
  #endif
    
    for (int i = 0; i < mMidiIn->getPortCount(); i++)
    {
      if (nameStrView == mMidiIn->getPortName(i).c_str())
        return (i + start);
    }
  }
  else
  {
    if (nameStrView == OFF_TEXT) return 0;
  
  #ifdef OS_MAC
    start = 2;
    if (nameStrView == "virtual output") return 1;
  #endif
  
    for (int i = 0; i < mMidiOut->getPortCount(); i++)
    {
      if (nameStrView == mMidiOut->getPortName(i).c_str())
        return (i + start);
    }
  }
  
  return -1;
}

void IPlugAPPHost::ProbeAudioIO()
{
  mAudioInputDevIDs.clear();
  mAudioOutputDevIDs.clear();
  // Device IDs belong to one driver type, so forget the previous driver's defaults. Otherwise
  // after switching DirectSound <-> ASIO a stale ID could be opened on the new driver
  mDefaultInputDev = std::nullopt;
  mDefaultOutputDev = std::nullopt;

  if (!mDAC)
    return;

  DBGMSG("\nRtAudio Version %s", RtAudio::getVersion().c_str());

  RtAudio::DeviceInfo info;

  auto deviceIDs = mDAC->getDeviceIds();

  for (auto deviceID : deviceIDs)
  {
    info = mDAC->getDeviceInfo(deviceID);

    if (info.inputChannels > 0)
    {
      mAudioInputDevIDs.push_back(deviceID);
    }
    
    if (info.outputChannels > 0)
    {
      mAudioOutputDevIDs.push_back(deviceID);
    }
    
    if (info.isDefaultInput)
    {
      mDefaultInputDev = deviceID;
    }
    
    if (info.isDefaultOutput)
    {
      mDefaultOutputDev = deviceID;
    }
  }
}

void IPlugAPPHost::ProbeMidiIO()
{
  mMidiInputDevNames.clear();
  mMidiOutputDevNames.clear();

  if (!mMidiIn || !mMidiOut)
    return;
  else
  {
    int nInputPorts = mMidiIn->getPortCount();

    mMidiInputDevNames.push_back(OFF_TEXT);

#ifdef OS_MAC
    mMidiInputDevNames.push_back("virtual input");
#endif

    for (int i=0; i<nInputPorts; i++)
    {
      mMidiInputDevNames.push_back(mMidiIn->getPortName(i));
    }

    int nOutputPorts = mMidiOut->getPortCount();

    mMidiOutputDevNames.push_back(OFF_TEXT);

#ifdef OS_MAC
    mMidiOutputDevNames.push_back("virtual output");
#endif

    for (int i=0; i<nOutputPorts; i++)
    {
      mMidiOutputDevNames.push_back(mMidiOut->getPortName(i));
      //This means the virtual output port wont be added as an input
    }
  }
}

bool IPlugAPPHost::AudioSettingsInStateAreEqual(AppState& os, AppState& ns)
{
  if (os.mAudioDriverType != ns.mAudioDriverType) return false;
  if (std::string_view(os.mAudioInDev.Get()) != ns.mAudioInDev.Get()) return false;
  if (std::string_view(os.mAudioOutDev.Get()) != ns.mAudioOutDev.Get()) return false;
  if (os.mAudioSR != ns.mAudioSR) return false;
  if (os.mBufferSize != ns.mBufferSize) return false;
  if (os.mInputMap != ns.mInputMap) return false;
  if (os.mOutputMap != ns.mOutputMap) return false;

  return true;
}

bool IPlugAPPHost::MIDISettingsInStateAreEqual(AppState& os, AppState& ns)
{
  if (std::string_view(os.mMidiInDev.Get()) != ns.mMidiInDev.Get()) return false;
  if (std::string_view(os.mMidiOutDev.Get()) != ns.mMidiOutDev.Get()) return false;
  if (os.mMidiInChan != ns.mMidiInChan) return false;
  if (os.mMidiOutChan != ns.mMidiOutChan) return false;

  return true;
}

bool IPlugAPPHost::TryToChangeAudioDriverType()
{
  CloseAudio();

  if (mDAC)
  {
    mDAC = nullptr;
  }

  // Skip RtAudio initialization in no-I/O mode or screenshot mode
  if (mNoIO || IsScreenshotMode())
    return true;

#if defined OS_WIN
  if (mState.mAudioDriverType == kDeviceASIO)
    mDAC = std::make_unique<RtAudio>(RtAudio::WINDOWS_ASIO);
  else if (mState.mAudioDriverType == kDeviceDS)
    mDAC = std::make_unique<RtAudio>(RtAudio::WINDOWS_DS);
#elif defined OS_MAC
  if (mState.mAudioDriverType == kDeviceCoreAudio)
    mDAC = std::make_unique<RtAudio>(RtAudio::MACOSX_CORE);
  //else
  //mDAC = std::make_unique<RtAudio>(RtAudio::UNIX_JACK);
#elif defined OS_LINUX
  if (mState.mAudioDriverType == kDeviceJack)
    mDAC = std::make_unique<RtAudio>(RtAudio::UNIX_JACK);
  else
  {
    // Fall back to ALSA for an unrecognised driver in the settings file
    mState.mAudioDriverType = kDeviceAlsa;
    mDAC = std::make_unique<RtAudio>(RtAudio::LINUX_ALSA);
  }
#endif

  if (mDAC)
  {
    mDAC->setErrorCallback(ErrorCallback);
    return true;
  }

  return false;
}

bool IPlugAPPHost::TryToChangeAudio(bool interactive)
{
  // Skip audio initialization in no-I/O mode or screenshot mode
  if (mNoIO || IsScreenshotMode())
    return true;

  mWantAudio = true;

  if (!mDAC)
  {
#ifdef OS_LINUX
    fprintf(stderr, "Cannot initialize audio: audio driver is not initialized\n");
#endif
    return false;
  }

  const char* inputName = GetPreferredInputDevName();
  auto inputID = GetAudioDeviceID(inputName);
  auto outputID = GetAudioDeviceID(mState.mAudioOutDev.Get());

  // A device that isn't connected stays the preferred one in mState, and the default is used until
  // it's connected again (see CheckDevices)
  if (!inputID && mDefaultInputDev)
  {
    DBGMSG("Audio input device %s not found, using the default\n", inputName);
    inputID = mDefaultInputDev;
  }

  if (!outputID && mDefaultOutputDev)
  {
    DBGMSG("Audio output device %s not found, using the default\n", mState.mAudioOutDev.Get());
    outputID = mDefaultOutputDev;
  }

  if (!inputID || !outputID)
  {
    if (interactive)
      MessageBox(gHWND, "Please check the audio settings", "Error", MB_OK);

    return false;
  }

  return InitAudio(inputID.value(), outputID.value(), mState.mAudioSR, mState.mBufferSize);
}

bool IPlugAPPHost::SelectMIDIDevice(ERoute direction, const char* pPortName)
{
  const bool isInput = direction == ERoute::kInput;
  std::string& openName = isInput ? mOpenMidiInDev : mOpenMidiOutDev;
  RtMidi* pPort = isInput ? static_cast<RtMidi*>(mMidiIn.get()) : static_cast<RtMidi*>(mMidiOut.get());

  if (!pPort)
    return false;

  if (isInput && !openName.empty())
    mSendAllNotesOff = true; // notes from the previous device would otherwise hang

  pPort->closePort();
  openName.clear();

  // -1 if the port isn't connected. It stays selected in mState, and is opened when it is (see CheckDevices)
  const int port = GetMIDIPortNumber(direction, pPortName);

  if (port <= 0)
    return port == 0;

#ifdef OS_MAC
  // port 1 is the virtual port, real ports start at 2
  if (port == 1)
  {
    std::string virtualName = isInput ? "To " : "From ";
    virtualName += BUNDLE_NAME;
    pPort->openVirtualPort(virtualName);
  }
  else
    pPort->openPort(port - 2);
#else
  pPort->openPort(port - 1);
#endif

  openName = pPortName;
  return true;
}

void IPlugAPPHost::CloseAudio()
{
  if (mDAC && mDAC->isStreamOpen())
  {
    if (mDAC->isStreamRunning())
    {
      mAudioEnding = true;

      // Don't wait forever: the driver may have stopped calling back (e.g. after an ASIO
      // reset request), in which case mAudioDone never gets set and the app hangs
      for (int waited = 0; !mAudioDone && waited < kCloseAudioTimeoutMs; waited += 10)
        Sleep(10);

      mDAC->abortStream();
    }
    
    mDAC->closeStream();
  }
}

bool IPlugAPPHost::InitAudio(uint32_t inID, uint32_t outID, uint32_t sr, uint32_t iovs)
{
  CloseAudio();

  // The state the stream is started with. Its devices can differ from mState's if those aren't connected
  AppState newState = mState;
  newState.mAudioInDev.Set(GetAudioDeviceName(inID).c_str());
  newState.mAudioOutDev.Set(GetAudioDeviceName(outID).c_str());
  const bool preferredDevices = std::string_view(newState.mAudioInDev.Get()) == GetPreferredInputDevName() &&
                                std::string_view(newState.mAudioOutDev.Get()) == mState.mAudioOutDev.Get();

  // Device channels are opened from the first, up to the highest one the plug-in could use, so routing
  // changes within that range apply immediately. Never more than the device has (e.g. the mono MacBook
  // microphone), otherwise opening the stream fails
  const int nPlugInputs = GetPlug()->MaxNChannels(ERoute::kInput);
  const int nDeviceInputs = static_cast<int>(mDAC->getDeviceInfo(inID).inputChannels);
  const int nPlugOutputs = GetPlug()->MaxNChannels(ERoute::kOutput);
  const int nDeviceOutputs = static_cast<int>(mDAC->getDeviceInfo(outID).outputChannels);

  // With another device, the stored routing may not fit
  if (!preferredDevices)
  {
    newState.mInputMap.clear();
    newState.mOutputMap.clear();
  }
  ValidateChannelMap(ERoute::kInput, newState.mInputMap, nDeviceInputs);
  ValidateChannelMap(ERoute::kOutput, newState.mOutputMap, nDeviceOutputs);

  auto channelsToOpen = [](const std::vector<int>& map, int nPlugChans, int nDeviceChans) {
    const int highestRouted = map.empty() ? 0 : *std::max_element(map.begin(), map.end());
    return nPlugChans > 0 ? std::min(nDeviceChans, std::max(nPlugChans, highestRouted)) : 0;
  };

  RtAudio::StreamParameters iParams, oParams;
  iParams.deviceId = inID;
  iParams.nChannels = channelsToOpen(newState.mInputMap, nPlugInputs, nDeviceInputs);
  iParams.firstChannel = 0;

  oParams.deviceId = outID;
  oParams.nChannels = std::max(1, channelsToOpen(newState.mOutputMap, nPlugOutputs, nDeviceOutputs));
  oParams.firstChannel = 0;

  // The sample rate may not be supported after switching driver or device (e.g. DirectSound
  // -> ASIO), in which case use the output device's preferred rate rather than failing to open
  {
    const RtAudio::DeviceInfo outInfo = mDAC->getDeviceInfo(outID);
    const auto& rates = outInfo.sampleRates;

    if (!rates.empty() && std::find(rates.begin(), rates.end(), sr) == rates.end())
    {
      const uint32_t newSR = outInfo.preferredSampleRate ? outInfo.preferredSampleRate : rates.front();
      DBGMSG("sample rate %i not supported by %s, using %i\n", sr, outInfo.name.c_str(), newSR);
      sr = newSR;
      newState.mAudioSR = newSR;
    }
  }

  mBufferSize = iovs; // mBufferSize may get changed by stream

  DBGMSG("trying to start audio stream @ %i sr, buffer size %i\nindev = %s\noutdev = %s\ninputs = %i\noutputs = %i\n",
    sr, mBufferSize, newState.mAudioInDev.Get(), newState.mAudioOutDev.Get(), iParams.nChannels, oParams.nChannels);

  RtAudio::StreamOptions options;
  options.flags = RTAUDIO_NONINTERLEAVED;
  // options.streamName = BUNDLE_NAME; // JACK stream name, not used on other streams

  mBufIndex = 0;
  mSamplesElapsed = 0;
  mSampleRate = static_cast<double>(sr);
  mVecWait = 0;
  mAudioEnding = false;
  mAudioDone = false;
  
  mIPlug->SetBlockSize(APP_SIGNAL_VECTOR_SIZE);
  mIPlug->SetSampleRate(mSampleRate);
  mIPlug->OnReset();

  auto status = mDAC->openStream(&oParams, iParams.nChannels > 0 ? &iParams : nullptr, RTAUDIO_FLOAT64, sr, &mBufferSize, &AudioCallback, this, &options);

  if (status != RtAudioErrorType::RTAUDIO_NO_ERROR)
  {
    DBGMSG("%s", mDAC->getErrorText().c_str());
    return false;
  }

  sNStreamInputChans = iParams.nChannels;
  sNStreamOutputChans = oParams.nChannels;

  // mBufferSize is what the driver actually gave us, which may not be what was asked for
  sUseFifo = (mBufferSize % APP_SIGNAL_VECTOR_SIZE) != 0;
  sInFifo.Resize(std::max(nPlugInputs, 1) * APP_SIGNAL_VECTOR_SIZE);
  memset(sInFifo.Get(), 0, sInFifo.GetSize() * sizeof(double));
  sOutFifo.Resize(std::max(nPlugOutputs, 1) * APP_SIGNAL_VECTOR_SIZE);
  memset(sOutFifo.Get(), 0, sOutFifo.GetSize() * sizeof(double));
  sInRoutes.Resize(std::max(nPlugInputs, 1));
  sOutRoutes.Resize(std::max(nPlugOutputs, 1));
  sInPeaks.Resize(std::max(nPlugInputs, 1));
  sOutPeaks.Resize(std::max(nPlugOutputs, 1));
  DBGMSG("stream opened with buffer size %i%s\n", mBufferSize, sUseFifo ? " (not a multiple of the signal vector size, using FIFO)" : "");

  // One pointer per plug-in channel, into the vector buffers. Reset the lists so they don't grow each
  // time audio is reinitialised. Input pointers are set to null in the callback for inputs that aren't
  // routed, to disconnect them
  mInputBufPtrs.Empty();
  mOutputBufPtrs.Empty();

  for (int i = 0; i < nPlugInputs; i++)
    mInputBufPtrs.Add(sInFifo.Get() + i * APP_SIGNAL_VECTOR_SIZE);

  for (int i = 0; i < nPlugOutputs; i++)
    mOutputBufPtrs.Add(sOutFifo.Get() + i * APP_SIGNAL_VECTOR_SIZE);

  SetLiveChannelMap(ERoute::kInput, newState.mInputMap);
  SetLiveChannelMap(ERoute::kOutput, newState.mOutputMap);

  if (mDAC->startStream() != RTAUDIO_NO_ERROR)
  {
    DBGMSG("Error starting stream: %s\n", mDAC->getErrorText().c_str());
    return false;
  }

  mActiveState = newState;

  // Keep the validated routing, unless it was made for a fallback device
  if (preferredDevices)
  {
    mState.mInputMap = newState.mInputMap;
    mState.mOutputMap = newState.mOutputMap;
  }

  return true;
}

bool IPlugAPPHost::InitMidi()
{
  // Skip MIDI initialization in no-I/O mode or screenshot mode
  if (mNoIO || IsScreenshotMode())
    return true;

  try
  {
    mMidiIn = std::make_unique<RtMidiIn>();
  }
  catch (RtMidiError &error)
  {
    mMidiIn = nullptr;
    error.printMessage();
    return false;
  }

  try
  {
    mMidiOut = std::make_unique<RtMidiOut>();
  }
  catch (RtMidiError &error)
  {
    mMidiOut = nullptr;
    error.printMessage();
    return false;
  }

  mMidiIn->setCallback(&MIDICallback, this);
  mMidiIn->ignoreTypes(false, true, false );

  return true;
}

void ApplyFades(double *pBuffer, int nChans, int nFrames, bool down)
{
  for (int i = 0; i < nChans; i++)
  {
    double *pIO = pBuffer + (i * nFrames);
    
    if (down)
    {
      for (int j = 0; j < nFrames; j++)
        pIO[j] *= ((double) (nFrames - (j + 1)) / (double) nFrames);
    }
    else
    {
      for (int j = 0; j < nFrames; j++)
        pIO[j] *= ((double) j / (double) nFrames);
    }
  }
}

// static
int IPlugAPPHost::AudioCallback(void* pOutputBuffer, void* pInputBuffer, uint32_t nFrames, double streamTime, RtAudioStreamStatus status, void* pUserData)
{
  IPlugAPPHost* _this = (IPlugAPPHost*) pUserData;

  const int nins = _this->GetPlug()->MaxNChannels(ERoute::kInput);
  const int nouts = _this->GetPlug()->MaxNChannels(ERoute::kOutput);
  double* pInputBufferD = static_cast<double*>(pInputBuffer);
  double* pOutputBufferD = static_cast<double*>(pOutputBuffer);
  const int nStreamIns = pInputBufferD ? sNStreamInputChans : 0;
  const int nStreamOuts = sNStreamOutputChans;
  constexpr int vs = APP_SIGNAL_VECTOR_SIZE;

  bool startWait = _this->mVecWait >= APP_N_VECTOR_WAIT; // wait APP_N_VECTOR_WAIT * iovs before processing audio, to avoid clicks
  bool doFade = _this->mVecWait == APP_N_VECTOR_WAIT || _this->mAudioEnding;

  // Plug-in outputs are mixed into the device outputs, so device channels nothing is routed to are silent
  memset(pOutputBufferD, 0, nFrames * nStreamOuts * sizeof(double));

  if (startWait && !_this->mAudioDone)
  {
    if (doFade)
      ApplyFades(pInputBufferD, nStreamIns, nFrames, _this->mAudioEnding);

    // Take the routing once per callback, so that it can't change part way through
    int* pInRoutes = sInRoutes.Get();
    int* pOutRoutes = sOutRoutes.Get();
    float* pInPeaks = sInPeaks.Get();
    float* pOutPeaks = sOutPeaks.Get();

    for (int c = 0; c < nins; c++)
    {
      const int route = _this->GetLiveRoute(ERoute::kInput, c);
      pInRoutes[c] = route < nStreamIns ? route : -1;
      // A null input pointer disconnects the plug-in's input, see IPlugAPP::AppProcess
      _this->mInputBufPtrs.Set(c, pInRoutes[c] >= 0 ? sInFifo.Get() + c * vs : nullptr);
      pInPeaks[c] = 0.f;
    }

    for (int c = 0; c < nouts; c++)
    {
      const int route = _this->GetLiveRoute(ERoute::kOutput, c);
      pOutRoutes[c] = route < nStreamOuts ? route : -1;
      pOutPeaks[c] = 0.f;
    }

    double* pInVec = sInFifo.Get();
    double* pOutVec = sOutFifo.Get();

    auto peakOf = [](const double* pBuf, int n, float peak) {
      for (int i = 0; i < n; i++)
        peak = std::max(peak, static_cast<float>(std::fabs(pBuf[i])));
      return peak;
    };

    auto processVector = [&]() {
      for (int c = 0; c < nins; c++)
        pInPeaks[c] = peakOf(pInVec + c * vs, vs, pInPeaks[c]);

      _this->mIPlug->AppProcess(_this->mInputBufPtrs.GetList(), _this->mOutputBufPtrs.GetList(), vs);
      _this->mSamplesElapsed += vs;

      for (int c = 0; c < nouts; c++)
        pOutPeaks[c] = peakOf(pOutVec + c * vs, vs, pOutPeaks[c]);
    };

    // see sUseFifo
    if (!sUseFifo && (nFrames % vs) == 0 && _this->mBufIndex == 0)
    {
      for (uint32_t offset = 0; offset < nFrames; offset += vs)
      {
        for (int c = 0; c < nins; c++)
        {
          double* pDst = pInVec + c * vs;

          if (pInRoutes[c] >= 0)
            memcpy(pDst, pInputBufferD + pInRoutes[c] * nFrames + offset, vs * sizeof(double));
          else
            memset(pDst, 0, vs * sizeof(double));
        }

        processVector();

        for (int c = 0; c < nouts; c++)
        {
          if (pOutRoutes[c] < 0)
            continue;

          double* pDst = pOutputBufferD + pOutRoutes[c] * nFrames + offset;
          const double* pSrc = pOutVec + c * vs;

          for (int i = 0; i < vs; i++)
            pDst[i] += pSrc[i] * APP_MULT;
        }
      }
    }
    else
    {
      for (uint32_t i = 0; i < nFrames; i++)
      {
        const uint32_t idx = _this->mBufIndex;

        for (int c = 0; c < nins; c++)
          pInVec[c * vs + idx] = pInRoutes[c] >= 0 ? pInputBufferD[pInRoutes[c] * nFrames + i] : 0.;

        for (int c = 0; c < nouts; c++)
        {
          if (pOutRoutes[c] >= 0)
            pOutputBufferD[pOutRoutes[c] * nFrames + i] += pOutVec[c * vs + idx] * APP_MULT;
        }

        if (++_this->mBufIndex == vs)
        {
          processVector();
          _this->mBufIndex = 0;
        }
      }
    }

    // Publish the peaks for the meters, which reset them when they read them
    for (int c = 0; c < nins; c++)
    {
      if (pInPeaks[c] > _this->mInputPeaks[c].load(std::memory_order_relaxed))
        _this->mInputPeaks[c].store(pInPeaks[c], std::memory_order_relaxed);
    }

    for (int c = 0; c < nouts; c++)
    {
      if (pOutPeaks[c] > _this->mOutputPeaks[c].load(std::memory_order_relaxed))
        _this->mOutputPeaks[c].store(pOutPeaks[c], std::memory_order_relaxed);
    }

    if (doFade)
      ApplyFades(pOutputBufferD, nStreamOuts, nFrames, _this->mAudioEnding);

    if (_this->mAudioEnding)
      _this->mAudioDone = true;
  }

  _this->mVecWait = std::min(_this->mVecWait + 1, uint32_t(APP_N_VECTOR_WAIT + 1));

  return 0;
}

// static
void IPlugAPPHost::MIDICallback(double deltatime, std::vector<uint8_t>* pMsg, void* pUserData)
{
  IPlugAPPHost* _this = (IPlugAPPHost*) pUserData;
  
  if (pMsg->size() == 0 || _this->mExiting)
    return;
  
  if (pMsg->size() > 3)
  {
    if (pMsg->size() > MAX_SYSEX_SIZE)
    {
      DBGMSG("SysEx message exceeds MAX_SYSEX_SIZE\n");
      return;
    }
    
    SysExData data { 0, static_cast<int>(pMsg->size()), pMsg->data() };
    
    _this->mIPlug->mSysExMsgsFromCallback.Push(data);
    return;
  }
  else if (pMsg->size())
  {
    IMidiMsg msg;
    msg.mStatus = pMsg->at(0);
    pMsg->size() > 1 ? msg.mData1 = pMsg->at(1) : msg.mData1 = 0;
    pMsg->size() > 2 ? msg.mData2 = pMsg->at(2) : msg.mData2 = 0;

    _this->mIPlug->mMidiMsgsFromCallback.Push(msg);
  }
}

// static
void IPlugAPPHost::ErrorCallback(RtAudioErrorType type, const std::string &errorText)
{
  std::cerr << "\nerrorCallback: " << errorText << "\n\n";

  // Called on a driver thread. CheckDevices restarts audio, with another device if necessary
  if (type == RTAUDIO_DEVICE_DISCONNECT && sInstance)
    sInstance->mAudioDeviceLost = true;
}


std::vector<int> IPlugAPPHost::DefaultChannelMap(ERoute direction, int nPlugChans, int nDeviceChans) const
{
  std::vector<int> map(std::max(nPlugChans, 0), 0);

  // Instruments don't use their inputs unless the user routes them
  if (direction == ERoute::kInput && mIPlug->IsInstrument())
    return map;

  for (int i = 0; i < nPlugChans; i++)
  {
    if (i < nDeviceChans)
      map[i] = i + 1;
    else if (direction == ERoute::kInput && nDeviceChans == 1)
      map[i] = 1; // a mono input feeds every plug-in input
  }

  return map;
}

void IPlugAPPHost::ValidateChannelMap(ERoute direction, std::vector<int>& map, int nDeviceChans) const
{
  const int nPlugChans = mIPlug->MaxNChannels(direction);
  const bool valid = static_cast<int>(map.size()) == nPlugChans &&
                     std::all_of(map.begin(), map.end(), [&](int chan) { return chan >= 0 && chan <= nDeviceChans; });

  if (!valid)
    map = DefaultChannelMap(direction, nPlugChans, nDeviceChans);
}

void IPlugAPPHost::SetLiveChannelMap(ERoute direction, const std::vector<int>& map)
{
  auto& routes = direction == ERoute::kInput ? mInputRoutes : mOutputRoutes;

  for (size_t i = 0; i < routes.size(); i++)
    routes[i].store(i < map.size() ? map[i] - 1 : -1, std::memory_order_relaxed);

  // Keep the active state in step, so that the dialog doesn't restart audio for a change already heard
  if (direction == ERoute::kInput)
    mActiveState.mInputMap = map;
  else
    mActiveState.mOutputMap = map;
}

int IPlugAPPHost::GetNStreamChannels(ERoute direction) const
{
  return direction == ERoute::kInput ? sNStreamInputChans : sNStreamOutputChans;
}

bool IPlugAPPHost::StateDevicesAreActive() const
{
  return mDAC && mDAC->isStreamRunning() &&
         mState.mAudioDriverType == mActiveState.mAudioDriverType &&
         std::string_view(GetPreferredInputDevName()) == mActiveState.mAudioInDev.Get() &&
         std::string_view(mState.mAudioOutDev.Get()) == mActiveState.mAudioOutDev.Get();
}

// A string that changes when MIDI ports are added or removed. Cheap enough to call every second
static std::string GetMidiDeviceSignature(RtMidiIn* pMidiIn, RtMidiOut* pMidiOut)
{
  std::string sig;
#ifdef OS_MAC
  // Ask Core MIDI directly: RtMidi's port queries run the main run loop, which mustn't happen in a timer
  auto addEndpoint = [&sig](MIDIEndpointRef endpoint) {
    SInt32 uid = 0;
    MIDIObjectGetIntegerProperty(endpoint, kMIDIPropertyUniqueID, &uid);
    sig += std::to_string(uid) + ",";
  };

  for (ItemCount i = 0; i < MIDIGetNumberOfSources(); i++)
    addEndpoint(MIDIGetSource(i));

  sig += "|";

  for (ItemCount i = 0; i < MIDIGetNumberOfDestinations(); i++)
    addEndpoint(MIDIGetDestination(i));
#else
  if (pMidiIn)
  {
    for (unsigned int i = 0; i < pMidiIn->getPortCount(); i++)
      sig += pMidiIn->getPortName(i) + "\n";
  }

  sig += "|";

  if (pMidiOut)
  {
    for (unsigned int i = 0; i < pMidiOut->getPortCount(); i++)
      sig += pMidiOut->getPortName(i) + "\n";
  }
#endif
  return sig;
}

#ifdef OS_LINUX
// A string that changes when ALSA sound cards are added or removed
static std::string GetAlsaCardSignature()
{
  std::string sig;
  int card = -1;

  while (snd_card_next(&card) == 0 && card >= 0)
  {
    char* pName = nullptr;
    sig += std::to_string(card) + ":";

    if (snd_card_get_name(card, &pName) == 0 && pName)
    {
      sig += pName;
      free(pName);
    }

    sig += "\n";
  }

  return sig;
}
#endif

void IPlugAPPHost::CheckDevices()
{
  if (mNoIO || IsScreenshotMode() || mExiting)
    return;

  // Changes the OS doesn't tell us about are found by polling
#ifdef OS_LINUX
  if (mState.mAudioDriverType == kDeviceAlsa)
  {
    std::string sig = GetAlsaCardSignature();

    // No cards is a valid signature, so a card connected after the last one was disconnected is noticed
    if (sig != mAudioDeviceSignature)
    {
      if (mAudioDeviceSignature)
        mAudioDevicesChanged = true;

      mAudioDeviceSignature = std::move(sig);
    }
  }
#endif

  {
    std::string sig = GetMidiDeviceSignature(mMidiIn.get(), mMidiOut.get());

    if (sig != mMidiDeviceSignature)
    {
      if (!mMidiDeviceSignature.empty())
        mMidiDevicesChanged = true;

      mMidiDeviceSignature = std::move(sig);
    }
  }

  const uint32_t now = GetTickCount();
  const bool deviceLost = mAudioDeviceLost.exchange(false);

  if (mAudioDevicesChanged.exchange(false) || mMidiDevicesChanged.exchange(false) || deviceLost)
  {
    mDeviceRescanPending = true;
    mDeviceRescanTime = now + kDeviceSettleTimeMs;
  }

  if (!mDeviceRescanPending || static_cast<int32_t>(now - mDeviceRescanTime) < 0)
    return;

  mDeviceRescanPending = false;
  DBGMSG("Audio/MIDI devices changed, rescanning\n");

  // Audio
  if (mDAC)
  {
    ProbeAudioIO();

    bool restart = false;

    // While the user is switching driver in the preferences, leave the stream alone
    const bool switchingDriver = mPrefsDlg && mState.mAudioDriverType != mActiveState.mAudioDriverType;

    if (mWantAudio && !switchingDriver)
    {
      if (!mDAC->isStreamRunning())
      {
        restart = true; // the device was disconnected, or none was available before
      }
      else
      {
        auto isConnected = [this](const WDL_String& name) { return GetAudioDeviceID(name.Get()).has_value(); };
        const bool usesInput = GetPlug()->MaxNChannels(ERoute::kInput) > 0;

        // The driver didn't report the device being disconnected
        if ((usesInput && !isConnected(mActiveState.mAudioInDev)) || !isConnected(mActiveState.mAudioOutDev))
          restart = true;

        // A preferred device that wasn't connected is back (not while the user is changing them)
        auto isBack = [&](const WDL_String& preferred, const WDL_String& active) {
          return std::string_view(preferred.Get()) != active.Get() && isConnected(preferred);
        };

        if (!mPrefsDlg && (isBack(WDL_String(GetPreferredInputDevName()), mActiveState.mAudioInDev) || isBack(mState.mAudioOutDev, mActiveState.mAudioOutDev)))
          restart = true;
      }
    }

    if (restart)
    {
      DBGMSG("Restarting audio\n");
      CloseAudio();
      TryToChangeAudio(false);
    }

    if (mPrefsDlg)
      PopulateDriverSpecificControls(mPrefsDlg, true);
  }

  // MIDI
  if (mMidiIn && mMidiOut)
  {
    ProbeMidiIO();

    auto update = [this](ERoute direction, const WDL_String& preferred, std::string& openName) {
      const auto& names = direction == ERoute::kInput ? mMidiInputDevNames : mMidiOutputDevNames;
      const bool openIsConnected = std::find(names.begin(), names.end(), openName) != names.end();
      const bool preferredIsConnected = std::find(names.begin(), names.end(), std::string(preferred.Get())) != names.end();

      // (Re)open the preferred port if it was connected, or close the open one if it was disconnected
      const bool preferredIsOff = std::string_view(preferred.Get()) == OFF_TEXT;

      if ((preferredIsConnected && !preferredIsOff && openName != preferred.Get()) || (!openName.empty() && !openIsConnected))
      {
        DBGMSG("MIDI %s: %s\n", direction == ERoute::kInput ? "input" : "output", preferredIsConnected ? preferred.Get() : "disconnected");
        SelectMIDIDevice(direction, preferred.Get());
      }
    };

    update(ERoute::kInput, mState.mMidiInDev, mOpenMidiInDev);
    update(ERoute::kOutput, mState.mMidiOutDev, mOpenMidiOutDev);

    if (mPrefsDlg)
      PopulateMidiDialogs(mPrefsDlg);
  }
}
