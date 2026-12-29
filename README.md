# JustBend

Play an ordinary 12-TET keyboard and hear just intonation. PureGlide finds the root of what you hold
and slides each note to its ratio above that root.

Windows VST3 plugins.

- **JustBend**: instrument. Saw/square/triangle/sine, unison, resonant low-pass, ADSR, 16 voices.
- **JustBend MIDI**: MIDI effect that sends MPE to your own synth.

## Get the Windows build
Open the Actions tab, pick the latest `build` run and download `PureGlide-Windows`.
Copy the `.vst3` items to `C:\Program Files\Common Files\VST3`.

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
