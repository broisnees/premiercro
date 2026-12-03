---
name: a1edit
description: Build, inspect and render A1Edit video editing projects (.a1edit) from the command line. Use when asked to assemble clips into a sequence, render a frame, export a video, or check what a media file contains.
---

# A1Edit

A1Edit is a non-linear video editor. Projects are JSON files ending in
`.a1edit`. Every command below runs without a display, takes `--json` for
machine-readable output, exits 0 on success and 1 on failure with the error
on stderr.

| Command | What it does |
| --- | --- |
| `a1edit probe FILE` | Duration, size, frame rate and audio of a media file |
| `a1edit new PROJECT.a1edit MEDIA...` | New project with the media placed end to end on V1/A1 |
| `a1edit info PROJECT.a1edit` | Sequence format, duration, tracks and clips |
| `a1edit frame PROJECT.a1edit FRAME OUT.png` | Render one frame (number or timecode `00:00:01:00`) |
| `a1edit presets` | Export presets this machine's ffmpeg can encode |
| `a1edit export PROJECT.a1edit OUT [--preset ID] [--in-out]` | Render and encode the sequence |
| `a1edit open [FILE]` | Open the editor window |

Edit a project by changing its JSON: `sequence.clips[]` holds each clip's
`track`, `start`, `duration` and `in` in sequence frames, plus `opacity`,
`scale`, `x`, `y`, `rotation`, `volume`, `transIn` and `transOut`. Run
`a1edit info` afterwards to check it still loads.
