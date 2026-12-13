/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#ifndef _IPLUGWCLAP_
#define _IPLUGWCLAP_

/**
 * @file
 * @copydoc IPlugWCLAP
 */

#include "IPlugCLAP.h"
#include "IPlugWCLAPProtocol.h"

BEGIN_IPLUG_NAMESPACE

/** WCLAP API base class for an IPlug plug-in: a CLAP plug-in that is compiled to a standalone
 * WebAssembly module, with a UI that is a web page.
 *
 * The module has no window and no event loop. Its UI is a page in the WCLAP bundle that the host
 * shows in a web view, and the two exchange messages through the host with the clap.webview
 * extension (see IPlugWCLAPProtocol.h). The page ticks the plug-in, in place of an idle timer.
 *
 * A plug-in with an IGraphics UI is built in two halves, like IPlugWasmDSP and IPlugWasmUI: this
 * class is the DSP half, and the page loads the IPlugWasmUI module. That is another instance of the
 * plug-in, so as well as its parameters it is sent the plug-in's state (what SerializeState() writes)
 * when it opens and when the host restores state, as the controller of a distributed VST3 is.
 * A plug-in with a WebViewEditorDelegate is one module: the delegate's web view is the host's.
 *
 * Threads: everything here that talks to the UI runs on the main thread. A host calls the webview
 * extension only on its main thread, which is where the UI's ticks run OnTimer(), and the audio
 * thread only puts what it has for the UI in the queues that OnTimer() empties.
 *
 * @ingroup APIClasses */
class IPlugWCLAP : public IPlugCLAP
#if defined WEBVIEW_EDITOR_DELEGATE
                 , public IWCLAPWebViewTransport
#endif
{
public:
  IPlugWCLAP(const InstanceInfo& info, const Config& config);

#if defined WEBVIEW_EDITOR_DELEGATE
  // IWCLAPWebViewTransport
  void WCLAPSetUIPage(const char* page) override { mUIPage.Set(page); }
  void WCLAPEvaluateJavaScript(const char* script) override;
#else
  // IEditorDelegate - the UI is in another module, so these go to it as messages
  void SendControlValueFromDelegate(int ctrlTag, double normalizedValue) override;
  void SendControlMsgFromDelegate(int ctrlTag, int msgTag, int dataSize = 0, const void* pData = nullptr) override;
  void SendArbitraryMsgFromDelegate(int msgTag, int dataSize = 0, const void* pData = nullptr) override;
  void SendMidiMsgFromDelegate(const IMidiMsg& msg) override;
  void SendSysexMsgFromDelegate(const ISysEx& msg) override;
  void SendParameterValueFromDelegate(int paramIdx, double value, bool normalized) override;
#endif

protected:
  // clap_plugin
  bool init() noexcept override;
  bool activate(double sampleRate, uint32_t minFrameCount, uint32_t maxFrameCount) noexcept override;
  const void* extension(const char* id) noexcept override;

#if !defined WEBVIEW_EDITOR_DELEGATE
  // clap_plugin_state
  bool stateLoad(const clap_istream* pStream) noexcept override;
#endif

  // clap_plugin_gui - only for a web view
  bool guiIsApiSupported(const char* api, bool isFloating) noexcept override;
  bool guiGetPreferredApi(const char** pApi, bool* pIsFloating) noexcept override;
  bool guiCreate(const char* api, bool isFloating) noexcept override;
  void guiDestroy() noexcept override;
  // The web view is the host's: the plug-in has no window of its own to scale, show, hide or give a parent
  bool guiSetScale(double scale) noexcept override { return false; }
  bool guiShow() noexcept override { return HasUI(); }
  bool guiHide() noexcept override { return HasUI(); }
  bool guiSetParent(const clap_window* pWindow) noexcept override { return HasUI(); }

private:
  // clap_plugin_webview
  static int32_t CLAP_ABI WebViewGetURI(const clap_plugin* pPlugin, char* uri, uint32_t uriCapacity);
  static bool CLAP_ABI WebViewGetResource(const clap_plugin* pPlugin, const char* path, char* mime, uint32_t mimeCapacity, const clap_ostream* pStream);
  static bool CLAP_ABI WebViewReceive(const clap_plugin* pPlugin, const void* pBuffer, uint32_t size);

  /** Fills the URI of the UI's page */
  void GetUIURI(WDL_String& uri) const;

  /** Handles a message from the UI
   * @return \c true if the message was understood */
  bool OnMessageFromUI(const uint8_t* pData, uint32_t size);

  /** Called when the UI's page has loaded, and can take messages */
  void OnUIReady();

#if !defined WEBVIEW_EDITOR_DELEGATE
  /** Sends the plug-in's state to the UI module, which is another instance of the plug-in */
  void SendStateToUI();
#endif

  /** Sends a message to the UI, if it is there
   * @param type The EWCLAPMsg
   * @param pHeader The fixed part of the message, already packed
   * @param headerSize The size of the fixed part
   * @param pData The variable part of the message, if any
   * @param dataSize The size of the variable part */
  void SendToUI(EWCLAPMsg type, const void* pHeader, int headerSize, const void* pData = nullptr, int dataSize = 0);

  const WCLAPHostWebView* mHostWebView = nullptr;
  WDL_String mUIPage; // a path within the bundle, or a URL
  WDL_TypedBuf<uint8_t> mMsgBuf; // main thread only, as SendToUI() is
  bool mUIReady = false;
  bool mSendingToUI = false; // true while the host has mMsgBuf
};

IPlugWCLAP* MakePlug(const InstanceInfo& info);

END_IPLUG_NAMESPACE

#endif
