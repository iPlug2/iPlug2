#include "IPlugMGFX.h"
#include "IPlug_include_in_plug_src.h"

#if IPLUG_EDITOR
#include <fstream>
#include <iterator>
#include <vector>

#include "IPlugPaths.h"
#include "ShowcaseUI.h"
#endif

IPlugMGFX::IPlugMGFX(const InstanceInfo& info)
: iplug::Plugin(info, MakeConfig(kNumParams, kNumPresets))
{
  GetParam(kGain)->InitGain("Output", 0., -60., 12., 0.1);
  GetParam(kSource)->InitEnum("Source", 0, {"Input", "Demo synth"});
  GetParam(kFilterMode)->InitEnum("Filter mode", 0, {"Low", "Band", "High"});
  GetParam(kCutoff)->InitFrequency("Cutoff", 6000., 30., 18000., 1.);
  GetParam(kResonance)->InitDouble("Resonance", 3., -6., 24., 0.1, "dB");
  GetParam(kDrive)->InitPercentage("Drive", 0.);
  GetParam(kWidth)->InitPercentage("Width", 100., 0., 200.);
  GetParam(kDelayTime)->InitDouble("Time", 350., 20., 1000., 1., "ms");
  GetParam(kFeedback)->InitPercentage("Feedback", 35., 0., 90.);
  GetParam(kMix)->InitPercentage("Delay mix", 0.);

#if IPLUG_EDITOR
  mLayoutFunc = [this](mgfx::WidgetContext& ctx, float w, float h) { return LayoutUI(ctx, w, h); };
  mCornerResizer = true;
#endif
}

#if IPLUG_EDITOR
static_assert(showcase::Analysis::kNumBins * 2 == IPlugMGFX::kFFTSize);

void IPlugMGFX::SendControlMsgFromDelegate(int ctrlTag, int msgTag, int dataSize, const void* pData)
{
  if (auto* pUI = static_cast<showcase::UI*>(GetMGFXEditorUI()))
  {
    if (ctrlTag == kTagSpectrum)
    {
      const auto& d = *static_cast<const ISenderData<2, SpectrumSender::TDataPacket>*>(pData);
      for (int c = 0; c < 2; c++) pUI->SetSpectrum(c, d.vals[c].data(), GetSampleRate());
    }
    else if (ctrlTag == kTagScope)
    {
      const auto& d = *static_cast<const ISenderData<2, ScopeSender::TDataPacket>*>(pData);
      pUI->PushScope(d.vals[0].data(), d.vals[1].data(), kScopeSize);
    }
    else if (ctrlTag == kTagMeter)
    {
      const auto& d = *static_cast<const ISenderData<2, std::pair<float, float>>*>(pData);
      for (int c = 0; c < 2; c++) pUI->SetLevel(c, std::get<0>(d.vals[c]), std::get<1>(d.vals[c]));
    }
  }

  Plugin::SendControlMsgFromDelegate(ctrlTag, msgTag, dataSize, pData);
}

std::unique_ptr<MGFXEditorUI> IPlugMGFX::LayoutUI(mgfx::WidgetContext& ctx, float w, float h)
{
  WDL_String fontPath;
  if (LocateResource(ROBOTO_FN, "ttf", fontPath, GetBundleID(), nullptr, nullptr) != EResourceLocation::kNotFound)
  {
    std::ifstream file(fontPath.Get(), std::ios::binary);
    const std::vector<char> data {std::istreambuf_iterator<char>(file), {}};
    mgfx::Canvas2D::registerFont(data.data(), data.size(), "Roboto");
  }

  WDL_String buildInfoStr;
  GetBuildInfoStr(buildInfoStr, __DATE__, __TIME__);

  const showcase::ParamIndices params {kGain, kSource, kFilterMode, kCutoff, kResonance, kDrive, kWidth, kDelayTime, kFeedback, kMix};
  return std::make_unique<showcase::UI>(ctx, w, h, params, buildInfoStr.Get());
}
#endif

#if IPLUG_DSP
void IPlugMGFX::OnReset()
{
  mDSP.Reset(GetSampleRate());
  mMeterSender.Reset(GetSampleRate());
}

void IPlugMGFX::OnIdle()
{
  mSpectrumSender.TransmitData(*this);
  mScopeSender.TransmitData(*this);
  mMeterSender.TransmitData(*this);
}

void IPlugMGFX::ProcessBlock(sample** inputs, sample** outputs, int nFrames)
{
  ShowcaseDSP::Settings settings;
  settings.demo = GetParam(kSource)->Int() == 1;
  settings.filterMode = GetParam(kFilterMode)->Int();
  settings.cutoffHz = GetParam(kCutoff)->Value();
  settings.resonanceDB = GetParam(kResonance)->Value();
  settings.drive = GetParam(kDrive)->Value() / 100.;
  settings.width = GetParam(kWidth)->Value() / 100.;
  settings.delayMs = GetParam(kDelayTime)->Value();
  settings.feedback = GetParam(kFeedback)->Value() / 100.;
  settings.mix = GetParam(kMix)->Value() / 100.;
  settings.gain = GetParam(kGain)->DBToAmp();

  const int nOut = NOutChansConnected();
  mDSP.Process(inputs, outputs, NInChansConnected(), nOut, nFrames, settings);

  if (nOut > 0)
  {
    sample* meters[] = {outputs[0], outputs[nOut > 1 ? 1 : 0]};
    mSpectrumSender.ProcessBlock(meters, nFrames, kTagSpectrum, 2);
    mScopeSender.ProcessBlock(meters, nFrames, kTagScope, 2);
    mMeterSender.ProcessBlock(meters, nFrames, kTagMeter, 2);
  }
}
#endif
