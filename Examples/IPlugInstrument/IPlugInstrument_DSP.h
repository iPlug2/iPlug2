#pragma once

#include "MidiSynth.h"
#include "Oscillator.h"
#include "ADSREnvelope.h"
#include "Smoothers.h"
#include "LFO.h"

#include <algorithm>
#include <atomic>
#include <cassert>

using namespace iplug;

enum EModulations
{
  kModGainSmoother = 0,
  kModSustainSmoother,
  kModLFO,
  kNumModulations,
};

template<typename T>
class IPlugInstrumentDSP
{
public:
#pragma mark - Voice
  class Voice : public SynthVoice
  {
  public:
    Voice()
    : mAMPEnv("gain", [&](){ mOSC.Reset(); mTimbreOSC.Reset(); }) // capture ok on RT thread?
    {
//      DBGMSG("new Voice: %i control inputs.\n", static_cast<int>(mInputs.size()));
    }

    bool GetBusy() const override
    {
      return mAMPEnv.GetBusy();
    }

    void Trigger(double level, bool isRetrigger) override
    {
      mOSC.Reset();
      mTimbreOSC.Reset();
      
      if(isRetrigger)
        mAMPEnv.Retrigger(level);
      else
        mAMPEnv.Start(level);
    }
    
    void Release() override
    {
      mAMPEnv.Release();
    }

    void ProcessSamplesAccumulating(T** inputs, T** outputs, int nInputs, int nOutputs, int startIdx, int nFrames) override
    {
      // inputs to the synthesizer can just fetch a value every block, like this:
//      double gate = mInputs[kVoiceControlGate].endValue;
      double pitch = mInputs[kVoiceControlPitch].endValue;
      double pitchBend = mInputs[kVoiceControlPitchBend].endValue;

      // or write the entire control ramp to a buffer, like this, to get sample-accurate ramps:
      mInputs[kVoiceControlTimbre].Write(mTimbreBuffer.Get(), startIdx, nFrames);
      mInputs[kVoiceControlPressure].Write(mPressureBuffer.Get(), startIdx, nFrames);
      
      // convert from "1v/oct" pitch space to frequency in Hertz
      double osc1Freq = 440. * pow(2., pitch + pitchBend + inputs[kModLFO][0]);
      
      // make sound output for each output channel
      for(auto i = startIdx; i < startIdx + nFrames; i++)
      {
        // The three dimensions of an MPE note each do one thing that is easy to hear, and to measure:
        // pitch bend moves the oscillator, timbre (CC74) fades in a third harmonic, and pressure
        // (channel aftertouch) raises the level, by 6dB at full pressure.
        const T timbre = mTimbreBuffer.Get()[i] * kTimbreHarmonicGain;
        const T pressure = 1. + mPressureBuffer.Get()[i];
        outputs[0][i] += (mOSC.Process(osc1Freq) + mTimbreOSC.Process(osc1Freq * kTimbreHarmonic) * timbre) * mAMPEnv.Process(inputs[kModSustainSmoother][i]) * pressure * mGain;
        outputs[1][i] = outputs[0][i];
      }
    }

    /** Fills in what the UI shows for this voice. Called on the audio thread, after the voices are processed. */
    void GetState(IPlugInstrumentVoiceState& state) const
    {
      state.busy = GetBusy();
      state.zone = mZone;
      state.channel = mChannel;
      // without the LFO, which modulates the pitch of every voice alike
      state.note = static_cast<float>(69. + 12. * (mInputs[kVoiceControlPitch].endValue + mInputs[kVoiceControlPitchBend].endValue));
      state.pressure = static_cast<float>(mInputs[kVoiceControlPressure].endValue);
      state.timbre = static_cast<float>(mInputs[kVoiceControlTimbre].endValue);
    }

    void SetSampleRateAndBlockSize(double sampleRate, int blockSize) override
    {
      mOSC.SetSampleRate(sampleRate);
      mAMPEnv.SetSampleRate(sampleRate);
      
      mTimbreOSC.SetSampleRate(sampleRate);
      mTimbreBuffer.Resize(blockSize);
      mPressureBuffer.Resize(blockSize);
    }

    void SetProgramNumber(int pgm) override
    {
      //TODO:
    }

    // this is called by the VoiceAllocator to set generic control values.
    void SetControl(int controlNumber, float value) override
    {
      //TODO:
    }

  public:
    static constexpr double kTimbreHarmonic = 3.; // the harmonic that timbre fades in
    static constexpr double kTimbreHarmonicGain = 0.5; // its level, relative to the fundamental, at full timbre

    FastSinOscillator<T> mOSC;
    FastSinOscillator<T> mTimbreOSC;
    ADSREnvelope<T> mAMPEnv;

  private:
    WDL_TypedBuf<float> mTimbreBuffer;
    WDL_TypedBuf<float> mPressureBuffer;
  };

public:
#pragma mark -
  /** @param nVoices The number of voices for zone 0, which plays all notes in basic MIDI mode, and the notes of the lower zone in MPE mode
   * @param nUpperZoneVoices The number of voices for zone 1, which only plays the notes of the MPE upper zone */
  IPlugInstrumentDSP(int nVoices, int nUpperZoneVoices = 0)
  {
    assert(nVoices + nUpperZoneVoices <= kMaxDisplayVoices);

    for (auto i = 0; i < nVoices; i++)
    {
      // add a voice to Zone 0.
      mSynth.AddVoice(new Voice(), 0);
    }

    for (auto i = 0; i < nUpperZoneVoices; i++)
    {
      // add a voice to Zone 1. A note is only played by the voices in its zone.
      mSynth.AddVoice(new Voice(), 1);
    }

    // some MidiSynth API examples:
    // mSynth.SetKeyToPitchFn([](int k){return (k - 69.)/24.;}); // quarter-tone scale
    // mSynth.SetNoteGlideTime(0.5); // portamento
  }

  void ProcessBlock(T** inputs, T** outputs, int nOutputs, int nFrames, double qnPos = 0., bool transportIsRunning = false, double tempo = 120.)
  {
    // clear outputs
    for(auto i = 0; i < nOutputs; i++)
    {
      memset(outputs[i], 0, nFrames * sizeof(T));
    }
    
    // MPE mode is changed here, rather than in SetParam(), because the synth reads its zones while it processes MIDI
    const int mpeRequest = mMPERequest.exchange(kMPENoRequest);

    // Only if the mode has to change: the zones may have been set up by an MPE Configuration Message, and should then be left alone
    if (mpeRequest == kMPEOn && !mSynth.IsMPEMode())
      mSynth.InitBasicMPE();
    else if (mpeRequest == kMPEOff && mSynth.IsMPEMode())
      mSynth.ExitMPE();

    mParamSmoother.ProcessBlock(mParamsToSmooth, mModulations.GetList(), nFrames);
    mLFO.ProcessBlock(mModulations.GetList()[kModLFO], nFrames, qnPos, transportIsRunning, tempo);
    mSynth.ProcessBlock(mModulations.GetList(), outputs, 0, nOutputs, nFrames);
    
    for(int s=0; s < nFrames;s++)
    {
      T smoothedGain = mModulations.GetList()[kModGainSmoother][s];
      outputs[0][s] *= smoothedGain;
      outputs[1][s] *= smoothedGain;
    }
  }

  void Reset(double sampleRate, int blockSize)
  {
    mSynth.SetSampleRateAndBlockSize(sampleRate, blockSize);
    mSynth.Reset();
    mLFO.SetSampleRate(sampleRate);
    mModulationsData.Resize(blockSize * kNumModulations);
    mModulations.Empty();
    
    for(int i = 0; i < kNumModulations; i++)
    {
      mModulations.Add(mModulationsData.Get() + (blockSize * i));
    }
  }

  void ProcessMidiMsg(const IMidiMsg& msg)
  {
    mSynth.AddMidiMsgToQueue(msg);
  }

  /** Fills in what the UI shows: the MPE zones, and the state of each voice. Call on the audio thread. */
  void GetDisplayData(IPlugInstrumentDisplayData& data)
  {
    data.mpe = mSynth.IsMPEMode();
    data.lowerZoneChannels = mSynth.NMPEMemberChannels(false);
    data.upperZoneChannels = mSynth.NMPEMemberChannels(true);
    data.nVoices = std::min(static_cast<int>(mSynth.NVoices()), kMaxDisplayVoices);

    for (int v = 0; v < data.nVoices; v++)
      static_cast<Voice*>(mSynth.GetVoice(v))->GetState(data.voices[v]);
  }

  void SetParam(int paramIdx, double value)
  {
    using EEnvStage = ADSREnvelope<sample>::EStage;
    
    switch (paramIdx) {
      case kParamNoteGlideTime:
        mSynth.SetNoteGlideTime(value / 1000.);
        break;
      case kParamGain:
        mParamsToSmooth[kModGainSmoother] = (T) value / 100.;
        break;
      case kParamSustain:
        mParamsToSmooth[kModSustainSmoother] = (T) value / 100.;
        break;
      case kParamAttack:
      case kParamDecay:
      case kParamRelease:
      {
        EEnvStage stage = static_cast<EEnvStage>(EEnvStage::kAttack + (paramIdx - kParamAttack));
        mSynth.ForEachVoice([stage, value](SynthVoice& voice) {
          dynamic_cast<IPlugInstrumentDSP::Voice&>(voice).mAMPEnv.SetStageTime(stage, value);
        });
        break;
      }
      case kParamMPE:
        // The synth also enters and leaves MPE mode by itself, when it gets an MPE Configuration Message (RPN 6)
        mMPERequest = value > 0.5 ? kMPEOn : kMPEOff;
        break;
      case kParamLFODepth:
        mLFO.SetScalar(value / 100.);
        break;
      case kParamLFORateTempo:
        mLFO.SetQNScalarFromDivision(static_cast<int>(value));
        break;
      case kParamLFORateHz:
        mLFO.SetFreqCPS(value);
        break;
      case kParamLFORateMode:
        mLFO.SetRateMode(value > 0.5);
        break;
      case kParamLFOShape:
        mLFO.SetShape(static_cast<int>(value));
        break;
      default:
        break;
    }
  }
  
public:
  MidiSynth mSynth { VoiceAllocator::kPolyModePoly, MidiSynth::kDefaultBlockSize };
  WDL_TypedBuf<T> mModulationsData; // Sample data for global modulations (e.g. smoothed sustain)
  WDL_PtrList<T> mModulations; // Ptrlist for global modulations
  LogParamSmooth<T, kNumModulations> mParamSmoother;
  sample mParamsToSmooth[kNumModulations];
  LFO<T> mLFO;

private:
  enum EMPERequest { kMPENoRequest = -1, kMPEOff, kMPEOn };
  std::atomic<int> mMPERequest {kMPENoRequest};
};
