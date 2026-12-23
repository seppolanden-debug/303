# ACID-1 as a plugin (VST3, Windows)

The ACID-1 core from `core/` as an instrument in a DAW, with one panel in three layouts: piano roll, desk and
signal path. Switch between them at any time; the choice is saved with the project.

## Install

1. On GitHub: Actions, "plugin (Windows)", the latest green run, download `ACID-1-windows-vst3` (needs a GitHub
   sign-in).
2. Unzip it. Copy the whole `ACID-1.vst3` folder to `C:\Program Files\Common Files\VST3\`.
3. In Reaper: Options, Preferences, Plug-ins, VST, Re-scan. Then add **ACID-1** as a virtual instrument.
   In Ableton Live: Settings, Plug-Ins, set **Use VST3 Plug-In System Folders** to On and press Rescan. Then drag
   **ACID-1** from the plug-ins in the browser onto a MIDI track.

The panel uses the Microsoft Edge WebView2 Runtime, which Windows 11 and an updated Windows 10 already have.

## Use

- The patterns play in time with the host's transport. With the host stopped, **Play** in the panel previews.
- MIDI notes play the voice too; **Pattern on** switches the pattern playback off.
- Controllers move the knobs (74 cutoff, 71 resonance, 12 env mod, 75 decay, 16 accent, 104 tune, and the
  effects' numbers as on the FM-1).
- Double-click a knob (or Ctrl-click) to set it back to its start; Tune goes to exactly 0. Shift drags finely.
- **Drag pattern to a track**: the current pattern, or the chain, as a MIDI item.
- Ctrl-click a pattern number to copy the current pattern there.

## Build it yourself

Visual Studio 2022 or newer with the "C++ Clang tools", CMake 3.22 or newer, and the WebView2 NuGet package:

    nuget install Microsoft.Web.WebView2 -Version 1.0.3485.44 -OutputDirectory packages
    cmake -S plugin -B build -A x64 -T ClangCL -DJUCE_WEBVIEW2_PACKAGE_LOCATION=%CD%\packages
    cmake --build build --config Release

JUCE 9.0.7 is fetched by CMake. `-DACID1_STANDALONE=ON` also builds it as a program of its own.
Tests: `ctest --test-dir build -C Release`.

## Licence

ACID-1 is GPL-3.0-only. The plugin is built with [JUCE](https://juce.com), used here under the AGPLv3; a binary
built from this folder carries both licences' duties (its source must be available to whoever gets it). Selling
it closed would need a commercial JUCE licence, and would still not lift the GPL from the core. VST is a
trademark of Steinberg Media Technologies GmbH.
