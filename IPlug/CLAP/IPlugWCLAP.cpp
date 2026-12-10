/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#include <cmath>
#include <cstring>
#include <string>

#include "IPlugWCLAP.h"
#include "plugin.hxx"
#include "host-proxy.hxx"

// Where the host put the bundle, which it says in clap_entry.init()
extern std::string gPluginPath;

using namespace iplug;

namespace
{
// A WASM module is little-endian, as the messages are

template <typename T>
uint8_t* Pack(uint8_t* pDest, T value)
{
  memcpy(pDest, &value, sizeof(T));
  return pDest + sizeof(T);
}

template <typename T>
bool Unpack(const uint8_t*& pSrc, uint32_t& remaining, T& value)
{
  if (remaining < sizeof(T))
    return false;

  memcpy(&value, pSrc, sizeof(T));
  pSrc += sizeof(T);
  remaining -= static_cast<uint32_t>(sizeof(T));
  return true;
}

#if defined WEBVIEW_EDITOR_DELEGATE
/** WebViewEditorDelegate::OnMessageFromWebView() reads the fields of a message without checking that
 * they are there, which throws if they are not. A standalone WASM module can't catch an exception:
 * it aborts, and takes every instance of the plug-in with it. So only a well formed message gets that far. */
bool IsValidMessageFromWebView(const nlohmann::json& json, int nParams)
{
  if (!json.is_object())
    return false;

  auto has = [&json](const char* key, auto&& isType) {
    auto it = json.find(key);
    return it != json.end() && isType(*it);
  };
  auto number = [](const nlohmann::json& j) { return j.is_number(); };
  auto integer = [](const nlohmann::json& j) { return j.is_number_integer(); };
  auto string = [](const nlohmann::json& j) { return j.is_string(); };
  auto boolean = [](const nlohmann::json& j) { return j.is_boolean(); };
  auto inRange = [](const nlohmann::json& j, int64_t lo, int64_t hi) {
    return j.is_number_integer() && j.get<int64_t>() >= lo && j.get<int64_t>() <= hi;
  };
  auto param = [&](const nlohmann::json& j) { return inRange(j, 0, nParams - 1); };
  auto statusByte = [&](const nlohmann::json& j) { // not SysEx, which is not a short message
    return inRange(j, 0x80, 0xFF) && j.get<int64_t>() != 0xF0 && j.get<int64_t>() != 0xF7;
  };
  auto dataByte = [&](const nlohmann::json& j) { return inRange(j, 0, 0x7F); };

  if (!has("msg", string))
    return false;

  const std::string msg = json["msg"].get<std::string>();

  if (msg == "SPVFUI")
    return has("paramIdx", param) && has("value", number);
  else if (msg == "BPCFUI" || msg == "EPCFUI")
    return has("paramIdx", param);
  else if (msg == "SAMFUI")
  {
    if (!has("msgTag", integer) || !has("ctrlTag", integer))
      return false;

    // The data is base64, which is optional. Its decoded size is worked out from its length and its
    // padding, which for a string that is nothing but padding comes to less than nothing
    auto it = json.find("data");

    if (it != json.end() && it->is_string())
    {
      const std::string& data = it->get_ref<const std::string&>();
      const size_t size = data.size();
      const size_t nPadding = (size >= 2 && data[size - 2] == '=') ? 2 : (size >= 1 && data[size - 1] == '=') ? 1 : 0;

      if ((size * 3) / 4 < nPadding)
        return false;
    }

    return true;
  }
  else if (msg == "SMMFUI")
    return has("statusByte", statusByte) && has("dataByte1", dataByte) && has("dataByte2", dataByte);
  else if (msg == "SKPFUI")
    return has("keyCode", integer) && has("utf8", string) && has("S", boolean) && has("C", boolean) && has("A", boolean) && has("isUp", boolean);

  // One of the plug-in's own messages, for a plug-in that overrides OnMessageFromWebView().
  // It is for that override to check what it reads: nothing here knows what should be in it.
  return true;
}
#endif
} // namespace

IPlugWCLAP::IPlugWCLAP(const InstanceInfo& info, const Config& config)
: IPlugCLAP(info, config)
{
#if defined WEBVIEW_EDITOR_DELEGATE
  mUIPage.Set("web/index.html");
#else
  mUIPage.Set("ui/index.html");
#endif
}

#pragma mark - clap_plugin

bool IPlugWCLAP::init() noexcept
{
  if (!IPlugCLAP::init())
    return false;

  if (HasUI())
  {
    const clap_host* pHost = GetClapHost().host();
    mHostWebView = static_cast<const WCLAPHostWebView*>(pHost->get_extension(pHost, kWCLAPExtWebView));

#if defined WEBVIEW_EDITOR_DELEGATE
    // A host asks which page to show as soon as the plug-in is initialized, and never opens a window.
    // Opening the web view runs the plug-in's editor init function, which is what says which page to load.
    OpenWindow(nullptr);
#endif
  }

  return true;
}

bool IPlugWCLAP::activate(double sampleRate, uint32_t minFrameCount, uint32_t maxFrameCount) noexcept
{
  const bool activated = IPlugCLAP::activate(sampleRate, minFrameCount, maxFrameCount);

  // IPlugCLAP returns CLAP_PROCESS_TAIL to a host that has the tail extension, to leave it to work out when
  // the plug-in can sleep. Not every WCLAP host that has the extension can do that, so work it out here.
  // (IPlugCLAP::activate() is what sets this, so it is cleared after it and not before.)
  mHostHasTail = false;

  return activated;
}

const void* IPlugWCLAP::extension(const char* id) noexcept
{
  static const WCLAPPluginWebView sWebView = { WebViewGetURI, WebViewGetResource, WebViewReceive };

  if (HasUI() && !strcmp(id, kWCLAPExtWebView))
    return &sWebView;

  return IPlugCLAP::extension(id);
}

#pragma mark - clap_plugin_gui

bool IPlugWCLAP::guiIsApiSupported(const char* api, bool isFloating) noexcept
{
  return !isFloating && api && !strcmp(api, kWCLAPWindowAPIWebView);
}

bool IPlugWCLAP::guiGetPreferredApi(const char** pApi, bool* pIsFloating) noexcept
{
  *pApi = kWCLAPWindowAPIWebView;
  *pIsFloating = false;
  return true;
}

bool IPlugWCLAP::guiCreate(const char* api, bool isFloating) noexcept
{
  // There is nothing to create: the UI is a page that the host loads, which says when it is ready
  return HasUI() && guiIsApiSupported(api, isFloating);
}

void IPlugWCLAP::guiDestroy() noexcept
{
  if (mUIReady)
  {
    mUIReady = false;
    OnUIClose();
  }
}

#pragma mark - clap_plugin_webview

int32_t IPlugWCLAP::WebViewGetURI(const clap_plugin* pPlugin, char* uri, uint32_t uriCapacity)
{
  auto& self = static_cast<IPlugWCLAP&>(from(pPlugin));

  WDL_String str;
  self.GetUIURI(str);

  // The size that the URI needs is returned whether or not it fits, so a host can ask for it with no buffer
  if (uri && uriCapacity)
  {
    strncpy(uri, str.Get(), uriCapacity);
    uri[uriCapacity - 1] = 0;
  }

  return str.GetLength() + 1;
}

bool IPlugWCLAP::WebViewGetResource(const clap_plugin* pPlugin, const char* path, char* mime, uint32_t mimeCapacity, const clap_ostream* pStream)
{
  // The page and everything it loads are files in the bundle, which the host serves.
  // (A standalone WASM module couldn't read them to serve them itself.)
  return false;
}

bool IPlugWCLAP::WebViewReceive(const clap_plugin* pPlugin, const void* pBuffer, uint32_t size)
{
  auto& self = static_cast<IPlugWCLAP&>(from(pPlugin));

  return self.OnMessageFromUI(static_cast<const uint8_t*>(pBuffer), size);
}

void IPlugWCLAP::GetUIURI(WDL_String& uri) const
{
  if (strstr(mUIPage.Get(), "://"))
  {
    uri.Set(mUIPage.Get());
    return;
  }

  // Each host puts the bundle somewhere different, and maps a file: URI to wherever it serves the bundle from
  std::string bundlePath = gPluginPath;

  while (!bundlePath.empty() && bundlePath.back() == '/')
    bundlePath.pop_back();

  uri.Set("file://");
  uri.Append(bundlePath.c_str());
  uri.Append("/");
  uri.Append(mUIPage.Get());
}

#pragma mark - Messages from the UI

void IPlugWCLAP::OnUIReady()
{
  // Nothing takes from these queues unless a UI is ticking the plug-in, so what is in them is out of date.
  // (This is the thread that OnTimer() takes from them on. They don't grow: a full queue drops what is pushed.)
  ParamTuple param;
  while (mParamChangeFromProcessor.ElementsAvailable())
    mParamChangeFromProcessor.Pop(param);

  IMidiMsg midiMsg;
  while (mMidiMsgsFromProcessor.ElementsAvailable())
    mMidiMsgsFromProcessor.Pop(midiMsg);

  while (mSysExDataFromProcessor.ElementsAvailable())
    mSysExDataFromProcessor.Pop(mSysexBuf);

  mUIReady = true;

#if defined WEBVIEW_EDITOR_DELEGATE
  OnWebContentLoaded(); // gives the page the parameters, and calls OnUIOpen()
#else
  SendStateToUI();
  OnUIOpen();
#endif
}

bool IPlugWCLAP::OnMessageFromUI(const uint8_t* pData, uint32_t size)
{
  if (!pData || !size)
    return false;

  const uint8_t type = *pData++;
  size--;

  switch (type)
  {
    case kWCLAPMsgUIReady:
    {
      uint8_t version = 0;

      if (!Unpack(pData, size, version) || version != kWCLAPProtocolVersion)
      {
        DBGMSG("IPlugWCLAP: the UI and the plug-in were built from different versions of iPlug2\n");
        return false;
      }

      OnUIReady();
      return true;
    }
    case kWCLAPMsgUITick:
    {
      if (mUIReady)
        OnTimer();

      return true;
    }
    case kWCLAPMsgSPVFUI:
    {
      int32_t paramIdx;
      double normalizedValue;

      if (!Unpack(pData, size, paramIdx) || !Unpack(pData, size, normalizedValue) || paramIdx < 0 || paramIdx >= NParams())
        return false;

      if (std::isnan(normalizedValue))
        return false;

      SendParameterValueFromUI(paramIdx, Clip(normalizedValue, 0., 1.));
      return true;
    }
    case kWCLAPMsgBPCFUI:
    case kWCLAPMsgEPCFUI:
    {
      int32_t paramIdx;

      if (!Unpack(pData, size, paramIdx) || paramIdx < 0 || paramIdx >= NParams())
        return false;

      if (type == kWCLAPMsgBPCFUI)
        BeginInformHostOfParamChangeFromUI(paramIdx);
      else
        EndInformHostOfParamChangeFromUI(paramIdx);

      return true;
    }
    case kWCLAPMsgSMMFUI:
    {
      if (size < 3)
        return false;

      // What is not a short MIDI message goes no further: a plug-in may well index an array with a
      // note number, and SysEx has a message of its own
      const uint8_t status = pData[0];

      if (!(status & 0x80) || status == 0xF0 || status == 0xF7 || ((pData[1] | pData[2]) & 0x80))
        return false;

      SendMidiMsgFromUI(IMidiMsg{0, pData[0], pData[1], pData[2]});
      return true;
    }
    case kWCLAPMsgSSMFUI:
    {
      if (size >= MAX_SYSEX_SIZE) // more than the queue to the processor can hold
        return false;

      SendSysexMsgFromUI(ISysEx{0, pData, static_cast<int>(size)});
      return true;
    }
    case kWCLAPMsgSAMFUI:
    {
      int32_t msgTag, ctrlTag;

      if (!Unpack(pData, size, msgTag) || !Unpack(pData, size, ctrlTag))
        return false;

      SendArbitraryMsgFromUI(msgTag, ctrlTag, static_cast<int>(size), size ? pData : nullptr);
      return true;
    }
    case kWCLAPMsgEditorResize:
    {
      uint32_t width, height;

      if (!Unpack(pData, size, width) || !Unpack(pData, size, height) || !width || !height)
        return false;

      EditorResizeFromUI(static_cast<int>(width), static_cast<int>(height), true);
      return true;
    }
#if defined WEBVIEW_EDITOR_DELEGATE
    case kWCLAPMsgJSONFromUI:
    {
      const std::string str(reinterpret_cast<const char*>(pData), size);

      if (!IsValidMessageFromWebView(nlohmann::json::parse(str, nullptr, false), NParams()))
      {
        DBGMSG("IPlugWCLAP: ignored a malformed message from the web view\n");
        return false;
      }

      OnMessageFromWebView(str.c_str());
      return true;
    }
#endif
    default:
      return false;
  }
}

#pragma mark - Messages to the UI

void IPlugWCLAP::SendToUI(EWCLAPMsg type, const void* pHeader, int headerSize, const void* pData, int dataSize)
{
  if (!mUIReady || !mHostWebView)
    return;

  if (!pData || dataSize < 0)
    dataSize = 0;

  // A host might hand over a message from the UI before send() returns, and handling that one may
  // send another: it must not have the buffer that the host is still reading
  WDL_TypedBuf<uint8_t> nestedBuf;
  WDL_TypedBuf<uint8_t>& buf = mSendingToUI ? nestedBuf : mMsgBuf;

  const int size = 1 + headerSize + dataSize;
  uint8_t* pMsg = static_cast<uint8_t*>(buf.ResizeOK(size, false));

  if (!pMsg)
    return;

  pMsg[0] = type;

  if (headerSize)
    memcpy(pMsg + 1, pHeader, headerSize);

  if (dataSize)
    memcpy(pMsg + 1 + headerSize, pData, dataSize);

  const bool wasSending = mSendingToUI;
  mSendingToUI = true;
  mHostWebView->send(GetClapHost().host(), pMsg, static_cast<uint32_t>(size));
  mSendingToUI = wasSending;
}

#if defined WEBVIEW_EDITOR_DELEGATE

void IPlugWCLAP::WCLAPEvaluateJavaScript(const char* script)
{
  SendToUI(kWCLAPMsgEvalJS, nullptr, 0, script, static_cast<int>(strlen(script)));
}

#else

bool IPlugWCLAP::stateLoad(const clap_istream* pStream) noexcept
{
  if (!IPlugCLAP::stateLoad(pStream))
    return false;

  SendStateToUI();

  return true;
}

void IPlugWCLAP::SendStateToUI()
{
  if (!mUIReady)
    return;

  // The UI module is another instance of the plug-in. Parameter values reach it one by one, but it
  // knows nothing of any other state the plug-in has unless it is given it, as the controller of a
  // distributed VST3 is given its processor's state.
  IByteChunk chunk;

  if (SerializeState(chunk))
    SendToUI(kWCLAPMsgState, nullptr, 0, chunk.GetData(), chunk.Size());
}

void IPlugWCLAP::SendControlValueFromDelegate(int ctrlTag, double normalizedValue)
{
  uint8_t header[sizeof(int32_t) + sizeof(double)];
  Pack(Pack(header, static_cast<int32_t>(ctrlTag)), normalizedValue);
  SendToUI(kWCLAPMsgSCVFD, header, sizeof(header));
}

void IPlugWCLAP::SendControlMsgFromDelegate(int ctrlTag, int msgTag, int dataSize, const void* pData)
{
  uint8_t header[2 * sizeof(int32_t)];
  Pack(Pack(header, static_cast<int32_t>(ctrlTag)), static_cast<int32_t>(msgTag));
  SendToUI(kWCLAPMsgSCMFD, header, sizeof(header), pData, dataSize);
}

void IPlugWCLAP::SendArbitraryMsgFromDelegate(int msgTag, int dataSize, const void* pData)
{
  uint8_t header[sizeof(int32_t)];
  Pack(header, static_cast<int32_t>(msgTag));
  SendToUI(kWCLAPMsgSAMFD, header, sizeof(header), pData, dataSize);
}

void IPlugWCLAP::SendMidiMsgFromDelegate(const IMidiMsg& msg)
{
  const uint8_t header[3] = { msg.mStatus, msg.mData1, msg.mData2 };
  SendToUI(kWCLAPMsgSMMFD, header, sizeof(header));
}

void IPlugWCLAP::SendSysexMsgFromDelegate(const ISysEx& msg)
{
  SendToUI(kWCLAPMsgSSMFD, nullptr, 0, msg.mData, msg.mSize);
}

void IPlugWCLAP::SendParameterValueFromDelegate(int paramIdx, double value, bool normalized)
{
  if (!normalized)
    value = GetParam(paramIdx)->ToNormalized(value);

  uint8_t header[sizeof(int32_t) + sizeof(double)];
  Pack(Pack(header, static_cast<int32_t>(paramIdx)), value);
  SendToUI(kWCLAPMsgSPVFD, header, sizeof(header));
}

#endif
