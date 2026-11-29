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
#endif

#include "IPlugLogger.h"
#include "IPlugPaths.h" // IsSafeAbsoluteDir

using namespace iplug;

#ifndef MAX_PATH_LEN
#define MAX_PATH_LEN 2048
#endif

#define STRBUFSZ 512

std::unique_ptr<IPlugAPPHost> IPlugAPPHost::sInstance;
UINT gSCROLLMSG;

// State for adapting the device's channel counts to the plug-in's. There is only ever one IPlugAPPHost
static int sNStreamInputChans = 0;     // input channels actually opened on the device
static int sNStreamOutputChans = 0;    // output channels actually opened on the device
static WDL_TypedBuf<double> sSilence;  // fed to plug-in inputs when the device has no inputs
static WDL_TypedBuf<double> sDiscard;  // written by plug-in outputs the device doesn't have

// When the stream's buffer size isn't a multiple of APP_SIGNAL_VECTOR_SIZE (ASIO drivers often
// impose sizes such as 48 or 144, and the dialog offers 32, 96 and 192) the plug-in can't process
// in place: a vector starting near the end of the device buffer would run past it, corrupting the
// heap. In that case audio goes through these one-vector FIFOs instead (one vector of latency)
static bool sUseFifo = false;
static WDL_TypedBuf<double> sInFifo;   // nPlugInputs * APP_SIGNAL_VECTOR_SIZE
static WDL_TypedBuf<double> sOutFifo;  // nPlugOutputs * APP_SIGNAL_VECTOR_SIZE

// The longest CloseAudio waits for the callback to fade out before stopping the stream anyway
static const int kCloseAudioTimeoutMs = 1000;

// First device channel (0-based) for a block of nChans channels, from the 1-based dialog selection
static unsigned int FirstChannel(uint32_t selectedChan, int nChans, int nDeviceChans)
{
  const int maxFirst = std::max(0, nDeviceChans - nChans);
  return static_cast<unsigned int>(std::clamp(static_cast<int>(selectedChan) - 1, 0, maxFirst));
}

IPlugAPPHost::IPlugAPPHost()
: mIPlug(MakePlug(InstanceInfo{this}))
{
}

IPlugAPPHost::~IPlugAPPHost()
{
  mExiting = true;
  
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
  return mIPlug->OpenWindow(pX11Parent) != nullptr;
#else
  return mIPlug->OpenWindow(pParent) != nullptr;
#endif
}

void IPlugAPPHost::CloseWindow()
{
  mIPlug->CloseWindow();
}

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

      //audio
      mState.mAudioInChanL = GetPrivateProfileInt("audio", "in1", 1, mINIPath.Get()); // 1 is first audio input
      mState.mAudioInChanR = GetPrivateProfileInt("audio", "in2", 2, mINIPath.Get());
      mState.mAudioOutChanL = GetPrivateProfileInt("audio", "out1", 1, mINIPath.Get()); // 1 is first audio output
      mState.mAudioOutChanR = GetPrivateProfileInt("audio", "out2", 2, mINIPath.Get());
      //mState.mAudioInIsMono = GetPrivateProfileInt("audio", "monoinput", 0, mINIPath.Get());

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

  sprintf(buf, "%u", mState.mAudioInChanL);
  WritePrivateProfileString("audio", "in1", buf, ini);
  sprintf(buf, "%u", mState.mAudioInChanR);
  WritePrivateProfileString("audio", "in2", buf, ini);
  sprintf(buf, "%u", mState.mAudioOutChanL);
  WritePrivateProfileString("audio", "out1", buf, ini);
  sprintf(buf, "%u", mState.mAudioOutChanR);
  WritePrivateProfileString("audio", "out2", buf, ini);
  //sprintf(buf, "%u", mState.mAudioInIsMono);
  //WritePrivateProfileString("audio", "monoinput", buf, ini);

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

#ifdef OS_WIN
// Convert string from system codepage (e.g. Shift-JIS on Japanese Windows) to UTF-8.
// RtAudio returns device names in the system codepage via DirectSoundEnumerateA / ASIO registry.
// WDL's combo box hook (CB_GETLBTEXT) always converts to UTF-8, causing an encoding mismatch.
// By converting at the source, all device name handling becomes consistently UTF-8.
static std::string ConvertACP2UTF8(const std::string& str)
{
  if (str.empty()) return str;

  // Step 1: system codepage -> UTF-16
  int wlen = MultiByteToWideChar(CP_ACP, 0, str.c_str(), -1, NULL, 0);
  if (wlen <= 0) return str;
  std::wstring wstr(wlen, 0);
  MultiByteToWideChar(CP_ACP, 0, str.c_str(), -1, &wstr[0], wlen);

  // Step 2: UTF-16 -> UTF-8
  int ulen = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, NULL, 0, NULL, NULL);
  if (ulen <= 0) return str;
  std::string utf8(ulen - 1, 0); // -1 to exclude null terminator
  WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &utf8[0], ulen, NULL, NULL);

  return utf8;
}
#endif

std::string IPlugAPPHost::GetAudioDeviceName(uint32_t deviceID) const
{
  auto str = mDAC->getDeviceInfo(deviceID).name;
  std::size_t pos = str.find(':');

  if (pos != std::string::npos)
  {
    str = str.substr(pos + 1);
  }

#ifdef OS_WIN
  str = ConvertACP2UTF8(str);
#endif

  return str;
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
  if (os.mAudioInChanL != ns.mAudioInChanL) return false;
  if (os.mAudioInChanR != ns.mAudioInChanR) return false;
  if (os.mAudioOutChanL != ns.mAudioOutChanL) return false;
  if (os.mAudioOutChanR != ns.mAudioOutChanR) return false;
//  if (os.mAudioInIsMono != ns.mAudioInIsMono) return false;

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

bool IPlugAPPHost::TryToChangeAudio()
{
  // Skip audio initialization in no-I/O mode or screenshot mode
  if (mNoIO || IsScreenshotMode())
    return true;

  if (!mDAC)
  {
#ifdef OS_LINUX
    fprintf(stderr, "Cannot initialize audio: audio driver is not initialized\n");
#endif
    return false;
  }

#if defined OS_WIN
  // ASIO has one device, use the output for the input ID
  auto inputID = GetAudioDeviceID(mState.mAudioDriverType == kDeviceASIO ? mState.mAudioOutDev.Get() : mState.mAudioInDev.Get());
#elif defined OS_MAC
  auto inputID = GetAudioDeviceID(mState.mAudioInDev.Get());
#elif defined OS_LINUX
  auto inputID = GetAudioDeviceID(mState.mAudioInDev.Get());
#endif
  auto outputID = GetAudioDeviceID(mState.mAudioOutDev.Get());

  bool failedToFindDevice = false;
  bool resetToDefault = false;

  if (!inputID)
  {
    if (mDefaultInputDev)
    {
      resetToDefault = true;
      inputID = mDefaultInputDev;

      if (mAudioInputDevIDs.size())
        mState.mAudioInDev.Set(GetAudioDeviceName(inputID.value()).c_str());
    }
    else
      failedToFindDevice = true;
  }

  if (!outputID)
  {
    if (mDefaultOutputDev)
    {
      resetToDefault = true;
      outputID = mDefaultOutputDev;

      if (mAudioOutputDevIDs.size())
        mState.mAudioOutDev.Set(GetAudioDeviceName(outputID.value()).c_str());
    }
    else
      failedToFindDevice = true;
  }

  if (resetToDefault)
  {
    DBGMSG("Couldn't find previous audio device, reseting to default\n");
    UpdateINI();
  }

  if (failedToFindDevice)
    MessageBox(gHWND, "Please check the audio settings", "Error", MB_OK);

  if (inputID && outputID)
  {
    return InitAudio(inputID.value(), outputID.value(), mState.mAudioSR, mState.mBufferSize);
  }

  return false;
}

bool IPlugAPPHost::SelectMIDIDevice(ERoute direction, const char* pPortName)
{
  int port = GetMIDIPortNumber(direction, pPortName);

  if (direction == ERoute::kInput)
  {
    if (port == -1)
    {
      mState.mMidiInDev.Set(OFF_TEXT);
      UpdateINI();
      port = 0;
    }

    //TODO: send all notes off?
    if (mMidiIn)
    {
      mMidiIn->closePort();

      if (port == 0)
      {
        return true;
      }
  #if defined OS_WIN
      else
      {
        mMidiIn->openPort(port-1);
        return true;
      }
  #elif defined OS_MAC
      else if (port == 1)
      {
        std::string virtualMidiInputName = "To ";
        virtualMidiInputName += BUNDLE_NAME;
        mMidiIn->openVirtualPort(virtualMidiInputName);
        return true;
      }
      else
      {
        mMidiIn->openPort(port-2);
        return true;
      }
  #elif defined OS_LINUX
      else
      {
        mMidiIn->openPort(port-1);
        return true;
      }
  #endif
    }
  }
  else
  {
    if (port == -1)
    {
      mState.mMidiOutDev.Set(OFF_TEXT);
      UpdateINI();
      port = 0;
    }
    
    if (mMidiOut)
    {
      //TODO: send all notes off?
      mMidiOut->closePort();
      
      if (port == 0)
        return true;
#if defined OS_WIN
      else
      {
        mMidiOut->openPort(port-1);
        return true;
      }
#elif defined OS_MAC
      else if (port == 1)
      {
        std::string virtualMidiOutputName = "From ";
        virtualMidiOutputName += BUNDLE_NAME;
        mMidiOut->openVirtualPort(virtualMidiOutputName);
        return true;
      }
      else
      {
        mMidiOut->openPort(port-2);
        return true;
      }
#elif defined OS_LINUX
      else
      {
        mMidiOut->openPort(port-1);
        return true;
      }
#endif
    }
  }
  
  return false;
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

  RtAudio::StreamParameters iParams, oParams;
  iParams.deviceId = inID;
  // Don't ask for more input channels than the device has (e.g. the mono MacBook microphone),
  // otherwise opening the stream fails
  const int nPlugInputs = GetPlug()->MaxNChannels(ERoute::kInput);
  const int nDeviceInputs = static_cast<int>(mDAC->getDeviceInfo(inID).inputChannels);
  iParams.nChannels = std::min(nPlugInputs, nDeviceInputs);
  iParams.firstChannel = FirstChannel(mState.mAudioInChanL, iParams.nChannels, nDeviceInputs);

  // Likewise for outputs
  oParams.deviceId = outID;
  const int nPlugOutputs = GetPlug()->MaxNChannels(ERoute::kOutput);
  const int nDeviceOutputs = static_cast<int>(mDAC->getDeviceInfo(outID).outputChannels);
  oParams.nChannels = std::min(nPlugOutputs, nDeviceOutputs);
  oParams.firstChannel = FirstChannel(mState.mAudioOutChanL, oParams.nChannels, nDeviceOutputs);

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
      mState.mAudioSR = newSR;
    }
  }

  mBufferSize = iovs; // mBufferSize may get changed by stream

  DBGMSG("trying to start audio stream @ %i sr, buffer size %i\nindev = %s\noutdev = %s\ninputs = %i (from %i)\noutputs = %i (from %i)\n",
    sr, mBufferSize, GetAudioDeviceName(inID).c_str(), GetAudioDeviceName(outID).c_str(),
    iParams.nChannels, iParams.firstChannel + 1, oParams.nChannels, oParams.firstChannel + 1);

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

  // One pointer per plug-in input (not per device input), and reset the lists so they
  // don't grow each time audio is reinitialised
  sNStreamInputChans = iParams.nChannels;
  sNStreamOutputChans = oParams.nChannels;
  // mBufferSize is the size the stream actually opened with; the plug-in reads APP_SIGNAL_VECTOR_SIZE
  // samples from each offset into the buffer
  sSilence.Resize(mBufferSize + APP_SIGNAL_VECTOR_SIZE);
  memset(sSilence.Get(), 0, sSilence.GetSize() * sizeof(double));
  sDiscard.Resize(mBufferSize + APP_SIGNAL_VECTOR_SIZE);

  // MBufferSize is what the driver actually gave us, which may not be what was asked for
  sUseFifo = (mBufferSize % APP_SIGNAL_VECTOR_SIZE) != 0;
  sInFifo.Resize(std::max(nPlugInputs, 1) * APP_SIGNAL_VECTOR_SIZE);
  memset(sInFifo.Get(), 0, sInFifo.GetSize() * sizeof(double));
  sOutFifo.Resize(std::max(nPlugOutputs, 1) * APP_SIGNAL_VECTOR_SIZE);
  memset(sOutFifo.Get(), 0, sOutFifo.GetSize() * sizeof(double));
  DBGMSG("stream opened with buffer size %i%s\n", mBufferSize, sUseFifo ? " (not a multiple of the signal vector size, using FIFO)" : "");

  mInputBufPtrs.Empty();
  mOutputBufPtrs.Empty();

  for (int i = 0; i < nPlugInputs; i++)
  {
    mInputBufPtrs.Add(nullptr); //will be set in callback
  }

  for (int i = 0; i < nPlugOutputs; i++)
  {
    mOutputBufPtrs.Add(nullptr); //will be set in callback
  }
    
  if (mDAC->startStream() != RTAUDIO_NO_ERROR)
  {
    DBGMSG("Error starting stream: %s\n", mDAC->getErrorText().c_str());
    return false;
  }

  mActiveState = mState;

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

  int nins = _this->GetPlug()->MaxNChannels(ERoute::kInput);
  int nouts = _this->GetPlug()->MaxNChannels(ERoute::kOutput);
  const int nStreamIns = sNStreamInputChans; // May be fewer than nins
  const int nStreamOuts = sNStreamOutputChans; // May be fewer than nouts
  
  double* pInputBufferD = static_cast<double*>(pInputBuffer);
  double* pOutputBufferD = static_cast<double*>(pOutputBuffer);

  bool startWait = _this->mVecWait >= APP_N_VECTOR_WAIT; // wait APP_N_VECTOR_WAIT * iovs before processing audio, to avoid clicks
  bool doFade = _this->mVecWait == APP_N_VECTOR_WAIT || _this->mAudioEnding;
  
  if (startWait && !_this->mAudioDone)
  {
    if (doFade)
      ApplyFades(pInputBufferD, nStreamIns, nFrames, _this->mAudioEnding);
    
    // see sUseFifo
    const bool useFifo = sUseFifo || (nFrames % APP_SIGNAL_VECTOR_SIZE) != 0;

    if (useFifo)
    {
      for (int i = 0; i < nFrames; i++)
      {
        const uint32_t idx = _this->mBufIndex % APP_SIGNAL_VECTOR_SIZE;

        // plug-in inputs beyond the device's channels reuse the last device channel, as below
        for (int c = 0; c < nins; c++)
          sInFifo.Get()[c * APP_SIGNAL_VECTOR_SIZE + idx] = nStreamIns > 0 ? pInputBufferD[std::min(c, nStreamIns - 1) * nFrames + i] : 0.;

        for (int c = 0; c < nStreamOuts; c++)
          pOutputBufferD[c * nFrames + i] = sOutFifo.Get()[c * APP_SIGNAL_VECTOR_SIZE + idx] * APP_MULT;

        _this->mBufIndex = idx + 1;

        if (_this->mBufIndex == APP_SIGNAL_VECTOR_SIZE)
        {
          for (int c = 0; c < nins; c++)
            _this->mInputBufPtrs.Set(c, sInFifo.Get() + c * APP_SIGNAL_VECTOR_SIZE);

          for (int c = 0; c < nouts; c++)
            _this->mOutputBufPtrs.Set(c, sOutFifo.Get() + c * APP_SIGNAL_VECTOR_SIZE);

          _this->mIPlug->AppProcess(_this->mInputBufPtrs.GetList(), _this->mOutputBufPtrs.GetList(), APP_SIGNAL_VECTOR_SIZE);
          _this->mSamplesElapsed += APP_SIGNAL_VECTOR_SIZE;
          _this->mBufIndex = 0;
        }
      }
    }
    else for (int i = 0; i < nFrames; i++)
    {
      _this->mBufIndex %= APP_SIGNAL_VECTOR_SIZE;

      if (_this->mBufIndex == 0)
      {
        // Plug-in inputs beyond the device's channels reuse the last device channel
        // (mono input -> both sides), or silence if the device has no inputs
        for (int c = 0; c < nins; c++)
        {
          double* pIn = nStreamIns > 0 ? pInputBufferD + (std::min(c, nStreamIns - 1) * nFrames) + i
                                       : sSilence.Get() + i;
          _this->mInputBufPtrs.Set(c, pIn);
        }
        
        // Plug-in outputs beyond the device's channels are discarded
        for (int c = 0; c < nouts; c++)
        {
          double* pOut = c < nStreamOuts ? pOutputBufferD + (c * nFrames) + i : sDiscard.Get() + i;
          _this->mOutputBufPtrs.Set(c, pOut);
        }
        
        _this->mIPlug->AppProcess(_this->mInputBufPtrs.GetList(), _this->mOutputBufPtrs.GetList(), APP_SIGNAL_VECTOR_SIZE);

        _this->mSamplesElapsed += APP_SIGNAL_VECTOR_SIZE;
      }
      
      for (int c = 0; c < nStreamOuts; c++)
      {
        pOutputBufferD[c * nFrames + i] *= APP_MULT;
      }

      _this->mBufIndex++;
    }
    
    if (doFade)
      ApplyFades(pOutputBufferD, nStreamOuts, nFrames, _this->mAudioEnding);
    
    if (_this->mAudioEnding)
      _this->mAudioDone = true;
  }
  else
  {
    memset(pOutputBufferD, 0, nFrames * nStreamOuts * sizeof(double));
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
}
