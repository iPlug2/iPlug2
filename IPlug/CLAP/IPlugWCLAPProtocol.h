/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#pragma once

/**
 * @file
 * @brief The clap.webview extension and the messages an IPlugWCLAP exchanges with its UI
 *
 * A WCLAP's DSP is a standalone WASM module, and its UI is a web page that the host shows.
 * The two only meet through the host, which carries opaque byte messages between them.
 */

#include <cstdint>

#include <clap/clap.h>

#include "IPlugPlatform.h"

BEGIN_IPLUG_NAMESPACE

/** The (draft) clap.webview extension, as WCLAP hosts implement it.
 * These are declared here, under their own names, because the extension is a draft that only recent
 * CLAP SDKs include, and because a WCLAP host offers exactly this revision of it. */
static constexpr char kWCLAPExtWebView[] = "clap.webview/3";

/** The clap.gui window API of a web view. The host has no window to hand over: it only wants sizes */
static constexpr char kWCLAPWindowAPIWebView[] = "webview";

extern "C"
{
struct WCLAPPluginWebView
{
  /** Writes the URI of the page to show, returns its length including the terminating null. [main-thread] */
  int32_t(CLAP_ABI* get_uri)(const clap_plugin_t* pPlugin, char* uri, uint32_t uriCapacity);
  /** Provides a resource of a page that has a relative URI. [main-thread] */
  bool(CLAP_ABI* get_resource)(const clap_plugin_t* pPlugin, const char* path, char* mime, uint32_t mimeCapacity, const clap_ostream_t* pStream);
  /** Receives a message from the page. [main-thread] */
  bool(CLAP_ABI* receive)(const clap_plugin_t* pPlugin, const void* pBuffer, uint32_t size);
};

struct WCLAPHostWebView
{
  /** Sends a message to the page, fails if the page is not open. [main-thread] */
  bool(CLAP_ABI* send)(const clap_host_t* pHost, const void* pBuffer, uint32_t size);
};
}

/** Bumped when a message changes. The UI states the version it speaks in kWCLAPMsgUIReady */
static constexpr uint8_t kWCLAPProtocolVersion = 1;

/** The first byte of every message. What follows it is packed, little-endian and unpadded,
 * and a trailing "bytes" runs to the end of the message.
 * IPlug/WEB/TemplateWCLAP/scripts/IPlugWclapProtocol.js mirrors this. */
enum EWCLAPMsg : uint8_t
{
  // UI -> plug-in
  kWCLAPMsgUIReady = 0x01,       // u8 version
  kWCLAPMsgUITick = 0x02,        // -
  kWCLAPMsgSPVFUI = 0x10,        // i32 paramIdx, f64 normalizedValue
  kWCLAPMsgBPCFUI = 0x11,        // i32 paramIdx
  kWCLAPMsgEPCFUI = 0x12,        // i32 paramIdx
  kWCLAPMsgSMMFUI = 0x13,        // u8 status, u8 data1, u8 data2
  kWCLAPMsgSSMFUI = 0x14,        // bytes
  kWCLAPMsgSAMFUI = 0x15,        // i32 msgTag, i32 ctrlTag, bytes
  kWCLAPMsgEditorResize = 0x16,  // u32 width, u32 height
  kWCLAPMsgJSONFromUI = 0x20,    // UTF-8 JSON, as a web view page gives to IPlugSendMsg()

  // plug-in -> UI
  kWCLAPMsgSPVFD = 0x80,         // i32 paramIdx, f64 normalizedValue
  kWCLAPMsgSCVFD = 0x81,         // i32 ctrlTag, f64 normalizedValue
  kWCLAPMsgSCMFD = 0x82,         // i32 ctrlTag, i32 msgTag, bytes
  kWCLAPMsgSAMFD = 0x83,         // i32 msgTag, bytes
  kWCLAPMsgSMMFD = 0x84,         // u8 status, u8 data1, u8 data2
  kWCLAPMsgSSMFD = 0x85,         // bytes
  kWCLAPMsgState = 0x86,         // bytes: the plug-in's state, as SerializeState() writes it
  kWCLAPMsgEvalJS = 0xA0         // UTF-8 JavaScript, for a web view page to evaluate
};

/** How the web view of a WebViewEditorDelegate reaches the IPlugWCLAP that it is part of */
struct IWCLAPWebViewTransport
{
  virtual ~IWCLAPWebViewTransport() = default;

  /** Sets the page that the host should show: a path within the bundle, or a URL */
  virtual void WCLAPSetUIPage(const char* page) = 0;

  /** Sends some JavaScript for the page to evaluate */
  virtual void WCLAPEvaluateJavaScript(const char* script) = 0;
};

END_IPLUG_NAMESPACE
