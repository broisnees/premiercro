# TODO

Every Premiere Pro feature I want in A1Edit, as 31 **macro** features
(whole systems or panels) broken into numbered **minor** features. Checked
items already work, `[~]` items are partly there with what is left noted, and `[-]` items can't be done offline (the reason is noted). Sources: Premiere's own feature set, a fast-editing setup
video, and an r/premiere thread on the features editors can't live without.

## M1. Media import and the Project bin

- [x] 1. **Import anything FFmpeg reads**: video, audio, stills, MKV and WebM included.
- [x] 2. **Drag and drop import** from the desktop onto the window.
- [x] 3. **Bin search** by name.
- [x] 4. **Bins and nested bins** to organize media in folders.
- [x] 5. **List and icon views**, with hover-scrubbing through thumbnails in icon view.
- [x] 6. **Metadata columns**: frame rate, duration, codec, resolution, In/Out, sortable.
- [x] 7. **Label colors** on clips and bins, with "select all clips with this label".
- [x] 8. **Subclips** from a Source In/Out range.
- [x] 9. **Relink offline media** and **Replace Footage** keeping every edit.
- [x] 10. **Interpret Footage** in batch: conform frame rate (60 to 24), pixel aspect, alpha, field order. *Alpha: Straight (from file), Premultiplied, Ignore or Invert, saved with the project.*
- [x] 11. **Colorspace override** per clip (Rec.709, log, HDR).
- [x] 12. **Image sequences and layered PSDs** on import.
- [x] 13. **Media Browser** panel to browse disk without importing.
- [x] 14. **Remove unused media** and **Project Manager** (collect and consolidate files).

## M2. Projects, sharing and collaboration

- [x] 15. **New, open, save** `.a1edit` projects (JSON).
- [x] 16. **Atomic saves** and an **autosave** every 30 seconds.
- [x] 17. **Crash recovery** offered on the next launch.
- [x] 18. **Autosave folder and version count** as settings.
- [x] 19. **Productions**: several projects sharing media for long or serial work.
- [x] 20. **Team projects** with live saving and change merging.
- [x] 21. **Review notes** synced to timecode; clicking a note jumps the playhead (Frame.io style).
- [x] 22. **Shared asset library** for logos, color palettes, graphics and text styles.
- [x] 23. **Interchange**: EDL, AAF, OMF and FCP XML import and export. *EDL, FCP XML and AAF import into a new sequence (File > Import EDL, XML or AAF; or drop the file). AAF import reads the top-level composition cut by cut through master clips to file locators, centered dissolves, nested compositions, stereo pairs and comment markers. [-] OMF export: OMF is the Bento container with no open writer or reader to check files against (Pro Tools and Media Composer aren't available here), and every app that reads OMF also reads the AAF we export.*
- [x] 24. **Live link to a compositor**: send a clip out, see the comp update in the timeline (Dynamic Link style). *Clip > Edit in Compositor: the clip (with handles, at the sequence rate) goes out as source.mov in a link folder and the compositor command from Preferences runs on it (Natron, Blender, Fusion: anything with a command line); each time the comp writes render.mov the clip plays it in sync, live, re-armed when the project opens; Restore Unrendered unlinks.*

## M3. Performance and proxies

- [x] 25. **GPU decode** with NVDEC and VAAPI, falling back to software per file.
- [x] 26. **GPU compositing** of every layer in the monitors.
- [x] 27. **Prefetch** six frames ahead; scrubbing drops stale requests.
- [x] 28. **Audio mixed on its own thread** a quarter second ahead.
- [x] 29. **Playback resolution** setting.
- [x] 30. **YUV to RGB in a shader** for smooth 4K playback.
- [x] 31. **Create proxies on ingest** with presets.
- [x] 32. **Custom proxy presets** (codec, size). *Named presets (format, size, watermark) saved in Preferences > Media.*
- [x] 33. **One-click proxy toggle** in the monitor.
- [x] 34. **Proxy watermark** so nobody exports proxies by mistake. *Preferences > Media burns a PROXY plate into new proxies.*
- [x] 35. **Render previews** for In to Out, with the red/yellow/green render bar.
- [x] 36. **Smart rendering**: pass untouched ProRes/DNx frames straight through on export. *ProRes and DNxHR exports (MOV and MXF) copy every stretch that is one untouched clip of the same codec, profile, pixel format, size and rate, encode the rest, and join them; plain exports only (no output scaling, LUT, overlays, burn-in or loudness pass). The MXF Match Source preset still rewraps a single clip.*
- [x] 37. **Media cache** folder setting with auto-delete after N days.
- [x] 38. **Memory reserve** setting for other apps.
- [x] 39. **Dropped-frame indicator** in the monitor.
- [x] **Fast startup**: QML compiled ahead of time, panels and menus built on first show, Qt Multimedia loaded on a worker. First frame takes a third of the GUI thread time it did.
- [x] **Keyed list models** for track headers, mixer strips and Project panel rows: a mute or an edit updates the rows it touched instead of rebuilding every one.
- [x] **Hidden panels stay quiet**: closed menus, the Timecode panel, meters and mixers do no work on seek or playback until shown.
- [x] **Off the GUI thread**: media probed in parallel when a project opens; autosave and versioned saves write on a worker.

## M4. Sequences and multicam

- [x] 40. **Multiple sequences** per project: new, open, rename, duplicate, delete.
- [x] 41. **Sequence settings**: resolution and frame rate.
- [x] 42. **Nest selection** into a new sequence.
- [x] 43. **Sequence presets**, including 9x16 vertical and 1x1 square.
- [x] 44. **New sequence from clip** matching its settings.
- [x] 45. **Sequences in the Source monitor**, editing pieces of one sequence into another.
- [x] 46. **Multicam source sequence**, synced by audio, timecode or In point.
- [x] 47. **Multicam editing** with an angle viewer and live angle switching.
- [x] 48. **Audio drift correction** when syncing separately recorded audio. Synchronize > Correct Drift measures the drift near the start and the end and retimes the audio.
- [x] 49. **Default media scaling** preference: none, Set to Frame Size, Scale to Frame Size.

## M5. Source monitor

- [x] 50. **In and Out marks** on the loaded clip.
- [x] 51. **Insert and Overwrite** into the sequence at the playhead.
- [x] 52. **Track targeting** for where edits land.
- [x] 53. **Source patching** indicators on track headers.
- [x] 54. **Drag video only / audio only** buttons.
- [x] 55. **Waveform view** for audio clips.
- [x] 56. **Match Frame** (`F`) and **Reverse Match Frame** (`Shift+R`).
- [x] 57. **Recent clips** dropdown.

## M6. Program monitor

- [x] 58. **Playback with loop**.
- [x] 59. **Safe margins**.
- [x] 60. **Zoom levels**: fit, 25, 50, 100, 200 percent.
- [x] 61. **Direct manipulation** (`Ctrl+T`): drag, scale and rotate the selected clip with handles.
- [x] 62. **Transparency grid** to see alpha.
- [x] 63. **Guides and rulers**.
- [x] 64. **Comparison view**: side by side or split, for grading.
- [x] 65. **Trim mode view** with outgoing and incoming frames.
- [x] 66. **Export Frame** button, with "import into project".
- [x] 67. **Full-screen playback on a second monitor**.

## M7. Timeline

- [x] 68. **Multitrack video and audio** with linked clips.
- [x] 69. **Move clips across time and tracks**.
- [x] 70. **Overwrite drop, or insert with Ctrl**.
- [x] 71. **Snapping** (`S`).
- [x] 72. **Markers** (`M`) and jumping between them.
- [x] 73. **Sequence In/Out**.
- [x] 74. **Lift and Extract**.
- [x] 75. **Add and remove tracks**.
- [x] 76. **Lock, mute, solo and hide** tracks.
- [x] 77. **Link and unlink** clips (`Ctrl+L`).
- [x] 78. **Enable and disable a clip** without hiding the track (picture-in-picture toggling).
- [x] 79. **Close gaps** with ripple delete on a gap.
- [x] 80. **Marker types and a Markers panel** with names, notes, colors and durations.
- [x] 81. **Track height and rename**.
- [x] 82. **Sync lock** per track.
- [x] 83. **Group and ungroup** clips.
- [x] 84. **Copy, cut and paste** clips with their effects.
- [x] 85. **Waveforms shown while dragging** audio clips.
- [x] 86. **Volume and opacity rubber bands** drawn on clips.
- [x] 87. **Label colors** on timeline clips.
- [x] 88. **Selection follows playhead**, so one-key commands need no click.
- [x] 89. **Auto-scroll modes**: none, page, smooth.
- [x] 90. **Type a timecode** to move the playhead.
- [x] 91. **Undo selection changes**. Edit > Undo Selection (Ctrl+Alt+Z) and Redo Selection (Ctrl+Alt+Shift+Z) step through clip selections apart from edit undo; quick changes (a marquee) count as one.

## M8. Editing tools and trim commands

- [x] 92. **Selection** (`V`) and **Track Select Forward** (`A`).
- [x] 93. **Ripple Edit** (`B`) and **Rolling Edit** (`N`).
- [x] 94. **Razor** (`C`) and **Add Edit** at playhead (`Ctrl+K`).
- [x] 95. **Ripple trim previous/next edit to playhead** (`Q`/`W`).
- [x] 96. **Clear** and **Ripple Delete**.
- [x] 97. **Slip** (`Y`) and **Hand** (`H`).
- [x] 98. **Nudge** clips by frame.
- [x] 99. **Track Select Backward** (`Shift+A`).
- [x] 100. **Add Edit to All Tracks** (`Ctrl+Shift+K`).
- [x] 101. **Slide** tool (`U`).
- [x] 102. **Rate Stretch** tool (`R`).
- [x] 103. **Zoom** tool (`Z`).
- [x] 104. **Extend edit to playhead** (`E`).
- [x] 105. **Trim mode** (`Shift+T`) with dynamic J/K/L trimming. *J/L play from the edit point and K commits the edit where playback stopped, clamped to the media.*
- [x] 106. **Morph Cut** to hide jump cuts in talking heads.
- [x] 107. **Replace with clip** from the bin or Source monitor.

## M9. Playback and navigation

- [x] 108. **J/K/L shuttle** with 2x, 4x, 8x on repeat presses.
- [x] 109. **Frame step** and **previous/next edit point**.
- [x] 110. **Go to In/Out**.
- [x] 111. **Audio scrubbing** while dragging the playhead.

## M10. Speed and time

- [x] 112. **Clip speed and reverse**.
- [x] 113. **Speed/Duration dialog** with ripple and maintain audio pitch.
- [x] 114. **Time interpolation**: frame sampling, frame blending, optical flow.
- [x] 115. **Time remapping** speed ramps with keyframes.
- [x] 116. **Add Frame Hold** (`Ctrl+Shift+F`): freeze everything after the playhead.
- [x] 117. **Insert Frame Hold Segment**.
- [x] 118. **Frame hold options**: hold on In, Out or a chosen frame.

## M11. Effect Controls and keyframes

- [x] 119. **Motion**: position, scale, rotation, opacity, volume.
- [x] 120. **Scrubbable numbers**; a slider drag is one undo step.
- [x] 121. **Keyframes on any parameter**, with previous/next key navigation.
- [x] 122. **Linear, hold and ease** interpolation.
- [x] 123. **Effect enable, reorder and reset**.
- [x] 124. **Anchor point and uniform scale**.
- [x] 125. **Blend modes** (screen, multiply, overlay and the rest).
- [x] 126. **Separate Ease In and Ease Out**, bindable to keys (`.` and `,`). Ease In, Ease Out, Linear, Hold, Bezier, Auto and Continuous Bezier are commands (Keyframes category) acting on the selected keys, ready to bind in Keyboard Shortcuts; unbound by default since `,` and `.` are Insert and Overwrite.
- [x] 127. **Bezier handles and a speed graph**.
- [x] 128. **Keyframes shown on timeline clips**.
- [x] 129. **Multi-select, copy and paste keyframes**.
- [x] 130. **Masks**: ellipse, polygon, pen; feather, expansion, invert.
- [x] 131. **Mask tracking** forward and backward.
- [x] 132. **Master clip effects** that apply to every use of a clip.

## M12. Effect presets and attributes

- [x] 133. **Paste Attributes** (`Ctrl+Alt+V`), all attributes at once. The checkbox dialog is item 315.
- [x] 134. **Remove Attributes** selectively.
- [x] 135. **Save an effect stack as a preset**.
- [x] 136. **Import and export preset packs**. *Export Effect Presets (all, or one from its right-click menu) as an .a1presets pack; Import Presets reads packs and .prfpst.*
- [x] 137. **Anchor preset keyframes to In or Out** (transform up at the start, down at the end).
- [x] 138. **Adjustment layers**.

## M13. Video effects

- [x] 139. **Effects panel** with search and categories.
- [x] 140. **Crop**.
- [x] 141. **Gaussian Blur**.
- [x] 142. **Black & White, Tint, Invert**.
- [x] 143. **Transform effect** with shutter-angle motion blur.
- [x] 144. **Basic 3D** (swivel, tilt, distance).
- [x] 145. **Directional Blur, Camera Blur, Sharpen**.
- [x] 146. **Ultra Key** chroma key.
- [x] 147. **Track Matte and Luma Key**.
- [x] 148. **Warp Stabilizer**.
- [x] 149. **Lens Distortion, Mirror, Corner Pin**.
- [x] 150. **Drop Shadow, Glow, Noise and Grain**. Grain (Video Effects > Noise & Grain): soft film grain with Intensity, Size, Color, Midtone Weighting, Animate and Seed, on the CPU and GPU renderers alike; stylize passes now work on color mattes too.
- [x] 151. **Generators**: color matte, gradient, black video, bars and tone, counting leader.
- [x] 152. **OpenFX plugin hosting**. *.ofx.bundle plug-ins from OFX_PLUGIN_PATH, the system OFX folder and ~/OFX/Plugins become effects under Video Effects > OpenFX (filter and general contexts, 8-bit or float), their double, int, 2D/3D, boolean, choice and color parameters keyframable in Effect Controls; rendered on the CPU over the clip's picture before the built-in effects. No overlays (on-screen controls), custom or parametric parameters, or GPU render suites.*

## M14. Transitions

- [x] 153. **Cross Dissolve, Dip to Black/White, Wipe**.
- [x] 154. **Fade from or to black** on a free edge.
- [x] 155. **Audio crossfade**.
- [x] 156. **More transitions**: push, slide, iris, zoom, clock wipe, page peel.
- [x] 157. **Edit transition duration and alignment** (center, start, end at cut).
- [x] 158. **Default transition and duration** settings (2-frame audio fades).
- [x] 159. **Apply default transitions to selection**.

## M15. Audio

- [x] 160. **Clip volume and master volume**.
- [x] 161. **Live audio meters**.
- [x] 162. **Audio Track Mixer**: pan, sends, inserts, automation.
- [x] 163. **Audio Clip Mixer**.
- [x] 164. **Submix tracks**.
- [x] 165. **Audio Gain** (`G`) and normalize peaks.
- [x] 166. **Channel mapping**: mono, stereo, 5.1 on the same track.
- [x] 167. **Waveforms on clips**.
- [x] 168. **Parametric and Graphic EQ**.
- [x] 169. **Multiband compressor, dynamics and limiter** with presets.
- [x] 170. **Studio reverb, delay and distortion**.
- [x] 171. **DeNoise, DeReverb, DeHum, DeEsser**.
- [x] 172. **Enhance Speech** and a one-slider dialogue **Clarity** compressor.
- [x] 173. **Essential Sound** tagging (dialogue, music, SFX) with **Auto-Match** loudness.
- [x] 174. **Auto ducking** of music under dialogue.
- [x] 175. **Remix**: retime a music clip to a target length.
- [x] 176. **Stretch time and pitch** on a voiceover clip.
- [x] 177. **Voiceover recording** into a track.
- [x] 178. **Copy and paste audio effects** between clips and tracks.

## M16. Color

- [x] 179. **Lumetri Color** effect.
- [x] 180. **Full Lumetri panel**: basic, creative, curves, color wheels, HSL secondary, vignette.
- [x] 181. **LUTs**: apply input and look LUTs, export a `.cube`.
- [x] 182. **Color Match** between shots.
- [x] 183. **Scopes**: waveform, vectorscope, histogram, parade.
- [~] 184. **Color management**: log auto-detect, HDR timelines, tone mapping. *Left: true HDR timelines (compositing stays Rec. 709).*

## M17. Titles and graphics

- [x] 185. **Titles** on the timeline with text and stroke.
- [x] 186. **Type tool** (`T`) to type straight on the Program monitor.
- [x] 187. **Typography**: font, size, tracking, kerning, leading, faux italic and slant.
- [x] 188. **Multiple strokes, depth stroke, shadows, background box**.
- [x] 189. **Shapes** (rectangle, ellipse, pen).
- [x] 190. **Responsive design**: pin layers to the frame or each other.
- [x] 191. **Essential Graphics panel**.
- [x] 192. **Motion graphics templates** with editable fields. *Our own templates with editable fields are in. [-] Adobe .mogrt: one made in After Effects carries an After Effects project that only After Effects' renderer can play, and one made in Premiere carries Adobe's undocumented graphics format; neither can be rendered without Adobe's software.*
- [x] 193. **Text styles** that live in the bin, and **Replace Fonts** across the project.
- [x] 194. **Rolling and crawling credits**.

## M18. Captions and transcription

- [x] 195. **Speech to text** transcription of clips and sequences.
- [x] 196. **Transcript search** to find sound bites across hours of footage. *The Text panel searches This Sequence or All Media; a hit opens its clip in the Source monitor at the line.*
- [x] 197. **Text-based editing**: cut the sequence by editing the transcript. *Click, drag or Shift+click words in the transcript, then Delete ripple-cuts them (one undo step).*
- [x] 198. **Caption track and styles**, with an opaque or translucent background.
- [x] 199. **Import and export SRT, VTT, SCC**.
- [x] 200. **Align a pasted script** to the audio for exact captions. *Captions > Align Script: the pasted script's wording, timed by an edit-distance alignment to the transcript.*
- [x] 201. **Convert captions to graphics** so they can animate and fade.
- [-] 202. **Burn-in captions on export** and translate them. *Burn-in done. Translation needs a translation model or online service; none ships offline, so it is left out.*

## M19. Workspaces and UI

- [x] 203. **Editing workspace** laid out like Premiere's.
- [x] 204. **Shortcut overlay** (`?`).
- [x] 205. **Undo history panel**.
- [x] 206. **Dockable panels** across several monitors.
- [x] 207. **Save, switch and export workspaces**. Workspaces > Export Workspace… writes the layout and panel sizes to a `.a1workspace` file; Import Workspace… adds one as a custom workspace.
- [x] 208. **Jump to a panel by shortcut** even when closed (Project, Effect Controls, Effects).
- [x] 209. **Maximize the panel under the cursor** (`` ` ``).
- [x] 210. **Keyboard shortcut editor** (`Ctrl+Alt+K`): keyboard map, search, drag a command onto a key, conflicts, presets, right-click any command to bind it. Right-click any command in a menu to open Keyboard Shortcuts on it.
- [x] 211. **Preferences dialog**: appearance brightness, highlight color, timeline and playback settings.

## M20. Export

- [x] 212. **H.264 and H.265** on NVENC, x264 or x265.
- [x] 213. **ProRes 422 HQ**.
- [x] 214. **Whole sequence or In to Out**.
- [x] 215. **Headless CLI export** with `--json`.
- [x] 216. **Bitrate controls**: CBR, VBR one and two pass.
- [x] 217. **More formats**: ProRes 4444, DNxHR, AV1 and VP9 in WebM, GIF, image sequences.
- [x] 218. **Audio-only export**: WAV, MP3, AAC.
- [x] 219. **Loudness normalization on export** (LUFS targets for broadcast).
- [x] 220. **Export overlays**: LUT, timecode, watermark.
- [x] 221. **Save and share export presets**.
- [x] 222. **Render queue** for batch exports.
- [x] 223. **Export Frame** shortcut (`Ctrl+Shift+E`).

## M21. AI-assisted features

- [x] 224. **Scene Edit Detection**: cut an already-edited file at its cuts.
- [x] 225. **Auto Reframe** for 9x16 and 1x1 versions.
- [-] 226. **Generative Extend** of a clip's head or tail. *Not possible offline: it needs a generative video model, which A1Edit doesn't ship.*
- [x] 227. **Object masking and tracking**.
- [x] 228. **Auto color** and shot matching.

## M22. Timeline panel chrome (match Premiere's look)

- [x] 229. **Sequence tab** above the timeline.
- [x] 230. **Timeline Display Settings** menu: thumbnails, waveforms, clip names, track heights.
- [x] 231. **Tab close button and panel menu** (≡) on each sequence tab.
- [x] 232. **Several sequence tabs at once**: drag to reorder, middle-click to close. Sequence tabs drag sideways to reorder (a line marks where) and close on a middle-click.
- [x] 233. **Timecode in Premiere's blue**, not white.
- [x] 234. **Scrub the timecode**: drag on it left or right to move the playhead.
- [x] 235. **Type into the timecode**: `500` means 00:00:05:00, `+30` moves 30 frames ahead, `-1.` one second back.
- [x] 236. **Toolbar order like Premiere**: nest toggle, Snap, Linked Selection, Add Marker, Display Settings, Caption options.
- [x] 237. **"Insert or overwrite sequences as nests or individual clips"** toggle.
- [x] 238. **Zoom on the bottom scrollbar**: round end handles to drag-zoom, middle to scroll, replacing the top slider.
- [x] 239. **Vertical scrollbars with zoom handles**, one for the video half and one for the audio half.
- [x] 240. **Draggable divider between video and audio tracks**, so each half scrolls on its own.
- [x] 241. **Mouse wheel**: scroll time, Alt+wheel zooms at the cursor, Shift+wheel scrolls tracks.
- [x] 242. **Zoom keeps the playhead on screen** with `=` and `-`.
- [x] 243. **Zoom down to single frames**, with a tick per frame.
- [x] 244. **Gaps are selectable**: click empty space between clips to highlight it, `Delete` closes it.
- [x] 245. **Resizable track header column**.
- [x] 246. **Blue focus outline** on whichever panel has keyboard focus.
- [x] 247. **Premiere's grays** for lanes, headers, ruler and scrollbar, and its type sizes.
- [x] 248. **Thumbnail modes**: head only, head and tail, continuous.
- [x] 249. **Show through edits**: mark Add Edits that changed nothing, with Join Through Edits.
- [x] 250. **Show duplicate frame markers** for clips used twice in a sequence.
- [x] 251. **Show video / audio keyframes** toggles in Display Settings.
- [x] 252. **Customize Video Header / Audio Header** button editors.
- [x] 253. **Hide the "1920 × 1080 · 30 fps" readout** into Sequence Settings, as Premiere does.

## M23. Ruler and playhead

- [x] 254. **Ruler with timecode labels** and click-to-scrub.
- [x] 255. **Blue shield-shaped playhead head** with a blue line, instead of the white square.
- [x] 256. **Playhead line through every track**, down past the audio scrollbar.
- [x] 257. **Adaptive tick spacing** at every zoom level.
- [x] 258. **In/Out range bar** with draggable ends and a draggable middle to move the whole range. The ruler's In/Out bar: drag an end to move In or Out, the middle to move the range, in one undo step.
- [x] 259. **In/Out shading** across all tracks.
- [x] 260. **Markers with color and duration bars**; drag to move, double-click to edit.
- [x] 261. **Marker hover tooltip** with name and comment.
- [x] 262. **Render bar** under the ruler: red, yellow, green.
- [x] 263. **Snap indicator**: vertical line with arrowheads where a clip snaps. A white line with arrowheads runs down the lanes where a dragged clip, edge or drop snaps.
- [x] 264. **Shift while scrubbing** snaps the playhead to edits and markers.
- [x] 265. **Time display formats**: timecode, frames, feet+frames, audio samples.
- [x] 266. **Drop-frame timecode** for 29.97 and 59.94.
- [x] 267. **Darker area after the sequence end**. The lanes past the sequence's end are shaded darker.

## M24. Track headers

- [x] 268. **Lock, eye, mute and solo** buttons.
- [x] 269. **Add video / audio track** buttons.
- [x] 270. **Separate source patch column** (left V1/A1) and track target column, like Premiere.
- [x] 271. **Drag source patches** to remap which source track feeds which sequence track.
- [x] 272. **Targeted tracks in Premiere's blue**.
- [x] 273. **Sync lock** button on every track.
- [x] 274. **Locked tracks drawn with diagonal stripes**.
- [x] 275. **Voice-over record button** (microphone) on each audio header.
- [x] 276. **Expanded audio header**: volume knob, pan, keyframe add and previous/next buttons.
- [x] 277. **Expanded video header**: opacity keyframe add and previous/next buttons.
- [x] 278. **Drag a header border** to resize one track; double-click to expand or collapse.
- [x] 279. **Shift+= / Shift+-** for track heights, Ctrl variants for all tracks.
- [x] 280. **Track meter** inside each audio header.
- [x] 281. **Track type badge**: mono, stereo, 5.1, adaptive.
- [x] 282. **Mix (master) track** at the bottom with its own volume and keyframes.
- [x] 283. **Add Tracks dialog**: how many, where, which audio type.
- [x] 284. **Delete Tracks dialog** and **Delete Empty Tracks**.
- [x] 285. **Shift-click a header toggle** to flip it on every track.
- [x] 286. **Thicker divider between V1 and A1**.
- [x] 287. **Drop above the top track** to make a new track.

## M25. Clips on the timeline

- [x] 288. **Head thumbnail** on video clips.
- [x] 289. **Waveform** on audio clips.
- [x] 290. **fx badge**, yellow when keyframed.
- [x] 291. **Label color menu** on clips.
- [x] 292. **Premiere's default label colors**: video Iris, audio Caribbean, stills Lavender, nests Forest, adjustment layers Lavender, titles Mango. Titles and graphics default to Mango, adjustment layers to Lavender.
- [x] 293. **Premiere's 16 label swatches** with names (Violet, Iris, Caribbean, Lavender, Cerulean, Forest, Rose, Mango and the rest).
- [x] 294. **Still images get their own label color** (today the JPEG and the MP4 share purple).
- [x] 295. **Still image thumbnails**: show the picture, not an empty dark box.
- [x] 296. **Rectified waveform** filling the clip height, per channel on tall tracks (today it is a thin line).
- [x] 297. **fx badge colors**: grey none, yellow Motion/Opacity changed, purple effect added, both. Grey untouched, yellow when Motion/Opacity/Volume or another fixed effect changed, purple with an added effect, green for both; a red underline when the master clip has effects.
- [x] 298. **Selected clip**: brighter body and white outline.
- [x] 299. **Linked clip names underlined**. Linked clips have their names underlined.
- [x] 300. **Out-of-sync badge** with the frame offset in red, and Move/Slip into Sync. Right-click an out-of-sync clip: Move into Sync or Slip into Sync (the partner stays put).
- [x] 301. **Media-end triangles** in clip corners when the clip reaches the media's first or last frame. A corner triangle shows where a clip reaches its media's first or last frame.
- [x] 302. **Speed in the clip name**: `[200%]`, `[-100%]` for reverse.
- [x] 303. **Offline media** drawn red with "Media Offline". Clips whose media is missing or made offline are drawn red with "Media Offline", without thumbnails or waveforms.
- [x] 304. **Transitions drawn as a shaded block** with the name, trimmable from either edge.
- [x] 305. **Clip markers** drawn on the clip.
- [x] 306. **Keyframe dots on rubber bands**: drag to change, Ctrl-click to add.
- [x] 307. **Disabled clips dimmed**.
- [x] 308. **Trim cursors like Premiere**: red bracket trim, yellow ripple, roll, slip (brackets around a two-way arrow) and slide (a clip block between neighbour edges), drawn at the screen's pixel ratio.
- [x] 309. **Trim tooltip** with the delta (+00:00:00:12) and new duration.
- [x] 310. **Move tooltip** with the time offset while dragging.
- [x] 311. **Insert arrows** on the ghost while Ctrl-dragging.
- [x] 312. **Short clips** hide names and thumbnails cleanly instead of clipping text.

## M26. Copy, paste and duplicate with effects

- [x] 313. **Copy and cut** keep effects and keyframes.
- [x] 314. **Paste and Paste Insert** at the playhead.
- [x] 315. **Paste Attributes dialog**: checkboxes for Motion, Opacity, Time Remapping, Volume, Channel Volume, Panner and each effect. Paste Attributes (Ctrl+Alt+V) opens a dialog listing Motion, Opacity, Time Remapping, Volume, Channel Volume, Panner and each copied effect, with checkboxes.
- [x] 316. **Scale Attribute Times** option to stretch keyframes to the target clip's length. Scale Attribute Times in the dialog stretches keys to each target's length; off, they keep their distance from the clip's start.
- [x] 317. **Paste to the lowest targeted track**, as Premiere does by default, or to the same track. Paste goes to the lowest targeted track of each kind, keeping the copied clips' spacing across tracks; Preferences > Timeline turns it off to paste on the clips' own tracks.
- [x] 318. **Paste Insert** shortcut (`Ctrl+Shift+V`).
- [x] 319. **Alt-drag to duplicate** a clip with its effects.
- [x] 320. **Alt-drag one half of a linked clip** without the other.
- [x] 321. **Ctrl+Alt-drag to swap** two clips (rearrange edit). Ctrl+Alt held as a clip drag starts is Premiere's rearrange: extract (the gap closes) and insert where it's dropped; dropped past a neighbor, the two swap.
- [x] 322. **Copy between sequences** keeping track layout and offsets.
- [x] 323. **Copy one effect** in Effect Controls and paste onto many clips. With an effect picked in Effect Controls, Copy copies just it; Paste puts it on every selected clip of the same kind, keys kept in place.
- [x] 324. **Copy and paste keyframes** between clips at the playhead.
- [x] 325. **Copy a transition** and paste it onto other edits.
- [x] 326. **Drag an effect from Effect Controls** onto another clip. An effect's heading in Effect Controls drags onto any timeline clip, which gets a copy with its keys.
- [x] 327. **Copy and paste markers**.
- [x] 328. **Paste keeps link groups** between video and audio.

## M27. Timeline selection and mouse behavior

- [x] 329. **Clip context menu**: cut, copy, paste attributes, enable, link, nest, label, speed, reveal, rename.
- [x] 330. **Right-click a gap** for Ripple Delete and Paste.
- [x] 331. **Deselect all** (`Ctrl+Shift+A`).
- [x] 332. **Marquee selection** by dragging in empty space.
- [x] 333. **Alt-click** selects one half of a linked clip.
- [x] 334. **Linked Selection toggle** decides whether linked clips select together.
- [x] 335. **Select edit points**: click an edit for a red bracket, Ctrl-click for yellow ripple, several at once.
- [x] 336. **Double-click a clip** to open it in the Source monitor.
- [x] 337. **Shift-drag** moves a clip between tracks without changing time. Shift locks a clip drag to one axis: mostly up or down keeps the time and moves between tracks; mostly sideways pins the track.
- [x] 338. **Fuller context menu**: Group, Synchronize, Merge Clips, Make Subsequence, Multi-Camera, Frame Hold, Time Interpolation, Scale/Set to Frame Size, Link Media, Make Offline, Properties.
- [x] 339. **Drop ghost from the bin** at the clip's real length.
- [x] 340. **Drop onto the Program monitor**: Insert, Overwrite, Overlay, Replace, Place on Top, Append at End.

## M28. Audio editing in depth

- [x] 341. **Audio Track Mixer panel** with a fader, pan knob, meter, mute/solo/record and name per track.
- [x] 342. **Effects inserts (5 slots)** and **sends** per track in the mixer.
- [x] 343. **Automation modes**: Off, Read, Latch, Touch, Write.
- [x] 344. **Audio Clip Mixer** that writes clip volume keyframes while playing.
- [x] 345. **Voice-over recording**: pick input, countdown, pre-roll, record onto the targeted track at the playhead.
- [x] 346. **Punch-in recording** between In and Out.
- [x] 347. **Audio Hardware preferences**: input/output device, sample rate, buffer size, latency.
- [x] 348. **Audio Track Meters** with peak hold, clip indicators and dB scale choice.
- [x] 349. **Clip channel editing**: Modify > Audio Channels to split stereo into two mono clips.
- [x] 350. **Fill Left / Fill Right**, **Swap Channels**, **Channel Volume**.
- [x] 351. **Panner** effect on every clip with keyframes.
- [x] 352. **Volume keyframes with the Pen tool** and Ctrl-click on the rubber band.
- [x] 353. **Pull a whole clip's level** by dragging the rubber band up or down.
- [x] 354. **Audio Gain dialog**: set gain, adjust gain, normalize max peak, normalize all peaks.
- [x] 355. **Audio-only Source edits** and audio-only drag from the Source monitor.
- [x] 356. **Expanded waveform editing**: zoom into samples, edit audio at sub-frame precision. *The Sample View: zoom past the timeline's closest zoom into a clip's samples; select at zero crossings, silence/fade/repair the selection, draw samples, Shift-scrub.*
- [x] 357. **Audio time units** in the ruler for sample-accurate edits. *Edits inside a clip are sample-accurate in the Sample View, and so are audio clip edges: drag the head or tail handle in the Sample View (snapped to a zero crossing when that's on) and the clip trims to that sample, its sound starting or stopping on it (kept in source time, so moves keep it).*
- [x] 358. **Render and Replace** an audio clip with its effects baked in.
- [x] 359. **Edit in an external audio editor** and see the change come back.
- [x] 360. **Extract audio** from video clips to new WAV files.
- [x] 361. **Essential Sound panel**: tag clip type, then Loudness, Repair, Clarity, Creative and Volume per type.
- [x] 362. **Audio presets** (podcast voice, phone call, radio, underwater, large room). Essential Sound has Podcast Voice, From Radio, From Telephone, Underwater (dialogue, SFX, ambience) and Large Room presets.
- [x] 363. **Audio Effects category** in the Effects panel: Amplitude, Delay, Filter and EQ, Modulation, Noise Reduction, Reverb, Special, Stereo Imagery, Time and Pitch.
- [x] 364. **Single effects**: Amplify, Channel Mixer, Hard Limiter, Tube-modeled Compressor, Analog Delay, Notch Filter, High/Low Pass, Bass, Treble, Chorus/Flanger, Phaser, Vocal Enhancer, Pitch Shifter, Stereo Expander.
- [x] 365. **Audio effect editor windows** with curves and presets, not only sliders.
- [x] 366. **Track effects** applied in the mixer that affect every clip on the track.
- [x] 367. **Loudness meter** (Loudness Radar) with LUFS and true peak.
- [x] 368. **Audio crossfade types**: Constant Power, Constant Gain, Exponential Fade.
- [x] 369. **Synchronize clips by waveform** (camera audio to recorder audio).
- [x] 370. **Merge Clips** of separate video and audio into one clip.

## M29. Still images

- [x] 371. **Import stills** with a default 5-second duration.
- [x] 372. **Still image default duration** preference in seconds or frames.
- [x] 373. **Scale stills to frame size** on import (preference).
- [x] 374. **Keep full resolution** of large stills when zooming in, instead of the downscaled frame. Zoomed in past fit, the Program Monitor renders above the sequence's resolution (up to 4x, 8192 px), so a large still or a title keeps its detail; at fit nothing costs more.
- [x] 375. **Layered PSD import** as a sequence, merged image or chosen layers.
- [x] 376. **Transparent PNG / PSD** with correct alpha over lower tracks.
- [x] 377. **Image sequence import** from numbered files at a chosen frame rate.
- [x] 378. **Ken Burns pan and zoom** presets for photos. Clip > Ken Burns: Zoom In, Zoom Out, Pan Left/Right/Up/Down key Motion from the clip's first frame to its last, sized to the sequence so no edge shows.
- [x] 379. **Rotate and flip** stills without opening Effect Controls. Clip > Rotate and Flip: Rotate 90° Clockwise/Counterclockwise (Motion's rotation, keys and all) and Flip Horizontal/Vertical (adds or removes the Flip effect), bindable.
- [x] 380. **Edit Original** opens the image in an external image editor and reloads it.
- [x] 381. **Export Frame** as JPEG, PNG, TIFF, BMP, DPX.
- [x] 382. **Freeze frame to a still** in the bin.
- [x] 383. **Photo slideshow**: Automate to Sequence with default transitions between stills.
- [x] 384. **EXIF orientation** respected on import. Stills read their EXIF orientation (ffmpeg doesn't), so portrait photos import upright at their turned size.
- [x] 385. **Image-control effects on stills**: Brightness & Contrast, Color Balance, Levels, Curves, Unsharp Mask.

## M30. Effect Controls, Project and monitor UI

- [x] 386. **Effect reorder** by drag.
- [x] 387. **Color swatches** on color parameters.
- [x] 388. **Mini scrubber** under the monitors.
- [x] 389. **Effect Controls mini-timeline** beside the parameters, with the clip range, playhead and keyframes.
- [x] 390. **Blue stopwatch** when a parameter is animated, and previous / add / next keyframe buttons per row.
- [x] 391. **Eyedropper** on color parameters.
- [x] 392. **Fine and coarse drags**: Ctrl for fine, Shift for coarse on scrubbable numbers.
- [x] 393. **Source / Sequence clip dropdown** at the top of Effect Controls.
- [x] 394. **New Item menu** in the Project panel: Sequence, Adjustment Layer, Bars and Tone, Black Video, Color Matte, Counting Leader, Transparent Video.
- [x] 395. **Thumbnail size slider** and **poster frame** setting in icon view.
- [x] 396. **Usage column**: how many times a clip is used in sequences.
- [x] 397. **Double-click a sequence in the bin** to open it in the timeline.
- [x] 398. **Monitor button editor** (+) to add or remove transport buttons.
- [x] 399. **Monitor settings menu**: paused resolution, high quality playback, display mode (composite, alpha, waveform), overlays.
- [x] 400. **Monitor zoom with scrollbars**. A zoomed-in monitor shows scrollbars along its bottom and right; drag a thumb or click the bar to pan.

## M31. Menus, panels and dialogs

- [x] 401. **Shortcut shown beside every menu item**.
- [x] 402. **Full menu bar** in Premiere's order: File, Edit, Clip, Sequence, Markers, Graphics and Titles, View, Window, Help.
- [x] 403. **Panel menu** (≡) on every panel: close, undock, close others in group, panel group settings.
- [x] 404. **Dialogs in Premiere's layout**: Sequence Settings, Speed/Duration, Add Tracks, Clip Properties.
- [x] 405. **Status bar** with progress for proxies, renders and exports running in the background.
- [x] 406. **Undo menu names the action**: "Undo Paste Attributes".

## M32. Performance and polish follow-ups

- [x] 407. **Stable marker ids**: moving a marker rebuilds its row in the Markers panel and loses its selection, because markers are keyed by frame. Give markers an id in C++ and key the lists on it.
- [x] 408. **Review-note flags** (`ReviewNoteMarks.qml`) still use a JS array model; move them to `KeyedListModel` like the marker lists.
- [x] 409. **Clip nudge creates 56 objects** somewhere on the timeline. Traced with qmlprofiler: what was left was the History panel, whose string-list model rebuilt every visible row on each new undo step; it's keyed by position now. A nudge creates no objects.
- [x] 410. **Selection cost**: one click still costs about 13 ms, half of it in Essential Graphics. Essential Graphics and the Info panel read only the clip's kind (`timeline.clipKind`) or shared parts, and wait while hidden; selecting now takes 1 ms (2 ms worst).
- [x] 411. **Zoom tree walks**: clips toggling visibility while zooming still make Qt walk the item tree. Measured on 300 clips: the toggling costs about 0.4 ms a step; the cost was the fade handles' visibility binding (prefs and track reads, twice per clip per step), now worked out once per clip. A zoom step went from 13 ms to 5 ms.
- [x] 412. **Waveforms drawn during sync**: `WaveformItem` still draws on the render thread while the GUI waits. It works out its columns in `updatePolish()` on the GUI thread; the sync copies them into scene graph geometry (GPU) or shows the picture painted in polish (software renderer).
- [x] 413. **Scopes stall seen once**: one real-GPU run built only 128 scope plots in playback and none during a drag. Not reproduced (no display here; an unfocused window's frame callbacks are the compositor's to throttle). Found and fixed a real gap on the way: a frame drawn inside the scopes' 100 ms readback interval was skipped, so the last frame of a drag never reached the scopes; a skipped readback now asks for one more draw when the interval is up (checked on OpenGL: the scopes end on the final picture).
- [x] 414. **YCbCr Parade labels**: the monitor's YCbCr Parade labels its columns R G B when the panel's parade type is RGB. The monitor's parade now carries the panel's options, so YCbCr Parade labels its columns Y Cb Cr.
- [x] 415. **Default track height**: 44 px is taller than Premiere's. Decide on a smaller default and check the scripts that click by row. Default is 36 px, about Premiere's; double-click reset and the header use it. The six UI scripts that click by pixel set 44 px rows first.
- [x] 416. **Eyedropper keyframes**: a color picked with the eyedropper can't be keyframed yet. Colors key through their stopwatch (Effect Controls) with prev/add/next key buttons; a keyed color is three hidden params (`key@r/g/b`), so undo, save, presets and paste carry it, and the compositor draws each frame's color.
- [x] 417. **PSD blend modes**: layered PSD import only does Normal. `psd::merge` blends every Photoshop mode (Multiply, Screen, Overlay, Soft/Hard/Vivid/Linear/Pin Light, Hard Mix, Difference, Exclusion, Subtract, Divide, Hue, Saturation, Color, Luminosity, Dissolve, Darker/Lighter Color...) with the W3C formulas, at 8 and 16 bits.

### Drag start latency

Measured with `perf.dragStart()` (A1EDIT_PERF) and the drag-start benchmark on the real display.
In the Edit workspace the first frame of a drag lands 5-20 ms after the move that caused it.
The pause shows in the Color workspace, where Effect Controls and Lumetri drags run the script GC 2-3 times per one-second drag (60-130 ms cycles).

- [x] 418. **No GC pause at drag start**: `Timeline::clipParts` + `Ui.shareClip` send only changed params (50 Lumetri edits: 16.9 MB to 3.4 MB of script heap). Then (qmlprofiler memory events, 50 Lumetri edits in the Color workspace): the Properties panel's refresh compared the whole clip, fetched twice, as JSON on every edit (43 MB); it now asks `timeline.propertiesKey()` and fetches only on a change. 46.3 MB to 2.7 MB allocated, and 200 edits run 10 GC cycles instead of 73. Lumetri reads the one param it shows instead of a 72-entry map, Effect Controls rebuilds only the edited effect's rows without throwaway arrays, the Monitor transform overlay gets null from `clipBoundsIfChanged()` when the clip didn't move, and a script GC runs half a second after a drag when nothing plays (`GestureWatch::setAfterDrag`).
- [x] 419. **Scrub audio stream on the GUI thread**: each trim or playhead drag start created a PipeWire context and stream (`QAudioSink::start`), and the stop 500 ms after a scrub ran `malloc_trim` (about 19 ms). The sink is suspended after a scrub and resumed by the next one (or by Play), and let go after 30 s without a scrub. Not run against a real audio device here (no PipeWire on this machine).
