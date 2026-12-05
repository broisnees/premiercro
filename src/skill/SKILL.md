---
name: a1edit
description: Build, inspect, edit and render A1Edit video editing projects (.a1edit) from the command line or over MCP. Use when asked to assemble clips into a sequence, cut a talking-head video by its transcript, remove silences or filler words, add animated captions, render a frame, export a video, or check what a media file contains.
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

## Every feature by name: `a1edit run` and MCP

The app keeps one command registry. Each command has a typed argument
schema, and the same names work three ways:

| Way | How |
| --- | --- |
| Command line | `a1edit run clip_split PROJECT.a1edit --frame 120 --json` |
| MCP, on a file (no window) | `a1edit mcp PROJECT.a1edit` (stdio) |
| MCP, on the open window | `a1edit mcp --attach` (I watch the edits and can undo them) |
| MCP over HTTP | `a1edit mcp PROJECT.a1edit --http 8765 --token SECRET` (localhost, `Authorization: Bearer SECRET`) |

`a1edit run list` lists the commands, `a1edit run NAME --help` prints one
command's JSON Schema. Arguments go as `--name value` (JSON values such as
`[1,2]` or `true` are parsed) or all at once with `--args '{...}'`. Add
`--dry-run` to see the diff an edit would make without making it, and
`--read-only` to refuse any edit. A headless run saves the project after
an edit that changed it.

Add it to Claude Code with:

```sh
claude mcp add a1edit -- a1edit mcp /path/to/project.a1edit
claude mcp add a1edit-live -- a1edit mcp --attach
```

### Tools

All frames are sequence frames; `sequence_get` gives the frame rate.

| Read | |
| --- | --- |
| `project_info` | Sequences, active sequence, undo state |
| `media_list` | Project panel items and bins |
| `sequence_get` | Tracks, clips (id, track, start, duration, in, path), markers, captions, In/Out; `effects: true` adds every effect parameter and keyframe |
| `clip_get` | One clip with its effects and parameter values at a frame |
| `effect_catalog`, `preset_list`, `export_presets` | What `effect_add`, `preset_apply` and `export_run` take |
| `transcript_get` | Indexed words with frames, speaker and whisper's confidence `p` |
| `transcript_find`, `transcript_fillers`, `transcript_takes`, `transcript_lowConfidence` | Word ranges to cut or check |
| `audio_summary`, `audio_silences` | Loudness (LUFS), peaks, silent ranges and a coarse waveform |
| `frame_render`, `frame_contactSheet` | PNG images of the result |
| `history_list` | The undo steps |

| Edit (each call is one undo step, "Agent: ...") | |
| --- | --- |
| `media_import`, `clip_place` | Bring in media and put it on the timeline (overwrite or insert) |
| `clip_trim`, `clip_split`, `clip_move`, `clip_delete`, `range_delete`, `clip_set` | Cut and arrange |
| `effect_add`, `effect_setParam`, `keyframe_add`, `effect_remove`, `preset_apply` | Effects and animation |
| `caption_add`, `captions_animate`, `captions_dodgeFaces`, `marker_add`, `inout_set` | Captions and markers |
| `transcript_cut`, `transcript_removeFillers`, `transcript_removeTakes`, `audio_removeSilences` | Text-based editing (ripple deletes) |
| `transcript_fixWord`, `transcript_renameSpeaker`, `transcript_vocabulary` | Transcript fixes |
| `edit_undo`, `edit_redo`, `project_save` | History and saving |
| `export_run` | Render and encode, with progress |
| `job_start`, `job_status`, `job_wait`, `job_cancel` | Background transcription, silence analysis, exports, background mattes, auto zoom and tracking |
| `commands_list`, `command_run` | Every other command: the app's own methods (`timeline.splitClip`, `mediaPool.newBin`...) and, attached, its menu commands (`ui_run`) |

Every editing tool takes `"dryRun": true`. Tools that delete media or
overwrite files need `"confirm": true` headless; attached, the app asks.

### Recipes

Tighten a talking-head video:

1. `job_start {"kind": "transcribe"}`, then `job_wait` (needs whisper.cpp's `whisper-cli` installed).
2. `transcript_takes` and `transcript_fillers` to see what goes; `transcript_removeTakes`, `transcript_removeFillers`.
3. `audio_silences {"threshold": -45, "minSeconds": 0.6, "padSeconds": 0.1}`, then `audio_removeSilences` with the same values.
4. `frame_contactSheet` to look over the result, `audio_summary` to check loudness.

Cut by words: `transcript_find {"text": "as I said before"}` returns word
indexes; `transcript_cut {"from": 120, "to": 145}` removes them.

Social captions: `captions_animate {"preset": "pop", "maxWordsPerLine": 3,
"keywords": ["free=🔥"]}` (presets: pop, bounce, typewriter, box, karaoke),
then `captions_dodgeFaces` on vertical video.

Cut the subject out: `job_start {"kind": "matte", "args": {"clip": 12}}` adds
Remove Background with a click in the middle and analyzes the whole clip;
`"points": [{"x": 0.5, "y": 0.3}, {"x": 0.9, "y": 0.1, "include": false}]`
(fractions of the frame) picks it, `"mode": "plate", "frame": 40` uses a frame
without the subject as a clean plate, and `"mode": "key"` keys a green screen.

Screen recordings: `job_start {"kind": "autozoom", "args": {"clip": 12}}`
zooms on the recorded clicks when the recording has them, else on where the
picture changes (`"from": "motion"`).

Tracking: `job_start {"kind": "track", "args": {"clip": 12, "target": 15,
"frame": 0, "x": 640, "y": 300}}` follows that point (sequence pixels) and
moves clip 15 with it; `{"clip": 12, "face": true}` blurs the main face.
`job_cancel` stops any of them.

Format templates: `sequence_applyTemplate {"template": "short"}` (or
youtubeTutorial, podcastClip; `"newSequence": true` for a copy) sets the frame,
lays the clips out, styles and builds captions from the transcript, and makes
`export_run` default to the template's preset.

Export: `export_presets`, then `export_run {"output": "/tmp/out.mp4", "preset": "h264"}`.
