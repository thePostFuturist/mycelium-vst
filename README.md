Mycelium (a fork of PluginCollider)
===================================

This is mycelium's VST3: **PluginCollider** (Pascal Gauthier,
https://github.com/asb2m10/plugincollider, GPL-3), forked so that a track
exported from mycelium as an Ableton Live set plays in Live the way mycelium's
own render plays it. Mycelium's exporter (`treeui/alsexport.py` in mycelium)
writes this plug-in's state into every MIDI track, Return track and the Main
track of the set; the brief is mycelium's `todo/p-the-plugin-and-als.md`.

It installs and runs beside PluginCollider: it has its own name and VST3 class
id (manufacturer `Mycl`, plug-in `Mycv`), and it still reads a PluginCollider
0.5 state ("B").

## What it changes

- **SuperCollider 3.14.1**, the revision mycelium's server and desktop app run.
- **Every unit mycelium can name is linked in**: SuperCollider's core plus the
  Myc pack (mycelium's `myc/`), 380 of 380 in mycelium's
  `synthdefs/_vocabulary.json` everywhere tier. Nothing is loaded from disk and
  no SuperCollider install is needed. `mycelium_render --units` lists them.
- **The render's timing.** scsynth runs 64-sample blocks behind a FIFO, so any
  host buffer works (a power of two or not) and the plug-in reports 64 samples
  of latency. The block grid is put on every 64th sample of the song when the
  transport starts, and each MIDI event is performed at its offset within its
  block, before the block runs: the scheduling an NRT render gives a
  timestamped bundle, onset for onset.
- **State "M1"**: PluginCollider's tree plus a stored gain (unity), 62 control
  buses whose values are stored and applied when the nodes start, legato and
  unpitched note nodes, and sample buffers (embedded float frames, or a bank
  file named by its sha256 in `<user data>/Mycelium/bank/`, or
  `$MYCELIUM_BANK`).
- **Notes as mycelium plays them**: a note never cuts the last one's tail, a
  legato note node plays a run of tied notes as one synth, `prevFreq` is the
  last note's frequency and `bpm` reads the host's tempo.
- **Fixed scsynth buses**: outputs 0-7, the host's input 8-9, the sidechain
  10-11, whichever channels the host enables.
- **Safety**: a NaN or infinity becomes silence, nothing leaves louder than
  +12 dBFS, a CPU watchdog mutes a graph that cannot keep up, real-time memory
  is capped, and no UDP port is opened unless the editor asks.

## Building

This repository is mycelium's `vst/` submodule
(`git submodule update --init --recursive vst` in mycelium fetches it with
JUCE and SuperCollider). The Myc pack's source is read from `../myc` there, from
`../mycelium/myc` in a checkout beside mycelium, or from `-DMYC_DIR=`.

- Linux: `cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release && cmake --build
  build-linux --target Mycelium_VST3 mycelium_render`.
- Windows, from Linux: MSVC under Wine (https://github.com/mstorsjo/msvc-wine),
  `tools/build-win.sh`, with MSVC's runtime linked statically (no
  redistributable needed), then the installer, an unsigned Inno Setup exe
  (`assets/installers/windows/mycelium.iss`) that installs the VST3 alone into
  `Common Files\VST3`, when Inno Setup is installed in the same Wine prefix.
- macOS (Apple Silicon): `tools/build-mac.sh`: the `.vst3` signed inside out
  with the hardened runtime, notarized and stapled, in a dmg that is signed,
  notarized and stapled too, when given an identity (`SIGN`), a keychain
  (`KEYCHAIN`) and a notarytool profile (`NOTARY`).
- pluginval (https://github.com/Tracktion/pluginval) at strictness 10 passes on
  Linux and macOS: `pluginval --strictness-level 10 --validate <Mycelium.vst3>`.

`mycelium_render <job.json>` drives the processor offline (see
`tools/render_main.cpp`): mycelium's tests use it to hold the plug-in's timing
to an NRT render.

Upstream's README follows.

PluginCollider
==============

PluginCollider is a generic (cross-platform/plugin format) wrapper that allows using a [SuperCollider](https://supercollider.github.io/) server inside a VST3 plugin. The embedded server may be controlled over OSC as usual.

![plugincollider screenshot](resources/ui/screenshot_bitwig.png)

Now support Linux, macOS and Windows.

*PluginCollider is based on AU version of https://github.com/supercollider/SuperColliderAU*

# Changelog
## Version 0.5.2 (In development)
* Added more precision for ranges
* ControlBus state synchronization with DAW and parameters values
* Write host tempo/transport to control buses 32-35 (thanks @unthingable)
* Read ControlSpec metadata from .txarcmeta when loading SynthDef (thanks @unthingable)
* Preserve parameter state when reloading SynthDefs (thanks @unthingable)
* Fix out parameter range from 1-16 to 0-15 (thanks @unthingable)

## Version 0.5.1
* Added server configuration options
* On macOS, support loading external SuperCollider plugins installed by the user

## Version 0.5.0
* Hybrid plugin mode; standard SuperCollider plugins are statically linked but can still loaded extended plugins

## Version 0.4.0
* Multiple SynthDef snapshot tree configuration: route midi SynthDef outputs to dedicated SynthDef effects
* Support for array parameters
* Fix synthDefPath persistence change on the same VST session

## Version 0.3.1
* Fix sessions issue upon reloading plugin FX

## Version 0.3.0
* Added TreeView to browse active objects from the server (Node, Buffer, Synthdefs, Unit). This is still a work in progress since it will be the editor to push the desired node hierarchy.
* You can now assign a name and range values to plugin parameters that will be exposed as a controlbus on SuperCollider.
* You can now assign a controlbus on a synthdef parameter upon synth instanciation
* UIUGen units (MouseX, MouseY, MouseButton) are now available by using JUCE events

## Version 0.2.1
* Fixed [crash](https://forum.juce.com/t/accessible-list-box-row-segfault-crash-on-exit/51162) on pluginwindow close
* Avoid sending midi notes events if the plugin is in FX mode

# State of the project

SuperCollider is a highly modular ecosystem (sc-plugins, scsynth definitions) that needs to be adapted for each platform from the VST3/clap component. For now consider this as a vanilla scsynth implementation with no external plugins.

Latest build are available from [https://github.com/asb2m10/plugincollider/actions](https://github.com/asb2m10/plugincollider/actions)

# Usage - SynthDefs files

PluginCollider can load previously compiled [SynthDefs](resources/scsyndef) (*.scsyndef) that will be saved within the DAW plugin state. No installation/usage of Supercollider afterwards is required if you want to exclusively use scsyndef files.

Follow [PluginCollider WIKI](https://github.com/asb2m10/plugincollider/wiki) for more information.

# Known issues

* Be sure to set your DAW latency size to a power of two (256, 512, 1024) otherwise some SC plugins might not work properly.
* If you are running multiple VST instances, scsynth errors messages might end up into one specific unrelated vst logs since scsynth is design to be run into one single process. Some DAWs has a "Dedicated process" runtime that might resolve this issue.
* On Windows, if you are using the github releases, be sure to update the [MSVC Runtime](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist?view=msvc-170#visual-studio-2015-2017-2019-and-2022) to the latest version

# TODO
- [ ] add [CLAP](https://github.com/free-audio/clap) plugin format
- [x] assign scsyndef parameters to controlbus (and plug parameters values)
- [x] multi scsyndef support
- [x] implement /freq and /amp from DAW midi message
- [o] *macOS* enable PluginCollider to use SuperCollider scsynth plugin that the user previously installed (handle notarization)
- [o] *Windows* bundle sndfile.dll within the plugin installation
- [ ] more accurate OSC DAW timing

# Build instructions

Be sure to install SuperCollider and JUCE dependencies; dont forget [sndfile](https://github.com/libsndfile/libsndfile) on Linux. Then clone recursivly the repository and build PluginCollider like a normal cmake project :

    git clone --recursive https://github.com/asb2m10/PluginCollider
    cd PluginCollider
    mkdir build
    cd build
    cmake ..       # add `-G Xcode` if you want to use Xcode
    make
