/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#ifndef __IGRAPHICS_SRC_INC__
#define __IGRAPHICS_SRC_INC__

/**
 * @file IGraphics_include_in_plug_hdr.h
 * @brief IGraphics source include
 * Include this file in the main cpp file if using IGraphics outside a plugin context
 */

#include "IPlugPlatform.h"

#ifndef NO_IGRAPHICS

  #if defined OS_WEB

  #include <emscripten.h>
  #include <emscripten/bind.h>
  #include <vector>
  #include <algorithm>

  // Instance registry for multi-instance support (Shadow DOM / web components)
  std::vector<iplug::igraphics::IGraphicsWeb*> gGraphicsInstances;

  void RegisterGraphicsInstance(iplug::igraphics::IGraphicsWeb* pGraphics)
  {
    gGraphicsInstances.push_back(pGraphics);
  }

  void UnregisterGraphicsInstance(iplug::igraphics::IGraphicsWeb* pGraphics)
  {
    gGraphicsInstances.erase(
      std::remove(gGraphicsInstances.begin(), gGraphicsInstances.end(), pGraphics),
      gGraphicsInstances.end()
    );
  }

  void StartMainLoopTimer()
  {
    emscripten_set_main_loop(iplug::igraphics::IGraphicsWeb::OnMainLoopTimer, 0, 1);
  }

  // Scale fixed-size UIs down so they fit in a width x height (CSS px) area,
  // e.g. on a phone. Never scales above 1. Returns false if no IGraphics
  // instance exists yet, so the caller can retry.
  static bool ScaleUIToFit(int width, int height)
  {
    using namespace iplug::igraphics;

    if (gGraphicsInstances.empty() || width <= 0 || height <= 0)
      return false;

    for (IGraphicsWeb* pGraphics : gGraphicsInstances)
    {
      const float scaleX = static_cast<float>(width) / static_cast<float>(pGraphics->Width());
      const float scaleY = static_cast<float>(height) / static_cast<float>(pGraphics->Height());
      const float scale = std::min(1.0f, std::min(scaleX, scaleY));

      // The default minimum draw scale (0.5) is too large for a phone screen,
      // so allow going below it only as far as this fit needs.
      pGraphics->SetScaleConstraints(std::min(scale, static_cast<float>(DEFAULT_MIN_DRAW_SCALE)),
                                     static_cast<float>(DEFAULT_MAX_DRAW_SCALE));

      // Resize() returns early if neither the size nor the scale changed
      pGraphics->Resize(pGraphics->Width(), pGraphics->Height(), scale, false);
    }

    return true;
  }

  EMSCRIPTEN_BINDINGS(IGraphicsWebScaleToFit) {
    emscripten::function("ScaleUIToFit", &ScaleUIToFit);
  }

  #elif defined OS_WIN
  extern HINSTANCE gHINSTANCE;
  #endif

  BEGIN_IPLUG_NAMESPACE
  BEGIN_IGRAPHICS_NAMESPACE

  #if defined OS_WIN
  IGraphics* MakeGraphics(IGEditorDelegate& dlg, int w, int h, int fps = 0, float scale = 1.)
  {
    IGraphicsWin* pGraphics = new IGraphicsWin(dlg, w, h, fps, scale);
    pGraphics->SetWinModuleHandle(gHINSTANCE);
    return pGraphics;
  }
  #elif defined OS_MAC
  IGraphics* MakeGraphics(IGEditorDelegate& dlg, int w, int h, int fps = 0, float scale = 1.)
  {
    IGraphicsMac* pGraphics = new IGraphicsMac(dlg, w, h, fps, scale);
    pGraphics->SetBundleID(BUNDLE_ID);
    pGraphics->SetAppGroupID(APP_GROUP_ID);
    pGraphics->SetSharedResourcesSubPath(SHARED_RESOURCES_SUBPATH);
    
    return pGraphics;
  }
  #elif defined OS_IOS
  IGraphics* MakeGraphics(IGEditorDelegate& dlg, int w, int h, int fps = 0, float scale = 1.)
  {
    IGraphicsIOS* pGraphics = new IGraphicsIOS(dlg, w, h, fps, scale);
    pGraphics->SetBundleID(BUNDLE_ID);
    pGraphics->SetAppGroupID(APP_GROUP_ID);

    return pGraphics;
  }
  #elif defined OS_WEB
  IGraphics* MakeGraphics(IGEditorDelegate& dlg, int w, int h, int fps = 0, float scale = 1., emscripten::val canvas = emscripten::val::undefined())
  {
    IGraphicsWeb* pGraphics = new IGraphicsWeb(dlg, w, h, fps, scale, canvas);
    RegisterGraphicsInstance(pGraphics);
    return pGraphics;
  }
  #elif defined OS_LINUX
  IGraphics* MakeGraphics(IGEditorDelegate& dlg, int w, int h, int fps = 0, float scale = 1.)
  {
    return new IGraphicsLinux(dlg, w, h, fps, scale);
  }
  #else
    #error "No OS defined!"
  #endif

  END_IGRAPHICS_NAMESPACE
  END_IPLUG_NAMESPACE

#endif //NO_IGRAPHICS

#endif //__IGRAPHICS_SRC_INC__
