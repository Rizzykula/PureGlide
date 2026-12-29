# JustBend

Play an ordinary 12-TET keyboard and hear just intonation. PureGlide finds the root of what you hold
and slides each note to its ratio above that root.

Two plugins (VST3 and Standalone, plus AU on macOS):

- **JustBend**: instrument. Saw/square/triangle/sine, unison, resonant low-pass, ADSR, 16 voices.
- **JustBend MIDI**: MIDI effect that sends MPE to your own synth.

## Get the Mac and Windows builds (no local tools)
1. Create a GitHub repository and upload the contents of this folder, including the hidden `.github` folder.
2. Open the Actions tab and wait for the `build` run (or start it with "Run workflow").
3. Download `PureGlide-Windows` or `PureGlide-macOS` from that run.

## Build on your own computer
Needs CMake 3.22+, git and Visual Studio 2022 (Windows) or Xcode (macOS).

    cmake -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release --parallel
    ctest --test-dir build -C Release

## Install
- Windows VST3: `C:\Program Files\Common Files\VST3`
- macOS VST3: `/Library/Audio/Plug-Ins/VST3`; AU: `/Library/Audio/Plug-Ins/Components`

The Mac builds are not notarized, so macOS may block them. After copying, run
`xattr -dr com.apple.quarantine <path to the plugin>`.

## Using JustBend MIDI
Route its MIDI output to a synth with MPE on, pitch bend range 48 semitones (match "MPE range").
MIDI effect routing differs between DAWs, and some do not accept VST3 MIDI effects or pass their
pitch bend through. Logic loads the AU as a MIDI FX. If routing is a problem, use the Synth.

## Controls
- **Root mode**: Chord (reads inversions), Lowest note, Most played, Fixed key.
- **Amount**: 0% is normal tuning, 100% is the full ratio.
- **Glide / shape**: how notes slide when the root changes.
- **Ratios**: type `5/4`, `7:4` or cents such as `386.3`. Press Return.
- **Detune**: extra cents per interval.

The root itself always stays at its 12-TET pitch (A = 440 Hz), so the tuning never drifts.

## Licence note
Built on JUCE 8, which is dual licensed (AGPLv3 or a JUCE commercial licence). Check its terms
before you sell or share builds.

## BendOne
A separate, simple synth. The pitch wheel (or the Bend knob) moves one note of a chord: the last,
highest or lowest held note, or all of them. The note is chosen when the bend starts.
**Auto return** slides it back to normal after "Hold ms", taking "Return ms".

## Single-note bend in JustBend
The pitch wheel or Bend knob moves the last, highest or lowest held note, or all notes ("Bend which").
"Auto return" slides it back after "Hold ms", taking "Return ms".

## JustScope
A visualizer for a mixer slot; audio passes through unchanged. Views: Shape (draws figures even from
mono sound), XY stereo, Goniometer, Waveform and Spectrum.

## JustDraw
An instrument that plays a picture (PNG, JPG, GIF, SVG), an OBJ model, words or a built-in shape as
sound: left is X, right is Y. View it with JustScope set to "XY stereo". Put nothing that changes the
sound (reverb, distortion, panning) between them.

JustScope has a **Full screen** button. Press Esc or double-click the picture to return.
