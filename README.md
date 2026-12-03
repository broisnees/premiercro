<img src="assets/icon.svg" width="64" height="64" alt="">

# Premiercro

A non-linear video editor I'm building from scratch in C++ and Qt Quick,
laid out like Premiere Pro's Editing workspace: Source and Program monitors,
Effect Controls, the Project bin, a tools strip, a multitrack timeline and
audio meters.

![Premiercro editing a sequence with a cross dissolve](docs/screenshot.png)

## What works

Nearly all of Premiere Pro's editing surface: `docs/todo.md` tracks 1,423
items from Premiere's menus, panels, shortcuts, preferences, effects and
export settings, and about 1,300 of them work. The main areas:

- **Projects**: several sequences per project, bins, list, icon and
  freeform views, subclips, Interpret Footage, proxies, Link Media, Project
  Manager, autosave with crash recovery, and AAF, XML, EDL and ALE
  interchange.
- **Timeline**: every Premiere tool (Selection, Track Select, Ripple, Roll,
  Rate Stretch, Razor, Slip, Slide, Pen, Hand, Zoom, Type). Also trim mode,
  sync locks, track targeting, markers, groups, nests, multi-camera editing,
  captions, adjustment layers and render previews.
- **Effects**: Motion, Opacity and Time Remapping, about 200 video and
  audio effects and transitions, and keyframes with value and speed graphs.
  Masks on Opacity, Lumetri and most video effects, with tracking. Effect
  presets.
- **Color**: the Lumetri Color panel (Basic, Creative looks and LUTs,
  curves, wheels, HSL Secondary, vignette), Comparison View and Apply Match,
  Lumetri Scopes, and HDR and log footage tone-mapped to the sequence.
- **Graphics**: text, shapes, images and video clips as layers in one
  graphic, with layer groups. Responsive design, text styles, Roll/Crawl,
  templates (built in, your own, and local folders), and typing in the
  Program Monitor.
- **Audio**: the Audio Track and Audio Clip mixers with automation,
  submixes, sends, five inserts per track and a Mix track. Also Essential
  Sound, loudness matching, voice-over recording, and meters with solo.
- **Export**: H.264, H.265, AV1, VP9, ProRes, DNxHR, image sequences and
  audio formats, on hardware encoders where the GPU has them, with captions,
  markers and metadata.
- **Interface**: Premiere's workspaces and rearrangeable panels, remappable
  shortcuts with Premiere, Avid and Final Cut Pro 7 layouts, and the
  monitors' overlays, guides, rulers and button editor. Translated into
  German, Spanish, French, Japanese and Nepali.

## How it's fast

- **GPU decode**: NVDEC through CUDA on NVIDIA, VAAPI elsewhere on Linux,
  VideoToolbox on macOS and D3D11VA on Windows, with a
  fallback to multithreaded software decoding per file the moment the
  hardware refuses a stream. VAAPI is skipped on NVIDIA, where its driver can
  hang instead of failing.
- **GPU compositing**: the monitors draw every layer through the Qt Quick
  scene graph (Vulkan or OpenGL), so scale, rotation, opacity and dissolves
  cost the GPU, not the CPU, and so do Lumetri (one 3D LUT), the effect
  passes, masks and blend modes. Frames go up as YUV (10-bit and HDR as
  16-bit textures) and convert in shaders, decoded only as large as the
  monitor shows them.
- **Prefetch**: a render thread keeps six frames ahead while playing, and
  scrubbing always renders the latest request and drops the rest.
- **Audio** is mixed a quarter second ahead on its own thread, so a slow
  decode plays silence for a moment rather than stalling the UI.

Export renders with the same QRhi renderer as the monitors, offscreen
(Vulkan, Metal, D3D11, or OpenGL through EGL when headless), so what plays is
what renders, and pipes frames to `ffmpeg` for encoding. Without a GPU, the
software renderer runs the same math, spread across the CPU cores.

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
bin/build        # build/premiercro
bin/test         # about 180 unit tests: edits, decoders, both renderers, export, audio
bin/uitest-fast  # 139 scripted UI tests, in parallel under Xvfb
bin/install      # makepkg -fsi, adds it to the app launcher
```

## Not built yet

What's left is mostly what needs other hardware, platforms or services:
5.1 and multichannel mixing (the mixer is stereo), Windows and macOS builds
that haven't run in CI yet, free-floating panels, and Adobe-only formats and
cloud features (Team Projects, Frame.io, .mogrt). `docs/todo.md` has the full
list, with notes on the partly working items.
