# Changelog

All notable changes to A1Edit are listed here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and versions
follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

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

[Unreleased]: https://github.com/panelab/a1edit/compare/v0.1.1...HEAD
[0.1.1]: https://github.com/panelab/a1edit/compare/v0.1.0...v0.1.1
[0.1.0]: https://github.com/panelab/a1edit/releases/tag/v0.1.0
