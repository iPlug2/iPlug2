#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "IPlugConstants.h"
#include "SVF.h"

/** Demo source -> drive -> filter -> width -> ping-pong delay -> output gain */
class ShowcaseDSP
{
public:
  using Filter = iplug::SVF<double, 2>;

  struct Settings
  {
    bool demo = false;
    int filterMode = 0; // low, band, high
    double cutoffHz = 20000.;
    double resonanceDB = 0.;
    double drive = 0.; // 0-1
    double width = 1.; // 0-2
    double delayMs = 350.;
    double feedback = 0.; // 0-1
    double mix = 0.; // 0-1
    double gain = 1.;
  };

  void Reset(double sampleRate)
  {
    mSampleRate = sampleRate;
    mDelaySize = static_cast<int>(sampleRate * 1.1) + 4;
    for (auto& line : mDelay) line.assign(mDelaySize, 0.f);
    mWritePos = 0;
    mFilter.SetSampleRate(sampleRate);
    mFilter.Reset();
    mDemo = {};
    mSnap = true;
  }

  /** Realtime safe. The output may be the same buffer as the input */
  void Process(iplug::sample** inputs, iplug::sample** outputs, int nIn, int nOut, int nFrames, const Settings& target)
  {
    if (mDelaySize == 0 || nOut < 1) return;

    static constexpr Filter::EMode kModes[] = {Filter::kLowPass, Filter::kBandPass, Filter::kHighPass};
    mFilter.SetMode(kModes[std::clamp(target.filterMode, 0, 2)]);

    for (int start = 0; start < nFrames; start += kChunk)
    {
      const int n = std::min(kChunk, nFrames - start);
      const double coeff = mSnap ? 1. : 1. - std::exp(-n / (0.02 * mSampleRate));
      mSnap = false;

      auto smooth = [coeff](double& value, double goal) { value += coeff * (goal - value); };
      const Settings from = mNow;
      smooth(mNow.cutoffHz, target.cutoffHz);
      smooth(mNow.resonanceDB, target.resonanceDB);
      smooth(mNow.drive, target.drive);
      smooth(mNow.width, target.width);
      smooth(mNow.delayMs, target.delayMs);
      smooth(mNow.feedback, target.feedback);
      smooth(mNow.mix, target.mix);
      smooth(mNow.gain, target.gain);

      for (int s = 0; s < n; s++)
      {
        double l = nIn > 0 ? inputs[0][start + s] : 0.;
        double r = nIn > 1 ? inputs[1][start + s] : l;

        if (target.demo) mDemo.Add(l, r, mSampleRate);

        const double t = (s + 1.) / n;
        const double pre = 1. + Lerp(from.drive, mNow.drive, t) * 15.;
        const double post = 1. / std::sqrt(pre);
        const double wet = std::min(1., (pre - 1.) * 2.); // clean at zero drive
        mBuffer[0][s] = l + wet * (std::tanh(l * pre) * post - l);
        mBuffer[1][s] = r + wet * (std::tanh(r * pre) * post - r);
      }

      mFilter.SetFreqCPS(std::min(mNow.cutoffHz, mSampleRate * 0.45));
      mFilter.SetQ(std::pow(10., mNow.resonanceDB / 20.));
      double* channels[2] = {mBuffer[0].data(), mBuffer[1].data()};
      mFilter.ProcessBlock(channels, channels, 2, n);

      for (int s = 0; s < n; s++)
      {
        const double t = (s + 1.) / n;
        const double mid = 0.5 * (mBuffer[0][s] + mBuffer[1][s]);
        const double side = 0.5 * (mBuffer[0][s] - mBuffer[1][s]) * Lerp(from.width, mNow.width, t);
        const double l = mid + side;
        const double r = mid - side;

        const double delaySamples = std::clamp(Lerp(from.delayMs, mNow.delayMs, t) * 0.001 * mSampleRate, 1., mDelaySize - 2.);
        const double dl = Read(0, delaySamples);
        const double dr = Read(1, delaySamples);
        const double feedback = Lerp(from.feedback, mNow.feedback, t);
        mDelay[0][mWritePos] = static_cast<float>(std::tanh(0.5 * (l + r) + dr * feedback));
        mDelay[1][mWritePos] = static_cast<float>(std::tanh(dl));
        if (++mWritePos == mDelaySize) mWritePos = 0;

        const double mix = Lerp(from.mix, mNow.mix, t);
        const double gain = Lerp(from.gain, mNow.gain, t);
        const double outL = (l + dl * mix) * gain;
        const double outR = (r + dr * mix) * gain;

        if (nOut > 1)
        {
          outputs[0][start + s] = static_cast<iplug::sample>(outL);
          outputs[1][start + s] = static_cast<iplug::sample>(outR);
        }
        else
          outputs[0][start + s] = static_cast<iplug::sample>(0.5 * (outL + outR));
      }
    }
  }

private:
  static constexpr int kChunk = 32;

  static double Lerp(double a, double b, double t) { return a + (b - a) * t; }

  double Read(int channel, double delaySamples) const
  {
    double pos = mWritePos - delaySamples;
    if (pos < 0.) pos += mDelaySize;
    const int i = std::min(static_cast<int>(pos), mDelaySize - 1);
    const double frac = pos - i;
    return Lerp(mDelay[channel][i], mDelay[channel][i + 1 == mDelaySize ? 0 : i + 1], frac);
  }

  /** A generative arpeggio over a slow bass, so that there is something to look at without any input */
  struct Demo
  {
    struct Voice { double phase = 0., freq = 0., env = 0., pan = 0.; };
    std::array<Voice, 6> voices;
    double bassPhase = 0., bassFreq = 55., bassEnv = 0., toStep = 0.;
    int step = 0, next = 0;
    unsigned seed = 22222;

    static double Saw(double& phase, double inc)
    {
      phase += inc;
      if (phase >= 1.) phase -= 1.;
      double v = 2. * phase - 1.;
      if (phase < inc) { const double t = phase / inc; v -= t + t - t * t - 1.; }
      else if (phase > 1. - inc) { const double t = (phase - 1.) / inc; v -= t * t + t + t + 1.; }
      return v;
    }

    void Add(double& l, double& r, double sampleRate)
    {
      if (toStep <= 0.)
      {
        toStep += sampleRate * 60. / 104. / 4.; // 16ths at 104 bpm
        static constexpr int kRoots[] = {45, 41, 48, 43};
        static constexpr int kScale[] = {0, 3, 7, 10, 12, 15, 19, 22};
        const int root = kRoots[(step / 32) % 4];
        if (step % 8 == 0) { bassFreq = Hz(root - 12); bassEnv = 1.; }
        seed = seed * 1664525u + 1013904223u;
        if ((seed >> 24) < 190)
        {
          auto& v = voices[next++ % voices.size()];
          v.freq = Hz(root + 12 + kScale[(step * 3 + (seed >> 16) % 3) % 8]);
          v.env = 1.;
          v.pan = ((seed >> 8) & 255) / 255.;
        }
        step++;
      }
      toStep -= 1.;

      const double decay = std::exp(-1. / (0.22 * sampleRate));
      for (auto& v : voices)
      {
        if (v.env < 1.e-4) continue;
        const double x = Saw(v.phase, v.freq / sampleRate) * v.env * v.env * 0.16;
        v.env *= decay;
        l += x * std::sqrt(1. - v.pan);
        r += x * std::sqrt(v.pan);
      }

      const double bass = Saw(bassPhase, bassFreq / sampleRate) * bassEnv * 0.2;
      bassEnv *= std::exp(-1. / (0.6 * sampleRate));
      l += bass;
      r += bass;
    }

    static double Hz(int note) { return 440. * std::pow(2., (note - 69) / 12.); }
  };

  double mSampleRate = 44100.;
  Settings mNow;
  bool mSnap = true;
  Filter mFilter;
  Demo mDemo;
  std::array<std::array<double, kChunk>, 2> mBuffer {};
  std::array<std::vector<float>, 2> mDelay;
  int mDelaySize = 0;
  int mWritePos = 0;
};
