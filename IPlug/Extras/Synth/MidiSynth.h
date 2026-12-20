/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
 */

#pragma once

/**
 * @file
 * @copydoc MidiSynth
 */

#include <array>
#include <vector>
#include <stdint.h>

#include "ptrlist.h"

#include "IPlugConstants.h"
#include "IPlugMidi.h"
#include "IPlugLogger.h"

#include "SynthVoice.h"
#include "VoiceAllocator.h"

#define DEBUG_VOICE_COUNT 0

BEGIN_IPLUG_NAMESPACE

/** A monophonic/polyphonic synthesiser base class which can be supplied with a custom voice.
 *  Supports different kinds of after touch, pitch bend, velocity and after touch curves, unison (currently monophonic mode only) */
class MidiSynth
{
public:
  /** This defines the size in samples of a single block of processing that will be done by the synth. */
  static constexpr int kDefaultBlockSize = 32;
  static constexpr int kDefaultPitchBendRange = 12;

#pragma mark - MidiSynth class

  MidiSynth(VoiceAllocator::EPolyMode mode, int blockSize = kDefaultBlockSize);
  ~MidiSynth();

  MidiSynth(const MidiSynth&) = delete;
  MidiSynth& operator=(const MidiSynth&) = delete;
    
  void Reset()
  {
    mSampleTime = 0;
    mVoiceAllocator.Clear();
  }

  void SetSampleRateAndBlockSize(double sampleRate, int blockSize);

  /** If you are using this class in a non-traditional mode of polyphony (e.g.to stack loads of voices) you might want to manually SetVoicesActive()
   * usually this would happen when you trigger notes
   * @param active should the class report that voices are active */
  void SetVoicesActive(bool active)
  {
    mVoicesAreActive = active;
  }
  
  /** Enter MPE mode with a lower zone that uses all 15 member channels, as if an MPE Configuration Message had been received.
   * Like such a message, this releases the notes that are sounding. Call it on the audio thread, or when audio is not being processed. */
  void InitBasicMPE()
  {
    SetMPEZones(0, 16);
  }

  /** Remove both MPE zones, which returns the synth to basic MIDI mode. This releases the notes that are sounding.
   * Call it on the audio thread, or when audio is not being processed. */
  void ExitMPE()
  {
    SetMPEZones(kMPELowerZoneMasterChannel, 0);
    SetMPEZones(kMPEUpperZoneMasterChannel, 0);
  }

  /** @return \c true if the synth is in MPE mode, i.e. it has at least one MPE zone */
  bool IsMPEMode() const { return mMPEMode; }

  /** @param upperZone \c true for the upper zone, \c false for the lower zone
   * @return The number of member channels in the zone, which is 0 if there is no such zone */
  int NMPEMemberChannels(bool upperZone) const
  {
    const int totalChannels = upperZone ? mMPEUpperZoneChannels : mMPELowerZoneChannels;
    return totalChannels ? totalChannels - 1 : 0;
  }
  
  /** Set the pitch bend range for non-MPE mode */
  void SetPitchBendRange(int pitchBendRange)
  {
    mNonMPEPitchBendRange = pitchBendRange;
    
    if(!mMPEMode)
    {
      for(int i=0; i<16; ++i)
      {
        mChannelStates[i].pitchBendRange = pitchBendRange;
      }
    }
  }

  void SetPolyMode(VoiceAllocator::EPolyMode mode)
  {
    mVoiceAllocator.mPolyMode = mode;
  }

  void SetATMode(VoiceAllocator::EATMode mode)
  {
    mVoiceAllocator.mATMode = mode;
  }

  /** Set this function to something other than the default
   * if you need to implement a tuning table for microtonal support
   * @param fn A function taking an integer key value and returning a double-precision
   *  pitch value, where 0.5 = 220Hz, 1.0 = 440 Hz, 2.0 = 880 Hz ("1v / octave"). */
  void SetKeyToPitchFn(const std::function<float(int)>& fn)
  {
    mVoiceAllocator.SetKeyToPitchFunction(fn);
  }

  void SetNoteOffset(double offset)
  {
    mVoiceAllocator.SetPitchOffset(static_cast<float>(offset));
  }

  void SetNoteGlideTime(double t)
  {
    mVoiceAllocator.SetNoteGlideTime(t);
  }

  void SetControlGlideTime(double t)
  {
    mVoiceAllocator.SetControlGlideTime(t);
  }

  SynthVoice* GetVoice(int voiceIdx)
  {
    return mVoiceAllocator.GetVoice(voiceIdx);
  }
  
  void ForEachVoice(std::function<void(SynthVoice& voice)> func)
  {
    for (auto v = 0; v < NVoices(); v++)
      func(*GetVoice(v));
  }
  
  size_t NVoices() const
  {
    return mVoiceAllocator.GetNVoices();
  }

  /** adds a SynthVoice to this MidiSynth, taking ownership of the object.
   * A note is only played by the voices in its zone, so with MPE a note in the upper zone needs voices added to zone 1 (the lower zone, and non-MPE notes, use zone 0). */
  void AddVoice(SynthVoice* pVoice, uint8_t zone)
  {
    mVoiceAllocator.AddVoice(pVoice, zone);
  }

  void AddMidiMsgToQueue(const IMidiMsg& msg)
  {
    mMidiQueue.Add(msg);
  }

  /** Processes a block of audio samples
   * @param inputs Pointer to input Arrays
   * @param outputs Pointer to output Arrays
   * @param nInputs The number of input channels that contain valid data
   * @param nOutputs input channels that contain valid data
   * @param nFrames The number of sample frames to process
   * @return \c true if the synth is silent */
  bool ProcessBlock(sample** inputs, sample** outputs, int nInputs, int nOutputs, int nFrames);

  void SetLegato(bool isLegatoEnabled) { mVoiceAllocator.SetLegato(isLegatoEnabled); }

private:

  // maintain the state for one MIDI channel including RPN receipt state and pitch bend range.
  struct ChannelState
  {
    uint8_t paramMSB;
    uint8_t paramLSB;
    uint8_t valueMSB;
    uint8_t valueLSB;
    uint8_t pitchBendRange; // in semitones
    float pitchBend;
    float pressure;
    float timbre;
  };

  // MPE helper functions
  const int kMPELowerZoneMasterChannel = 0;
  const int kMPEUpperZoneMasterChannel = 15;
  inline bool IsMasterChannel(int c) const { return ((c == 0)||(c == 15)); }
  // Channels 0 and 15 are only master channels if their zone exists: a zone with 15 member channels has the other one as a member
  bool IsMasterChannelOfZone(int c) const { return ((c == kMPELowerZoneMasterChannel) && mMPELowerZoneChannels) || ((c == kMPEUpperZoneMasterChannel) && mMPEUpperZoneChannels); }
  bool IsInLowerZone(int c) const { return ((c > 0)&&(c < mMPELowerZoneChannels)); }
  bool IsInUpperZone(int c) const { return ((c < 15)&&(c > 15 - mMPEUpperZoneChannels)); }
  int MasterChannelFor(int memberChan) const { return IsInUpperZone(memberChan) ? kMPEUpperZoneMasterChannel : kMPELowerZoneMasterChannel; }
  int MasterZoneFor(int memberChan) const { return IsInUpperZone(memberChan) ? 1 : 0; }

  // handy functions for writing loops on lower and upper Zone member channels
  int LowerZoneStart() const { return 1; }
  int LowerZoneEnd() const { return mMPELowerZoneChannels - 1; }
  int UpperZoneStart() const { return 16 - mMPEUpperZoneChannels; }
  int UpperZoneEnd() const { return 14; }

  void SetMPEZones(int channel, int nChans);
  void SetChannelPitchBendRange(int channel, int range);

  VoiceInputEvent MidiMessageToEventBasic(const IMidiMsg& msg);
  VoiceInputEvent MidiMessageToEventMPE(const IMidiMsg& msg);
  VoiceInputEvent MidiMessageToEvent(const IMidiMsg& msg);
  void HandleRPN(IMidiMsg msg);
  void AddNoteOnExpressionEvents(const VoiceInputEvent& noteOn);
  void AddMasterChannelEvents();

  // basic MIDI data
  VoiceAllocator mVoiceAllocator;
  uint16_t mUnisonVoices{1};
  IMidiQueue mMidiQueue;
  float mVelocityLUT[128];
  float mAfterTouchLUT[128];
  ChannelState mChannelStates[16]{};
  int mBlockSize;
  int64_t mSampleTime{0};
  double mSampleRate = DEFAULT_SAMPLE_RATE;
  bool mVoicesAreActive = false;
  int mNonMPEPitchBendRange = kDefaultPitchBendRange;
  
  // the synth will startup in basic MIDI mode. When an MPE Zone setup message is received, MPE mode is entered.
  // To leave MPE mode, use RPNs to set all MPE zone channel counts to 0 as per the MPE spec.
  bool mMPEMode{false};

  // which of a master channel's values changed since the voices of its zone were last sent them, for the lower and the upper zone
  enum EMasterExpression { kMasterPitchBend = 0, kMasterPressure, kMasterTimbre, kNumMasterExpressions };
  bool mMasterExpressionChanged[2][kNumMasterExpressions]{};

  // MPE state - channels in zone including master channels.
  int mMPELowerZoneChannels{0};
  int mMPEUpperZoneChannels{0};
};

END_IPLUG_NAMESPACE

