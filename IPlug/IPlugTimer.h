/*
 ==============================================================================
 
 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers. 
 
 See LICENSE.txt for  more info.
 
 ==============================================================================
*/


#pragma once

/** @file
 * @brief Platform timer primitives. Linux worker timers require explicit main-thread dispatch for UI work.
 * The interface is partially based on the api of Steinberg's timer.cpp from the VST3_SDK for compatibility,
 * base/source/timer.cpp, so thanks to them 
 * */

#include <cstring>
#include <stdint.h>
#include <cstring>
#include <cmath>
#include <functional>
#include "ptrlist.h"
#include "mutex.h"

#include "IPlugPlatform.h"

#if defined OS_MAC || defined OS_IOS
#include <CoreFoundation/CoreFoundation.h>
#elif defined WCLAP_API
// A WCLAP is a standalone WASM module: there is no JS event loop to run a timer on
#elif defined OS_WEB
#include <emscripten/html5.h>
#elif defined OS_LINUX
#include <memory>
#include <pthread.h>
#endif

BEGIN_IPLUG_NAMESPACE

/** Base class for timer */
struct Timer
{
  Timer() = default;
  Timer(const Timer&) = delete;
  Timer& operator=(const Timer&) = delete;
  
  using ITimerFunction = std::function<void(Timer& t)>;

  /** On Linux, callbacks run on a worker; returns nullptr if that worker cannot be created.
   * A callback may stop or destroy its own timer. External Stop() waits for the worker to exit. */
  static Timer* Create(ITimerFunction func, uint32_t intervalMs);
  virtual ~Timer() {};
  virtual void Stop() = 0;
};

#if defined OS_MAC || defined OS_IOS

class Timer_impl : public Timer
{
public:
  
  Timer_impl(ITimerFunction func, uint32_t intervalMs);
  ~Timer_impl();
  
  void Stop() override;
  static void TimerProc(CFRunLoopTimerRef timer, void *info);
  
private:
  CFRunLoopTimerRef mOSTimer;
  ITimerFunction mTimerFunc;
  uint32_t mIntervalMs;
};
#elif defined OS_WIN
class Timer_impl : public Timer
{
public:
  Timer_impl(ITimerFunction func, uint32_t intervalMs);
  ~Timer_impl();
  void Stop() override;
  static void CALLBACK TimerProc(HWND hwnd, UINT uMsg, UINT_PTR idEvent, DWORD dwTime);
  
private:
  static WDL_Mutex sMutex;
  static WDL_PtrList<Timer_impl> sTimers;
  UINT_PTR ID = 0;
  ITimerFunction mTimerFunc;
  uint32_t mIntervalMs;
};
#elif defined WCLAP_API
/** A timer that never fires. A WCLAP has no event loop of its own: IPlugWCLAP is ticked by its UI instead. */
class Timer_impl : public Timer
{
public:
  void Stop() override {}
};
#elif defined OS_WEB
class Timer_impl : public Timer
{
public:
  Timer_impl(ITimerFunction func, uint32_t intervalMs);
  ~Timer_impl();
  void Stop() override;
  static void TimerProc(void *userData);
  
private:
  long ID = 0;
  ITimerFunction mTimerFunc;
};
#elif defined OS_LINUX
class Timer_impl : public Timer
{
public:
  ~Timer_impl();
  void Stop() override;

private:
  friend struct Timer;
  Timer_impl(ITimerFunction func, uint32_t intervalMs);
  bool Start();
  static void* ThreadProc(void* pParam);
  struct State;
  std::shared_ptr<State> mState;
};
#endif

END_IPLUG_NAMESPACE
