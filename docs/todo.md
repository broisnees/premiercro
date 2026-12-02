# Premiercro todo

Checklist against `docs/premiere-features.md`. `[x]` works and is tested or
checked in the app, `[~]` partly there, `[ ]` not started. Order inside each
section is roughly the order I'm building it in.

## Engine

- [x] Decode with FFmpeg, NVDEC/VAAPI/VideoToolbox/D3D11 hardware with software fallback
- [x] YUV 4:2:0 / NV12 / RGBA frames straight to the GPU, color conversion in shaders
- [x] One QRhi renderer for monitors (Qt Quick) and export (offscreen Vulkan/Metal/D3D11, OpenGL through EGL when headless)
- [x] Software renderer fallback with the same grading math
- [x] Render-ahead playback, latest-wins scrubbing, audio mixed ahead on its own thread
- [x] Nested sequences rendered to textures, recursion guard
- [x] Titles rasterized once per change, composited on the GPU
- [x] Export: H.264/H.265 (NVENC, x264, x265), ProRes 422 HQ, In to Out
- [x] Export formats: H.264/H.265 (NVENC, x264, x265), AV1 (SVT, NVENC when the GPU has it), VP9 WebM, ProRes 422 HQ/LT, DNxHR HQ, animated GIF, PNG and JPEG sequences, WAV, MP3, AAC; GPU encoders are tried before they are listed
- [x] Export Settings: Match Sequence Settings, frame size presets or custom (letterboxed), frame rate, quality (Draft to Best) or target bitrate, audio bitrate, size estimate; the same options on the command line
- [x] Render previews: render bar (red heavy, yellow live, green rendered), Render In to Out (Enter), Stop Rendering, Delete Render Files (all or In to Out); previews are keyed by what shapes their frames, survive restarts, and fall out of date only when something inside them changes
- [x] 10-bit and HDR: 10/12-bit 4:2:0 and P010 go to the GPU as 16-bit textures, Rec.2020 PQ and HLG detected on import and tone-mapped to the Rec.709 sequence in the shader and the software path
- [x] Frame Blending for speed changes (Clip > Video Options > Time Interpolation)
- [x] Optical Flow interpolation (Clip > Video Options > Time Interpolation): ffmpeg minterpolate renders a cached file per clip speed in the background, Frame Blending stands in until it is ready, export makes it first
- [x] Maintain Audio Pitch for speed changes (windowed overlap-add on a fixed grain grid), in Speed/Duration
- [x] Proxies: build in background, toggle per monitor, export uses originals
- [x] Proxies: Attach Proxy (link a file made elsewhere), ingest format (H.264 or ProRes 422 Proxy) and size in Preferences

## Project and sequences

- [x] Project file v2 (multiple sequences), atomic saves, v1 migration
- [x] Crash recovery autosave + versioned Auto Save folder
- [x] Multiple sequences, tabs, New Sequence presets, Sequence Settings (timebase change keeps time)
- [x] Nest selection, drag a sequence into another
- [x] Duplicate / rename / delete sequences
- [x] Bins (folders) in the Project panel: New Bin (Ctrl+/), nest, drag items and bins in, breadcrumbs, inline rename, delete keeps contents, saved in the project
- [x] Project panel list view: tree with disclosure triangles, sortable columns (Name, Frame Rate, Media Duration, Video Info, Audio Info), label colors, multi-select (Ctrl/Shift)
- [x] Freeform view: tiles anywhere on a canvas (drag one or a marquee selection, Alt-drag snaps, drag off the canvas to a sequence), Align to Grid, Reset to Grid, clip size slider and Ctrl+wheel, layout and size saved with the project
- [x] New Item: Color Matte, Black Video, Bars and Tone, Adjustment Layer, Transparent Video
- [x] Universal Counting Leader: 8 to 2 with the sweep, the 2-pop beep, then black
- [x] Subclips (Make Subclip Ctrl+U, or from a project item): own name, bin and label, open on their stretch, drag to the timeline
- [x] Project file identity (.pcro, MIME type, document icon), relative media paths, auto relink on open
- [x] Link Media dialog (locate file, search a folder), Project Manager collect files
- [x] Make Offline: drawn offline and silent until Link Media brings it back
- [x] Interpret Footage: assume another frame rate (picture and sound slow down or speed up), saved with the project
- [x] Interpret Footage: pixel aspect ratio (Square, D1/DV NTSC and PAL, widescreen, anamorphic 2:1, HD anamorphic, DVCPRO HD, or from the file) changes the fitted picture on both renderers; field order (from file, none, upper, lower) is kept and shown; saved with the project
- [x] Media Browser panel (Shift+8): places, folders, preview in Source without importing, import files and folders, open projects
- [x] Import Folder (Ctrl+Alt+I) and dropped folders become bins, with a bin per subfolder; imports land in the open bin

## Timeline

- [x] Overwrite / insert drops, Ctrl-drag insert, source patching via targets
- [x] Selection, Track Select Forward, Ripple, Rolling, Razor, Slip, Hand, Type tools
- [x] Trim, ripple trim, roll, slip, Q/W ripple trim to playhead, extend edit (E)
- [x] Snapping, linked selection, link/unlink, marquee select
- [x] Lift / Extract, Add Edit, Add Edit to All Tracks, ripple delete gap
- [x] Cut / Copy / Paste / Paste Insert / Paste Attributes / Duplicate
- [x] In/Out, Mark Clip, Match Frame
- [x] Markers: name, comment, duration, eight colors, labeled tags in the ruler and Program scrubber, drag to move, Marker dialog (M twice), Markers panel with search and color filters
- [x] Track lock (hatched), output toggle, mute, solo, add/delete/rename tracks
- [x] Clip enable/disable, labels, rename, speed badge, fx badge
- [x] Timeline display settings (thumbnails, waveforms, names, track heights)
- [~] Track header controls (sync lock, voice-over record, per-track keyframe button)
- [x] Slide tool (U), Rate Stretch tool (R), Pen tool (P), Zoom tool (Z)
- [x] Track Select Backward (Shift+A), Alt-click selects one side of a link or group
- [x] Opacity and volume rubber bands drawn on clips, Ctrl-click to add keyframes
- [x] Individually resizable track heights (drag a header edge, double-click to expand, Expand/Minimize All Tracks), saved with the project and kept through undo
- [x] Groups (Ctrl+G, Ctrl+Shift+G), Select All Matching
- [x] Trim mode in the Program Monitor (Shift+T): outgoing and incoming frames, roll or ripple either side, -5/-1/+1/+5; trim nudges Ctrl+Left/Right (Shift for five)
- [x] Render bar interaction: double-click a section to render it, right-click for render and delete (In/Out stands in for the old work area bar, as in Premiere since CC 2014)
- [x] Multi-camera: Create Multi-Camera Source Sequence (sync by audio or In points), nested angle switching, Program Monitor camera grid (Shift+0), cut with 1-9 or a click
- [x] Captions: caption track (move, trim, double-click to edit), Text panel, burn-in, SubRip import/export, sidecar .srt on export
- [x] Adjustment layers
- [x] Go to Next/Previous Gap, Close Gap (keeps tracks in sync, honors In/Out and locks)

## Effects and keyframes

- [x] Effect stacks per clip; Motion, Opacity (blend modes), Volume, Panner intrinsic
- [x] Lumetri basic (exposure, contrast, highlights, shadows, whites, blacks, temperature, tint, saturation, vibrance)
- [x] Black & White, Tint, Invert, Crop, Gaussian Blur, Amplify
- [x] Keyframes on source time: stopwatch, add/remove, previous/next, keyframe lane, linear/hold/ease
- [x] Transitions: Cross Dissolve, Additive, Film, Dip to Black/White, Wipes, Barn Doors, Clock Wipe, Iris Round/Box, Push, Slide, Cross Zoom; Constant Gain/Power, Exponential Fade
- [x] Transition boxes on clips: select, drag edges to resize, Effect Controls settings, apply default (Ctrl+D / Ctrl+Shift+D)
- [x] Effects panel with folders, search, drag to clip or cut, double-click to apply
- [x] Transform handles in the Program Monitor (move, scale, rotate, anchor), motion path with keyframe dots
- [x] Opacity masks (ellipse, rectangle) with feather, expansion, invert; 27 Premiere blend modes on the GPU
- [x] Keyframe interpolation menu (Linear, Bezier, Auto Bezier, Hold, Ease In, Ease Out)
- [ ] Value and velocity graphs, Continuous Bezier handles
- [x] Drag keyframes in the lane
- [x] Select keyframes (click, Shift/Ctrl to add), Copy, Paste at the playhead keeping their spacing, Delete
- [x] Video effects: Transform, Sharpen, Brightness & Contrast, Gamma, Ultra Key, Mosaic, Vignette, Horizontal/Vertical Flip
- [x] Video effects: Levels, Color Balance, Change to Color, Posterize (folded into the GPU color table), Mirror, Lens Distortion, Noise, Directional Blur
- [x] Video effects: Unsharp Mask, Track Matte Key (alpha or luma, reverse, the matte track hides), Drop Shadow (color, opacity, direction, distance, softness, shadow only), Warp Stabilizer (vid.stab analysis and stabilize in the background into the cache, "Analyzing" banner on the monitors and a Progress panel row; three of Premiere's four framings)
- [x] Transitions: Page Peel (a flat fold, not a curl), Morph Cut (held frames either side of the cut, eased cross-fade with a slight push in; no face tracking)
- [x] Audio effects: Parametric EQ, High/Low Pass, Compressor, Hard Limiter, Delay, Gain
- [x] Audio effects: Studio Reverb (Freeverb), DeNoise (learned noise floor, hiss softening)
- [x] Lumetri Color panel: Basic Correction, Creative (8 built-in looks, import .cube LUTs, faded film, tints), RGB and Hue vs Saturation curves, three color wheels with levels, HSL Secondary, Vignette; baked into one 3D LUT on the GPU and the CPU path
- [x] Lumetri Scopes: luma and RGB waveform, RGB parade, YUV vectorscope with 75% targets and skin line, histogram; fed by a GPU readback of the Program monitor
- [x] Effect presets: save, apply, Presets folder, import Premiere .prfpst

## Titles and graphics

- [x] Text layers: font, size, weight, tracking, alignment, fill, stroke, background box
- [x] Type tool click-to-place in the Program Monitor
- [x] Shapes (rectangle, ellipse), multiple layers per graphic, Essential Graphics panel (Browse/Edit), templates
- [x] Appearance: fill, stroke, shadow (opacity, angle, distance, blur), vector motion
- [x] Roll and Crawl for graphics (Essential Graphics > Responsive Design: Time, or the Roll/Crawl effect): start/end off screen, preroll, postroll, ease in/out
- [x] Text editing directly in the Program Monitor: the Type tool starts typing in a new title or an existing one, double-click a title's text to edit, caret and selection over the rendered text

## Audio

- [x] Mixer: per-track fader, pan, mute, solo, meters, master fader
- [x] Clip volume/pan keyframes, varispeed resampling, reverse
- [x] Audio device and buffer from Preferences
- [x] Audio Clip Mixer panel (Shift+9): the clip under the playhead on each track, its volume and pan (keyframed when animated), mute
- [x] Audio Gain dialog (G): set, adjust, normalize peaks
- [x] Audio Track Mixer as Premiere's: five effect inserts per track (categorized menu, bypass, edit), output, pan knob, automation (Off, Read, Latch, Touch, Write) recorded into track volume/pan keyframes, Mute/Solo, dB-scaled fader and calibrated meters with peak hold, transport
- [x] Track Fx Editor: live spectrum of the track; DeNoise (Processing Focus, Amount, Output Noise Only, Gain), Multiband Compressor (4 bands with solo/bypass, crossovers you drag, limiter, options, presets), every other effect in rows
- [x] Audio effects in every category: Multiband Compressor, DeHummer, Automatic Click Remover, DeReverb, Chorus/Flanger, Stereo Expander, Distortion, Pitch Shifter
- [x] Voice-over recording from an audio track header (mic button), takes saved beside the project and placed at the playhead
- [x] Submix tracks (effects, automation, fader), track outputs to a submix, two sends per track (pre or post fader, level), Premiere-green audio clips
- [x] Essential Sound panel: Dialogue/Music/SFX/Ambience, Loudness Auto-Match (LUFS), Repair, Clarity, Creative reverb, Ducking keyframes, Stereo Width, Pan, Clip Volume
- [x] Scrub audio while dragging the playhead in the ruler or a monitor scrubber (Preferences > Audio)
- [x] Audio Channels (stereo, left, right, mono, swap) and Breakout to Mono

## Monitors

- [x] Source and Program monitors on the GPU, playback resolution, zoom levels, Hand panning
- [x] Safe margins, loop, Export Frame, Toggle Proxies, Insert/Overwrite/Lift/Extract buttons
- [x] J/K/L shuttle, Play In to Out, Play Around (preroll/postroll)
- [x] Button Editor (+ at the right of each transport): every transport button for that monitor, drag or click to add, drag to reorder, drag out to remove, spacers, Reset Layout, saved in Preferences
- [x] Comparison View, Reference Monitor (gang to Program), audio waveform in the Source Monitor for sound files
- [x] Drop-frame timecode for 29.97/59.94 (HH:MM:SS;FF), typed timecodes read the same way, Display Format in Sequence Settings
- [x] Rulers and guides in the Program Monitor: Show Rulers, Show Guides (Ctrl+;), Add Guide…, Lock Guides, Clear Guides, Snap in Program Monitor (guides and the transform handles snap to guides and the frame's edges and center); drag guides out of the rulers and off the picture to remove; saved per sequence with the project

## Interface

- [x] Premiere-style kit: buttons, fields, combos, checkboxes, menus, dialogs, tooltips
- [x] High-contrast palette, native text rendering, Premiere blue highlight
- [x] Right-click menus: clips, empty timeline, track headers, sequence tabs, monitors, bin items, bin
- [x] Menu bar with every command, current keys shown
- [x] Remappable keyboard shortcuts with conflict reassignment and reset
- [x] Preferences (13 categories), Reset Options, Home screen, recent projects
- [x] Maximize frame under cursor (`), status bar tool hints
- [x] Rearrangeable panels: drag a tab to another frame, Move Panel To, Close Panel, reopen from Window; each panel exists once and moves (monitors keep their GPU view)
- [x] Workspaces: Editing, Assembly, Color, Effects, Audio, Graphics (Alt+Shift+1-6), changes kept per workspace, Reset to Saved Layout, Save as New Workspace, Delete Workspace
- [ ] Free docking: split a frame by dropping on its edge, floating panels
- [x] Panel menus (≡): close, maximize, move, plus each panel's own commands
- [x] Markers panel
- [x] Info, Metadata, Events and Progress panels
- [x] Keyboard layout view in Keyboard Shortcuts (keys colored by application or tool command, modifier toggles, click a key to see and assign, drop a command on a key), named presets (Save As, Delete), export/import .json
- [x] Translations: bin/i18n-extract collects every qsTr/tr string; menus, panels, dialogs and common controls in German, Spanish, French, Japanese and Nepali; Language in Preferences > General; missing strings fall back to English

## Platform and packaging

- [x] Linux build (qmake), Arch PKGBUILD, desktop entry, icon
- [x] macOS/Windows code paths (Metal/D3D11 export, VideoToolbox/D3D11VA decode, native file dialogs, lock-file recovery)
- [~] CMake build for Windows (MSVC) and macOS bundles; windeployqt / macdeployqt packaging scripts (CMake builds and passes the tests on Linux; Windows and macOS untested until CI runs)
- [~] CI builds on all three (.github/workflows/build.yml written, not yet run)

## Gaps against docs/premiere-features.md

Commands and features in the inventory with no trace in the code yet.

- [ ] Frame hold: Add Frame Hold, Insert Frame Hold Segment, Frame Hold Options
- [ ] Clip menu: Remove Attributes, Merge Clips, Make Subsequence, Edit Subclip, Field Options, Set to Frame Size, Audio Channels dialog, Extract Audio, Edit Original
- [ ] Render menu: Render Selection, Render Audio, Render and Replace, Restore Unrendered
- [ ] Project cleanup: Replace Footage, Consolidate Duplicates, Remove Unused, Save All, Revert
- [ ] Timeline: Show Through Edits, Selection Follows Playhead, Reverse Match Frame, Show Clip Keyframes per track
- [ ] Graphics: Bring Forward, Send Backward, Bring to Front, Send to Back for layers
- [ ] Monitors: Show Transparency Grid, High Quality Playback toggle
- [ ] Audio: Normalize Master Track, Remix (retime music to a length)
- [ ] Captions: caption tracks with styles, Upgrade Caption to Graphic, Speech to Text transcription
- [ ] Color: Auto Color and Color Match in Lumetri
- [ ] Sequence: Scene Edit Detection, Auto Reframe Sequence, Simplify Sequence
- [ ] Interchange: export EDL, Final Cut Pro XML, AAF and OMF; Send to Media Encoder as a render queue
