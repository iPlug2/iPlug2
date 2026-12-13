/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#include "IPlugWasmUI.h"

#include <memory>

#include <emscripten.h>
#include <emscripten/bind.h>

using namespace iplug;
using namespace emscripten;

#if defined OS_WEB && defined NO_IGRAPHICS
void StartMainLoopTimer()
{
}
#endif

IPlugWasmUI::IPlugWasmUI(const InstanceInfo& info, const Config& config)
: IPlugAPIBase(config, kAPIWEB)
{
  mControllerName.SetFormatted(32, "%s_Hybrid", GetPluginName());
}

void IPlugWasmUI::SendParameterValueFromUI(int paramIdx, double value)
{
  // Send parameter value to DSP via controller
  EM_ASM({
    if (typeof window.iPlugController !== 'undefined') {
      window.iPlugController.setParam($0, $1);
    } else {
      console.warn('IPlugWasmUI: controller not ready');
    }
  }, paramIdx, value);

  // Call super class to trigger OnParamChangeUI()
  IPlugAPIBase::SendParameterValueFromUI(paramIdx, value);
}

void IPlugWasmUI::DirtyParametersFromUI()
{
  for (int p = 0; p < NParams(); p++)
    SendParameterValueFromUI(p, GetParam(p)->GetNormalized());
}

void IPlugWasmUI::SendMidiMsgFromUI(const IMidiMsg& msg)
{
  EM_ASM({
    if (typeof window.iPlugController !== 'undefined') {
      window.iPlugController.sendMidi($0, $1, $2);
    } else {
      console.warn('IPlugWasmUI: controller not ready');
    }
  }, msg.mStatus, msg.mData1, msg.mData2);
}

void IPlugWasmUI::SendSysexMsgFromUI(const ISysEx& msg)
{
  EM_ASM({
    if (typeof window.iPlugController !== 'undefined') {
      var data = new Uint8Array($1);
      data.set(HEAPU8.subarray($0, $0 + $1));
      window.iPlugController.sendSysex(data);
    } else {
      console.warn('IPlugWasmUI: controller not ready');
    }
  }, reinterpret_cast<intptr_t>(msg.mData), msg.mSize);
}

void IPlugWasmUI::SendArbitraryMsgFromUI(int msgTag, int ctrlTag, int dataSize, const void* pData)
{
  if (dataSize > 0 && pData)
  {
    EM_ASM({
      if (typeof window.iPlugController !== 'undefined') {
        var data = new Uint8Array($2);
        data.set(HEAPU8.subarray($3, $3 + $2));
        window.iPlugController.sendArbitraryMsg($0, $1, data);
      } else {
        console.warn('IPlugWasmUI: controller not ready');
      }
    }, msgTag, ctrlTag, dataSize, reinterpret_cast<intptr_t>(pData));
  }
  else
  {
    EM_ASM({
      if (typeof window.iPlugController !== 'undefined') {
        window.iPlugController.sendArbitraryMsg($0, $1, null);
      }
    }, msgTag, ctrlTag);
  }

  IPlugAPIBase::SendArbitraryMsgFromUI(msgTag, ctrlTag, dataSize, pData);
}

void IPlugWasmUI::SendDSPIdleTick()
{
  EM_ASM({
    if (typeof window.iPlugController !== 'undefined') {
      window.iPlugController.sendIdleTick();
    }
  });
}

void IPlugWasmUI::BeginInformHostOfParamChange(int paramIdx)
{
  EM_ASM({
    if (typeof window.iPlugController !== 'undefined' && typeof window.iPlugController.beginParamChange === 'function') {
      window.iPlugController.beginParamChange($0);
    }
  }, paramIdx);
}

void IPlugWasmUI::EndInformHostOfParamChange(int paramIdx)
{
  EM_ASM({
    if (typeof window.iPlugController !== 'undefined' && typeof window.iPlugController.endParamChange === 'function') {
      window.iPlugController.endParamChange($0);
    }
  }, paramIdx);
}

bool IPlugWasmUI::EditorResize(int width, int height)
{
  SetEditorSize(width, height);

  EM_ASM({
    if (typeof window.__iPlugWasmEditorResize === 'function') {
      window.__iPlugWasmEditorResize($0, $1);
    }
  }, width, height);

  return true;
}

// Global instance for Emscripten bindings
extern std::unique_ptr<iplug::IPlugWasmUI> gPlug;

// Parent-window dims that arrived before `gPlug` was constructed.
// `iplug_fsready()` runs asynchronously after IDBFS syncs — so on the
// first page load the JS bundle's initial ResizeObserver callback can
// fire before `gPlug` exists. Without buffering, that resize is lost
// and the canvas stays pinned at the plugin's default dimensions until
// the parent element is resized again. Replayed by
// `IPlugWasmUI_ApplyPendingParentWindowResize()`.
static int gPendingParentWindowW = 0;
static int gPendingParentWindowH = 0;

extern "C" EMSCRIPTEN_KEEPALIVE void IPlugWasmUI_ApplyPendingParentWindowResize()
{
  if (gPlug && gPendingParentWindowW > 0 && gPendingParentWindowH > 0)
  {
    gPlug->OnParentWindowResize(gPendingParentWindowW, gPendingParentWindowH);
    gPendingParentWindowW = 0;
    gPendingParentWindowH = 0;
  }
}

// Callback functions called by JavaScript controller when DSP sends messages
static void _SendParameterValueFromDelegate(int paramIdx, double normalizedValue)
{
  gPlug->SendParameterValueFromDelegate(paramIdx, normalizedValue, true);
}

static void _SendControlValueFromDelegate(int ctrlTag, double normalizedValue)
{
  gPlug->SendControlValueFromDelegate(ctrlTag, normalizedValue);
}

static void _SendControlMsgFromDelegate(int ctrlTag, int msgTag, int dataSize, uintptr_t pData)
{
  const uint8_t* pDataPtr = reinterpret_cast<uint8_t*>(pData);
  gPlug->SendControlMsgFromDelegate(ctrlTag, msgTag, dataSize, pDataPtr);
}

static void _SendArbitraryMsgFromDelegate(int msgTag, int dataSize, uintptr_t pData)
{
  const uint8_t* pDataPtr = reinterpret_cast<uint8_t*>(pData);
  gPlug->SendArbitraryMsgFromDelegate(msgTag, dataSize, pDataPtr);
}

static void _SendMidiMsgFromDelegate(int status, int data1, int data2)
{
  IMidiMsg msg{0, (uint8_t)status, (uint8_t)data1, (uint8_t)data2};
  gPlug->SendMidiMsgFromDelegate(msg);
}

static void _SendSysexMsgFromDelegate(int dataSize, uintptr_t pData)
{
  const uint8_t* pDataPtr = reinterpret_cast<uint8_t*>(pData);
  ISysEx msg(0, pDataPtr, dataSize);
  gPlug->SendSysexMsgFromDelegate(msg);
}

static void _SetStateFromDSP(int dataSize, uintptr_t pData)
{
  if (!gPlug)
    return;

  // The UI is another instance of the plug-in than the one that processes. This gives it that one's
  // state, as the controller of a distributed VST3 gets its processor's (IPlugVST3State::SetState())
  IByteChunk chunk;
  chunk.PutBytes(reinterpret_cast<const void*>(pData), dataSize);

  if (gPlug->UnserializeState(chunk, 0) >= 0)
    gPlug->OnRestoreState();
}

static void _StartIdleTimer()
{
  gPlug->CreateTimer();
}

static void _OnParentWindowResize(int width, int height)
{
  if (gPlug)
  {
    gPlug->OnParentWindowResize(width, height);
  }
  else
  {
    // gPlug not constructed yet — stash the dims so
    // `iplug_fsready()` can replay them once the UI is open.
    gPendingParentWindowW = width;
    gPendingParentWindowH = height;
  }
}

EMSCRIPTEN_BINDINGS(IPlugWasmUI) {
  function("SPVFD", &_SendParameterValueFromDelegate);
  function("SCVFD", &_SendControlValueFromDelegate);
  function("SCMFD", &_SendControlMsgFromDelegate);
  function("SAMFD", &_SendArbitraryMsgFromDelegate);
  function("SMMFD", &_SendMidiMsgFromDelegate);
  function("SSMFD", &_SendSysexMsgFromDelegate);
  function("SetStateFromDSP", &_SetStateFromDSP);
  function("StartIdleTimer", &_StartIdleTimer);
  function("OnParentWindowResize", &_OnParentWindowResize);
}
