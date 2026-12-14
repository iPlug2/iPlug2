// This file is part of the iPlug 2 library. See LICENSE.txt for more info.
#include "IGraphicsWin.h"
#include "IGraphicsEditorDelegate.h"
#include "IControls.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <psapi.h>
#ifndef IGRAPHICS_GL
  #include <d2d1_1.h>
  #include <dxgi.h>
  #include <wrl/client.h>
#endif

using namespace iplug;
using namespace igraphics;
using Clock = std::chrono::steady_clock;

float GetScaleForHWND(HWND) { return 1.f; }
static const char* const scenes[] = {"48 dials", "1000 arcs", "200 PNGs", "4 SVGs"};

struct Delegate : IGEditorDelegate
{
  Delegate()
    : IGEditorDelegate(1)
  {
  }
  void BeginInformHostOfParamChangeFromUI(int) override {}
  void EndInformHostOfParamChangeFromUI(int) override {}
  int mScene = 0, mFrames = 0, mLabels = 0;
  IBitmap mPng;
  ISVG mSvg{nullptr};
  IRECT mRects[1000];
  IColor mColors[1000];

  void LayoutUI(IGraphics* pGraphics) override
  {
    if (pGraphics->NControls())
      return;
    if (!pGraphics->LoadFont("Roboto-Regular", "fonts/Roboto-Regular.ttf"))
      exit(2);
    mPng = pGraphics->LoadBitmap("img/smiley.png");
    mSvg = pGraphics->LoadSVG("img/23.svg");
    if (!mPng.IsValid() || !mSvg.IsValid())
      exit(3);
    srand(12345);
    for (int i = 0; i < 1000; ++i)
    {
      mRects[i] = pGraphics->GetBounds().GetRandomSubRect();
      mColors[i] = IColor::GetRandomColor();
    }
    pGraphics->AttachPanelBackground(IColor(255, 32, 34, 41));
    pGraphics->AttachControl(new ILambdaControl(pGraphics->GetBounds(), [this](ILambdaControl*, IGraphics& g, IRECT& r) {
      float phase = (++mFrames % 240) * 0.02617994f;
      if (mScene == 0)
      {
        for (int i = 0; i < 48; ++i)
        {
          float x = 64 + 128 * (i % 8), y = 51 + 128 * (i / 8);
          g.FillCircle(IColor(255, 51, 55, 66), x, y, 37);
          g.DrawArc(COLOR_GRAY, x, y, 40, -135, 135, nullptr, 4);
          g.DrawArc(IColor(255, 111, 214, 208), x, y, 40, -135, 130 * sinf(phase + i), nullptr, 4);
          char value[32];
          const char* text = "Level";
          if (mLabels)
          {
            snprintf(value, sizeof(value), "%d", mLabels == 1 ? i : mFrames * 48 + i);
            text = value;
          }
          g.DrawText(IText(16, COLOR_WHITE), text, IRECT(x - 60, y + 44, x + 60, y + 68));
        }
      }
      else if (mScene == 1)
      {
        for (int i = 0; i < 1000; ++i)
        {
          const auto& a = mRects[i];
          g.DrawArc(mColors[i], a.MW(), a.MH(), std::max(1.f, std::max(a.W(), a.H()) * 0.5f), i % 360, i % 360 + 175 + 25 * sinf(phase), nullptr, 5);
        }
      }
      else if (mScene == 2)
      {
        for (int i = 0; i < 200; ++i)
          g.DrawFittedBitmap(mPng, mRects[i].GetTranslated(4 * sinf(phase), 0));
      }
      else
        for (int i = 0; i < 4; ++i)
          g.DrawSVG(mSvg, r.GetGridCell(i, 2, 2).GetPadded(-10 + 5 * sinf(phase)));
    }));
  }
};

int main(int argc, char** argv)
{
  if (argc < 3 || argc > 4 || atoi(argv[1]) < 0 || !(atof(argv[2]) > 0.))
  {
    fprintf(stderr, "Usage: benchmark trial seconds [paced|labels|capture-file]\n");
    return 1;
  }
  const bool paced = argc == 4 && !strcmp(argv[3], "paced");
  const bool labels = argc == 4 && !strcmp(argv[3], "labels");
  SetProcessDPIAware();
  int trial = atoi(argv[1]);
  double seconds = atof(argv[2]);

  struct Apartment
  {
    HRESULT mResult = CoInitialize(nullptr);
    ~Apartment() { if (SUCCEEDED(mResult)) CoUninitialize(); }
  } apartment;
  if (FAILED(apartment.mResult))
    return 18;

  Delegate d;
  IGraphicsWin g(d, 1024, 768, 60, 1.f);
  auto instance = GetModuleHandle(nullptr);
  g.SetWinModuleHandle(instance);
  HWND parent = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"IGraphics benchmark", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 1024, 768, nullptr, nullptr, instance, nullptr);
  if (!parent)
    return 4;
  HWND child = (HWND)g.OpenWindow(parent);
  if (!child || !g.GetDrawContext())
    return 4;
  // Drive full WM_PAINT updates synchronously instead of using IGraphicsWin's timer.
  KillTimer(child, 2);
  ShowWindow(parent, SW_SHOWNOACTIVATE);
  RECT rc;
  GetClientRect(child, &rc);
  fprintf(stderr, "%s %ldx%ld ", g.GetDrawingAPIStr(), rc.right, rc.bottom);
  if (rc.right != 1024 || rc.bottom != 768)
    return 5;
#ifdef IGRAPHICS_GL
  const char* api = "NanoVG";
  {
    IGraphics::ScopedGLContext ctx(&g);
    fprintf(stderr, "%s ", glGetString(GL_RENDERER));
    auto interval = (BOOL(WINAPI*)(int))wglGetProcAddress("wglSwapIntervalEXT");
    fprintf(stderr, "swap0=%d\n", interval && interval(0));
  }
#else
  const char* api = "D2D";
#endif

  auto paint = [&] {
    MSG msg;
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
    {
      if (msg.message == WM_QUIT)
        exit(6);
      DispatchMessage(&msg);
    }
    int before = d.mFrames;
    RedrawWindow(child, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    if (d.mFrames != before + 1)
      exit(7);
  };
  paint();
#ifndef IGRAPHICS_GL
  {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID2D1Image> img;
    ComPtr<ID2D1Bitmap1> bmp;
    ComPtr<IDXGISurface> surface;
    ComPtr<IDXGIDevice> device;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    ((ID2D1DeviceContext*)g.GetDrawContext())->GetTarget(&img);
    if (!img || FAILED(img.As(&bmp)) || FAILED(bmp->GetSurface(&surface)) || FAILED(surface->GetDevice(IID_PPV_ARGS(&device))) || FAILED(device->GetAdapter(&adapter)))
      return 8;
    adapter->GetDesc(&desc);
    fprintf(stderr, "%ls\n", desc.Description);
  }
  if (argc > 3 && !paced && !labels)
  {
    using Microsoft::WRL::ComPtr;
    // Capture three phases per scene as BGRA for comparisons between D2D builds.
    FILE* out = fopen(argv[3], "wbx");
    if (!out)
      return 12;
    for (int scene = 0; scene < 4; ++scene)
    {
      d.mScene = scene;
      for (int frame : {0, 60, 120})
      {
        d.mFrames = frame;
        paint();
        auto* dc = static_cast<ID2D1DeviceContext*>(g.GetDrawContext());
        ComPtr<ID2D1Image> img;
        ComPtr<ID2D1Bitmap1> bitmap, staging;
        dc->GetTarget(&img);
        if (!img || FAILED(img.As(&bitmap)))
          return 13;
        auto props = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_CPU_READ | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, bitmap->GetPixelFormat());
        D2D1_MAPPED_RECT map{};
        if (FAILED(dc->CreateBitmap(bitmap->GetPixelSize(), nullptr, 0, &props, &staging)) || FAILED(staging->CopyFromBitmap(nullptr, bitmap.Get(), nullptr))
            || FAILED(staging->Map(D2D1_MAP_OPTIONS_READ, &map)))
          return 14;
        for (int y = 0; y < 768; ++y)
          if (fwrite(map.bits + y * map.pitch, 4, 1024, out) != 1024)
            return 17;
        staging->Unmap();
      }
    }
    if (fclose(out))
      return 17;
    g.CloseWindow();
    DestroyWindow(parent);
    return 0;
  }
#endif

  const int scenesToRun = paced ? 1 : labels ? 2 : 4;
  for (int n = 0; n < scenesToRun; ++n)
  {
    d.mScene = (paced || labels) ? 0 : (n + trial) % 4;
    d.mLabels = labels ? 1 + (n + trial) % 2 : 0;
    const char* name = d.mLabels == 1 ? "48 distinct" : d.mLabels == 2 ? "48 changing" : scenes[d.mScene];
    HANDLE timer = paced ? CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS) : nullptr;
    if (paced && !timer)
      return 15;
    auto start = Clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(Clock::now() - start).count(); };
    auto waitUntil = [&](double deadline) {
      double delay = deadline - elapsed();
      if (delay <= 0)
        return;
      LARGE_INTEGER due;
      due.QuadPart = -std::max(1LL, (long long)(delay * 1.e7));
      if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE))
        exit(16);
      WaitForSingleObject(timer, INFINITE);
    };
    if (paced)
      for (int f = 1; f <= 60; ++f)
      {
        paint();
        waitUntil(f / 60.);
      }
    else
      while (elapsed() < 0.75)
        paint();
    d.mFrames = 0;
    int count = 0, samples = 0;
    double ws = 0, commit = 0, next = 0;
    start = Clock::now();
    do
    {
      paint();
      ++count;
      if (elapsed() >= next)
      {
        PROCESS_MEMORY_COUNTERS_EX mem{};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&mem, sizeof(mem)))
          return 9;
        ws += mem.WorkingSetSize / 1048576.;
        commit += mem.PrivateUsage / 1048576.;
        ++samples;
        next += 0.1;
      }
      if (paced)
        waitUntil(count / 60.);
    } while (paced ? count < int(seconds * 60) : elapsed() < seconds);
    double duration = elapsed();
    if (timer)
      CloseHandle(timer);
#ifdef IGRAPHICS_GL
    {
      IGraphics::ScopedGLContext ctx(&g);
      if (glGetError() != GL_NO_ERROR)
        return 10;
    }
#else
    {
      Microsoft::WRL::ComPtr<ID2D1Image> target;
      ((ID2D1DeviceContext*)g.GetDrawContext())->GetTarget(&target);
      if (!target)
        return 11;
    }
#endif
    printf("%s,%d,%s,%d,%.5f,%.2f,%.2f,%.2f\n", api, trial, name, count, duration, count / duration, ws / samples, commit / samples);
    fflush(stdout);
  }

  g.CloseWindow();
  DestroyWindow(parent);
  return 0;
}
