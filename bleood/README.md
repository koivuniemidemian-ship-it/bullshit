# How Bleood Stole Xmas — by ballhogaudio

A Christmas effect plugin (VST3 + Audio Unit for macOS) starring Bleood.
Turn the **Jolly** knob and your melody gets sparkle, a shimmering colour reverb, stereo width,
frosty air and little bell notes that hop on top of every note you play. Bleood bounces along.

## Get the installer

**Easiest: let GitHub build it**
1. Open the **Actions** tab → latest **Build How Bleood Stole Xmas installer** run.
2. Download the **How-Bleood-Stole-Xmas-Installer** artifact (a zip with `How Bleood Stole Xmas Installer.pkg`).
3. Double-click the `.pkg` and click through.

To publish a release with the `.pkg` attached, push a tag:
```
git tag bleood-v1.0.0 && git push origin bleood-v1.0.0
```

**Or build it on your own Mac**
1. In the `bleood` folder, double-click `Build Bleood Installer.command`
   (if macOS blocks it: right-click → Open → Open).
2. If it asks for Apple's Command Line Tools, install them and run it again.
3. `How Bleood Stole Xmas Installer.pkg` appears in the `bleood` folder after a few minutes.

| Format | Where | For |
|---|---|---|
| VST3 | `/Library/Audio/Plug-Ins/VST3/How Bleood Stole Xmas.vst3` | Ableton, FL Studio, Bitwig, Reaper, Studio One, Cubase |
| AU | `/Library/Audio/Plug-Ins/Components/How Bleood Stole Xmas.component` | Logic Pro, GarageBand |

Rescan plugins in your DAW; it is listed under **ballhogaudio** as a reverb effect.

The plugins and installer are ad-hoc signed, not notarised. On another Mac, macOS may ask
you to allow the installer in **System Settings → Privacy & Security**.

## What's inside

| Control | What it does |
|---|---|
| **Jolly** (big knob) | One macro for everything below. 0 = untouched, 10 = full Christmas |
| Decay, Size, Rooms | The colour reverb: Snow Globe, Chimney, Sleigh Hall, Cathedral, Ice Cave, Aurora |
| Jumpy, Speed | How many bell notes hop on your melody, and how fast (locks to the DAW tempo by default) |
| Chroma EQ | 6 bands (low/high cut 12/24/48 dB per octave, shelves, bells, notch). Shapes the reverb only or the whole sound |
| Settings | How much sparkle, reverb, width and air the Jolly knob adds, jump pattern, bell voice, octave range, swing, dry level, output |
| Presets | 8 built-in (Snow Globe, Midnight Cathedral, Ice Cave, Sleigh Ride, Elf Workshop, North Pole Lights, Bleood's Heist…) plus your own, saved for every project |

Every control is a real plugin parameter, so it can be automated.

## How it's built
| Path | What |
|---|---|
| `Source/PluginProcessor.*` | DSP: exciter (2× oversampled), chorus, generated-impulse convolution reverb, tempo-synced echoes, 6-band EQ, air and presence shelves, glue compressor; live pitch tracking that triggers the jumpy bell voices |
| `Source/PluginEditor.*` | Hosts the interface in a native web view; sends parameters both ways, streams spectra, levels and note events to the page |
| `Resources/index.html` | The interface. Opened in a normal browser it runs its own preview engine, so you can try it with an MP3 |
| `Build Bleood Installer.command` | Fetches JUCE 8 (and CMake if missing), builds a universal binary, ad-hoc signs, makes the `.pkg` |
| `../.github/workflows/bleood.yml` | Runs the same script on GitHub's macOS runners whenever `bleood/` changes |

Built with [JUCE](https://juce.com) 8, which the build script downloads. Check JUCE's licence terms before distributing builds publicly.
