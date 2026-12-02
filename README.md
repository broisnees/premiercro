<img src="assets/icon.svg" width="64" height="64" alt="">

# Premiercro

A non-linear video editor I'm building from scratch in C++ and Qt Quick,
laid out like Premiere Pro's Editing workspace: Source and Program monitors,
Effect Controls, the Project bin, a tools strip, a multitrack timeline and
audio meters.

![Premiercro editing a sequence with a cross dissolve](docs/screenshot.png)

## What works

- **Import** video, audio and stills (anything FFmpeg reads) through the
  desktop file chooser or by dropping files on the window.
- **Source monitor** with In/Out marks, then **Insert** (`,`) and
  **Overwrite** (`.`) into the sequence at the playhead on the targeted tracks.
- **Timeline** with linked video and audio, drag to move across time and
  tracks (overwrite, or insert with Ctrl when dropping from the bin), edge trims,
  snapping, markers, sequence In/Out, Lift and Extract, add tracks, lock,
  mute, solo and hide.
- **Tools**: Selection, Track Select Forward, Ripple Edit, Rolling Edit,
  Razor, Slip and Hand.
- **Effect Controls** per clip: position, scale, rotation, opacity and volume,
  with Premiere's scrubbable numbers. Slider drags merge into one undo step.
- **Transitions**: cross dissolve and audio crossfade on a cut (`Ctrl+D`,
  `Ctrl+Shift+D`), or a fade from or to black on a free edge.
- **Playback** with J/K/L shuttle, playback resolution, loop, safe margins
  and live audio meters.
- **Export** to H.264 or H.265 on the NVIDIA encoder, x264, x265 or ProRes 422
  HQ, for the whole sequence or In to Out.
- **Undo history** panel, atomic saves (`.pcro`, JSON), and an autosave every
  30 seconds that the next launch offers back after a crash.

## How it's fast

- **GPU decode**: NVDEC through CUDA on NVIDIA, VAAPI elsewhere, with a
  fallback to multithreaded software decoding per file the moment the
  hardware refuses a stream. VAAPI is skipped on NVIDIA, where its driver can
  hang instead of failing.
- **GPU compositing**: the monitors draw every layer through the Qt Quick
  scene graph (Vulkan or OpenGL), so scale, rotation, opacity and dissolves
  cost the GPU, not the CPU. Frames are decoded only as large as the monitor
  shows them.
- **Prefetch**: a render thread keeps six frames ahead while playing, and
  scrubbing always renders the latest request and drops the rest.
- **Audio** is mixed a quarter second ahead on its own thread, so a slow
  decode plays silence for a moment rather than stalling the UI.

Export renders on the CPU with the same layer list the monitor draws, so what
plays is what renders, and pipes frames to `ffmpeg` for encoding. A 5-second
1080p sequence exports in about 2 seconds with NVENC on an RTX 2060 Super.

## Keys

| Key | Action |
| --- | --- |
| `Space` | Play / stop the active monitor |
| `J` `K` `L` | Shuttle back, stop, forward (repeat for 2×, 4×, 8×) |
| `←` `→`, `Shift+←` `→` | Step 1 or 5 frames |
| `↑` `↓` | Previous / next edit point |
| `I` `O`, `Shift+I` `O` | Mark In / Out, go to In / Out |
| `,` `.` | Insert / Overwrite from Source |
| `;` `'` | Lift / Extract In to Out |
| `Ctrl+K` | Add edit at playhead |
| `Q` `W` | Ripple trim previous / next edit to playhead |
| `Delete`, `Shift+Delete` | Clear, ripple delete |
| `Ctrl+D`, `Ctrl+Shift+D`, `Shift+D` | Video, audio, both transitions |
| `M`, `Shift+M` | Marker, next marker |
| `V` `A` `B` `N` `C` `Y` `H` | Selection, Track Select Forward, Ripple, Roll, Razor, Slip, Hand |
| `S` | Toggle snapping |
| `=` `-` `\` | Zoom in, out, to sequence |
| `Ctrl+Z`, `Ctrl+Shift+Z` | Undo, redo |
| `Ctrl+I`, `Ctrl+M` | Import, export |
| `Ctrl+S`, `Ctrl+O`, `Ctrl+N` | Save, open, new |
| `?` | All shortcuts |
| `Ctrl+Q` | Quit (asks first with unsaved changes) |

`Q` and `W` keep their Premiere meaning, so quitting is `Ctrl+Q` here rather
than Omarchy's usual `Q`.

## Command line

Every command runs without a display, takes `--json`, and exits 1 with the
error on stderr when it fails.

```sh
premiercro probe clip.mp4
premiercro new cut.pcro intro.mp4 main.mp4      # media end to end on V1/A1
premiercro info cut.pcro
premiercro frame cut.pcro 00:00:01:00 frame.png
premiercro presets
premiercro export cut.pcro cut.mp4 --preset h264_nvenc
premiercro skill install                        # agent skill for the above
```

`PREMIERCRO_HWACCEL=off` forces software decoding and `=vaapi` forces VAAPI.

## Build

Needs `qt6-base`, `qt6-declarative`, `qt6-multimedia`, `qt6-svg`,
`qt6-wayland` and `ffmpeg`.

```sh
bin/build      # build/premiercro
bin/test       # 34 tests: edits, decoders, compositor, export, recovery
bin/install    # makepkg -fsi, adds it to the app launcher
```

## Not built yet

Keyframes, clip speed, titles and text, color correction, effects beyond
Motion/Opacity/Volume, nested sequences, multiple sequences, proxies and
audio track mixing are next. Monitor previews upload RGBA frames; moving the
YUV to RGB conversion into a shader is the next step for 4K playback.
