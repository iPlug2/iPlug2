#!/usr/bin/env python3
"""Tests the MPE support of IPlugInstrument in REAPER.

For each plug-in format this writes a REAPER project in which every test case has its own track, with
its own instance of IPlugInstrument and a MIDI item. REAPER renders the project (reaper -renderproject),
and the script then measures the partials in the rendered audio. IPlugInstrument makes that easy: each
voice is a sine wave, pitch bend moves it, pressure raises its level (to double at full pressure) and
timbre (CC74) fades in the third harmonic (to half the level of the fundamental at full timbre).

Build and install the plug-ins first, e.g.

  cmake -S Examples/IPlugInstrument -B build/iplug-instrument -G Ninja
  ninja -C build/iplug-instrument IPlugInstrument-vst3 IPlugInstrument-clap

then run

  Examples/IPlugInstrument/scripts/test-mpe-reaper.py [--formats vst3 clap] [--keep] [--only CASE ...]

REAPER must not be running. It needs to have scanned the plug-ins, which it does when it starts.
The exit code is the number of test cases that failed, counted over all formats.
Needs numpy.
"""

import argparse
import base64
import math
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

try:
  import numpy as np
except ImportError:
  sys.exit("This script needs numpy: pip install numpy")

SAMPLE_RATE = 48000
CASE_LENGTH = 3.0  # seconds given to each test case on the timeline
TAIL = 0.5

# What the plug-in does, see IPlugInstrument.cpp and IPlugInstrument_DSP.h
SUSTAIN = 0.5  # default of the Sustain parameter
TIMBRE_HARMONIC = 3
TIMBRE_HARMONIC_GAIN = 0.5
BASIC_BEND_RANGE = 12  # MidiSynth::kDefaultPitchBendRange
MPE_MEMBER_BEND_RANGE = 48
MPE_MASTER_BEND_RANGE = 2

VELOCITY = 64
LEVEL = VELOCITY / 127 * SUSTAIN  # the level of the fundamental of a sustaining note

# The FX chunks of a REAPER project, for a plug-in that starts with its default state. The IDs in them follow from
# PLUG_UNIQUE_ID, PLUG_MFR_ID and the bundle names in config.h: REAPER lists them in reaper-vstplugins*.ini and reaper-clap-*.ini.
# REAPER does not process a VST3 plug-in whose chunk lacks REAPER's own header: the plug-in's ID, a magic number,
# the number of inputs (0) and outputs (2), a pin mapping for each of them, the size of the plug-in's state (none) and a footer.
VST3_ID = 235301727
VST3_HEADER = base64.b64encode(struct.pack("<IIII", VST3_ID, 0xFEED5EEE, 0, 2) + struct.pack("<QQ", 1, 2)
                               + struct.pack("<II", 0, 1) + bytes([0xFF, 0xFF, 0x10, 0x00])).decode()

FX_CHUNKS = {
  "vst3": f'<VST "VST3i: IPlugInstrument (AcmeInc)" IPlugInstrument.vst3 0 "" {VST3_ID}{{F2AEE70D00DE4F4E41636D65506D426C}} ""\n        {VST3_HEADER}\n      >',
  "clap": '<CLAP "CLAPi: IPlugInstrument (AcmeInc)" com.AcmeInc.IPlugInstrument ""\n        CFG 4 760 335 ""\n      >',
}


# A ReaScript that plays the project from the start. When REAPER runs it at launch, it may not be ready to play yet,
# so the script tries again until the transport is playing.
PLAY_SCRIPT = """local t0 = reaper.time_precise()
local function play()
  if reaper.GetPlayState() & 1 == 1 then return end
  if reaper.time_precise() - t0 > 1 and reaper.Audio_IsRunning() == 1 then
    reaper.SetEditCurPos(0, true, false)
    reaper.OnPlayButton()
  end
  if reaper.time_precise() - t0 < 20 then reaper.defer(play) end
end
play()
"""


def note_freq(note):
  return 440. * 2. ** ((note - 69) / 12.)


# MIDI messages. Channels count from 1, as in the MPE specification. Times are in milliseconds.

def note_on(t, ch, note, vel=VELOCITY):
  return [(t, (0x90 | (ch - 1), note, vel))]


def note_off(t, ch, note):
  return [(t, (0x80 | (ch - 1), note, 0))]


def cc(t, ch, num, val):
  return [(t, (0xB0 | (ch - 1), num, val))]


def bend(t, ch, semitones, bend_range):
  value = max(0, min(16383, 8192 + round(semitones / bend_range * 8192)))
  return [(t, (0xE0 | (ch - 1), value & 0x7F, value >> 7))]


def pressure(t, ch, val):
  return [(t, (0xD0 | (ch - 1), val, 0))]


def timbre(t, ch, val):
  return cc(t, ch, 74, val)


def rpn(t, ch, num, val, spacing=1):
  """A registered parameter number, with its three messages `spacing` ms apart"""
  return cc(t, ch, 101, num >> 7) + cc(t + spacing, ch, 100, num & 0x7F) + cc(t + 2 * spacing, ch, 6, val)


def mcm(t, master_ch, n_members, spacing=1):
  """An MPE Configuration Message: master_ch is 1 for the lower zone, 16 for the upper zone"""
  return rpn(t, master_ch, 6, n_members, spacing)


class Case:
  def __init__(self, name, description, events, checks):
    self.name = name
    self.description = description
    self.events = events  # list of (time in ms, (status, data1, data2))
    self.checks = checks  # list of (label, start in ms, end in ms, [(note, level), ...])


def partial(note, level=LEVEL, harmonic=1):
  return (note_freq(note) * harmonic, level)


def make_cases():
  cases = []

  def add(name, description, events, checks):
    cases.append(Case(name, description, events, checks))

  add("basic_pitch_bend",
      "Basic MIDI mode: pitch bend on the note's channel, with the default range of 12 semitones",
      note_on(100, 1, 69) + bend(800, 1, 12, BASIC_BEND_RANGE),
      [("before the bend", 300, 700, [partial(69)]),
       ("after the bend", 1000, 1400, [partial(81)])])

  add("mpe_per_note_bend",
      "An MCM on channel 1 starts MPE mode. Pitch bend on a member channel only bends that channel's note, with a range of 48 semitones",
      mcm(0, 1, 15) + note_on(100, 2, 69) + note_on(100, 3, 76) + bend(800, 2, 1, MPE_MEMBER_BEND_RANGE),
      [("before the bend", 300, 700, [partial(69), partial(76)]),
       ("after bending channel 2", 1000, 1400, [partial(70), partial(76)])])

  add("mpe_mcm_at_one_time",
      "As mpe_per_note_bend, but the three messages of the MCM have the same time",
      mcm(0, 1, 15, spacing=0) + note_on(100, 2, 69) + note_on(100, 3, 76) + bend(800, 2, 1, MPE_MEMBER_BEND_RANGE),
      [("after bending channel 2", 1000, 1400, [partial(70), partial(76)])])

  add("mpe_master_bend",
      "Pitch bend on the master channel bends every note of the zone, with a range of 2 semitones, and adds to the bend of a member channel",
      mcm(0, 1, 15) + note_on(100, 2, 69) + note_on(100, 3, 76)
      + bend(800, 1, 2, MPE_MASTER_BEND_RANGE) + bend(1500, 2, 1, MPE_MEMBER_BEND_RANGE),
      [("after bending the master channel", 1000, 1400, [partial(71), partial(78)]),
       ("after also bending channel 2", 1700, 2100, [partial(72), partial(78)])])

  add("mpe_pressure",
      "Channel pressure on a member channel only affects that channel's note",
      mcm(0, 1, 15) + note_on(100, 2, 69) + note_on(100, 3, 76) + pressure(800, 2, 127),
      [("before the pressure", 300, 700, [partial(69), partial(76)]),
       ("after pressing channel 2", 1000, 1400, [partial(69, LEVEL * 2), partial(76)])])

  add("mpe_timbre",
      "CC74 on a member channel only affects that channel's note",
      mcm(0, 1, 15) + note_on(100, 2, 69) + note_on(100, 3, 76) + timbre(800, 3, 127),
      [("after CC74 on channel 3", 1000, 1400,
        [partial(69), partial(76), partial(76, LEVEL * TIMBRE_HARMONIC_GAIN, TIMBRE_HARMONIC)])])

  add("mpe_expression_before_note_on",
      "Pitch bend, pressure and CC74 sent just before a note on set the note's initial state (MPE specification, 3.3.1)",
      mcm(0, 1, 15) + bend(100, 2, 2, MPE_MEMBER_BEND_RANGE) + pressure(100, 2, 127) + timbre(100, 2, 127) + note_on(102, 2, 69),
      [("the note", 300, 700,
        [partial(71, LEVEL * 2), partial(71, LEVEL * 2 * TIMBRE_HARMONIC_GAIN, TIMBRE_HARMONIC)])])

  # The 16 lower zone voices are used in turn, so the 17th note gets the voice that played the bent note on channel 2
  leak = mcm(0, 1, 15) + note_on(50, 2, 57) + bend(100, 2, 12, MPE_MEMBER_BEND_RANGE) + note_off(200, 2, 57)
  for i in range(15):
    leak += note_on(300 + i * 60, 3, 60) + note_off(330 + i * 60, 3, 60)
  leak += note_on(1300, 3, 69)
  add("mpe_expression_of_previous_note",
      "A note does not get the pitch bend of the note that its voice played before, on another channel",
      leak,
      [("the 17th note, on channel 3", 1500, 1900, [partial(69)])])

  add("mpe_channel_16_is_a_member",
      "With 15 member channels in the lower zone, channel 16 is a member channel and not the master of the upper zone",
      mcm(0, 1, 15) + note_on(100, 16, 69) + note_on(100, 2, 76)
      + bend(800, 16, 1, MPE_MEMBER_BEND_RANGE) + pressure(800, 16, 127),
      [("before the bend", 300, 700, [partial(69), partial(76)]),
       ("after bending and pressing channel 16", 1000, 1400, [partial(70, LEVEL * 2), partial(76)])])

  add("mpe_bend_range_rpn",
      "RPN 0 on a member channel sets the pitch bend range of all the member channels of the zone",
      mcm(0, 1, 15) + rpn(20, 2, 0, 24) + note_on(100, 2, 69) + note_on(100, 3, 76)
      + bend(800, 2, 12, 24) + bend(800, 3, -12, 24),
      [("after the bends", 1000, 1400, [partial(81), partial(64)])])

  add("mpe_upper_zone",
      "An MCM on channel 16 makes an upper zone, whose member channels count down from 15",
      mcm(0, 16, 7) + note_on(100, 15, 69) + note_on(100, 14, 76)
      + bend(800, 15, 1, MPE_MEMBER_BEND_RANGE) + bend(1500, 16, 2, MPE_MASTER_BEND_RANGE),
      [("before the bend", 300, 700, [partial(69), partial(76)]),
       ("after bending channel 15", 1000, 1400, [partial(70), partial(76)]),
       ("after also bending the master channel, 16", 1700, 2100, [partial(72), partial(78)])])

  add("mpe_two_zones",
      "With two zones, pitch bend on a master channel only bends the notes of its own zone",
      mcm(0, 1, 7) + mcm(10, 16, 7) + note_on(100, 2, 69) + note_on(100, 15, 76)
      + bend(800, 1, 2, MPE_MASTER_BEND_RANGE) + bend(1500, 16, -2, MPE_MASTER_BEND_RANGE),
      [("after bending the lower master channel", 1000, 1400, [partial(71), partial(76)]),
       ("after also bending the upper master channel", 1700, 2100, [partial(71), partial(74)])])

  add("mpe_off",
      "An MCM with no member channels ends MPE mode, so pitch bend has the basic range of 12 semitones again",
      mcm(0, 1, 15) + mcm(20, 1, 0) + note_on(100, 2, 69) + bend(800, 2, 12, BASIC_BEND_RANGE),
      [("after the bend", 1000, 1400, [partial(81)])])

  return cases


def ramp(make, t0, t1, ch, v0, v1, *args, step=10):
  """A message every `step` ms that takes a value from v0 to v1: make is bend, pressure or timbre"""
  events = []
  n = max(1, (t1 - t0) // step)
  for i in range(n + 1):
    v = v0 + (v1 - v0) * i / n
    events += make(t0 + (t1 - t0) * i // n, ch, v if make is bend else round(v), *args)
  return events


def make_demo():
  """Something to listen to and to watch on the plug-in's display, rather than to measure: a chord whose notes, each on its own
  member channel, are bent, pressed and brightened one at a time. Returns a Case with no checks."""
  chord = {2: 57, 3: 64, 4: 69}  # channel: note
  member = MPE_MEMBER_BEND_RANGE
  events = mcm(0, 1, 15)
  for ch, note in chord.items():
    events += note_on(500, ch, note, 40)

  # per-note pitch bend: the top note up a tone and back, the bottom note down a fourth and back, vibrato on the middle note
  events += ramp(bend, 1500, 2500, 4, 0, 2, member) + ramp(bend, 2500, 3500, 4, 2, 0, member)
  events += ramp(bend, 3500, 4500, 2, 0, -5, member) + ramp(bend, 4500, 5500, 2, -5, 0, member)
  for t in range(5500, 7000, 10):
    events += bend(t, 3, 0.5 * math.sin(2 * math.pi * 5 * (t - 5500) / 1000.), member)
  events += bend(7000, 3, 0, member)

  # pressure, then timbre: a swell on each note in turn
  t = 7500
  for make in (pressure, timbre):
    for ch in chord:
      events += ramp(make, t, t + 600, ch, 0, 127) + ramp(make, t + 600, t + 1200, ch, 127, 0)
      t += 1300

  # the top note up an octave and back
  events += ramp(bend, t, t + 2000, 4, 0, 12, member) + ramp(bend, t + 2000, t + 3000, 4, 12, 0, member)
  t += 3500

  # pitch bend on the master channel: the whole chord up a tone and back
  events += ramp(bend, t, t + 1000, 1, 0, 2, MPE_MASTER_BEND_RANGE) + ramp(bend, t + 1000, t + 2000, 1, 2, 0, MPE_MASTER_BEND_RANGE)
  t += 2500

  for ch, note in chord.items():
    events += note_off(t, ch, note)

  return Case("mpe_demo", "A chord whose notes are bent, pressed and brightened one at a time", events, []), t + 500


def midi_source(events, length_ms):
  """The <SOURCE MIDI> chunk of an item. The project has 60bpm, so with 1000 ticks per quarter note a tick is 1ms."""
  events = sorted(events, key=lambda e: e[0])  # stable: messages with the same time keep their order
  lines = ["<SOURCE MIDI", "HASDATA 1 1000 QN"]
  t = 0
  for time, msg in events:
    lines.append("E %d %02x %02x %02x" % (time - t, msg[0], msg[1], msg[2]))
    t = time
  lines.append("E %d b0 7b 00" % (length_ms - t))
  lines.append(">")
  return "\n        ".join(lines)


def make_project(fmt, cases, wav_path, length_ms=int((CASE_LENGTH - TAIL) * 1000), show_fx=False):
  tracks = []
  for i, case in enumerate(cases):
    tracks.append(f"""  <TRACK
    NAME "{case.name}"
    NCHAN 2
    FX 1
    MAINSEND 1 0
    <FXCHAIN
      SHOW {1 if show_fx else 0}
      BYPASS 0 0 0
      {FX_CHUNKS[fmt]}
      WAK 0 0
    >
    <ITEM
      POSITION {i * CASE_LENGTH}
      LENGTH {length_ms / 1000}
      LOOP 0
      NAME "{case.name}"
      <SOURCE MIDI
        {midi_source(case.events, length_ms)[len("<SOURCE MIDI"):].lstrip()}
    >
  >""")

  # RENDER_CFG is a 32 bit floating point WAV file. RENDER_RANGE 1 is the entire project, with a tail.
  return f"""<REAPER_PROJECT 0.1 "7.0" 0
  RENDER_FILE "{wav_path}"
  RENDER_PATTERN ""
  RENDER_FMT 0 2 {SAMPLE_RATE}
  RENDER_1X 0
  RENDER_RANGE 1 0 0 18 {int(TAIL * 1000)}
  RENDER_RESAMPLE 3 0 1
  RENDER_ADDTOPROJ 0
  RENDER_STEMS 0
  RENDER_DITHER 0
  SAMPLERATE {SAMPLE_RATE} 1 0
  <RENDER_CFG
    ZXZhdyAAAA==
  >
  TEMPO 60 4 4
  MASTER_NCH 2 2
  MASTER_VOLUME 1 0 -1 -1 1
{chr(10).join(tracks)}
>
"""


def read_wav(path):
  """Reads a 32 bit floating point or 16/24 bit PCM WAV file, returning (mono samples, sample rate)"""
  data = Path(path).read_bytes()
  assert data[:4] == b"RIFF" and data[8:12] == b"WAVE", "not a WAV file"
  pos = 12
  fmt = None
  while pos + 8 <= len(data):
    chunk_id = data[pos:pos + 4]
    size = int.from_bytes(data[pos + 4:pos + 8], "little")
    body = data[pos + 8:pos + 8 + size]
    if chunk_id == b"fmt ":
      tag = int.from_bytes(body[0:2], "little")
      n_chans = int.from_bytes(body[2:4], "little")
      sample_rate = int.from_bytes(body[4:8], "little")
      bits = int.from_bytes(body[14:16], "little")
      if tag == 0xFFFE:  # WAVE_FORMAT_EXTENSIBLE: the format is the start of the sub format GUID
        tag = int.from_bytes(body[24:26], "little")
      fmt = (tag, n_chans, sample_rate, bits)
    elif chunk_id == b"data":
      tag, n_chans, sample_rate, bits = fmt
      if tag == 3 and bits == 32:
        samples = np.frombuffer(body, dtype="<f4").astype(np.float64)
      elif tag == 1 and bits == 16:
        samples = np.frombuffer(body, dtype="<i2") / 32768.
      elif tag == 1 and bits == 24:
        raw = np.frombuffer(body[:len(body) // 3 * 3], dtype=np.uint8).reshape(-1, 3).astype(np.int32)
        samples = ((raw[:, 0] | (raw[:, 1] << 8) | (raw[:, 2] << 16)) << 8 >> 8) / 8388608.
      else:
        raise ValueError(f"unsupported WAV format: tag {tag}, {bits} bits")
      samples = samples[:len(samples) // n_chans * n_chans].reshape(-1, n_chans)
      return samples[:, 0], sample_rate
    pos += 8 + size + (size & 1)
  raise ValueError("no data chunk")


def find_partials(samples, sample_rate, threshold=0.03):
  """Returns the (frequency, level) of each sine wave in the samples that is above the threshold"""
  n = len(samples)
  if n < 1024:
    return []
  window = np.hanning(n)
  size = 1 << 19
  spectrum = np.abs(np.fft.rfft(samples * window, size)) * 2. / window.sum()
  partials = []
  min_distance = int(40. / (sample_rate / size))  # partials are at least 40Hz apart
  candidates = np.where((spectrum[1:-1] > threshold) & (spectrum[1:-1] >= spectrum[:-2]) & (spectrum[1:-1] >= spectrum[2:]))[0] + 1
  for idx in sorted(candidates, key=lambda i: -spectrum[i]):
    if all(abs(idx - other) > min_distance for other, _ in partials):
      partials.append((idx, spectrum[idx]))
  return sorted((idx * sample_rate / size, level) for idx, level in partials)


def cents(f, ref):
  return 1200. * math.log2(f / ref)


def describe(partials):
  return ", ".join(f"{f:.1f}Hz at {level:.3f}" for f, level in partials) or "silence"


def check(samples, sample_rate, case_idx, start_ms, end_ms, expected, cents_tolerance=10., level_tolerance=0.1):
  """Returns (passed, what was found)"""
  offset = case_idx * CASE_LENGTH
  # REAPER's MIDI timing is quantized to samples, the plug-in's control glides take 10ms: the windows start 200ms after any change
  first = int((offset + start_ms / 1000.) * sample_rate)
  last = int((offset + end_ms / 1000.) * sample_rate)
  found = find_partials(samples[first:last], sample_rate)
  ok = len(found) == len(expected)
  if ok:
    for (f, level), (ef, elevel) in zip(found, sorted(expected)):
      if abs(cents(f, ef)) > cents_tolerance or abs(level / elevel - 1.) > level_tolerance:
        ok = False
  return ok, found


def reaper_path():
  if platform.system() == "Darwin":
    return "/Applications/REAPER.app/Contents/MacOS/REAPER"
  if platform.system() == "Windows":
    return r"C:\Program Files\REAPER (x64)\reaper.exe"
  return shutil.which("reaper") or "reaper"


def main():
  parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
  parser.add_argument("--formats", nargs="+", default=["vst3", "clap"], choices=sorted(FX_CHUNKS))
  parser.add_argument("--reaper", default=reaper_path(), help="path of the REAPER executable")
  parser.add_argument("--only", nargs="+", metavar="CASE", help="only run these test cases")
  parser.add_argument("--keep", action="store_true", help="keep the projects and the rendered audio, and print where they are")
  parser.add_argument("--list", action="store_true", help="list the test cases")
  parser.add_argument("--demo", action="store_true",
                      help="instead of testing, open a project in REAPER that plays slow MPE gestures, to listen to and to watch on the plug-in's display. Uses the first of --formats")
  args = parser.parse_args()

  cases = make_cases()
  if args.only:
    unknown = set(args.only) - {c.name for c in cases}
    if unknown:
      parser.error("unknown test case: " + ", ".join(sorted(unknown)))
    cases = [c for c in cases if c.name in args.only]

  if args.list:
    for case in cases:
      print(f"{case.name}\n    {case.description}")
    return 0

  if not Path(args.reaper).exists() and not shutil.which(args.reaper):
    sys.exit(f"REAPER not found at {args.reaper}: use --reaper")

  if args.demo:
    fmt = args.formats[0]
    demo, length_ms = make_demo()
    demo_dir = Path(tempfile.mkdtemp(prefix="iplug-mpe-demo-"))
    rpp_path = demo_dir / f"mpe-demo-{fmt}.rpp"
    lua_path = demo_dir / "play.lua"
    rpp_path.write_text(make_project(fmt, [demo], demo_dir / "mpe-demo.wav", length_ms, show_fx=True))
    lua_path.write_text(PLAY_SCRIPT)
    # REAPER opens the project, then runs the script, which starts playback
    subprocess.Popen([args.reaper, "-nosplash", str(rpp_path), str(lua_path)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print(f"Playing {rpp_path} in REAPER")
    return 0

  out_dir = Path(tempfile.mkdtemp(prefix="iplug-mpe-test-"))
  n_failed = 0

  for fmt in args.formats:
    rpp_path = out_dir / f"mpe-{fmt}.rpp"
    wav_path = out_dir / f"mpe-{fmt}.wav"
    rpp_path.write_text(make_project(fmt, cases, wav_path))

    print(f"\n== {fmt.upper()} ==")
    try:
      subprocess.run([args.reaper, "-nosplash", "-newinst", "-ignoreerrors", "-renderproject", str(rpp_path)],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
    except subprocess.TimeoutExpired:
      print("FAIL  REAPER did not finish rendering")
      n_failed += len(cases)
      continue

    if not wav_path.exists():
      print("FAIL  REAPER did not render the project. Is it already running?")
      n_failed += len(cases)
      continue

    samples, sample_rate = read_wav(wav_path)

    if not np.any(np.abs(samples) > 1e-4):
      print("FAIL  the render is silent. Has REAPER scanned this build of the plug-in?")
      n_failed += len(cases)
      continue

    for i, case in enumerate(cases):
      results = [(label, expected) + check(samples, sample_rate, i, start, end, expected) for label, start, end, expected in case.checks]
      passed = all(ok for _, _, ok, _ in results)
      n_failed += not passed
      print(f"{'pass' if passed else 'FAIL'}  {case.name}")
      if not passed:
        print(f"        {case.description}")
        for label, expected, ok, found in results:
          if not ok:
            print(f"        {label}:")
            print(f"          expected {describe(sorted(expected))}")
            print(f"          found    {describe(found)}")

  if args.keep:
    print(f"\nProjects and renders are in {out_dir}")
  else:
    shutil.rmtree(out_dir, ignore_errors=True)

  n_total = len(cases) * len(args.formats)
  print(f"\n{n_total - n_failed} of {n_total} passed")
  return min(n_failed, 255)


if __name__ == "__main__":
  sys.exit(main())
