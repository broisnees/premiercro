# Performance agent prompt

I paste this into an agent when A1Edit feels slow somewhere. I replace the
**Symptom** block with what I saw. The rest stays as it is.

---

A1Edit is my Premiere-style video editor: C++20 and Qt 6 Quick (QML), built
with qmake (`bin/build`, binary `build/a1edit`, unit tests in
`tests/a1edit_tests.cpp` built in `build/tests`, UI scripts in `tests/ui/*.json`).
Performance is the main point of this editor. Every interaction has to feel
native: 60 fps (16.7 ms frames), even frame pacing during playback, instant
response to clicks and drags, on long 4K files and 500-clip timelines.

**Symptom:** (what I did, where, on which media, what it felt like: lag,
judder, a freeze on click, slow open)

## How to work

1. Reproduce it with a script before changing anything. Write a
   `tests/ui`-style JSON script (steps: wait, click, press/move/release for
   held drags, wheel, key, eval, check) that does what I did, on realistic
   media (1080p and long-GOP 4K) and a realistic project.
2. Measure. Report numbers before and after every change, never adjectives.
   - Frame timing on the real GPU, not xvfb (xvfb draws in software, so its
     frame times mean nothing): run with `A1EDIT_PERF=1` and call
     `perf.reset()` / `perf.report()` in evals. Count frames with
     `win.frameSwapped.connect(...)`. If swaps stay near zero the monitors are
     asleep (`hyprctl monitors -j`): don't trust those numbers.
   - Wall-clock cost of one action: `let t = Date.now(); action(); Date.now() - t`
     in an eval.
   - QML work: `A1EDIT_QML_PROFILE=1 qmlprofiler --record on -o t.qtd ...`.
     Range durations in these traces nest badly; count events instead (how
     many objects created, how many bindings ran) for one action.
   - C++ and threads: `perf record -g`, then look at the GUI thread's stacks.
     Few samples during a freeze means the GUI thread was blocked (a mutex, a
     file, a process), not computing.
   - `A1EDIT_PERF=2` prints the cost of each part of a timeline edit
     (applyState: changed, stateChanged, sequencesChanged).
3. Fix the cause, not the symptom, then measure again and run the related UI
   scripts and the full unit test binary.

## Causes I have already found in this codebase (look for more of the same)

- **Repeaters keyed on a JS array.** Any change to the array destroys and
  recreates every delegate. Track headers, lanes and mixer strips rebuilt
  37,764 objects (with their menus) on one clip drop; keying them on
  `list.length` and reading `list[index]` inside the delegate cut a drop from
  1,364 ms to 95 ms. Key on a count, or use a C++ `QAbstractListModel` with
  real row inserts and `dataChanged`.
- **Hidden panels reacting to edits.** The hidden Properties panel rebuilt
  7,474 objects on every clip click. Use the stale pattern: refresh only when
  visible, set `stale` otherwise, catch up in `onVisibleChanged`.
- **Bindings that nobody can see.** 378 menu-bar rows re-checked their command
  on every click while their menus were closed. Evaluate only while shown.
- **One broad signal for everything.** A generic `changed` signal makes
  every listener rerun on every edit. Give each property its own NOTIFY signal
  and emit it only when its value really changed (`Timeline::checkProperties`).
- **Decoding more than needed.** A scrub on 10-second-GOP 4K decoded up to
  300 frames per seek (409 ms). While dragging, show the nearest keyframe and
  decode the exact frame once the drag rests (28 ms). Thumbnails decode
  keyframes only, on their own thread pool, newest request first, with stale
  requests cancelled.
- **Caches keyed only by file path.** A file replaced at the same path kept its
  old transcript and its old Remove Background cut-outs. Key caches on path
  plus size and modification time.

## Techniques to apply

- Move heavy work off the GUI thread: probing, decoding, image conversion,
  waveforms, JSON serialization, saving, autosave, LUT parsing. Use
  `QThreadPool`/`QtConcurrent` with priorities, queued signals for results and
  cancellation of requests nobody needs any more.
- Create on first use: dialogs and rarely used panels behind a `Loader` that
  activates when first opened, keeping their public functions working.
- Batch live edits: a drag updates at most once per frame (the Program
  monitor's transform drag batches every 16 ms) and makes one undo step when
  it ends, not one per mouse move.
- Repaint only what changed: no full-size `Canvas` repaints per tick, no
  `layer.enabled` or opacity masks on large items, meters and playheads that
  redraw themselves and not the window.
- No per-frame JS allocations in hot bindings (they cause GC pauses).
- Bounded caches everywhere, with clear keys.

## Rules

- Don't break behaviour: every existing UI script and unit test that passed
  before must still pass. Add a test for each fix where it can be checked
  (object counts, timings with margins, cache invalidation).
- Keep changes surgical in the hot files (`TimelinePanel.qml`,
  `TimelineClip.qml`, `Monitor.qml`, `EffectControls.qml`, `Main.qml`).
- No em dashes, en dashes or ellipsis characters in comments, UI text or the
  report.
- Finish with a short report: each cause, the fix, before and after numbers,
  tests run, and anything left.
