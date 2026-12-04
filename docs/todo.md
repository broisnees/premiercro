# A1Edit todo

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
- [x] Camera RAW through the vendor SDKs: Blackmagic RAW (.braw) and RED R3D (.r3d), each bridge built when its SDK is given (BRAW_SDK_DIR, R3DSDK_DIR) and its decoder library loaded with dlopen from the folder in Preferences > Media; probe, frames at full/half/quarter/eighth resolution, RGBA to the GPU (tested end to end against stand-in SDKs). [-] Testing against the real SDKs: Blackmagic and RED hand them out only through registered developer accounts, which this build can't use; RAW audio and RAW controls wait on the same.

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
- [x] Project file identity (.a1edit, MIME type, document icon), relative media paths, auto relink on open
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
- [x] Track header controls (sync lock, voice-over record, per-track keyframe button)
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
- [x] Value and velocity graphs, Continuous Bezier handles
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
- [x] Free docking: split a frame by dropping on its edge (splits nest and close when emptied), stacked panel groups, floating panels, a resizable Tools panel
- [x] Panel menus (≡): close, maximize, move, plus each panel's own commands
- [x] Markers panel
- [x] Info, Metadata, Events and Progress panels
- [x] Keyboard layout view in Keyboard Shortcuts (keys colored by application or tool command, modifier toggles, click a key to see and assign, drop a command on a key), named presets (Save As, Delete), export/import .json
- [x] Translations: bin/i18n-extract collects every qsTr/tr string; menus, panels, dialogs and common controls in German, Spanish, French, Japanese and Nepali; Language in Preferences > General; missing strings fall back to English

## Platform and packaging

- [x] Linux build (qmake), Arch PKGBUILD, desktop entry, icon
- [x] macOS/Windows code paths (Metal/D3D11 export, VideoToolbox/D3D11VA decode, native file dialogs, lock-file recovery)
- [x] CMake build for Windows (MSVC) and macOS bundles; windeployqt / macdeployqt packaging scripts (CI builds, passes the unit tests and packages on Windows x64, macOS Apple Silicon and Intel, Linux x86_64 and ARM64)
- [x] CI builds on all three (.github/workflows/build.yml: build, unit tests and packages on five runners, green on master)

## Premiere parity checklist

Every feature in docs/premiere-features.md, item by item, in the same section order. I checked each one against the code on 2026-12-02.

**Legend.** `[x]` works, `[~]` partly works, `[ ]` not built yet, `[-]` not planned: Adobe accounts and cloud services, Team Projects, Frame.io, tape capture and device control, macOS or Windows only hardware settings.

**Count.** 1360 working, 1 partial, 0 not built, 93 not planned, out of 1454.

### 1. Menus

#### 1.1 File

- [x] New > Project (Ctrl+Alt+N)
- [-] New > Production
- [x] New > Sequence (Ctrl+N)
- [x] New > Sequence From Clip
- [x] New > Bin (Ctrl+/)
- [x] New > Bin From Selection
- [x] New > Search Bin
- [x] New > Project Shortcut
- [-] New > Linked Team Project / Team Project
- [x] New > Offline File
- [x] New > Adjustment Layer
- [x] New > Bars and Tone
- [x] New > HD Bars and Tone
- [x] New > Black Video
- [x] New > Captions (opens New Captions Track: standard, stream and name)
- [x] New > Color Matte
- [x] New > Universal Counting Leader
- [x] New > Transparent Video
- [x] Open Project (Ctrl+O)
- [-] Open Production
- [-] Open Team Project
- [x] Open Recent
- [x] Close (Ctrl+W)
- [x] Close Project (Ctrl+Shift+W)
- [-] Close Production
- [x] Close All Projects
- [-] Close All Other Projects (A1Edit has one project open at a time)
- [-] Refresh All Projects (one project open at a time; it watches its own media)
- [x] Save (Ctrl+S)
- [x] Save As (Ctrl+Shift+S)
- [x] Save a Copy (Ctrl+Alt+S)
- [x] Save All
- [x] Revert
- [-] Capture (F5)
- [-] Batch Capture (F6)
- [x] Link Media
- [x] Make Offline
- [x] Edit Offline
- [x] Project Settings > General / Scratch Disks / Ingest Settings
- [-] Production Settings >
- [x] Project Manager
- [x] Import from Media Browser (Ctrl+Alt+I)
- [x] Import (Ctrl+I)
- [x] Import Recent File
- [x] Export > Media (Ctrl+M)
- [x] Export > Send to Media Encoder (Alt+Shift+M)
- [-] Export > Motion Graphics Template (a .mogrt wraps a project only Adobe apps open; graphics save as our own templates from Essential Graphics)
- [-] Export > Tape (DV/HDV)... / Tape (Serial Device)
- [x] Export > EDL
- [-] Export > OMF (OMF 2.0 is a Bento container with no open reader or writer to check against; AAF, its successor, is exported)
- [x] Export > Markers
- [-] Export > Selection as Premiere Project (.prproj is an undocumented Adobe schema)
- [x] Export > AAF
- [x] Export > Avid Log Exchange
- [x] Export > Final Cut Pro XML
- [x] Export > Captions
- [x] Get Properties for > File... / Selection (Ctrl+Shift+H (Selection))
- [x] Exit (Ctrl+Q)

#### 1.2 Edit

- [x] Undo (Ctrl+Z)
- [x] Redo (Ctrl+Shift+Z)
- [x] Cut (Ctrl+X)
- [x] Copy (Ctrl+C)
- [x] Paste (Ctrl+V)
- [x] Paste Insert (Ctrl+Shift+V)
- [x] Paste Attributes (Ctrl+Alt+V)
- [x] Remove Attributes
- [x] Clear (Delete)
- [x] Ripple Delete (Shift+Delete)
- [x] Duplicate (Ctrl+Shift+/)
- [x] Select All (Ctrl+A)
- [x] Select All Matching
- [x] Deselect All (Ctrl+Shift+A)
- [x] Find (Ctrl+F)
- [x] Find Faces (OpenCV's Viola-Jones frontal face cascade, evaluated in-app; the media with faces are picked out)
- [x] Label > Select Label Group, plus one entry per label color
- [x] Remove Unused
- [x] Consolidate Duplicates
- [-] Generate Media Intelligence
- [x] Edit Original (Ctrl+E)
- [-] Edit in Adobe Audition > Clip / Sequence
- [-] Edit in Adobe Photoshop
- [x] Keyboard Shortcuts (Ctrl+Alt+K)
- [x] Preferences > (one entry per category, see section 5)

#### 1.3 Clip

- [x] Rename
- [x] Make Subclip (Ctrl+U)
- [x] Edit Subclip
- [x] Edit Offline
- [x] Source Settings
- [x] Modify > Audio Channels (Shift+G)
- [x] Modify > Interpret Footage
- [x] Modify > Timecode
- [x] Video Options > Frame Hold Options
- [x] Video Options > Add Frame Hold
- [x] Video Options > Insert Frame Hold Segment
- [x] Video Options > Field Options
- [x] Video Options > Time Interpolation > Frame Sampling / Frame Blending / Optical Flow
- [x] Video Options > Scale to Frame Size
- [x] Video Options > Set to Frame Size
- [x] Audio Options > Audio Gain (G)
- [x] Audio Options > Breakout to Mono
- [x] Audio Options > Render and Replace
- [x] Audio Options > Extract Audio
- [x] Speed/Duration (Ctrl+R)
- [x] Scene Edit Detection
- [-] Capture Settings > Set / Clear Capture Settings
- [x] Insert (,)
- [x] Overwrite
- [x] Replace Footage
- [x] Replace With Clip > From Source Monitor / From Source Monitor, Match Frame / From Bin
- [x] Render and Replace (transcodes the media the clip uses, with handles, to ProRes; "with Effects" renders its effects and master clip effects in, Motion/Opacity/Time Remapping stay live)
- [x] Restore Unrendered
- [x] Enable (Shift+E)
- [x] Link / Unlink (Ctrl+L)
- [x] Group (Ctrl+G)
- [x] Ungroup (Ctrl+Shift+G)
- [x] Synchronize (Clip Start, Clip End, Timecode, Clip Marker and Audio)
- [x] Merge Clips
- [x] Nest
- [x] Create Multi-Camera Source Sequence
- [x] Multi-Camera > Enable / Flatten / Camera 1..n
- [x] Label > (colors)

#### 1.4 Sequence

- [x] Sequence Settings
- [x] Render Effects In to Out (Enter)
- [x] Render In to Out
- [x] Render Selection
- [x] Render Audio
- [x] Delete Render Files
- [x] Delete Render Files In to Out
- [x] Match Frame (F)
- [x] Reverse Match Frame (Shift+R)
- [x] Add Edit (Ctrl+K)
- [x] Add Edit to All Tracks (Ctrl+Shift+K)
- [x] Trim Edit (Shift+T)
- [x] Extend Selected Edit to Playhead (E)
- [x] Apply Video Transition (Ctrl+D)
- [x] Apply Audio Transition (Ctrl+Shift+D)
- [x] Apply Default Transitions to Selection (Shift+D)
- [x] Lift (;)
- [x] Extract (')
- [x] Zoom In (=)
- [x] Zoom Out (-)
- [x] Close Gap
- [x] Go to Gap > Next in Sequence (Shift+;)
- [x] Go to Gap > Previous in Sequence (Ctrl+Shift+;)
- [x] Go to Gap > Next in Track / Previous in Track
- [x] Snap in Timeline (S)
- [x] Linked Selection
- [x] Selection Follows Playhead
- [x] Show Through Edits
- [x] Normalize Master Track
- [x] Make Subsequence (Shift+U)
- [x] Auto Reframe Sequence (a copy at the new aspect with the Auto Reframe effect on every video clip: filled, and panned to follow the action, faces first; Motion Tracking preset)
- [x] Simplify Sequence
- [x] Scene Edit Detection
- [x] Add Tracks
- [x] Delete Tracks
- [x] Captions > Add New Caption Track (Ctrl+Alt+A)
- [x] Captions > Add Caption at Playhead (Ctrl+Alt+C)
- [x] Captions > Go to Next Caption Segment (Ctrl+Alt+Down)
- [x] Captions > Go to Previous Caption Segment (Ctrl+Alt+Up)

#### 1.5 Markers

- [x] Mark In (I)
- [x] Mark Out (O)
- [x] Mark Clip (X)
- [x] Mark Selection (/)
- [x] Mark Split > Video In / Video Out / Audio In / Audio Out
- [x] Go to In (Shift+I)
- [x] Go to Out (Shift+O)
- [x] Go to Split > (same four)
- [x] Clear In (Ctrl+Shift+I)
- [x] Clear Out (Ctrl+Shift+O)
- [x] Clear In and Out (Ctrl+Shift+X)
- [x] Add Marker (M)
- [x] Go to Next Marker (Shift+M)
- [x] Go to Previous Marker (Ctrl+Shift+M)
- [x] Clear Selected Marker (Ctrl+Alt+M)
- [x] Clear All Markers (Ctrl+Alt+Shift+M)
- [x] Edit Marker
- [x] Add Chapter Marker
- [x] Add Flash Cue Marker
- [x] Ripple Sequence Markers
- [x] Copy Paste including Sequence Markers

#### 1.6 Graphics and Titles (24.x/25.x)

- [x] Install Motion Graphics Template (A1Edit .pgt templates; Adobe .mogrt holds After Effects projects)
- [x] New Layer > Text (Ctrl+T)
- [x] New Layer > Vertical Text
- [x] New Layer > Rectangle (Ctrl+Alt+R)
- [x] New Layer > Ellipse (Ctrl+Alt+E)
- [x] New Layer > Polygon
- [x] New Layer > From File (still images, and video files that play with the graphic from its first frame; their sound stays out)
- [x] Align > Left / Center horizontal / Right / Top / Center vertical / Bottom
- [x] Arrange > Bring to Front (Ctrl+Shift+])
- [x] Arrange > Bring Forward (Ctrl+])
- [x] Arrange > Send Backward (Ctrl+[)
- [x] Arrange > Send to Back (Ctrl+Shift+[)
- [x] Select > Select Next Layer (Ctrl+Alt+])
- [x] Select > Select Previous Layer (Ctrl+Alt+[)
- [x] Upgrade Caption to Graphic
- [x] Export As Motion Graphics Template (A1Edit .pgt format)
- [x] Replace Fonts in Projects

#### 1.7 View

- [x] Playback Resolution > Full / 1/2 / 1/4 / 1/8 / 1/16
- [x] Paused Resolution > Full / 1/2 / 1/4 / 1/8 / 1/16
- [x] High Quality Playback
- [x] Display Mode > Composite Video / Alpha / All Scopes / Vectorscope / YC Waveform / YCbCr Parade / RGB Parade / Vect/YC Wave/YCbCr Parade / Vect/YC Wave/RGB Parade
- [x] Magnification > Fit / 10% / 25% / 50% / 75% / 100% / 150% / 200% / 400%
- [x] Show Transparency Grid
- [x] Safe Margins
- [x] Show Rulers
- [x] Show Guides
- [x] Lock Guides
- [x] Add Guide
- [x] Snap in Program Monitor
- [x] Guide Templates > Edit Guides / Import / Export / presets

#### 1.8 Window

- [x] Workspaces > (built-in list, see 3.0) (Alt+Shift+1..9 select the first nine in menu order)
- [x] Workspaces > Reset to Saved Layout (Alt+Shift+0)
- [x] Workspaces > Save as New Workspace
- [x] Workspaces > Edit Workspaces
- [x] Workspaces > Import Workspace from Projects
- [-] Find Extensions on Exchange
- [-] Extensions >
- [x] Maximize Frame (` (backtick); Shift+` for active frame)
- [x] Audio Clip Effect Editor
- [x] Audio Clip Mixer (Shift+9)
- [x] Audio Meters
- [x] Audio Track Effect Editor
- [x] Audio Track Mixer (Shift+6)
- [-] Capture
- [-] Comments ((Frame.io))
- [x] Effect Controls (Shift+5)
- [x] Effects (Shift+7)
- [x] Essential Graphics
- [x] Essential Sound
- [x] Events
- [-] Frame.io (, 25.x)
- [x] Graphics Templates (, 25.0+)
- [x] History
- [x] Info
- [-] Learn
- [-] Libraries
- [x] Lumetri Color
- [x] Lumetri Scopes
- [x] Markers
- [x] Media Browser (Shift+8)
- [x] Metadata
- [-] Production
- [x] Program Monitor > (one per open sequence) (Shift+4)
- [x] Progress
- [x] Projects > (one per open project/bin) (Shift+1)
- [x] Properties (25.0+)
- [x] Reference Monitor
- [x] Source Monitor > (clip list) (Shift+2)
- [x] Text
- [x] Timecode
- [x] Timelines > (one per open sequence) (Shift+3)
- [x] Tools
- [x] Workspaces (panel)

#### 1.9 Help

- [x] Premiere Pro Help (F1)
- [-] Premiere Pro Learn / Tutorials
- [x] Keyboard
- [-] What's New / Release Notes
- [-] System Compatibility Report
- [-] Updates
- [-] Manage My Account... / Sign Out
- [-] Provide Feedback
- [x] About Premiere Pro

### 2. Keyboard shortcuts not in menus

#### 2.1 Tools (Core)

- [x] Selection (V)
- [x] Track Select Forward (A)
- [x] Track Select Backward (Shift+A)
- [x] Ripple Edit (B)
- [x] Rolling Edit (N)
- [x] Rate Stretch (R)
- [x] Razor (C)
- [x] Slip (Y)
- [x] Slide (U)
- [x] Pen (P)
- [x] Rectangle / Ellipse / Polygon (shape group)
- [x] Hand (H)
- [x] Zoom (Z)
- [x] Type (Text) (T)
- [x] Vertical Type
- [x] Object Mask (Selection Mask) (a GrabCut graph cut from the click, traced into a polygon mask that follows the object's outline)
- [-] Generative Extend

**Tool behaviors**

- [x] Track Select picks the clicked clip and all to its right in that track
- [x] Shift-click selects across all tracks
- [x] Razor Shift-click cuts all tracks
- [x] Pen Ctrl-click on a rubber band adds a keyframe
- [x] Zoom tool: click or marquee to zoom in, Alt-click to zoom out
- [x] Tool groups in 24.x Tools panel: Selection
- [x] Track Select (forward/backward)
- [x] Ripple Edit (Ripple, Rolling, Rate Stretch)
- [x] Razor
- [x] Slip (Slip, Slide)
- [x] Pen (Pen, Rectangle, Ellipse, Polygon)
- [x] Hand (Hand, Zoom)
- [x] Type (Type, Vertical Type)

#### 2.2 Application (global, panel focus independent)

- [x] Play-Stop Toggle (Space)
- [x] Shuttle Left (J)
- [x] Shuttle Stop (K)
- [x] Shuttle Right (L)
- [x] Shuttle Slow Left (Shift+J)
- [x] Shuttle Slow Right (Shift+L)
- [x] Play Around (Shift+K)
- [x] Play In to Out (Ctrl+Shift+Space)
- [x] Play In to Out with Preroll/Postroll (Shift+Space)
- [x] Play from Playhead to Out Point (Ctrl+Space)
- [x] Step Back (Left)
- [x] Step Forward (Right)
- [x] Step Back Five Frames (Units) (Shift+Left)
- [x] Step Forward Five Frames (Units) (Shift+Right)
- [x] Go to Next Edit Point (Down)
- [x] Go to Previous Edit Point (Up)
- [x] Go to Next Edit Point on Any Track (Shift+Down)
- [x] Go to Previous Edit Point on Any Track (Shift+Up)
- [x] Go to Selected Clip Start (Shift+Home)
- [x] Go to Selected Clip End (Shift+End)
- [x] Go to Sequence-Clip Start (Home)
- [x] Go to Sequence-Clip End (End)
- [x] Increase Clip Volume (])
- [x] Increase Clip Volume Many (Shift+])
- [x] Decrease Clip Volume / Many ([ and Shift+[)
- [x] Maximize or Restore Frame Under Cursor (`)
- [x] Maximize or Restore Active Frame (Shift+`)
- [x] Toggle Full Screen (Ctrl+`)
- [x] Minimize All Tracks (Shift+-)
- [x] Expand All Tracks (Shift+=)
- [x] Reveal Nested Sequence (Ctrl+Shift+F)
- [x] Ripple Trim Previous Edit to Playhead (Q)
- [x] Ripple Trim Next Edit to Playhead (W)
- [x] Trim Previous Edit to Playhead (Ctrl+Alt+Q)
- [x] Trim Next Edit to Playhead (Ctrl+Alt+W)
- [x] Select Camera 1..9 (1..9)
- [x] Toggle Multi-Camera View (Shift+0)
- [x] Select Find Box (Shift+F)
- [x] Select Clip at Playhead (D)
- [x] Select Next Clip (Ctrl+Down)
- [x] Select Previous Clip (Ctrl+Up)
- [x] Select Next Panel (Ctrl+Shift+)
- [x] Select Previous Panel (Ctrl+Shift+,)
- [x] Set Poster Frame (Shift+P)
- [x] Clear Poster Frame (Ctrl+Shift+P (proj-icon doc))
- [x] Toggle All Audio Targets (Ctrl+9)
- [x] Toggle All Video Targets (Ctrl+0)
- [x] Toggle All Source Audio (Ctrl+Alt+9)
- [x] Toggle All Source Video (Ctrl+Alt+0)
- [x] Toggle Audio During Scrubbing (Shift+S)
- [-] Toggle Control Surface Clip Mixer Mode
- [x] Toggle Trim Type (Shift+T)
- [x] Trim Backward (Ctrl+Left)
- [x] Trim Backward Many (Ctrl+Shift+Left)
- [x] Trim Forward (Ctrl+Right)
- [x] Trim Forward Many (Ctrl+Shift+Right)
- [x] Workspaces 1..9 (Alt+Shift+1..9)
- [x] Reset to Saved Layout (Alt+Shift+0)
- [x] "Many" step counts come from Playback preference "Step forward/back many" (default 10 frames, although the Shift+arrow command names say Five Frames)
- [x] Trim "Many" uses Trim preference "Large Trim Offset"

#### 2.3 Timeline panel (Core)

- [x] Clear Selection (Backspace)
- [x] Ripple Delete (Alt+Backspace)
- [x] Nudge Clip Selection Left One Frame (Alt+Left)
- [x] Nudge Clip Selection Right One Frame (Alt+Right)
- [x] Nudge Clip Selection Left Five Frames (Alt+Shift+Left)
- [x] Nudge Clip Selection Right Five Frames (Alt+Shift+Right)
- [x] Slide Clip Selection Left One Frame (Alt+,)
- [x] Slide Clip Selection Right One Frame (Alt+)
- [x] Slide Clip Selection Left Five Frames (Alt+Shift+,)
- [x] Slide Clip Selection Right Five Frames (Alt+Shift+)
- [x] Slip Clip Selection Left One Frame (Ctrl+Alt+Left)
- [x] Slip Clip Selection Right One Frame (Ctrl+Alt+Right)
- [x] Slip Clip Selection Left Five Frames (Ctrl+Alt+Shift+Left)
- [x] Slip Clip Selection Right Five Frames (Ctrl+Alt+Shift+Right)
- [x] Increase Video Tracks Height (Ctrl+=)
- [x] Decrease Video Tracks Height (Ctrl+-)
- [x] Increase Audio Tracks Height (Alt+=)
- [x] Decrease Audio Tracks Height (Alt+-)
- [x] Set Work Area Bar In Point (Alt+[)
- [x] Set Work Area Bar Out Point (Alt+])
- [x] Show Next Screen (Page Down)
- [x] Show Previous Screen (Page Up)
- [x] Zoom to sequence (toggle) (\ (doc says Roman and Russian keyboards))
- [x] Click: Toggle selected state (patching), Toggle selected state (targeting)
- [x] Ctrl+Drag: Toggle on/off while dragging, based on first track (patching), Same (targeting)
- [x] Drag: Swap tracks (patching), n/a (targeting)
- [x] Shift+Drag: Move whole set of tracks up or down (patching), n/a (targeting)
- [x] Shift+Scroll: Change all video or all audio track heights (patching), Same (targeting)
- [x] Alt+Click: Toggle "Gap" (patching), n/a (targeting)
- [x] Alt+Scroll: Change height of single track (patching), Same (targeting)
- [x] Ctrl+Alt+Drag: Toggle "Gap" (patching), n/a (targeting)

**Other timeline mouse behaviors**

- [x] Ctrl while dragging a clip enters Insert mode
- [x] Shift-drag the playhead snaps to edits and markers
- [x] Shift-click Eye or Mute affects all tracks of that type
- [x] Shift-click Sync Lock toggles all tracks of that type
- [x] Alt+wheel scrolls horizontally on Windows (with Horizontal mouse scrolling the plain wheel goes across, Ctrl+wheel up and down, Alt+wheel zooms as in Premiere's current builds)
- [x] mouse wheel default is horizontal on Windows (Ctrl switches to vertical); vertical on macOS

#### 2.4 Program Monitor panel

- [x] Show Rulers (Ctrl+R)
- [x] Show Guides (Ctrl+;)
- [x] Snap in Program Monitor (Ctrl+Shift+;)
- [x] Lock Guides (Ctrl+Alt+Shift+R)
- [x] Nudge Selected Object Up/Down/Left/Right by one (Ctrl+Up / Ctrl+Down / Ctrl+Left / Ctrl+Right)
- [x] Nudge Selected Object by five (Ctrl+Shift+Arrow)
- [x] Nudge applies to graphic layers when a layer is selected and the Program Monitor (or Essential Graphics) has focus
- [x] Source Monitor uses the application transport keys plus I/O, , and

#### 2.5 Project panel

- [x] New Bin (Ctrl+B)
- [x] Delete (Backspace)
- [x] Delete Selection with Options (Ctrl+Delete)
- [x] List view (Ctrl+Page Up)
- [x] Icon view (Ctrl+Page Down)
- [x] Toggle View (Shift+\)
- [x] Hover Scrub (Shift+H)
- [x] Open in Source Monitor (Shift+O)
- [x] Move Selection Up/Down/Left/Right (Arrow keys)
- [x] Extend Selection (Shift+Arrow)
- [x] Move Selection Home / End (Home / End)
- [x] Move Selection Page Up / Page Down (Page Up / Page Down)
- [x] Next / Previous Column Field (Tab / Shift+Tab)
- [x] Next / Previous Row Field (Enter / Shift+Enter)
- [x] Thumbnail Size Next / Previous (Shift+] / Shift+[)
- [x] Zoom In / Zoom Out (= / -)

**During hover scrub**

- [x] I and O set In/Out
- [x] J/K/L shuttle
- [x] double-click loads the clip at the hovered frame

#### 2.6 Effect Controls panel

- [x] Remove Selected Effect (Backspace)
- [x] Loop During Audio-Only Playback (Ctrl+L)

#### 2.7 Effects panel

- [x] New Custom Bin (Ctrl+/)
- [x] Delete Custom Item (Backspace)

#### 2.8 Audio Track Mixer panel

- [x] Show/Hide Tracks (Ctrl+Alt+T)
- [x] Loop (Ctrl+L)
- [x] Meter Input(s) Only (Ctrl+Shift+I)

#### 2.9 History panel

- [x] Step Backward (Left)
- [x] Step Forward (Right)
- [x] Delete (Backspace)

#### 2.10 Media Browser panel

- [x] Open in Source Monitor (Shift+O)
- [x] Select Directory List (Shift+Left)
- [x] Select Media List (Shift+Right)

#### 2.11 Metadata panel

- [x] Loop (Ctrl+L)
- [x] Play (Space)

#### 2.12 Captions / Text panel

- [x] Move between caption segments
- [-] Navigate menu or feedback items (Adobe's transcription feedback service)
- [-] Open menu items, Caption Translation dialog, feedback dialog (Adobe cloud translation and feedback services)
- [x] Activate next / previous caption track

#### 2.13 Essential Graphics / graphics layers

- [x] Uses Graphics and Titles menu shortcuts (Ctrl+T, Ctrl+Alt+R, Ctrl+Alt+E, arrange and select-layer keys) and Program Monitor nudge keys

#### 2.14 Keyboard Shortcuts dialog (feature to clone)

- [x] visual keyboard layout
- [x] purple keys = application shortcuts, green = panel shortcuts, both = panel shortcut overrides an application shortcut
- [x] Command list filter by Application / Panels / Tools
- [x] Search field
- [x] Multiple shortcuts per command (editable chips with x to delete)
- [x] Drag a command onto a key, hold modifiers during drop to bind with modifiers
- [x] Conflict warning at the bottom with Undo and Clear
- [x] clicking the conflicting command selects it
- [x] Presets dropdown (Adobe Premiere Pro Default, Avid Media Composer, Final Cut Pro 7, Custom), Save As, Delete
- [x] Ctrl+Shift while opening the dialog adds a Clipboard button that copies the list as text
- [x] Numpad + and - are reserved for relative timecode entry
- [x] Shortcut file format .kys, stored in Documents/Adobe/Premiere Pro/<version>/Profile-<user>/Win/ (saved presets are .kys XML in Documents/A1Edit/<version>/Profile-<user>/<Win|Mac|Linux>/; Export and Import read and write .kys, Premiere's own files map by command name)

### 3. Panels

#### 3.0 Workspaces

**Header bar**

- [x] Home button
- [x] Import / Edit / Export mode tabs (Import: the Media Browser full window with Copy media, New bin and Create new sequence; Export opens Export Settings)
- [x] project name
- [x] Workspaces menu
- [x] Quick Export button
- [x] Maximize video output button
- [x] Built-in workspaces in 24.x/25.x (15 per the Oct 2024 doc; 16 in the 2026 doc): Essentials, Starter (24.x only), Vertical, Learning, Assembly, Editing, Color, Effects, Audio, Captions and Graphics, Text-Based Editing, Review, Production, Libraries, Metalogging, All Panels

**Workspace features**

- [x] docking zones and grouping zones (a frame's edges split it, its middle groups), Ctrl-drag to float, Undock Panel / Undock Panel Group, Panel Group Settings (stacked vs tabbed), resize dividers, maximize panel under cursor (`), Save as New Workspace, Edit Workspaces dialog (reorder, hide, delete custom), Reset to Saved Layout, Import Workspace from Projects

#### 3.1 Panel list

- [x] Project
- [x] Source Monitor
- [x] Program Monitor
- [x] Timeline (Timelines)
- [x] Tools
- [x] Effect Controls
- [x] Effects
- [x] Audio Track Mixer
- [x] Audio Clip Mixer
- [x] Audio Meters
- [x] History
- [x] Info
- [x] Markers
- [x] Media Browser
- [x] Metadata
- [x] Essential Graphics
- [x] Properties (25.0+)
- [x] Text
- [x] Essential Sound
- [x] Lumetri Color
- [x] Lumetri Scopes
- [-] Libraries
- [-] Capture
- [x] Events
- [x] Progress
- [-] Production
- [x] Reference Monitor
- [x] Timecode
- [x] Audio Track Effect Editor / Audio Clip Effect Editor
- [-] Learn
- [-] Comments / Frame.io
- [x] Graphics Templates (25.0+)
- [x] Workspaces
- [-] Search / Media Intelligence (25.x beta, 26)
- [-] Color Management (27.0)

#### 3.2 Monitor details

**Source and Program Monitor (both)**

- [x] time ruler, zoom scroll bar, playhead, timecode (Ctrl-click toggles timecode vs frame count), Set In, Set Out, Add Marker, Go to In/Out, Step Back/Forward, Play-Stop, button editor (drag buttons in, up to two rows, spacers), safe margins, overlays (configurable metadata overlays with import/export settings), dropped frame indicator, high quality playback, playback resolution, transparency grid, display modes (composite, alpha, scopes), magnification, interlaced display options, gang Source and Program, guides (add, lock, snap, templates), rulers, units of measurement (Display Field: first, second or both fields)

**Source-only**

- [x] Insert, Overwrite, Drag Video Only, Drag Audio Only, Show audio waveform view for audio clips, Source clip menu (recent clips, Close, Close All)

**Program-only**

- [x] Lift
- [x] Extract
- [x] Export Frame (camera button)
- [x] Compare View
- [x] Comparison (shot or frame)
- [x] trim mode with Large Trim Offset buttons

### 4. Timeline features

#### 4.1 Timeline panel controls

- [x] Sequence tabs with panel menu (three lines next to name): Work Area Bar toggle, Show/hide time ruler numbers, Close, Close Others in Panel Group, panel group settings

**Playhead position timecode field**

- [x] typed entry supports omitted leading zeros
- [x] omitted separators
- [x] overflow values
- [x] +N / -N relative
- [x] .N absolute frame number
- [x] Buttons, left to right: Insert and overwrite sequences as nests or individual clips, Snap in Timeline (S), Linked Selection, Add Marker, Timeline Display Settings (wrench), Caption track options
- [x] Time ruler
- [x] work area bar (optional)
- [x] playhead (blue)
- [x] zoom scroll bar
- [x] vertical scroll bar
- [x] Render bar above the ruler (4.8)

#### 4.2 Track headers

- [x] Source patch indicator (V1 etc. on the far left)
- [x] Track target toggle (track name label, e.g. V1)
- [x] Toggle Sync Lock
- [x] Toggle Track Lock
- [x] Toggle Track Output (eye)
- [x] Track name (editable when expanded)
- [x] Customize Video Header options: Track Keyframes, Go to Previous/Next Keyframe, Add-Remove Keyframe, Track Name, Toggle Track Output, Sync Lock, Track Lock. A proxy toggle button may also exist (unsure)
- [x] Source patch
- [x] target toggle
- [x] Sync Lock
- [x] Track Lock
- [x] Mute (M)
- [x] Solo (S)
- [x] Voice-over record (microphone)
- [x] Track meter
- [x] volume knob
- [x] pan knob in expanded header

**Customize Audio Header options**

- [x] Track Meter
- [x] Track Volume
- [x] Left/Right Balance
- [x] Track Keyframes
- [x] Mute
- [x] Solo
- [x] Voice-over Record
- [x] Track Name
- [x] Keyframe navigation
- [x] Mix / Master track at the bottom with its own keyframes and volume

**Track header context menu**

- [x] Rename
- [x] Add Track
- [x] Add Tracks
- [x] Delete Track
- [x] Delete Tracks
- [x] Delete Empty Tracks
- [x] Customize
- [x] Add Audio Submix Track

**Track resizing**

- [x] drag between tracks
- [x] header width draggable (about 2x minimum max)
- [x] Shift+wheel all tracks
- [x] Alt+wheel single track
- [x] Ctrl/Alt +/- keyboard

**Add Tracks dialog**

- [x] number of video tracks and placement (Before first, After last, etc.), number of audio tracks with placement and track type (Standard, 5.1, Adaptive, Mono), number of audio submix tracks with placement and type (5.1 and Adaptive submixes are as wide as the mix)

#### 4.3 Targeting, patching, locking

- [x] Source patching: decides which tracks receive Source Monitor clips on Insert/Overwrite. Drag indicator to another track. Alt-click to set a "gap" (insert empty space instead of that channel)

**Track targeting**

- [x] decides tracks used by Paste/Paste Insert (lowest targeted track)
- [x] Match Frame (highest targeted)
- [x] Up/Down edit navigation
- [x] Add Edit

**Sync Lock**

- [x] tracks with it on shift during insert
- [x] ripple delete
- [x] ripple trim even when not part of the edit
- [x] Track Lock: no edits possible; hatched display
- [x] Track Output / Mute: excluded from previews and export
- [x] Keyboard: Ctrl+0 / Ctrl+9 toggle all video / audio targets; Ctrl+Alt+0 / Ctrl+Alt+9 toggle all source video / audio

#### 4.4 Linked selection, snapping, groups

- [x] Linked Selection toggle: when on, clicking a linked A/V clip selects both; Alt-click overrides temporarily. Link/Unlink Ctrl+L
- [x] Out-of-sync indicators (red frame offset badges) when unlinked A/V drift; can be hidden via Timeline preference
- [x] Snapping (S): clip edges snap to clip edges, markers, playhead; vertical snap line shows. Preference "Snap playhead in Timeline when Snap is enabled"
- [x] Group / Ungroup (Ctrl+G / Ctrl+Shift+G)

#### 4.5 Timeline Display Settings (wrench)

- [x] Show Video Thumbnails
- [x] Show Video Keyframes
- [x] Show Video Names
- [x] Show Audio Waveform
- [x] Show Audio Keyframes
- [x] Show Audio Names
- [x] Show Duplicate Frame Markers
- [x] Show Through Edits
- [x] Show Clip Markers
- [x] Show Effect Badges (fx badges colored when effects applied)
- [x] Show Source Clip Name and Label [unsure]
- [-] Show Comment Markers (Frame.io) [unsure]
- [x] Rectified Audio Waveforms
- [x] Logarithmic Waveform Scaling
- [x] Dynamic Waveforms (24.x live update with volume)
- [x] Composite Preview During Trim
- [x] Animate Track Height Changes
- [x] Minimize All Tracks / Expand All Tracks
- [x] Save Preset... / Manage Presets... / preset list
- [x] Customize Video Header... / Customize Audio Header

#### 4.6 Clip context menu (Timeline, 24.x/25.x)

- [x] Cut, Copy, Paste Attributes..., Remove Attributes..., Clear, Ripple Delete, Edit Original, Edit Clip in Adobe Audition, Replace With After Effects Composition, Replace With Clip >, Render and Replace..., Restore Unrendered, Restore Captions from Graphic, Enable, Unlink / Link, Group, Ungroup, Synchronize, Merge Clips..., Nest..., Make Subsequence, Multi-Camera >, Label >, Speed/Duration..., Scene Edit Detection..., Audio Gain..., Audio Channels..., Remix > (music clips), Frame Hold Options..., Add Frame Hold, Insert Frame Hold Segment, Field Options..., Time Interpolation >, Scale to Frame Size, Set to Frame Size, Adjustment Layer (toggle), Link Media..., Make Offline..., Rename..., Make Subclip..., Reveal in Project, Reveal in Explorer..., Properties..., Show Clip Keyframes > (Motion, Opacity, Time Remapping, effects), Generative Extend (all on the clip menu but Generative Extend, which needs a generative video model)

**Gap context menu**

- [x] Ripple Delete, Close Gap

**Transition context menu**

- [x] Set Selected as Default Transition
- [x] Set Duration
- [x] Clear
- [x] Cut
- [x] Copy

**Keyframe context menu**

- [x] Linear
- [x] Bezier
- [x] Auto Bezier
- [x] Continuous Bezier
- [x] Hold
- [x] Ease In
- [x] Ease Out
- [x] Delete
- [x] Copy
- [x] Paste
- [x] spatial vs temporal interpolation submenus in Effect Controls

#### 4.7 Rubber bands and keyframes in the timeline

- [x] Each clip shows one property line (default Opacity for video, Volume for audio) selectable via Show Clip Keyframes or the fx badge context
- [x] Drag the line vertically to change the whole value; Ctrl-click or Pen tool adds a keyframe; Shift-click selects multiple; marquee with Pen selects contiguous
- [x] Ctrl-click a keyframe toggles Linear and Auto Bezier
- [x] Track keyframes (track volume, pan, mute) shown when header keyframe mode set to Track Keyframes
- [x] Audio track mixer automation writes track keyframes

#### 4.8 Rendering, render bar, work area

**Red**

- [x] unrendered
- [x] likely will not play in real time

**Yellow**

- [x] unrendered
- [x] may play in real time
- [x] Green: rendered preview file exists
- [x] No bar: plays from original media

**Commands**

- [x] Render Effects In to Out (Enter, red only), Render In to Out (red and yellow), Render Audio, Render Selection, Delete Render Files, Delete Render Files In to Out
- [x] Preview files move with edits and get trimmed when a segment changes
- [x] "Play after rendering previews" preference
- [x] Export can "Use Previews"

**Work area bar**

- [x] off by default since 2015
- [x] enable from the sequence panel menu
- [x] Alt+[ and Alt+] set its In/Out
- [x] hover tooltip shows start
- [x] end
- [x] duration
- [x] When enabled, render commands operate on work area instead of In/Out

#### 4.9 Nesting, subsequences, adjustment layers

- [x] Nest (Clip menu) replaces selection with a nested sequence clip; double-click to open; "Insert and overwrite sequences as nests or individual clips" button controls drop behavior. Reveal Nested Sequence Ctrl+Shift+F. Ctrl-double-click a nest opens it in Source Monitor
- [x] Make Subsequence (Shift+U)
- [x] Adjustment layer: File > New > Adjustment Layer, Video Settings dialog (width, height, timebase, PAR), place above clips; effects apply to all tracks below

#### 4.10 Speed and time

**Clip Speed/Duration dialog**

- [x] Speed %, Duration (linked to Speed via chain icon), Reverse Speed, Maintain Audio Pitch (25.x label; 26.x doc says "Lock pitch and speed"), Ripple Edit Shifting Trailing Clips, Time Interpolation (Frame Sampling, Frame Blending, Optical Flow)
- [x] 26.x adds audio stretching quality (Rendered Medium, Rendered High, Legacy) and algorithm (Monophonic, Polyphonic)

**Also**

- [x] Rate Stretch tool (R), Time Remapping (speed keyframes in Effect Controls and the clip rubber band), Frame Hold options

#### 4.11 Multi-camera basics

- [x] Create Multi-Camera Source Sequence: name, synchronize point (In Points, Out Points, Timecode, Clip Marker, Audio), sequence preset, audio settings (camera 1, all cameras, switch audio), offset, camera names, processed clips bin, create in bin
- [x] Program Monitor Toggle Multi-Camera View (Shift+0) shows camera grid; press 1-9 during playback to cut
- [x] Clip > Multi-Camera > Enable
- [x] Flatten
- [x] Camera N
- [x] Project panel multi-camera thumbnail options (all angles in a grid, or camera 1; sequences show rendered thumbnails)

#### 4.12 Trimming

- [x] Selection tool trims edges; Ctrl changes to ripple (or always with Trim preference "Allow Selection tool to choose Roll and Ripple trims without modifier key")
- [x] Ripple Edit (B)
- [x] Rolling Edit (N)
- [x] Slip (Y)
- [x] Slide (U)
- [x] Rate Stretch (R)

**Trim mode in Program Monitor**

- [x] Shift+T opens/toggles trim type
- [x] Ctrl+Left/Right trims by one
- [x] Ctrl+Shift by Large Trim Offset
- [x] loop playback around edit
- [x] Q/W ripple trim to playhead, Ctrl+Alt+Q/W trim to playhead without ripple, E extend edit
- [x] Trimming actions are logged in History

#### 4.13 Markers

**Marker types**

- [x] Comment
- [x] Chapter
- [x] Segmentation
- [x] Web Link
- [x] Flash Cue

**Marker dialog fields**

- [x] Name
- [x] Duration
- [x] Comments
- [x] Color (8 colors)
- [x] type
- [x] URL/Frame target
- [x] Clip markers vs sequence markers
- [x] Ripple Sequence Markers option
- [x] Markers panel lists them

### 5. Preferences

#### 5.1 General

- [x] At Startup (Show Home / Open Most Recent)
- [x] When Opening a Project (Show Open dialog / Show Home)
- [x] Bins: Double-click
- [x] Bins: + Ctrl
- [x] Bins: + Alt
- [x] Projects: Double-click / + Alt
- [x] Show Event Indicator
- [x] Show Tool Tips
- [x] Show Project Load Error dialog
- [x] Show Workspace Reset Warning dialog on double click
- [-] GPU accelerated UI rendering (restart required) (Qt Quick always draws through the GPU (QRhi); a software UI would also lose the GPU monitors)
- [-] Display Color Management (requires GPU acceleration) (needs per-display ICC/OS color management (macOS/Windows only))
- [-] Extended Dynamic Range Monitoring (needs OS EDR/HDR display support (macOS/Windows only))

#### 5.2 Appearance

- [x] Theme: Darkest / Dark / Light
- [x] High contrast / Low contrast mode
- [x] Brightness (pre-24.x)
- [x] Interactive Controls / Focus Indicators (pre-24.x)

#### 5.3 Audio

- [x] Automatch Time
- [x] 5.1 Mixdown Type
- [x] Sum multichannel outputs to mono in Source Monitor
- [x] Play audio while scrubbing in Source and Program Monitors
- [x] Maintain pitch while shuttling
- [x] Mute input during timeline recording
- [x] Generate waveforms automatically during import
- [x] Render audio when rendering video
- [x] Extend buffer for audio playback (fixes dropouts)
- [x] Auto-tag audio types in the timeline
- [x] Always override audio tags
- [x] Automation Keyframe Optimization: Linear keyframe thinning
- [x] Automation Keyframe Optimization: Minimum time interval thinning
- [x] Large Volume Adjustment
- [-] Render Edit in Audition files to
- [x] Manage Audio Plug-ins (LADSPA plug-ins hosted, Linux's counterpart of AU/VST: plug-in folders with Add and Remove, Scan for Plug-ins, every effect switchable; found ones under Audio Effects > Plugins > LADSPA > maker)

#### 5.4 Audio Hardware

- [x] Device Class (Linux: PulseAudio/PipeWire through Qt Multimedia, or ALSA and JACK driven directly; Windows: WASAPI and macOS: CoreAudio through Qt Multimedia; ASIO not offered)
- [x] Default Input
- [x] Default Output
- [x] Clock
- [x] Latency (Windows)
- [x] Sample Rate
- [x] Settings
- [x] Output Mapping: Map Output for (Adobe Desktop Audio / DV / devices), channel to speaker mapping
- [-] I/O Buffer Size (macOS)
- [-] Clock Source (macOS)
- [-] Attempt to force hardware to document sample rate (macOS)
- [x] For a Linux build, map Device Class to PipeWire/PulseAudio/ALSA/JACK

#### 5.5 Auto Save

- [x] Automatically save projects
- [x] Automatically Save Every
- [x] Maximum Project Versions
- [-] Save backup project to Creative Cloud
- [x] Auto Save also saves the current project(s)
- [-] Team Projects auto-save Location

**Behavior**

- [x] auto save triggers only when project changed
- [x] runs regardless of manual saves
- [x] forced after idle beyond interval
- [x] Versions named `ProjectName-yyyy-mm-dd_hh-mm-ss.prproj` in an Auto-Save folder (as .a1edit)
- [x] One emergency backup file per project
- [x] no suffix
- [x] overwritten each interval

#### 5.6 Capture

**Tape capture prefs**

- [-] Abort capture on dropped frames (CB, off), Report dropped frames (CB, on), Generate batch log file only on unsuccessful completion (CB, on), Use device control timecode (CB, on)

#### 5.7 Collaboration

- [-] Unshared Team Project Changes: Share reminder every N hours
- [-] Warn when closing the Team Project
- [-] Enable project locking
- [-] User Name

#### 5.8 Color (24.x/25.x, newer builds)

- [-] Display Color Management (needs per-display ICC/OS color management (macOS/Windows only))
- [-] Extended Dynamic Range Monitoring (needs OS EDR/HDR display support (macOS/Windows only))
- [x] 25.2+ color management defaults (input LUT, log auto-detect, tone mapping) (Window > Color Management: Preferences, Project, Source Clip with Input LUT, media color space, override and Preserve RGB, Sequence Color Setup and tone mapping, Sequence Clip conversions)

#### 5.9 Control Surface

- [-] Device Class list (control surfaces (EUCON, Mackie) are special hardware)
- [-] Add (EUCON, Mackie) (control surface hardware)
- [-] Edit (MIDI Input Device, MIDI Output Device) (control surface hardware)
- [-] Remove (control surface hardware)

#### 5.10 Device Control

- [-] Devices (None, DV/HDV Device Control)
- [-] Options
- [-] Preroll (NUM s)
- [-] Timecode Offset (NUM quarter frames)

#### 5.11 Graphics

- [x] Text: Ligatures
- [x] Text: Hindi digits
- [x] Text: Smart quotes
- [x] Text: Default paragraph direction (Left to right / Right to left)
- [x] Text: Stroke line join (Miter + Miter limit / Round / Bevel)
- [x] Text: Stroke line cap (Butt / Round / Square)
- [x] Text: Background fill (All lines / Per-line)
- [x] Default Subtitle and text font
- [x] Missing font replacement
- [x] Default emoji font
- [x] Shapes: Stroke line join / Stroke line cap
- [x] Closed Captions: Default closed caption font
- [x] Always import embedded CEA-708 closed captions with wide aspect

#### 5.12 Labels

- [x] Label Colors: 16 named swatches (editable name + color)
- [x] Label Defaults: Bin, Sequence, Video, Audio, Movie, Still, Dynamic Link, and other item types
- [x] Label color preset: Save / Import / folder

#### 5.13 Media

- [x] Indeterminate Media Timebase
- [x] Timecode (Use Media Source / Generate)
- [x] Frame Count (Start at 0 / Start at 1 / Timecode Conversion)
- [x] Default Media Scaling (None / Scale to frame size / Set to frame size / Fit to frame)
- [x] Write XMP ID to files on import
- [x] Write clip markers to XMP
- [x] Enable clip and XMP metadata linking
- [x] Show iXML metadata in audio clip headers and Source Monitor
- [x] Include captions on import
- [x] Enable proxies
- [x] Allow duplicate media during project import
- [x] Create folder for imported projects
- [x] Automatically Hide Dependent Clips
- [x] Growing Files: Automatically refresh growing files
- [x] Growing Files: Refresh growing files every N seconds
- [x] Growing Files: Automatically resume playback for growing files in Source monitor
- [x] Enable hardware accelerated decoding (requires restart)
- [-] Enable ProRes hardware accelerated encoding, if available (Apple silicon ProRes engines only (macOS))

#### 5.14 Media Cache

- [x] Media Cache Files location
- [x] Media Cache Database location
- [x] Remove Media Cache Files: Delete
- [x] Save .cfa and .pek files next to originals when possible
- [x] Media Cache Management: Do not automatically delete cache files
- [x] Automatically delete cache files older than N days
- [x] Automatically delete oldest cache files when cache exceeds N GB

**Cache contents**

- [x] peak files (.pek), conformed audio (.cfa)

#### 5.15 Memory

- [-] Installed RAM
- [-] RAM reserved for other applications
- [-] RAM available for Premiere Pro
- [x] Optimize rendering for (Performance / Memory)

#### 5.16 Playback

- [-] Player (Adobe Player / third-party)
- [x] Preroll
- [x] Postroll
- [x] Step forward/back many
- [-] Pause Media Encoder queue during playback
- [-] Enable Mercury Transmit
- [x] Audio Device / Primary Audio Device (Playback lists every class's outputs)
- [x] Audio offset
- [-] Video Device list: Device Name, Video Stream on/off, Video Offset, Audio Stream on/off, Setup
- [x] Disable video output when in the background

#### 5.17 Sync Settings

- [-] Sync Settings Now button, Use Settings From a Different Account..., Clear Settings..., checkboxes for what to sync (Preferences/Settings, Workspace Layouts, Keyboard Shortcuts), When syncing (Ask my preference / Always upload / Always download), Automatically clear settings on app quit (Adobe cloud account sync)

#### 5.18 Timeline

- [x] Video Transition Default Duration
- [x] Audio Transition Default Duration
- [x] Still Image Default Duration
- [x] Timeline Playback Auto-Scrolling (No Scroll / Page Scroll / Smooth Scroll)
- [x] Timeline Mouse Scrolling (Vertical / Horizontal)
- [x] Default Audio Tracks: Mono Media
- [x] Default Audio Tracks: Stereo Media
- [x] Default Audio Tracks: 5.1 Media
- [x] Default Audio Tracks: Multichannel Mono Media
- [x] Set focus on the Timeline when performing Insert/Overwrite edits
- [x] Snap playhead in Timeline when Snap is enabled
- [x] At playback end, return to beginning when restarting playback
- [x] Display out of sync indicators for unlinked clips
- [x] Play after rendering previews
- [x] Show Clip Mismatch Warning dialog
- [x] Match frame sets in point
- [x] Restore open sequences when opening projects
- [x] Add tracks automatically when editing source clips onto the Timeline
- [x] Reset Fit Clip dialog

**Track compatibility rules**

- [x] mono and stereo tracks hold mono and stereo clips
- [x] 5.1 tracks hold only 5.1 clips
- [x] adaptive tracks hold mono
- [x] stereo
- [x] adaptive (not 5.1)
- [x] Adaptive max N = 32 channels
- [x] Per-format mapping rules are in the Adobe Timeline preferences page (Use File keeps source layout; Mono splits stereo into two mono; Stereo pairs channels; 5.1 pads with silent channels) (Use File, Mono and Stereo: multichannel mono media pairs its channels 1+2, 3+4 into stereo clips)

#### 5.19 Trim

- [x] Large Trim Offset
- [x] Allow Selection tool to choose Roll and Ripple trims without modifier key
- [x] Shift clips that overlap trim point during ripple trimming
- [x] Ripple trim adds edits to keep both sides of trim in sync
- [x] Playhead position determines trim monitor loop playback

#### 5.20 Transcription (Media Analysis and Transcription in 25.x+)

- [x] Cache analysis results for re-use (sidecar next to media / in Media Cache / do not cache) on this system)
- [-] Analyze all imported media to visually search your projects (no vision model available)
- [x] Automatically transcribe clips installed)
- [x] Transcription preferences (Auto-transcribe all imported clips / only clips in sequence)
- [x] Speaker Labeling (Yes, separate speakers / No)
- [x] Enable language auto-detection
- [x] Default language

#### 5.22 Reset options dialog (launch-time)

- [x] Shown when holding a modifier during launch
- [x] Items (checkboxes)
- [x] Reset app preferences (keeps custom keyboard shortcut sets)
- [x] Clear media cache
- [-] Reset plugin loading cache
- [-] Disable third-party plugins (one time only)
- [x] Alt+Shift preselects both preferences and the media cache (there is no plugin cache)
- [x] Buttons: Continue (apply and launch), Cancel/Quit

### 6. Effects and transitions (Effects panel, 24.x/25.x)

**Top-level folders**

- [x] Presets
- [x] Lumetri Presets
- [x] Audio Effects
- [x] Audio Transitions
- [x] Video Effects
- [x] Video Transitions

**Lumetri Presets subfolders**

- [x] Cinematic
- [x] Creative
- [x] Filmstocks
- [x] SpeedLooks
- [x] Technical

#### 6.1 Video Effects (25.x categories)

**Adjust**

- [x] Extract
- [x] Levels
- [x] Lighting Effects
- [x] ProcAmp. (Auto Color, Auto Contrast, Auto Levels, Convolution Kernel, Shadow/Highlight were in Obsolete by 25.x.)

**Blur & Sharpen**

- [x] Camera Blur (Windows only in Premiere; here a bokeh lens blur everywhere)
- [x] Directional Blur
- [x] Gaussian Blur
- [x] Reduce Interlace Flicker
- [x] Sharpen
- [x] Unsharp Mask

**Channel**

- [x] Invert. (Arithmetic, Blend, Calculations, Compound Arithmetic, Set Matte, Solid Composite in Obsolete.)

**Color Correction**

- [x] ASC CDL
- [x] Brightness & Contrast
- [x] Color Balance
- [x] Lumetri Color
- [x] Tint
- [x] Video Limiter
- [x] Broadcast Colors

**Distort**

- [x] Corner Pin
- [x] Lens Distortion
- [x] Magnify
- [x] Mirror
- [x] Offset
- [x] Spherize
- [x] Turbulent Displace
- [x] Twirl
- [x] Wave Warp
- [x] Rolling Shutter Repair
- [x] Warp Stabilizer

**Generate**

- [x] 4-Color Gradient
- [x] Lens Flare
- [x] Lightning
- [x] Ramp. (Cell Pattern, Checkerboard, Circle, Ellipse, Eyedropper Fill, Grid, Paint Bucket, Write-on in Obsolete.)

**Image Control**

- [x] Black & White
- [x] Color Balance (RGB)
- [x] Color Pass
- [x] Color Replace
- [x] Gamma Correction

**Immersive Video**

- [x] VR Blur
- [x] VR Chromatic Aberrations
- [x] VR Color Gradients
- [x] VR De-Noise
- [x] VR Digital Glitch
- [x] VR Fractal Noise
- [x] VR Glow
- [x] VR Plane to Sphere
- [x] VR Projection
- [x] VR Rotate Sphere
- [x] VR Sharpen

**Keying**

- [x] Alpha Adjust
- [x] Color Key
- [x] Luma Key
- [x] Track Matte Key
- [x] Ultra Key. (Difference Matte, Image Matte Key, Non Red Key, Remove Matte in Obsolete.)

**Noise & Grain**

- [x] Noise. (Dust & Scratches, Median, Noise Alpha, Noise HLS, Noise HLS Auto in Obsolete.)

**Perspective**

- [x] Basic 3D
- [x] Drop Shadow. (Bevel Alpha, Bevel Edges, Radial Shadow in Obsolete.)

**Stylize**

- [x] Alpha Glow
- [x] Brush Strokes
- [x] Color Emboss
- [x] Find Edges
- [x] Mosaic
- [x] Posterize
- [x] Replicate
- [x] Roughen Edges
- [x] Strobe Light. (Emboss, Solarize, Texturize, Threshold in Obsolete.)

**Time**

- [x] Echo
- [x] Posterize Time

**Transform**

- [x] Auto Reframe
- [x] Crop
- [x] Edge Feather
- [x] Horizontal Flip
- [x] Transform
- [x] Vertical Flip. (Camera View, Horizontal Hold, Vertical Hold in Obsolete.)

**Transition**

- [x] Block Dissolve
- [x] Gradient Wipe
- [x] Linear Wipe. (Radial Wipe, Venetian Blinds in Obsolete.)
- [x] Utility: Cineon Converter

**Video**

- [x] Metadata & Timecode Burn-in
- [x] SDR Conform
- [x] Simple Text. (Clip Name, Timecode in Obsolete.)

**Obsolete**

- [x] folder holding the older effects listed in parentheses above plus Change Color
- [x] Change to Color
- [x] Channel Blur
- [x] Channel Mixer
- [x] Compound Blur
- [x] Fast Blur
- [x] Fast Color Corrector
- [x] Ghosting
- [x] Leave Color
- [x] Luma Corrector
- [x] Luma Curves
- [x] RGB Color Corrector
- [x] RGB Curves
- [x] Three-Way Color Corrector
- [x] Equalize

**Fixed (intrinsic) video effects on every clip**

- [x] Motion (Position, Scale, Scale Width, Uniform Scale, Rotation, Anchor Point, Anti-flicker Filter), Opacity (Opacity, Blend Mode, masks), Time Remapping (Speed)

**Blend modes**

- [x] Normal
- [x] Dissolve
- [x] Darken
- [x] Multiply
- [x] Color Burn
- [x] Linear Burn
- [x] Darker Color
- [x] Lighten
- [x] Screen
- [x] Color Dodge
- [x] Linear Dodge (Add)
- [x] Lighter Color
- [x] Overlay
- [x] Soft Light
- [x] Hard Light
- [x] Vivid Light
- [x] Linear Light
- [x] Pin Light
- [x] Hard Mix
- [x] Difference
- [x] Exclusion
- [x] Subtract
- [x] Divide
- [x] Hue
- [x] Saturation
- [x] Color
- [x] Luminosity

#### 6.2 Video Transitions (25.x)

**3D Motion**

- [x] Cube Spin
- [x] Flip Over

**Dissolve**

- [x] Additive Dissolve
- [x] Cross Dissolve (default transition)
- [x] Dip to Black
- [x] Dip to White
- [x] Film Dissolve
- [x] Morph Cut
- [x] Non-Additive Dissolve

**Immersive Video**

- [x] VR Chroma Leaks
- [x] VR Gradient Wipe
- [x] VR Iris Wipe
- [x] VR Light Leaks
- [x] VR Light Rays
- [x] VR Mobius Zoom
- [x] VR Random Blocks
- [x] VR Spherical Blur

**Iris**

- [x] Iris Box
- [x] Iris Cross
- [x] Iris Diamond
- [x] Iris Round

**Page Peel**

- [x] Page Peel
- [x] Page Turn

**Slide**

- [x] Band Slide
- [x] Center Split
- [x] Push
- [x] Slide
- [x] Split
- [x] Whip

**Wipe**

- [x] Band Wipe
- [x] Barn Doors
- [x] Checker Wipe
- [x] CheckerBoard
- [x] Clock Wipe
- [x] Gradient Wipe
- [x] Inset
- [x] Paint Splatter
- [x] Pinwheel
- [x] Radial Wipe
- [x] Random Blocks
- [x] Random Wipe
- [x] Spiral Boxes
- [x] Venetian Blinds
- [x] Wedge Wipe
- [x] Wipe
- [x] Zig-Zag Blocks
- [x] Zoom: Cross Zoom

**Transition Effect Controls**

- [x] Duration, Alignment (Center at Cut, Start at Cut, End at Cut, Custom Start), Start/End sliders with A/B previews, Show Actual Sources, Border Width, Border Color, Reverse, Anti-aliasing Quality, direction selector for directional transitions

**Dissolve semantics**

- [x] Additive adds B color to A then subtracts
- [x] Dip to Black affects lower tracks
- [x] Film Dissolve blends in linear (gamma 1.0) space
- [x] Morph Cut uses face tracking and interpolation (a background render: the frames either side of the cut, the incoming one aligned on the speaker's face, motion-compensated in-betweens, then the face carried from its outgoing place and size to its incoming one; a held-frame cross-fade until it's ready)
- [x] Non-Additive avoids brightening

#### 6.3 Audio Effects (25.x)

**Amplitude and Compression**

- [x] Amplify
- [x] Channel Mixer
- [x] Channel Volume
- [x] DeEsser
- [x] Dynamics
- [x] Dynamics Processing
- [x] Hard Limiter
- [x] Multiband Compressor
- [x] Single-band Compressor
- [x] Tube-modeled Compressor

**Delay and Echo**

- [x] Analog Delay
- [x] Delay
- [x] Multitap Delay

**Filter and EQ**

- [x] Bandpass
- [x] Bass
- [x] FFT Filter
- [x] Graphic Equalizer (10, 20, 30 bands)
- [x] Highpass
- [x] Lowpass
- [x] Notch Filter
- [x] Parametric Equalizer
- [x] Scientific Filter
- [x] Simple Parametric EQ
- [x] Simple Notch Filter
- [x] Treble

**Modulation**

- [x] Chorus/Flanger
- [x] Flanger
- [x] Phaser

**Noise Reduction/Restoration**

- [x] Automatic Click Remover
- [x] DeHummer
- [x] DeNoise
- [x] DeReverb
- [x] Adaptive Noise Reduction

**Reverb**

- [x] Convolution Reverb
- [x] Studio Reverb
- [x] Surround Reverb: on a 5.1 bus a front room (L, R, C) and a rear room (Ls, Rs), each hearing some of the other, the center taking the front tail and the LFE left dry; on stereo, the stereo room

**Special**

- [x] Distortion
- [x] Fill Left with Right
- [x] Fill Right with Left
- [x] Guitar Suite
- [x] Invert
- [x] Loudness Radar
- [x] Mastering
- [x] Swap Channels
- [x] Vocal Enhancer
- [x] Binauralizer - Ambisonics: on a first-order ambisonic bus (an Adaptive track in a 4+ channel Multichannel sequence, ACN/SN3D) turns the field by Pan, Tilt and Roll and decodes it for headphones through eight virtual speakers on a spherical head; on stereo it renders the pair binaurally
- [x] Panner - Ambisonics: encodes the clip's pair into W, Y, Z, X at Pan and Elevation, Spread apart, on an ambisonic bus; on stereo it renders the pair binaurally
- [x] Loudness Meter

**Stereo Imagery**

- [x] Stereo Expander
- [x] Balance
- [x] Time and Pitch: Pitch Shifter

**Uncategorized at top level**

- [x] Balance
- [x] Mute
- [x] Volume
- [x] Obsolete Audio Effects: prompt to replace when opening projects

**Fixed audio effects on every clip**

- [x] Volume (Bypass, Level)
- [x] Channel Volume
- [x] Panner (Balance/Pan)
- [x] Each audio effect has a Custom Setup UI (opens editor) and Individual Parameters, plus built-in presets

#### 6.4 Audio Transitions

**Crossfade**

- [x] Constant Gain
- [x] Constant Power (default)
- [x] Exponential Fade

### 7. Sequence settings and export

#### 7.1 New Sequence dialog

**Tabs**

- [x] Sequence Presets, Settings (labeled "General" in some docs), Tracks, VR Video

**tree of preset groups**

- [x] ARRI
- [x] AVC-Intra
- [x] AVCHD
- [x] Canon XF
- [x] Digital SLR
- [x] DNxHD/DNxHR
- [x] DV-24p
- [x] DV-NTSC
- [x] DV-PAL
- [x] DVCPRO50
- [x] DVCPROHD
- [x] HDV
- [x] Mobile and devices
- [x] RED
- [x] Social Media
- [x] XDCAM EX
- [x] XDCAM HD422
- [x] XDCAM HD
- [x] Custom folder for saved presets
- [x] description box on the right
- [x] Delete Preset, Import presets
- [x] Sequence name field at bottom

**Settings tab**

- [x] Editing Mode
- [x] Timebase
- [x] Video: Frame Size H x V
- [x] Video: Pixel Aspect Ratio (exports and Export Settings follow it; the monitors show non-square pixels at their shape, with Aspect Ratio Correction in the monitor menu)
- [x] Video: Fields (exports interlace in this field order; the monitors' Display Field menu shows the first, second or both fields)
- [x] Video: Display Format
- [~] Video: Working Color Space (exports default to it, Rec. 2100 PQ/HLG included; compositing stays Rec. 709)
- [x] Video: Auto Tone Map Media (Clip, Neutral or Filmic for HDR clips)
- [x] Scale motion effects proportionally when changing frame size
- [x] Audio: Sample Rate (the sequence mixes at 32, 44.1, 48 or 96 kHz; playback resamples to the device, exports and XML carry it)
- [x] Audio: Display Format (Show Audio Time Units in the timeline menu counts the ruler and timecode in samples or ms; edits still land on frames)
- [x] Video Previews: Preview File Format
- [x] Video Previews: Codec
- [x] Video Previews: Width / Height
- [x] Maximum Bit Depth
- [x] Maximum Render Quality
- [x] Composite in Linear Color (requires GPU or max render quality; the software renderer mixes in gamma)
- [x] Save Preset

**Video**

- [x] number of tracks (default 3)

**Audio**

- [x] Mix (Stereo, 5.1, Multichannel, Mono): 5.1 mixes L, R, C, LFE, Ls, Rs with a surround panner on stereo tracks (front/rear, center, LFE); Multichannel mixes its channel count; playback and stereo exports hear the ITU fold-down
- [x] number of channels for multichannel (the mix has that many; Adaptive tracks route source channels to them)
- [x] audio track table (Track Name, Track Type: Standard / Mono / Adaptive / 5.1, Pan/Balance): 5.1 tracks carry all six channels; Adaptive tracks route each source channel (Audio Track Mixer > Routing…)
- [x] Add, Delete
- [x] default 3 Standard audio tracks
- [x] Save Preset

**VR Video tab**

- [x] Projection (None / Equirectangular), Layout (Monoscopic / Stereoscopic Over/Under / Stereoscopic Side by Side), Captured View horizontal and vertical degrees (exports carry them as spherical metadata; the monitors' VR Video > Enable looks around the sphere by pan, tilt and field of view, one eye of a stereo layout)

#### 7.2 Export mode (File > Export > Media, Ctrl+M)

- [x] Layout (22.x+)
- [x] Left column: Destinations list with toggles: Media File, and FTP (server, port, remote directory, login, password, retries, send the local file to the trash after upload; uploads by curl with the sidecars or the whole P2 card, folders made as needed, the password kept out of presets and preferences); Quick Export from header bar
- [-] Social destinations (YouTube, Vimeo, X, TikTok, Facebook, Behance) and Frame.io: published through Adobe's accounts; the YouTube, Vimeo, X, Facebook and TikTok presets make the files to upload
- [x] Settings: File Name, Location, Preset (with Preset Manager, More presets, Save preset), Format

**Collapsible sections**

- [x] Video
- [x] Audio
- [x] Multiplexer
- [x] Captions
- [x] Effects
- [x] Metadata
- [x] General
- [x] Right: Preview player with Range dropdown (Entire Source, Source In/Out, Work Area, Custom), Scaling dropdown (Scale To Fit, Scale To Fill, Stretch To Fill), Estimated file size
- [x] Buttons: Send to Media Encoder, Export

**Video section**

- [x] Match Source
- [x] Frame Size
- [x] Frame Rate
- [x] Field Order
- [x] Aspect
- [x] Render at Maximum Depth
- [x] Transparency (GIF)
- [x] Performance (H.264/HEVC)
- [x] Profile
- [x] Level
- [x] Export Color Space
- [x] HDR Graphics White (Nits)
- [x] Include HDR10 Metadata
- [x] Bitrate Encoding
- [x] Target Bitrate [Mbps] / Maximum Bitrate
- [x] Key Frame Distance
- [x] Use Maximum Render Quality
- [x] Render Alpha Channel Only
- [x] Time Interpolation
- [x] VR: Video Is VR, Frame Layout, Horizontal/Vertical Field of View

**Audio Format (for H.264/HEVC/MPEG**

- [x] AAC, Dolby Digital, MPEG), Audio Codec, Sample Rate, Channels (Mono, Stereo, 5.1, and a Multichannel sequence's count: the sequence's own channels, each codec capped at what it carries), Audio Quality, Bitrate [kbps], Precedence (Bitrate / Sample Rate)

**Multiplexer**

- [x] Multiplexer (MP4, None for separate streams, MPEG standards), Stream Compatibility (Standard default)

**Captions**

- [x] Export Options (None, Create Sidecar File, Burn Captions Into Video, Embed In Output File), File Format for sidecar (.scc, .mcc, .xml Timed Text, .stl EBU N19, .srt), Frame Rate

**Effects**

- [x] Lumetri Look/LUT
- [x] SDR Conform
- [x] Image Overlay
- [x] Name Overlay
- [x] Timecode Overlay
- [x] Time Tuner
- [x] Video Limiter
- [x] Loudness Normalization
- [x] Export Tone Mapping (three methods)
- [x] master on/off switch on section header

**Metadata**

- [x] Export Options (Create Sidecar File, Embed in Output File, Embed and Create Sidecar, Minimum required, None), Export Template (New, Edit), Include markers, Set Start Timecode, Metadata dialog button (Export Template: New saves the title, author, copyright, description and markers fields by name, Edit overwrites, Delete; the fields sit in the section instead of a dialog)

**General**

- [x] Import into Project
- [x] Use Previews
- [x] Use Proxies (default off)
- [-] Export Content Credentials (25.x+)

**Formats**

- [x] AAC Audio
- [x] AIFF
- [x] Animated GIF
- [x] Apple ProRes MXF OP1a
- [-] AS-10 (needs the AS-10 shim's MXF descriptive metadata, which FFmpeg's MXF muxer can't write)
- [-] AS-11 (needs the AS-11 DPP descriptive metadata framework, which FFmpeg's MXF muxer can't write)
- [x] AV1 [unsure, recent builds]
- [x] BMP (Windows)
- [x] DNxHR/DNxHD MXF OP1a
- [x] DPX
- [x] GIF
- [x] H.264
- [x] H.264 Blu-ray
- [x] HEVC (H.265)
- [x] JPEG
- [x] JPEG 2000 MXF OP1a
- [x] MP3
- [x] MPEG2
- [x] MPEG2 Blu-ray
- [x] MPEG2-DVD
- [x] MPEG4
- [x] MXF OP1a
- [x] OpenEXR
- [x] P2 Movie (AVC-Intra 100 in MXF OP-Atom on a P2 card layout; the clip XML is read by Adobe's XMP Toolkit P2 handler: name, UMID, duration, codec, frame size, rate, drop-frame timecode)
- [x] PNG
- [x] QuickTime
- [x] Targa
- [x] TIFF
- [x] Waveform Audio
- [x] Windows Media
- [-] Wraptor DCP (a paid plug-in; a DCP needs SMPTE ST 429 track files that FFmpeg's MXF muxer can't write)

**Direct export (not via AME)**

- [x] AAF
- [x] BMP
- [x] DPX
- [x] EDL
- [x] JPEG
- [-] OMF (OMF 2.0 is a Bento container with no open reader or writer to check against; AAF, its successor, is exported)
- [x] PNG
- [x] ProRes
- [x] TGA
- [x] TIFF
- [x] Final Cut Pro XML

**Presets**

- [x] Match Source - Adaptive High/Medium/Low Bitrate (H.264)
- [x] Match Source (Rewrap) for MXF OP1a
- [x] QuickTime
- [x] DNxHR
- [x] Format-specific presets per destination (YouTube 1080p and 4K, Vimeo, X, Facebook, TikTok portrait: H.264 at each site's size and bitrate, in Export and Quick Export)

**Still frame export (camera button in Program/Source Monitor)**

- [x] name, format (BMP, DPX, JPEG, OpenEXR, PNG, Targa, TIFF), path, Import into Project

### 8. Project panel

#### 8.1 Views

**List View**

- [x] sortable columns
- [x] editable fields
- [x] Name column cannot be removed. Icon/label colors
- [x] nested bin twirl-downs

**Icon View**

- [x] thumbnails with hover scrub (Shift+H toggles, Shift held to enable temporarily)
- [x] poster frame (Shift+P, clear Ctrl+Shift+P)
- [x] usage badge with context menu to jump to sequence uses
- [x] drag to reorder
- [x] J/K/L and I/O on the thumbnail slider
- [x] Sort Icons menu (User Order, List View Sort, Metadata Sort ascending/descending)

**Freeform View**

- [x] (2023+): free placement
- [x] Alt+wheel or +/- zoom
- [x] Alt-drag snap edges
- [x] Align to Grid
- [x] Clip Size (Small/Medium default/Large/...)
- [x] stacks
- [x] hover scrub
- [x] save/restore/delete layouts
- [x] metadata display customization

**Bottom bar**

- [x] Project writable/read-only lock (blocks Project panel changes, timeline edits and Save)
- [x] List
- [x] Icon
- [x] Freeform
- [x] zoom slider
- [x] Sort Icons (icon view)
- [x] Automate to Sequence
- [x] Find (search bin)
- [x] New Bin
- [x] New Item
- [x] Clear

#### 8.2 List View columns

- [x] Name, Label, Frame Rate, Media Start, Media End, Media Duration, Video In Point, Video Out Point, Video Duration, Audio In Point, Audio Out Point, Audio Duration, Video Info, Video Usage, Audio Usage, Tape Name, Description, Comment, Log Note, Capture Settings, Status, Offline Properties, Scene, Shot, Client, Good, Media File Path, Media Type, Captured, Audio Info, Proxy, Proxy Media File Path, Color Space? (unsure), Subclip start/end
- [x] Column chooser: panel menu > Metadata Display

#### 8.3 New Item menu

- [x] Sequence
- [-] Shared Project
- [x] Offline File

**Adjustment Layer... (Video Settings dialog**

- [x] Width
- [x] Height
- [x] Timebase
- [x] Pixel Aspect Ratio)
- [x] Bars and Tone... (dialog: Width, Height, Timebase, PAR, Audio sample rate; default tone 1 kHz at -12 dB referenced to 0 dBFS)
- [x] HD Bars and Tone
- [x] Black Video

**Captions... (format**

- [x] CEA-608
- [x] CEA-708
- [x] Teletext
- [x] Open Subtitling
- [x] Australian OP-47
- [x] Subtitle)
- [x] Color Matte... (size/timebase/PAR, then Color Picker, then name)
- [x] Universal Counting Leader... (size/timebase/PAR/sample rate, then setup: Wipe Color, Background Color, Line Color, Target Color, Numeral Color, Cue Blip on Out, Cue Blip on 2, Cue Blip at all Second Starts; 11 seconds long; double-click to re-edit)
- [x] Transparent Video

#### 8.4 Bins and organization

- [x] New Bin (Ctrl+B), Bin from selection, Search Bin (saved query), Project Shortcut, open bin in place/new tab/new window (per General prefs), label colors, Find, Remove Unused, Consolidate Duplicates, Automate to Sequence dialog (Ordering: Sort Order / Selection Order; Placement: Sequentially / At Unnumbered Markers; Method: Insert Edit / Overwrite Edit; Clip Overlap N frames; Still Clip Duration: Use In/Out range or N frames per still; Apply Default Audio/Video Transition; Ignore Audio; Ignore Video)

#### 8.5 Project panel context and panel menu

- [x] New Bin, New Search Bin, New Item >, Import..., Find..., Rename, Make Subclip, Edit Subclip, Edit Offline, Label >, Speed/Duration, Audio Gain, Modify > (Audio Channels, Interpret Footage, Timecode), Proxy > (Create Proxies, Attach Proxies, Reconnect Full Resolution Media), Make Offline, Link Media, Replace Footage, Merge Clips, Create Multi-Camera Source Sequence, Disable Masterclip Effects, Reveal in Explorer, Properties, New Sequence From Clip, Sequence Settings (on sequences), Duplicate, Set Poster Frame, Clear Poster Frame (all on the item menu; Speed/Duration on a master clip sets the speed new instances get, Audio Gain on master clips puts a gain on every instance, Modify > Audio Channels sets per-media channel format)

**Panel menu adds**

- [x] Close Panel
- [x] Undock
- [x] View > List/Icon/Freeform
- [x] Thumbnails
- [x] Hover Scrub
- [x] Refresh Sort
- [x] Metadata Display
- [x] Font Size
- [x] Preview Area

### 9. Color, graphics, effect controls

#### 9.1 Lumetri Color panel (24.x/25.x)

**Header**

- [x] target clip name, Lumetri effect instance dropdown (multiple Lumetri effects per clip, rename, add new), on/off checkbox per section

**Basic Correction**

- [x] Input LUT (dropdown, Browse) (in Basic Correction, and per source clip in the Color Management panel as in 25.2+; it runs ahead of the grade)
- [-] HDR White (when HDR) (needs an HDR sequence working space; sequences here are Rec.709)

**White Balance**

- [x] WB Selector eyedropper
- [x] Temperature
- [x] Tint

**Tone**

- [x] Exposure
- [x] Contrast
- [x] Highlights
- [x] Shadows
- [x] Whites
- [x] Blacks
- [-] HDR Specular (needs an HDR sequence working space)
- [x] Auto, Reset buttons
- [x] Saturation

**Creative**

- [x] Look (dropdown, Browse, thumbnail preview with arrows), Intensity

**Adjustments**

- [x] Faded Film
- [x] Sharpen
- [x] Vibrance
- [x] Saturation
- [x] Shadow Tint wheel
- [x] Highlight Tint wheel
- [x] Tint Balance

**RGB Curves**

- [x] master (white) plus Red
- [x] Green
- [x] Blue channel buttons; click to add points
- [x] Ctrl-click delete
- [-] HDR Range slider (needs an HDR sequence working space)

**Hue Saturation Curves**

- [x] Hue vs Saturation
- [x] Hue vs Hue
- [x] Hue vs Luma
- [x] Luma vs Saturation
- [x] Saturation vs Saturation
- [x] each with eyedropper and reset

**Color Wheels & Match**

- [x] Comparison View toggle
- [x] Apply Match
- [x] Face Detection checkbox (Apply Match keys on the faces it finds in both frames, or on skin anywhere when it finds none)
- [x] Shadows, Midtones, Highlights wheels each with brightness slider; HDR Range

**HSL Secondary**

- [x] Key: Set color eyedropper, add color, remove color; H, S, L range sliders with feather; Color/Gray toggle (preview mode: Color/Gray, Color/Black, White/Black); Invert Mask; Reset
- [x] Refine: Denoise, Blur (the key made a picture: Denoise drops specks and fills pinholes, Blur softens its edge; both renderers draw the refined layer)
- [x] Correction: single wheel or three-way (Shadows/Midtones/Highlights) toggle, Temperature, Tint, Contrast, Sharpen, Saturation (Sharpen is the Creative one; the key is a color table, so nothing spatial runs inside it)

**Vignette**

- [x] Amount
- [x] Midpoint
- [x] Roundness
- [x] Feather
- [x] Masks on the Lumetri effect via Effect Controls (ellipse, rectangle, 4-point polygon, pen) with tracking; the whole Lumetri stack is graded inside the first mask

**Export**

- [x] Save .cube / .look from the Lumetri panel menu (.look is SpeedGrade's XML carrying the grade as its 3D LUT; .look files with a LUT also import as Looks)

#### 9.2 Lumetri Scopes

- [x] Vectorscope YUV (saturation radial, hue angular, color target boxes), Histogram (per channel, min/max values), Parade (RGB, plus YUV variants via Parade Type), Waveform (RGB, Luma IRE -20 to 120, YC, YC No Chroma)
- [x] Vectorscope HLS, presets menu, colorspace (Automatic, Rec. 601, Rec. 709, Rec. 2100), 8-bit / Float / HDR scale, brightness slider, Clamp Signal, multiple scopes at once
- [x] Program Monitor Display Mode also shows legacy scopes (YC Waveform, Vectorscope, YCbCr Parade, RGB Parade)

#### 9.3 Effect Controls panel features

- [x] Header: sequence name, clip name (Master/clip toggle for master clip effects)
- [x] Show/Hide Timeline View button; mini timeline zoomed to clip In/Out when Pin to Clip is on
- [x] Current time display, Filter Properties (show only keyframed/edited properties), Play only the audio for this clip, Toggle looping audio playback
- [x] Each effect: twirl, fx bypass toggle, Reset Effect, masks (Create ellipse mask, Create 4-point polygon mask, Free draw bezier) (masks on Opacity, Lumetri Color, the color effects, Gaussian and Fast Blur, and every effect that runs as a pass of its own: distort, generate, keying, lighting, immersive; the color effects grade as one, so the first masked one holds the grade; Sharpen, Mosaic and the stylize effects have none)

**Each property**

- [x] stopwatch (Toggle Animation)
- [x] value hot-text (drag or type)
- [x] Add/Remove Keyframe
- [x] Go to Previous/Next Keyframe
- [x] Reset Parameter
- [x] Expand property to see Value graph and Velocity graph; drag Bezier handles
- [x] Summary keyframes on effect headings (one per keyed time; click picks them all, drag moves them together, double-click goes there)
- [x] Markers in Effect Controls time ruler

**Mask controls**

- [x] Mask Path (track backward/forward one frame, track backward/forward; tracking method Location, Location and Scale, Location Scale and Rotation; Preview toggle), Mask Feather, Mask Opacity, Mask Expansion, Inverted
- [x] Keyframe interpolation
- [x] Linear
- [x] Bezier
- [x] Auto Bezier
- [x] Continuous Bezier
- [x] Hold
- [x] Ease In
- [x] Ease Out
- [x] Temporal vs spatial interpolation are set separately
- [x] spatial applies to Position-like properties with a motion path in the Program Monitor
- [x] Ctrl-click a keyframe toggles Linear and Auto Bezier
- [x] Copy/paste keyframes
- [x] delete
- [x] select (Shift, marquee)
- [x] move playhead to keyframe
- [x] snap keyframes to playhead

**Panel menu**

- [x] Pin to Clip
- [x] Snap
- [x] Show Audio Time Units
- [x] Loop
- [x] Audio Playback
- [x] Effect Enabled
- [x] Remove Effects
- [x] Save Preset
- [x] Undock
- [x] Close

**Effect presets**

- [x] Save Preset dialog with type Scale / Anchor to In Point / Anchor to Out Point
- [x] presets appear in Presets bin

#### 9.4 Essential Sound panel

- [x] Assign type: Dialogue, Music, SFX, Ambience; Clear Audio Type; preset dropdown; Save preset
- [x] Dialogue: Loudness (Auto-Match), Repair (Reduce Noise, Reduce Rumble, DeHum 50/60 Hz, DeEss, Reduce Reverb), Clarity (Dynamics, EQ preset + amount, Enhance Speech male/female tone; 24.x AI Enhance Speech), Creative (Reverb preset + amount), Clip Volume (Level, Mute) (Enhance Speech is the repair effects together at one Mix Amount, not a neural model)
- [x] Music: Loudness, Duration (Remix: target duration, Stretch), Ducking (duck against Dialogue/Music/SFX/Ambience/Unknown, Sensitivity, Reduce by, Fades, Generate Keyframes), Clip Volume

**SFX**

- [x] Loudness
- [x] Creative (Reverb)
- [x] Pan
- [x] Clip Volume

**Ambience**

- [x] Loudness
- [x] Creative (Reverb, Stereo Width)
- [x] Ducking
- [x] Clip Volume

#### 9.5 Essential Graphics (24.x) and Properties text controls (25.x)

- [x] 24.x Essential Graphics: Browse tab (My Templates, Adobe Stock, local MOGRT folders, search, install) and Edit tab (My Templates, local template folders read in place, search and install; Adobe Stock needs an Adobe account, and .mogrt files hold After Effects projects, so A1Edit templates (.pgt) stand in)
- [x] Layer list (text, shape, clip layers, groups), new layer button, show/hide, reorder, responsive design — groups (Group, Ungroup, rename, collapse, hide all) and clip layers (images and videos)
- [x] Responsive Design - Position (pin to video frame or another layer, edges)
- [x] Align and Transform: align buttons (left/center/right/top/middle/bottom, distribute), Position, Anchor Point, Scale (lock), Rotation, Opacity

**Styles**

- [x] Track Style / Linked Style / Master Style dropdown
- [x] create
- [x] push
- [x] sync
- [x] Text: Font family, Font style, Size, alignment (left/center/right, justify last line left/center/right/all), Tracking, Kerning, Leading, Baseline Shift, Tsume, Tab widths, Faux Bold, Faux Italic, All Caps, Small Caps, Superscript, Subscript, Underline
- [x] Appearance: Fill (solid, gradient linear/radial in 24.x), Stroke (multiple, Outer/Inner/Center, width), Background (opacity, size, corner radius), Shadow (multiple; color, opacity, angle, distance, size, blur), Mask with Text (two strokes and two shadows)
- [x] Responsive Design - Time: Intro Duration, Outro Duration, Roll (Start off screen, End off screen, Preroll, Postroll, Ease In, Ease Out)

**Graphics preferences that seed new layers**

- [x] 25.x: editing moved to Properties panel (multi-select edits shared properties, dashes for mixed values), template browsing moved to Graphics Templates panel

**Captions styling**

- [x] caption tracks
- [x] styles for captions
- [x] single-word captions
- [-] translate captions (Adobe cloud translation)
- [x] import .srt/.scc etc
- [x] upgrade caption to graphic

### 10. Newer Premiere features (requested 2026-12-03)

From screenshots of Premiere 25.x/26.

- [x] Window > Color Management panel (Preferences, Project, Source Clip, Sequence, Sequence Clip)
- [x] Tools panel resizes, its buttons wrapping into columns
- [x] Audio Effects > Special > Swap Channels
- [x] Audio Effects > Plugins (third-party plug-ins: LADSPA on Linux)
- [x] Clip menu: Fit to Frame, Fill Frame (beside Scale to Frame Size): Motion Scale set to fit inside or cover the frame, centered
- [x] Properties panel: Clip / Source toggle and the ⋯ menu; Video, Audio, Effects, Captions, Templates and Info tabs (Source: the master clip's Input LUT, speed, gain, interpretation, master clip effects)
- [x] Properties > Transform: Fill and Fit buttons; Crop section (always shown, adds Crop on first change), a reset per section
- [x] Properties: Adjust speed… button
- [x] Color Mode effect: Luminance (Contrast, Pivot, Exposure, Black), Chroma (Temperature, Tint, Saturation), Detail (Texture, Sharpness), each group with reset and on/off; Color Controls button
- [x] Color Management > Sequence Clip: Input Gamut Compression, Input Tone Mapping with Exposure, Highlight Saturation and Knee; Apply to all clip instances


### 11. Premiere detail audit (2026-12-03)

Compared against Premiere 25.x/26 screenshots the user sent and Premiere's
documented menus. Adobe-only cloud services stay `[-]`.

**Timeline**

- [x] Timeline Display Settings (wrench) in Premiere's order: Source Clip Name and Label, Video Thumbnails, Video Keyframes, Video Names, Video Fade Handles | Audio Clip Header on Small Tracks, Audio Waveform, Audio Keyframes, Audio Names, Audio Fade Handles, Audio Type Badges, Audio Channel Labels | Clip Markers, Duplicate Frame Markers, Through Edits, FX Badges, Proxy Badges, Sequence Label Color | Composite Preview During Trim | Minimize/Expand All Tracks, Save/Manage Presets | Customize Video/Audio Header
- [x] Fade handles at a clip's top corners: drag inward to fade with the default transition
- [x] Stereo clips split into L and R lanes with channel labels on tall tracks
- [x] Essential Sound type badge (Dialogue, Music, SFX, Ambience) beside fx
- [x] Clip right-click menu in Premiere's order; video-only and audio-only rows shown per clip
- [x] Clip menu: Duplicate, Ignore Transcript, Auto-Tag Audio Types, Enhance Audio >, Remix >, Reveal in Finder…
- [x] Clip menu: Separate Crosstalk (two or more dialogue mics: each dips 18 dB where another is 6 dB louder and someone is speaking; breaths bridged, blips ignored; reads the channel each clip plays)
- [-] Clip menu: License…, Replace With After Effects Composition, Find Adobe Stock Audio (Adobe services)
- [-] Generative Extend (Adobe Firefly)
- [x] Track header R button, "Enable track for recording", beside the mic (arms the track; the mic starts the take)
- [x] Program Monitor edit overlay while dragging media onto it: Insert, Overwrite (with the source frame), Replace, Place On Top, Append Above, Append zones; the Source picture itself drags to it

**Voice-over**

- [x] Voice-Over Record Settings dialog (right-click the mic): Name, Source (input device), Input (channel), Countdown Sound Cues, Preroll N s, Postroll N s, a level meter with a -54..0 dB scale, Close
- [x] Preroll (playback starts N seconds early; recording starts at the playhead), postroll (playback runs on N seconds after stop) and the countdown cues

**Audio Track Mixer**

- [x] Automation mode pill: the mode's name with a coloured check badge (green Read, amber Latch/Touch, red Write); a strip-narrow Off/Read/Latch/Touch/Write menu
- [x] Safe During Write on the right-click of each fader, pan knob and effect parameter (insert effect parameters are written in Write, Latch and Touch too)
- [x] Switch to Touch after Write (Premiere's panel menu option)

**Text panel (text-based editing)**

- [x] Filler words: find "um", "uh" and the like in the transcript, highlight, and delete them from the sequence in one go (word times from whisper.cpp -ojf or Whisper --word_timestamps, with a prompt that keeps disfluencies; older transcripts get estimated word times)
- [x] Pauses: show pauses longer than a set length as […] and delete them in one go

**Effects panel**

- [x] Clicking an effect picks that one row, not its whole folder

**Media drags**

- [x] The drag label and the timeline ghost clip follow the pointer exactly; the label hides over the timeline
