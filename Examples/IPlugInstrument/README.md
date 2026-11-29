# IPlugInstrument
A basic MPE capable synthesier plug-in with IGraphics GUI

## MPE

The synth goes into MPE mode when the MPE parameter is switched on (a lower zone with 15 member channels), or when it gets an
MPE Configuration Message (RPN 6 on channel 1 or 16). The parameter follows the mode the synth is in, and the display under
the LFO shows the zones it has. Each sounding voice
is a dot on that display, labelled with its MIDI channel: per-note pitch bend moves the dot sideways, timbre (CC74) moves it up
and pressure makes it bigger. What you hear follows: pressure raises the level of the note and timbre adds its third harmonic.
That goes for basic MIDI mode too, where channel aftertouch is the pressure of every note on its channel.

A VST3 plug-in gets MIDI CCs, channel pressure and pitch bend as parameters, so this example is built with
`VST3_NUM_MIDI_IN_CHANS=16` and `VST3_NUM_CC_CHANS=16`. These are preprocessor definitions of the build
(see `CMakeLists.txt` and the files in `config/`), they have no effect in `config.h`. The price is 130 parameters for each
channel: the VST3 has 2080 of them for MIDI, which is a lot for a host to list.

### Testing MPE in REAPER

`scripts/test-mpe-reaper.py` renders MPE MIDI through the VST3 and CLAP plug-ins in REAPER, and checks the pitch and level of
every note in the rendered audio. It is a manual test: it needs REAPER and Python with numpy, and has only been run on macOS.
Build and install the plug-ins, quit REAPER, then:

```
scripts/test-mpe-reaper.py                 # all test cases, VST3 and CLAP
scripts/test-mpe-reaper.py --list          # what the test cases are
scripts/test-mpe-reaper.py --formats clap --only mpe_master_bend --keep
```

`--keep` leaves the REAPER projects that were rendered, which you can open to watch a test case on the plug-in's display.
