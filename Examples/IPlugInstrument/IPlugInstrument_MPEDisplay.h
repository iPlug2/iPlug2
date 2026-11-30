#pragma once

#include <array>

#include "IPlugMidi.h"
#include "ISender.h"

#if IPLUG_EDITOR
#include "IControl.h"
#endif

/** The most voices that the display can show */
constexpr int kMaxDisplayVoices = 32;

/** What the UI shows for one synth voice */
struct IPlugInstrumentVoiceState
{
  bool busy = false;
  uint8_t zone = 0; // 0 for the voices of the MPE lower zone (and of basic MIDI mode), 1 for those of the upper zone
  uint8_t channel = 0; // the MIDI channel of the note the voice is playing, counting from 0
  float note = 0.f; // the pitch of the voice, including pitch bend, as a fractional MIDI note number
  float pressure = 0.f;
  float timbre = 0.f;
};

/** What the UI shows for the synth, sent from the audio thread with an ISender */
struct IPlugInstrumentDisplayData
{
  bool mpe = false;
  int lowerZoneChannels = 0; // the number of member channels in the MPE lower zone
  int upperZoneChannels = 0; // the number of member channels in the MPE upper zone
  int nVoices = 0;
  std::array<IPlugInstrumentVoiceState, kMaxDisplayVoices> voices;
};

using IPlugInstrumentDisplaySender = iplug::ISender<1, 8, IPlugInstrumentDisplayData>;

#if IPLUG_EDITOR

/** Shows the MPE zones of the synth, and each sounding voice as a dot labelled with its MIDI channel:
 * the pitch of the voice (including pitch bend) is the horizontal position of the dot, timbre is its height and pressure is its size.
 * So with an MPE controller, or an MPE MIDI item in a DAW, you can see whether each note has its own pitch bend, pressure and timbre. */
class IPlugInstrumentMPEDisplay : public iplug::igraphics::IControl
{
public:
  IPlugInstrumentMPEDisplay(const iplug::igraphics::IRECT& bounds, int minNote = 36, int maxNote = 96)
  : IControl(bounds)
  , mMinNote(minNote)
  , mMaxNote(maxNote)
  {
    mIgnoreMouse = true;
  }

  void Draw(iplug::igraphics::IGraphics& g) override
  {
    using namespace iplug::igraphics;

    const IRECT header = mRECT.GetFromTop(kHeaderHeight);
    const IRECT plot = mRECT.GetReducedFromTop(kHeaderHeight);

    g.FillRect(COLOR_BLACK.WithOpacity(0.8f), plot);

    // a line for each C
    for (int note = mMinNote; note <= mMaxNote; note++)
    {
      if (note % 12 == 0)
      {
        const float x = _NoteToX(plot, static_cast<float>(note));
        g.DrawVerticalLine(COLOR_WHITE.WithOpacity(0.2f), plot, (x - plot.L) / plot.W());
      }
    }

    WDL_String str;

    if (mData.mpe)
      str.SetFormatted(128, "MPE on: lower zone %i channels, upper zone %i channels", mData.lowerZoneChannels, mData.upperZoneChannels);
    else
      str.Set("MPE off");

    g.DrawText(IText(14.f, COLOR_BLACK, nullptr, EAlign::Near, EVAlign::Middle), str.Get(), header);

    for (int v = 0; v < mData.nVoices; v++)
    {
      const IPlugInstrumentVoiceState& voice = mData.voices[v];

      if (!voice.busy)
        continue;

      const float radius = kMinRadius + iplug::Clip(voice.pressure, 0.f, 1.f) * (kMaxRadius - kMinRadius);
      const float x = _NoteToX(plot, voice.note);
      const float y = plot.B - kMaxRadius - iplug::Clip(voice.timbre, 0.f, 1.f) * (plot.H() - 2.f * kMaxRadius);
      const IColor color = voice.zone == 0 ? COLOR_ORANGE : COLOR_GREEN;

      g.FillCircle(color.WithOpacity(0.7f), x, y, radius);
      g.DrawCircle(color, x, y, radius);

      str.SetFormatted(8, "%i", voice.channel + 1);
      g.DrawText(IText(11.f, COLOR_WHITE), str.Get(), IRECT(x - kMaxRadius, y - kMaxRadius, x + kMaxRadius, y + kMaxRadius));
    }
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    if (!IsDisabled() && msgTag == IPlugInstrumentDisplaySender::kUpdateMessage)
    {
      iplug::IByteStream stream(pData, dataSize);
      iplug::ISenderData<1, IPlugInstrumentDisplayData> d;
      stream.Get(&d, 0);
      mData = d.vals[0];
      SetDirty(false);
    }
  }

private:
  float _NoteToX(const iplug::igraphics::IRECT& plot, float note) const
  {
    const float frac = iplug::Clip((note - mMinNote) / static_cast<float>(mMaxNote - mMinNote), 0.f, 1.f);
    return plot.L + kMaxRadius + frac * (plot.W() - 2.f * kMaxRadius);
  }

  static constexpr float kHeaderHeight = 20.f;
  static constexpr float kMinRadius = 5.f;
  static constexpr float kMaxRadius = 14.f;

  int mMinNote;
  int mMaxNote;
  IPlugInstrumentDisplayData mData;
};

#endif // IPLUG_EDITOR
