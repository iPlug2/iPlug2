/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

/**
 * The messages that the UI of an iPlug2 WCLAP exchanges with the plug-in.
 *
 * The plug-in is a WebAssembly module that the WCLAP host runs, and the UI is a page that the host
 * shows. The host carries messages between them as bytes: the page posts an ArrayBuffer to its
 * parent, and gets a MessageEvent that has one.
 *
 * This mirrors IPlug/CLAP/IPlugWCLAPProtocol.h. The first byte of a message is its type, and what
 * follows it is packed, little-endian and unpadded.
 */
(function () {
  'use strict';

  /** What the UI says it speaks, in UI_READY. The plug-in ignores a UI that speaks something else */
  const VERSION = 1;

  const Msg = Object.freeze({
    // UI -> plug-in
    UI_READY: 0x01,       // u8 version
    UI_TICK: 0x02,        // -
    SPVFUI: 0x10,         // i32 paramIdx, f64 normalizedValue
    BPCFUI: 0x11,         // i32 paramIdx
    EPCFUI: 0x12,         // i32 paramIdx
    SMMFUI: 0x13,         // u8 status, u8 data1, u8 data2
    SSMFUI: 0x14,         // bytes
    SAMFUI: 0x15,         // i32 msgTag, i32 ctrlTag, bytes
    EDITOR_RESIZE: 0x16,  // u32 width, u32 height
    JSON_FROM_UI: 0x20,   // UTF-8 JSON

    // plug-in -> UI
    SPVFD: 0x80,          // i32 paramIdx, f64 normalizedValue
    SCVFD: 0x81,          // i32 ctrlTag, f64 normalizedValue
    SCMFD: 0x82,          // i32 ctrlTag, i32 msgTag, bytes
    SAMFD: 0x83,          // i32 msgTag, bytes
    SMMFD: 0x84,          // u8 status, u8 data1, u8 data2
    SSMFD: 0x85,          // bytes
    STATE: 0x86,          // bytes: the plug-in's state, as SerializeState() writes it
    EVAL_JS: 0xA0         // UTF-8 JavaScript
  });

  function toBytes(data) {
    if (data instanceof Uint8Array) return data;
    if (ArrayBuffer.isView(data)) return new Uint8Array(data.buffer, data.byteOffset, data.byteLength);
    return new Uint8Array(data);
  }

  /** Makes a message: its type, a fixed part that write() fills, and then any bytes */
  function make(type, fixedSize, write, bytes) {
    const tail = bytes ? toBytes(bytes) : null;
    const buffer = new ArrayBuffer(1 + fixedSize + (tail ? tail.length : 0));
    const view = new DataView(buffer);

    view.setUint8(0, type);
    if (write) write(view);
    if (tail) new Uint8Array(buffer).set(tail, 1 + fixedSize);

    return buffer;
  }

  /** The messages that a UI sends, each as an ArrayBuffer */
  const encode = Object.freeze({
    uiReady: () => make(Msg.UI_READY, 1, v => v.setUint8(1, VERSION)),
    uiTick: () => make(Msg.UI_TICK, 0),
    paramValue: (paramIdx, normalizedValue) => make(Msg.SPVFUI, 12, v => {
      v.setInt32(1, paramIdx, true);
      v.setFloat64(5, normalizedValue, true);
    }),
    beginParamChange: paramIdx => make(Msg.BPCFUI, 4, v => v.setInt32(1, paramIdx, true)),
    endParamChange: paramIdx => make(Msg.EPCFUI, 4, v => v.setInt32(1, paramIdx, true)),
    midi: (status, data1, data2) => make(Msg.SMMFUI, 3, v => {
      v.setUint8(1, status);
      v.setUint8(2, data1);
      v.setUint8(3, data2);
    }),
    sysex: bytes => make(Msg.SSMFUI, 0, null, bytes),
    arbitraryMsg: (msgTag, ctrlTag, bytes) => make(Msg.SAMFUI, 8, v => {
      v.setInt32(1, msgTag, true);
      v.setInt32(5, ctrlTag, true);
    }, bytes),
    editorResize: (width, height) => make(Msg.EDITOR_RESIZE, 8, v => {
      v.setUint32(1, width, true);
      v.setUint32(5, height, true);
    }),
    json: text => make(Msg.JSON_FROM_UI, 0, null, new TextEncoder().encode(text))
  });

  /** Reads a message from the plug-in. Returns null for one that isn't */
  function decode(buffer) {
    const view = new DataView(buffer);
    const size = view.byteLength;

    if (!size) return null;

    const type = view.getUint8(0);
    const rest = offset => new Uint8Array(buffer, offset);

    switch (type) {
      case Msg.SPVFD:
        return size < 13 ? null : { type, paramIdx: view.getInt32(1, true), value: view.getFloat64(5, true) };
      case Msg.SCVFD:
        return size < 13 ? null : { type, ctrlTag: view.getInt32(1, true), value: view.getFloat64(5, true) };
      case Msg.SCMFD:
        return size < 9 ? null : { type, ctrlTag: view.getInt32(1, true), msgTag: view.getInt32(5, true), data: rest(9) };
      case Msg.SAMFD:
        return size < 5 ? null : { type, msgTag: view.getInt32(1, true), data: rest(5) };
      case Msg.SMMFD:
        return size < 4 ? null : { type, status: view.getUint8(1), data1: view.getUint8(2), data2: view.getUint8(3) };
      case Msg.SSMFD:
      case Msg.STATE:
        return { type, data: rest(1) };
      case Msg.EVAL_JS:
        return { type, script: new TextDecoder().decode(rest(1)) };
      default:
        return null;
    }
  }

  /**
   * Connects the page to the plug-in, through the host that is showing it.
   * @param {function(Object)} onMessage Gets each message from the plug-in, as decode() reads it
   * @returns {{send: function(ArrayBuffer), close: function()}}
   */
  function connect(onMessage) {
    const host = window.parent;

    // The page can't know which origin a host has, so what it checks is that a message is from
    // the window that is showing it. (A host that is not a page shows this one as the top window,
    // and its messages have no source.)
    const isFromHost = e => e.source === host || (host === window && !e.source);

    const listener = e => {
      if (!isFromHost(e)) return;

      let data = e.data;

      if (ArrayBuffer.isView(data)) data = data.buffer.slice(data.byteOffset, data.byteOffset + data.byteLength);
      if (!(data instanceof ArrayBuffer)) return;

      const msg = decode(data);

      if (msg) onMessage(msg);
    };

    window.addEventListener('message', listener);

    return {
      send: buffer => host.postMessage(buffer, '*'),
      close: () => window.removeEventListener('message', listener)
    };
  }

  globalThis.IPlugWclapProtocol = Object.freeze({ VERSION, Msg, encode, decode, connect });
})();
