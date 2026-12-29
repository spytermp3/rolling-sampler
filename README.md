# Rolling Sampler

A VST3 effect that always keeps the last 30 seconds of its input.
Audio passes straight through.

## Using it

Put it on the track or bus you want to sample.

| Action | How |
|---|---|
| Grab the last 30 s | **CAPTURE LAST 30s**, or note B4 (MIDI 59) |
| Chop continuously | Tick **Auto-capture every 30s** (also an automatable parameter) |
| Trim | Drag across the big waveform; double-click to select all |
| Play | **Play** (selected region), double-click a clip, or notes C5-G5 (MIDI 60-67, whole clip) |
| Protect a clip | **Keep** |
| Export | **Drag to DAW** or **Save WAV** (files go to `Music/Rolling Sampler`) |

- It holds 8 clips. A ninth pushes out the oldest one that isn't kept.
  If all the older ones are kept, the oldest of them goes.
- Clips are saved inside your DAW project (24-bit FLAC, so peaks above 0 dBFS are clipped).
  A full set of 8 can add tens of MB to the project.
- The live 30-second history is not saved, and resets if the sample rate changes.
- It only records while the DAW is processing the plugin. Some DAWs suspend plugins on silent tracks.
- Playback is one clip at a time, at original pitch.

## Get it onto Windows

### Option A: let GitHub build it (nothing to install)
1. Unzip, then create a new repository on github.com.
2. Use "uploading an existing file" and drag in everything **inside** the `RollingSampler`
   folder, including `.github`. `CMakeLists.txt` must be at the top level of the repository.
3. Open the **Actions** tab and wait for "Build plugin" to finish.
4. Open the run and download `RollingSampler-Windows`.

### Option B: build it yourself
Install Visual Studio 2022 Community (with "Desktop development with C++") and Git, then run
these in "Developer PowerShell for VS 2022" from this folder:

    cmake -S . -B build
    cmake --build build --config Release

The result is in `build\RollingSampler_artefacts\Release\VST3`.

### Install
Copy the whole `Rolling Sampler.vst3` folder to `C:\Program Files\Common Files\VST3\`.

## FL Studio setup
1. **Options > Manage plugins > Find installed plugins**. It appears under
   Plugin database > Installed > Effects.
2. Load it in a mixer insert slot on the track you want to sample (Master records everything).
3. Open the wrapper settings (cog) and turn off **Allow smart disable**, so FL keeps
   recording through quiet passages.

### Playing clips from the piano roll (optional)
1. In the plugin's wrapper settings, set **MIDI Input port** to an unused number, such as 1.
2. Add a **MIDI Out** channel and set its **Port** to the same number.
3. Notes on that channel now control the sampler: **B4** captures, **C5 to G5** play clips 1-8.

## Tests

Add `-DBUILD_TESTS=ON` when configuring, build, then run `RollingSamplerTests`.

## License note

JUCE is dual-licensed (AGPLv3 or commercial). Fine for personal use; check the terms
before distributing the plugin.
