#pragma once

#include "IPlug_include_in_plug_hdr.h"
#include "ISender.h"
#include "ShowcaseDSP.h"

const int kNumPresets = 1;

enum EParams
{
  kGain = 0,
  kSource,
  kFilterMode,
  kCutoff,
  kResonance,
  kDrive,
  kWidth,
  kDelayTime,
  kFeedback,
  kMix,
  kNumParams
};

enum EControlTags
{
  kTagSpectrum = 0,
  kTagScope,
  kTagMeter
};

using namespace iplug;

class IPlugMGFX final : public Plugin
{
public:
  static constexpr int kFFTSize = 4096;
  static constexpr int kScopeSize = 256;
  using SpectrumSender = ISpectrumSender<2, 32, kFFTSize>;
  using ScopeSender = IBufferSender<2, 64, kScopeSize>;
  using MeterSender = IPeakAvgSender<2>;

  IPlugMGFX(const InstanceInfo& info);

  // The parameters, then the size of the editor
  bool SerializeState(IByteChunk& chunk) const override { return SerializeParams(chunk) && SerializeEditorState(chunk); }
  int UnserializeState(const IByteChunk& chunk, int startPos) override
  {
    const int pos = UnserializeParams(chunk, startPos);
    return pos < 0 ? pos : UnserializeEditorState(chunk, pos);
  }

#if IPLUG_EDITOR // http://bit.ly/2S64BDd
  void SendControlMsgFromDelegate(int ctrlTag, int msgTag, int dataSize, const void* pData) override;

private:
  std::unique_ptr<MGFXEditorUI> LayoutUI(mgfx::WidgetContext& ctx, float w, float h);
#endif

#if IPLUG_DSP // http://bit.ly/2S64BDd
public:
  void ProcessBlock(sample** inputs, sample** outputs, int nFrames) override;
  void OnReset() override;
  void OnIdle() override;

private:
  ShowcaseDSP mDSP;
  SpectrumSender mSpectrumSender {kFFTSize, 4, SpectrumSender::EWindowType::Hann, SpectrumSender::EOutputType::MagPhase};
  ScopeSender mScopeSender {-100., kScopeSize};
  MeterSender mMeterSender {-100., true, 10.f, 0.f, 10.f, 0.f};
#endif
};
