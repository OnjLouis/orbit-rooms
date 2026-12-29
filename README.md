# Orbit Rooms

Orbit Rooms is an OnjMusic stereo effect inspired by the Nokia N86 3D ringing tones. Place it after an instrument or other audio source. In Komplete Kontrol, choose it from User Effects. There are 25 factory presets and 24 controls across three NKS pages.

## Controls

1. Motion. Motion, Speed, Motion depth, Doppler, Listening mode, Stereo width, Effect mix and Output gain.
2. Room. Room, Room mix, Room size, Decay scale, Early reflections, Reverb tail, High damping and Distance effect.
3. Placement. Placement, Azimuth, Source distance, Elevation, Extra curve, Timing, Cycle length and Manual BPM.

To spin in time, start with **Circular**. On page three set knob 6, **Timing**, to Host. Knob 7 sets quarter-note beats per cycle. Four beats gives one revolution per bar in 4/4. Try three beats in 3/4 or half a beat for eighth-note motion. Host follows tempo and aligns to the play position when supplied. With playback stopped or position unavailable, the motion continues at the current tempo. For an independent clock select Manual and enter a tempo from 20 to 400 BPM with knob 8. That tempo also supplies the fallback if Host has no tempo. All 25 presets and earlier projects start in Hz mode with their original Speed settings.

Choose **Fixed** on the Placement page to hold a direction and distance. An azimuth of zero is in front, minus 90 degrees is left, plus 90 is right, and either 180-degree value is behind. The Elevation control adds headphone tonal cues above or below the listener. The room's Distance effect controls the strength of distance attenuation.

Choose **Motion** to use the original path selector. Choose **Extra curve** for Figure Eight, Pendulum or Breathing Orbit, with Speed and Motion depth still available on the Motion page. Headphones add interaural delay and head shadow. Speakers use level panning. Stereo Width adjusts the stereo spread already present in the audio input.

Choose **Still** on the Motion page to centre the source and stop any moving path, including the extra curves. Moving off Still resumes the selected extra curve. Fixed placement stays at the chosen position. An enabled room still adds stereo reflections.

In the desktop editor, Tab and Shift+Tab navigate. The arrow keys adjust values. On a slider, Enter opens direct entry, Enter confirms, and Escape cancels. F1 opens help for the focused control. Escape exits help and restores focus.

## Install

Download the package for your platform and quit audio hosts before copying the desired formats from its Plug-ins folder. [Orbit Rooms releases](https://github.com/OnjLouis/orbit-rooms/releases/latest)

- **Windows x64.** Copy the VST3 bundle to Common Files\VST3, the CLAP plug-in to Common Files\CLAP, or the VST2-compatible DLL to your host's VST2 folder.
- **macOS Apple Silicon.** Open the disk image and copy the AU, VST3 and CLAP bundles to the Components, VST3 and CLAP folders under /Library/Audio/Plug-Ins. The corresponding folders under ~/Library/Audio/Plug-Ins are also supported.
- **Linux x64.** Copy the VST3 bundle to ~/.vst3 and the CLAP plug-in to ~/.clap. The binary build targets Debian 13 and compatible distributions.
- **Komplete Kontrol.** Copy the supplied User Content/OnjMusic/Orbit Rooms folder into your User Content/OnjMusic folder and rescan. Load an instrument first, then open User Effects in a following slot. This bank uses the VST3.

### Ableton Move and Schwung

In Schwung Manager, open **Modules**, choose **Install Custom Module** and paste the repository URL below. You can also upload the orbit-rooms-module.tar.gz release asset on that page. [Schwung Manager instructions](https://schwung.dev/manual.html)

```text
https://github.com/OnjLouis/orbit-rooms
```

Add Orbit Rooms to a track’s Audio FX or to its Master FX. To process a native Move track or its mix, enable **Link to Tempo** under Move Settings → Link and **Move → Schwung** under Schwung Global Settings → Audio. The Placement and Room pages contain their respective controls.

## Update

Keep the **Update** folder together somewhere writable. It needs Python 3.9 or newer. For a custom Windows VST2 folder you can keep the Update folder next to the DLL. The Windows launcher uses the Python launcher (py.exe). The Mac and Linux launcher also uses the system OpenSSL command. The updater checks Orbit Rooms’ release signature and the archive SHA-256 before changing any plug-in files.

- **Windows.** Double-click **Update Orbit Rooms.cmd**, or pass **--check** to verify what is available.
- **Mac.** Open **Update Orbit Rooms.command** in Finder.
- **Mac and Linux terminals.** In the Update folder, run the command below. Add **--check** to verify what is available.

```sh
sh Update-Orbit-Rooms.sh
```

Quit all audio hosts before confirming the update. The script looks for installed copies in standard plug-in folders. To use a custom location, pass **--directory** followed by the quoted path to the folder containing the plug-in. Repeat that option for each custom folder. System-wide locations can require administrator access. The updater displays each replacement and its rollback path. It only updates plug-in formats already installed. Keep the NKS library with your other Komplete Kontrol user content and copy a newer bank separately when one is offered. Schwung has its own manager for module updates.

For a manual rollback, quit the audio host, move the updated bundle or DLL aside, and extract the displayed **previous.zip** into the original plug-in folder. Keep the latest rollback archive until you've tested the update.

## Provenance

Orbit Rooms uses original signal processing and numerical room settings informed by the Nokia N86 factory reverb table. Railway Station uses the concert hall values as a starting point, and Duct uses the sewerpipe values. The motion curves, spatial cues and room waveform are original approximations. The effect uses algorithmic reverb and requires no impulse response files, Nokia code, firmware, ROMs, sound banks or audio samples. Nokia and Ableton are references to their respective products.

## Build

Use CMake 3.22 or later, C++17 and an out-of-tree build. Set the dependency paths below when configuring CMake.

| Setting | Dependency | Pinned revision |
| --- | --- | --- |
| JUCE_DIR | [JUCE](https://github.com/juce-framework/JUCE) | 91ad83ae34a81e0833b1a2b0866f54846370ae53 |
| ORBIT_ROOMS_CLAP_DIR | [CLAP JUCE Extensions with submodules](https://github.com/free-audio/clap-juce-extensions) | cacbc07d54a86f35c2c4430ab37cdb57b6b746da |
| ORBIT_ROOMS_VST2_HEADERS | [Xaymar VST2-compatible](https://github.com/Xaymar/vst2sdk) include directory | 339d4f31590bf77c0d0d248e09a380ac6285e069 |

VST3 builds by default. macOS also builds AU. The optional CLAP path enables CLAP and the Windows-only optional VST2-compatible path enables the legacy DLL. The CLAP submodule is at 195b42a004144fab0b3cf95e9c067187d15365b7 and CLAP Helpers at a380c978f429103e08afc1d17e9efbf3e3c96ee2.

For Move, build Schwung/Module.cpp as a shared ARM64 Linux library using the Schwung audio FX v2 headers, a 2.34 glibc target and -DORBIT_ROOMS_MOVE=1. Run `python Schwung/stage.py path/to/built.so path/to/stage/orbit-rooms`. The track loader expects orbit-rooms.so, and the package also provides dsp.so for master inserts saved before 0.2.1. The adapter uses fixed storage and targets the Move's 44.1 kHz stereo stream. [Schwung ABI sources](https://github.com/charlesvestal/schwung/tree/5271768839ae375aed42c6c7971e5c8e75916aa1/src/host)

The CTest target covers static positions, motion, Doppler, rooms, preset audio and fixed-buffer parity. The orbit-host test captures native VST3 state and checks native and NKS recall with a fixed stereo input.

