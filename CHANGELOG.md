# Changelog

All notable changes to A1Edit are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions
follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.2.0]

### Fixes

- Windows and macOS: the ffmpeg and ffprobe shipped with A1Edit are
  found beside the app, so the start-up check no longer asks you to
  install them; the Windows installer adds the Visual C++ runtime the
  app needs.
- The interface tries Vulkan before falling back to drawing on the CPU.
- macOS: Quit works after a dialog has been open; packages carry their
  own ffmpeg and ffprobe.

### Audio overhaul

- Rebuilt so they sound right: Multiband Compressor, DeNoise,
  Dynamics Processing, Hard Limiter, DeEsser, Pitch Shifter (a
  phase-locked phase vocoder) and Studio Reverb (a feedback delay
  network). Every audio effect is now a node in one real-time rack.
  It allocates nothing while playing and stays in sync with the
  picture by compensating for each effect's delay.
- New effects:
  - Dynamics: Upward Compressor, Expander, Transient Shaper, Leveler,
    Clipper, Loudness Maximizer, Noise Gate, sidechain keys, and Auto
    Duck.
  - Repair: Noise Reduction with Get Noise Profile, DeHiss, Wind Noise
    Reduction, DePlosive, DeBreath, DeCrackle, Mouth De-click, Click
    Remover with an AR-model detector, DeHummer with drift tracking,
    and DeReverb.
  - Space: Plate, Spring, Gated, Shimmer and Reverse Reverb.
  - Delay: Stereo, Multitap, Ducking and Analog Delay.
  - Modulation: Chorus, Flanger with through-zero flanging, Phaser,
    Rotary Speaker, Ensemble, Tremolo, Wahwah and Auto Filter.
  - Character: Distortion with Audacity's eleven types, Tape, Exciter,
    Formant Shifter, Pitch Correction and Doppler.
  - EQ: Filter Curve EQ, Linear Phase and dynamic bands in the
    Parametric Equalizer, Match EQ, Auto EQ for Speech, and Graphic EQ
    Matched mode.
- Audacity's Effect, Analyze and Generate menus for clip audio:
  - Edit: Change Speed, Tempo and Pitch, Sliding Stretch, Paulstretch,
    Spectral Edit and Remove Silences.
  - Track tools: Align Tracks, Trim Audio, Duplicate to New Track,
    Crossfade Clips and Tracks, and Mix and Render.
  - Macros and Repeat Last.
  - Envelope Follower: one clip's loudness becomes volume keys that
    duck the others or make them follow it.
  - DeHummer Learn Hum: 50 or 60 Hz and the harmonics, from the
    selection.
  - Plot Spectrum, Contrast and Statistics, with CSV export.
- Seeing the sound:
  - Spectrogram and Multi-view for clips, and clipping drawn in red.
  - Meters: VU, PPM, K-14 and K-20 ballistics, an RMS core, short-term
    LUFS and true peak, and a phase correlation meter.
  - Loudness Meter history, plus Sequence > Analyze Loudness with a
    dialogue-gated reading.
  - Effect editors draw what each effect does: EQ and filter curves,
    dynamics transfer curves, the waveshaper, delay taps, reverb decay
    with RT60, the noise print, the Phaser's swept notches, the gain
    each band gets in spectral repair, and a goniometer with a mono-sum
    check for stereo and modulation effects.
- Effect editors: presets, A/B compare, double-click to reset a
  slider, Shift to drag ten times finer, and remembered window sizes.
- Playback: gapless loop seams and Play at Speed. Keyframed effect
  parameters update every 64 samples.
- Breaking change: the audio Echo, Invert and Channel Mixer have their
  own effect types now, so they no longer load the video effects'
  settings. Older projects are converted when opened.

## [0.1.1]

- macOS: smoother playback and scrubbing; stepping backward reuses the
  frames decoded on the way instead of seeking again.
- macOS: opened from the Finder or the Dock, A1Edit finds Homebrew's
  ffmpeg and ffprobe.
- Smooth playback on weak and GPU-less machines: Playback Resolution
  Auto, a software interface renderer where the only GPU is a CPU
  rasterizer, background work that leaves a core free for playback.
- GPU safety: a GPU that crashes or hangs A1Edit is remembered and
  skipped; GPU exports have a time limit and fall back to the CPU.
- Ripple Delete closes a gap on its own track when sync-locked tracks
  have clips across it; trim cursors on the timeline.
- Importing a clip no longer decodes all of it looking for captions it
  doesn't carry.
- Floating panel windows keep their panels when they are rebuilt.

## [0.1.0]

The first public release.

- Premiere-style Editing workspace: Source and Program monitors, Effect
  Controls, Project bin, tools, a multitrack timeline and audio meters.
- GPU decoding and compositing, Lumetri-style color, scopes and LUTs.
- Audio Track Mixer with automation (read, latch, touch, write), submixes,
  track effects and Safe During Write.
- Text-based editing with transcripts, filler-word and pause removal.
- Export through FFmpeg, plus XML, AAF, EDL and caption interchange.
- Installers for Linux (AppImage, .deb), Windows and macOS (Apple Silicon
  and Intel).

[Unreleased]: https://github.com/panelab/a1edit/compare/v0.2.0...HEAD
[0.2.0]: https://github.com/panelab/a1edit/compare/v0.1.1...v0.2.0
[0.1.1]: https://github.com/panelab/a1edit/compare/v0.1.0...v0.1.1
[0.1.0]: https://github.com/panelab/a1edit/releases/tag/v0.1.0
