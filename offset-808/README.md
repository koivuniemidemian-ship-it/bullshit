# OFFSET 808

Draw the DC offset of your 808s. VST3 + Audio Unit for macOS (Apple Silicon + Intel).

## Download

**[OFFSET-808-Installer.pkg](https://github.com/koivuniemidemian-ship-it/bullshit/releases/download/offset-808-latest/OFFSET-808-Installer.pkg)**

Double-click it and click through. It installs to `/Library/Audio/Plug-Ins/VST3` and `/Library/Audio/Plug-Ins/Components`. Rescan plugins in your DAW; it shows up under **Damp Audio**.

The installer is not notarized, so the first time macOS blocks it. Go to **System Settings → Privacy & Security** and click **Open Anyway**.

## Using it

- **Drag an 808** (WAV, AIFF, MP3, FLAC) onto the plugin, or click **Load 808**. It shows under the curve and Length snaps to its duration.
- **Draw** the offset with the mouse. **Line** drags straight ramps, **Erase** (or Alt / right-drag) pulls back to zero. **Undo**, **Clear**.
- **Transient** zooms onto the first 120 ms of the hit. Scroll to zoom around the cursor, Shift+scroll to pan.
- **Preview** plays the 808 through the plugin. **Export WAV** saves it to `Music/OFFSET 808/` and shows it in Finder. **Drag WAV out** drags the processed 808 straight onto a track.
- On a track as an insert, the curve restarts on every hit louder than **Trigger**.

| Knob | What it does |
|---|---|
| Range | How far the curve can push the offset (±) |
| Glide | Smooths the curve so steps don't click |
| Drive | tanh saturation after the offset; this is what makes the offset audible |
| Output | Output level |
| Length | How long the drawn curve lasts |
| Trigger | Input level that restarts the curve on a track |

A DC offset is silent on its own. You hear it through Drive, or through whatever clips or saturates later in your chain. Some limiters and high-pass filters remove DC.

## Building

Every push that touches `offset-808/` builds the installer on GitHub Actions (`.github/workflows/offset-808.yml`) and republishes the link above.

On your own Mac (needs Xcode command line tools and CMake 3.22+):

```bash
cd offset-808
git clone --depth 1 --branch 8.0.4 https://github.com/juce-framework/JUCE.git JUCE
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"
cmake --build build --config Release -j
bash packaging/build_pkg.sh 1.0.0
```

Built with [JUCE](https://juce.com) 8 (AGPLv3 or commercial license). Check JUCE's terms before selling it.
