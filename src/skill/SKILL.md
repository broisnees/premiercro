---
name: premiercro
description: Build, inspect and render Premiercro video editing projects (.pcro) from the command line. Use when asked to assemble clips into a sequence, render a frame, export a video, or check what a media file contains.
---

# Premiercro

Premiercro is a non-linear video editor. Projects are JSON files ending in
`.pcro`. Every command below runs without a display, takes `--json` for
machine-readable output, exits 0 on success and 1 on failure with the error
on stderr.

| Command | What it does |
| --- | --- |
| `premiercro probe FILE` | Duration, size, frame rate and audio of a media file |
| `premiercro new PROJECT.pcro MEDIA...` | New project with the media placed end to end on V1/A1 |
| `premiercro info PROJECT.pcro` | Sequence format, duration, tracks and clips |
| `premiercro frame PROJECT.pcro FRAME OUT.png` | Render one frame (number or timecode `00:00:01:00`) |
| `premiercro presets` | Export presets this machine's ffmpeg can encode |
| `premiercro export PROJECT.pcro OUT [--preset ID] [--in-out]` | Render and encode the sequence |
| `premiercro open [FILE]` | Open the editor window |

Edit a project by changing its JSON: `sequence.clips[]` holds each clip's
`track`, `start`, `duration` and `in` in sequence frames, plus `opacity`,
`scale`, `x`, `y`, `rotation`, `volume`, `transIn` and `transOut`. Run
`premiercro info` afterwards to check it still loads.
