/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

/**
 * Connects the IGraphics UI of an iPlug2 WCLAP to the plug-in.
 *
 * The UI is the Wasm UI module (IPlugWasmUI) in its <iplug-...> element, as in a Wasm web build.
 * There, an IPlugWasmController makes an AudioWorklet for the plug-in and talks to it. Here the
 * plug-in is the WCLAP host's, so this controller takes that one's place: the UI module calls it
 * as window.iPlugController, and it exchanges messages with the plug-in through the host.
 *
 * Needs IPlugWclapProtocol.js, which the build puts in front of this file.
 */
class IPlugWclapController {
  constructor() {
    this.uiModule = null;
    this.isReady = false;
    this._destroyed = false;
    this._listeners = new Map();
    this._link = IPlugWclapProtocol.connect(msg => this._onMessage(msg));
  }

  /** Called by the <iplug-...> element's connectController(), with the UI module */
  connectUI(uiModule) {
    this.uiModule = uiModule;
  }

  /**
   * Tells the plug-in that its UI is open, as soon as it is.
   * The UI module makes the plug-in's UI some time after the module has loaded, and can't take
   * anything from the plug-in before then.
   * @param {HTMLCanvasElement} canvas The canvas of the <iplug-...> element
   */
  start(canvas) {
    const whenUIExists = () => {
      if (this._destroyed) return;

      if (!canvas._iplugGraphics) {
        setTimeout(whenUIExists, 10);
        return;
      }

      // When the UI resizes itself (e.g. with a corner resizer), ask the host for the room
      window.__iPlugWasmEditorResize = (width, height) => this.sendEditorResize(width, height);

      this.isReady = true;
      this.uiModule.StartIdleTimer(); // the UI's timer is what ticks the plug-in: see sendIdleTick()
      this._link.send(IPlugWclapProtocol.encode.uiReady());
      this.emit('ready');
    };

    whenUIExists();
  }

  // ---- UI -> plug-in: what IPlugWasmUI calls on window.iPlugController ----

  setParam(paramIdx, normalizedValue) {
    this._link.send(IPlugWclapProtocol.encode.paramValue(paramIdx, normalizedValue));
  }

  beginParamChange(paramIdx) {
    this._link.send(IPlugWclapProtocol.encode.beginParamChange(paramIdx));
  }

  endParamChange(paramIdx) {
    this._link.send(IPlugWclapProtocol.encode.endParamChange(paramIdx));
  }

  sendMidi(status, data1, data2) {
    this._link.send(IPlugWclapProtocol.encode.midi(status, data1, data2));
  }

  sendSysex(data) {
    this._link.send(IPlugWclapProtocol.encode.sysex(data));
  }

  sendArbitraryMsg(msgTag, ctrlTag, data = null) {
    this._link.send(IPlugWclapProtocol.encode.arbitraryMsg(msgTag, ctrlTag, data));
  }

  /** The plug-in has no timer of its own: this is what runs its OnIdle() and brings what it has queued for the UI */
  sendIdleTick() {
    if (this.isReady) this._link.send(IPlugWclapProtocol.encode.uiTick());
  }

  sendEditorResize(width, height) {
    this._link.send(IPlugWclapProtocol.encode.editorResize(width, height));
  }

  // ---- plug-in -> UI ----

  _onMessage(msg) {
    const ui = this.uiModule;

    // The plug-in may think that an earlier page is still there
    if (!this.isReady || !ui) return;

    const Msg = IPlugWclapProtocol.Msg;

    switch (msg.type) {
      case Msg.SPVFD:
        this.emit('paramChange', { paramIdx: msg.paramIdx, value: msg.value });
        ui.SPVFD(msg.paramIdx, msg.value);
        break;
      case Msg.SCVFD:
        this.emit('controlValue', { ctrlTag: msg.ctrlTag, value: msg.value });
        ui.SCVFD(msg.ctrlTag, msg.value);
        break;
      case Msg.SCMFD:
        this.emit('controlMsg', { ctrlTag: msg.ctrlTag, msgTag: msg.msgTag, data: msg.data });
        this._withBytes(msg.data, (ptr, size) => ui.SCMFD(msg.ctrlTag, msg.msgTag, size, ptr));
        break;
      case Msg.SAMFD:
        this.emit('arbitraryMsg', { msgTag: msg.msgTag, data: msg.data });
        this._withBytes(msg.data, (ptr, size) => ui.SAMFD(msg.msgTag, size, ptr));
        break;
      case Msg.SMMFD:
        this.emit('midiMsg', { status: msg.status, data1: msg.data1, data2: msg.data2 });
        ui.SMMFD(msg.status, msg.data1, msg.data2);
        break;
      case Msg.SSMFD:
        this.emit('sysexMsg', { data: msg.data });
        this._withBytes(msg.data, (ptr, size) => ui.SSMFD(size, ptr));
        break;
      case Msg.STATE:
        // The UI module is another instance of the plug-in: this is the state of the one that processes
        this.emit('state', { data: msg.data });
        this._withBytes(msg.data, (ptr, size) => ui.SetStateFromDSP(size, ptr));
        break;
    }
  }

  /** Calls fn(ptr, size) with a copy of some bytes in the UI module's memory */
  _withBytes(bytes, fn) {
    const ui = this.uiModule;
    const ptr = bytes.length ? ui._malloc(bytes.length) : 0;

    try {
      if (ptr) ui.HEAPU8.set(bytes, ptr);
      fn(ptr, bytes.length);
    } finally {
      if (ptr) ui._free(ptr);
    }
  }

  // ---- events, for a page that wants to follow along: ready, paramChange, controlValue, ... ----

  on(event, listener) {
    if (!this._listeners.has(event)) this._listeners.set(event, new Set());
    this._listeners.get(event).add(listener);
    return () => this.off(event, listener);
  }

  off(event, listener) {
    this._listeners.get(event)?.delete(listener);
  }

  emit(event, data) {
    this._listeners.get(event)?.forEach(fn => fn(data));
  }

  destroy() {
    this._destroyed = true;
    this.isReady = false;
    this._link.close();
    this._listeners.clear();
  }
}

globalThis.IPlugWclapController = IPlugWclapController;
