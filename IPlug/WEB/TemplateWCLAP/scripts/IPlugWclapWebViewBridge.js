/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

/**
 * Gives the pages of an iPlug2 plug-in's WebView UI what they expect of the web view they are in,
 * where the plug-in is a WCLAP and the web view is the WCLAP host's.
 *
 * The page sends messages to the plug-in with IPlugSendMsg(), and the plug-in runs JavaScript in
 * the page (calling the SPVFD(), SAMFD() etc. that the page defines), as with any iPlug2 web view.
 * Here both go through the host, as messages to and from the plug-in's WebViewEditorDelegate.
 *
 * The build adds this to each of the plug-in's pages, ahead of the page's own scripts, with
 * IPlugWclapProtocol.js in front of it.
 */
(function () {
  'use strict';

  // The plug-in has no timer of its own: the page ticks it, which runs its OnIdle() and brings
  // what it has queued for the UI. This is the default IDLE_TIMER_RATE.
  const TICK_INTERVAL_MS = 20;

  const Protocol = IPlugWclapProtocol;
  let ready = false;

  const link = Protocol.connect(msg => {
    // Until the page has loaded there is nothing for a script to call, and the plug-in may think
    // that an earlier page is still there
    if (msg.type !== Protocol.Msg.EVAL_JS || !ready) return;

    try {
      (0, eval)(msg.script); // in the page's global scope, as a web view would
    } catch (err) {
      console.error('IPlug: a script from the plug-in failed', err, msg.script);
    }
  });

  window.IPlugSendMsg = message => {
    link.send(Protocol.encode.json(JSON.stringify(message)));
  };

  function forwardKeyEvent(e, isUp) {
    const active = document.activeElement;

    if (active && active.type === 'text') return;

    window.IPlugSendMsg({
      msg: 'SKPFUI',
      keyCode: e.keyCode,
      utf8: e.key,
      S: e.shiftKey,
      C: e.ctrlKey,
      A: e.altKey,
      isUp
    });
  }

  document.addEventListener('keydown', e => forwardKeyEvent(e, false));
  document.addEventListener('keyup', e => forwardKeyEvent(e, true));

  function onLoaded() {
    ready = true;

    // The plug-in answers with its parameters and their values (WebViewEditorDelegate::OnWebContentLoaded())
    link.send(Protocol.encode.uiReady());
    setInterval(() => link.send(Protocol.encode.uiTick()), TICK_INTERVAL_MS);
  }

  if (document.readyState === 'complete') {
    onLoaded();
  } else {
    window.addEventListener('load', onLoaded, { once: true });
  }
})();
