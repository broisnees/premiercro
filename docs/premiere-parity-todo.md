# Premiere parity: the small things

Worked through in order; each item is committed with a test (UI script in
`tests/ui/` or a unit test) and, where it touches a hot path, measured
against the perf-guard budgets. `[x]` done, `[ ]` open, `[-]` dropped (why).

## Timeline look
- [x] Default labels as Premiere: Video Iris, Movie (A/V) Violet, Audio Caribbean
- [x] Audio clip channel labels (L / R) at the clip's left edge, as Premiere (already there for stereo clips)
- [x] Audio crossfade drawn as Premiere's box: see-through, light outline, two crossing curves; Constant Power by default
- [ ] Track header keyframe navigator (add/remove, previous, next) on tall audio tracks
- [ ] Audio master meter: S (solo) buttons under each channel, dB scale
- [ ] Monitor control tooltips (Select Playback Resolution, Select Zoom Level, Settings)

## Masks and Program Monitor
- [x] Live mask drags at frame rate, one undo step
- [x] Ellipse / rectangle vertices; Cmd-click add / delete vertex
- [x] Feather and expansion handles, dashed feather guide
- [x] Mask (1) group in Effect Controls
- [x] Anchor point target, drag to move the anchor
- [x] Drag outside a corner to rotate
- [ ] Side handles scale width / height alone when Uniform Scale is off
- [ ] Scale about the anchor point

## Perf sweep (perf-guard)
- [ ] Timeline horizontal / vertical scroll at 500 clips: GUI time per step
- [ ] Timeline zoom at 500 clips
- [ ] Project panel scroll at 1000 items (list and icon view)
- [ ] Effect Controls with 20 effects: scroll and slider drag
- [ ] Panel resize and drag (splitter) frame time
- [ ] Idle CPU and redraws with meters, mixer and scopes open
- [ ] Playback: GUI time per frame with the timeline and Effect Controls open
- [ ] Memory flat over 60 s idle and over 200 edits

## From the audit (added below as it lands)
