# TODO

Every Premiere Pro feature I want in Premiercro, as 31 **macro** features
(whole systems or panels) broken into numbered **minor** features. Checked
items already work. Sources: Premiere's own feature set, a fast-editing setup
video, and an r/premiere thread on the features editors can't live without.

## M1. Media import and the Project bin

- [x] 1. **Import anything FFmpeg reads**: video, audio, stills, MKV and WebM included.
- [x] 2. **Drag and drop import** from the desktop onto the window.
- [x] 3. **Bin search** by name.
- [ ] 4. **Bins and nested bins** to organize media in folders.
- [ ] 5. **List and icon views**, with hover-scrubbing through thumbnails in icon view.
- [ ] 6. **Metadata columns**: frame rate, duration, codec, resolution, In/Out, sortable.
- [ ] 7. **Label colors** on clips and bins, with "select all clips with this label".
- [ ] 8. **Subclips** from a Source In/Out range.
- [ ] 9. **Relink offline media** and **Replace Footage** keeping every edit.
- [ ] 10. **Interpret Footage** in batch: conform frame rate (60 to 24), pixel aspect, alpha, field order.
- [ ] 11. **Colorspace override** per clip (Rec.709, log, HDR).
- [ ] 12. **Image sequences and layered PSDs** on import.
- [ ] 13. **Media Browser** panel to browse disk without importing.
- [ ] 14. **Remove unused media** and **Project Manager** (collect and consolidate files).

## M2. Projects, sharing and collaboration

- [x] 15. **New, open, save** `.pcro` projects (JSON).
- [x] 16. **Atomic saves** and an **autosave** every 30 seconds.
- [x] 17. **Crash recovery** offered on the next launch.
- [ ] 18. **Autosave folder and version count** as settings.
- [ ] 19. **Productions**: several projects sharing media for long or serial work.
- [ ] 20. **Team projects** with live saving and change merging.
- [ ] 21. **Review notes** synced to timecode; clicking a note jumps the playhead (Frame.io style).
- [ ] 22. **Shared asset library** for logos, color palettes, graphics and text styles.
- [ ] 23. **Interchange**: EDL, AAF, OMF and FCP XML import and export.
- [ ] 24. **Live link to a compositor**: send a clip out, see the comp update in the timeline (Dynamic Link style).

## M3. Performance and proxies

- [x] 25. **GPU decode** with NVDEC and VAAPI, falling back to software per file.
- [x] 26. **GPU compositing** of every layer in the monitors.
- [x] 27. **Prefetch** six frames ahead; scrubbing drops stale requests.
- [x] 28. **Audio mixed on its own thread** a quarter second ahead.
- [x] 29. **Playback resolution** setting.
- [ ] 30. **YUV to RGB in a shader** for smooth 4K playback.
- [ ] 31. **Create proxies on ingest** with presets.
- [ ] 32. **Custom proxy presets** (codec, size).
- [ ] 33. **One-click proxy toggle** in the monitor.
- [ ] 34. **Proxy watermark** so nobody exports proxies by mistake.
- [ ] 35. **Render previews** for In to Out, with the red/yellow/green render bar.
- [ ] 36. **Smart rendering**: pass untouched ProRes/DNx frames straight through on export.
- [ ] 37. **Media cache** folder setting with auto-delete after N days.
- [ ] 38. **Memory reserve** setting for other apps.
- [ ] 39. **Dropped-frame indicator** in the monitor.

## M4. Sequences and multicam

- [x] 40. **Multiple sequences** per project: new, open, rename, duplicate, delete.
- [x] 41. **Sequence settings**: resolution and frame rate.
- [x] 42. **Nest selection** into a new sequence.
- [ ] 43. **Sequence presets**, including 9x16 vertical and 1x1 square.
- [ ] 44. **New sequence from clip** matching its settings.
- [ ] 45. **Sequences in the Source monitor**, editing pieces of one sequence into another.
- [ ] 46. **Multicam source sequence**, synced by audio, timecode or In point.
- [ ] 47. **Multicam editing** with an angle viewer and live angle switching.
- [ ] 48. **Audio drift correction** when syncing separately recorded audio.
- [ ] 49. **Default media scaling** preference: none, Set to Frame Size, Scale to Frame Size.

## M5. Source monitor

- [x] 50. **In and Out marks** on the loaded clip.
- [x] 51. **Insert and Overwrite** into the sequence at the playhead.
- [x] 52. **Track targeting** for where edits land.
- [ ] 53. **Source patching** indicators on track headers.
- [ ] 54. **Drag video only / audio only** buttons.
- [ ] 55. **Waveform view** for audio clips.
- [ ] 56. **Match Frame** (`F`) and **Reverse Match Frame** (`Shift+R`).
- [ ] 57. **Recent clips** dropdown.

## M6. Program monitor

- [x] 58. **Playback with loop**.
- [x] 59. **Safe margins**.
- [ ] 60. **Zoom levels**: fit, 25, 50, 100, 200 percent.
- [ ] 61. **Direct manipulation** (`Ctrl+T`): drag, scale and rotate the selected clip with handles.
- [ ] 62. **Transparency grid** to see alpha.
- [ ] 63. **Guides and rulers**.
- [ ] 64. **Comparison view**: side by side or split, for grading.
- [ ] 65. **Trim mode view** with outgoing and incoming frames.
- [ ] 66. **Export Frame** button, with "import into project".
- [ ] 67. **Full-screen playback on a second monitor**.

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
- [ ] 80. **Marker types and a Markers panel** with names, notes, colors and durations.
- [ ] 81. **Track height and rename**.
- [ ] 82. **Sync lock** per track.
- [ ] 83. **Group and ungroup** clips.
- [x] 84. **Copy, cut and paste** clips with their effects.
- [ ] 85. **Waveforms shown while dragging** audio clips.
- [ ] 86. **Volume and opacity rubber bands** drawn on clips.
- [x] 87. **Label colors** on timeline clips.
- [ ] 88. **Selection follows playhead**, so one-key commands need no click.
- [ ] 89. **Auto-scroll modes**: none, page, smooth.
- [ ] 90. **Type a timecode** to move the playhead.
- [ ] 91. **Undo selection changes**.

## M8. Editing tools and trim commands

- [x] 92. **Selection** (`V`) and **Track Select Forward** (`A`).
- [x] 93. **Ripple Edit** (`B`) and **Rolling Edit** (`N`).
- [x] 94. **Razor** (`C`) and **Add Edit** at playhead (`Ctrl+K`).
- [x] 95. **Ripple trim previous/next edit to playhead** (`Q`/`W`).
- [x] 96. **Clear** and **Ripple Delete**.
- [x] 97. **Slip** (`Y`) and **Hand** (`H`).
- [x] 98. **Nudge** clips by frame.
- [ ] 99. **Track Select Backward** (`Shift+A`).
- [ ] 100. **Add Edit to All Tracks** (`Ctrl+Shift+K`).
- [ ] 101. **Slide** tool (`U`).
- [ ] 102. **Rate Stretch** tool (`R`).
- [ ] 103. **Zoom** tool (`Z`).
- [ ] 104. **Extend edit to playhead** (`E`).
- [ ] 105. **Trim mode** (`Shift+T`) with dynamic J/K/L trimming.
- [ ] 106. **Morph Cut** to hide jump cuts in talking heads.
- [ ] 107. **Replace with clip** from the bin or Source monitor.

## M9. Playback and navigation

- [x] 108. **J/K/L shuttle** with 2x, 4x, 8x on repeat presses.
- [x] 109. **Frame step** and **previous/next edit point**.
- [x] 110. **Go to In/Out**.
- [ ] 111. **Audio scrubbing** while dragging the playhead.

## M10. Speed and time

- [x] 112. **Clip speed and reverse**.
- [ ] 113. **Speed/Duration dialog** with ripple and maintain audio pitch.
- [ ] 114. **Time interpolation**: frame sampling, frame blending, optical flow.
- [ ] 115. **Time remapping** speed ramps with keyframes.
- [ ] 116. **Add Frame Hold** (`Ctrl+Shift+F`): freeze everything after the playhead.
- [ ] 117. **Insert Frame Hold Segment**.
- [ ] 118. **Frame hold options**: hold on In, Out or a chosen frame.

## M11. Effect Controls and keyframes

- [x] 119. **Motion**: position, scale, rotation, opacity, volume.
- [x] 120. **Scrubbable numbers**; a slider drag is one undo step.
- [x] 121. **Keyframes on any parameter**, with previous/next key navigation.
- [x] 122. **Linear, hold and ease** interpolation.
- [x] 123. **Effect enable, reorder and reset**.
- [ ] 124. **Anchor point and uniform scale**.
- [ ] 125. **Blend modes** (screen, multiply, overlay and the rest).
- [ ] 126. **Separate Ease In and Ease Out**, bindable to keys (`.` and `,`).
- [ ] 127. **Bezier handles and a speed graph**.
- [ ] 128. **Keyframes shown on timeline clips**.
- [ ] 129. **Multi-select, copy and paste keyframes**.
- [ ] 130. **Masks**: ellipse, polygon, pen; feather, expansion, invert.
- [ ] 131. **Mask tracking** forward and backward.
- [ ] 132. **Master clip effects** that apply to every use of a clip.

## M12. Effect presets and attributes

- [x] 133. **Paste Attributes** (`Ctrl+Alt+V`), all attributes at once. The checkbox dialog is item 315.
- [ ] 134. **Remove Attributes** selectively.
- [ ] 135. **Save an effect stack as a preset**.
- [ ] 136. **Import and export preset packs**.
- [ ] 137. **Anchor preset keyframes to In or Out** (transform up at the start, down at the end).
- [ ] 138. **Adjustment layers**.

## M13. Video effects

- [x] 139. **Effects panel** with search and categories.
- [x] 140. **Crop**.
- [x] 141. **Gaussian Blur**.
- [x] 142. **Black & White, Tint, Invert**.
- [ ] 143. **Transform effect** with shutter-angle motion blur.
- [ ] 144. **Basic 3D** (swivel, tilt, distance).
- [ ] 145. **Directional Blur, Camera Blur, Sharpen**.
- [ ] 146. **Ultra Key** chroma key.
- [ ] 147. **Track Matte and Luma Key**.
- [ ] 148. **Warp Stabilizer**.
- [ ] 149. **Lens Distortion, Mirror, Corner Pin**.
- [ ] 150. **Drop Shadow, Glow, Noise and Grain**.
- [ ] 151. **Generators**: color matte, gradient, black video, bars and tone, counting leader.
- [ ] 152. **OpenFX plugin hosting**.

## M14. Transitions

- [x] 153. **Cross Dissolve, Dip to Black/White, Wipe**.
- [x] 154. **Fade from or to black** on a free edge.
- [x] 155. **Audio crossfade**.
- [ ] 156. **More transitions**: push, slide, iris, zoom, clock wipe, page peel.
- [ ] 157. **Edit transition duration and alignment** (center, start, end at cut).
- [ ] 158. **Default transition and duration** settings (2-frame audio fades).
- [ ] 159. **Apply default transitions to selection**.

## M15. Audio

- [x] 160. **Clip volume and master volume**.
- [x] 161. **Live audio meters**.
- [ ] 162. **Audio Track Mixer**: pan, sends, inserts, automation.
- [ ] 163. **Audio Clip Mixer**.
- [ ] 164. **Submix tracks**.
- [ ] 165. **Audio Gain** (`G`) and normalize peaks.
- [ ] 166. **Channel mapping**: mono, stereo, 5.1 on the same track.
- [ ] 167. **Waveforms on clips**.
- [ ] 168. **Parametric and Graphic EQ**.
- [ ] 169. **Multiband compressor, dynamics and limiter** with presets.
- [ ] 170. **Studio reverb, delay and distortion**.
- [ ] 171. **DeNoise, DeReverb, DeHum, DeEsser**.
- [ ] 172. **Enhance Speech** and a one-slider dialogue **Clarity** compressor.
- [ ] 173. **Essential Sound** tagging (dialogue, music, SFX) with **Auto-Match** loudness.
- [ ] 174. **Auto ducking** of music under dialogue.
- [ ] 175. **Remix**: retime a music clip to a target length.
- [ ] 176. **Stretch time and pitch** on a voiceover clip.
- [ ] 177. **Voiceover recording** into a track.
- [ ] 178. **Copy and paste audio effects** between clips and tracks.

## M16. Color

- [x] 179. **Lumetri Color** effect.
- [ ] 180. **Full Lumetri panel**: basic, creative, curves, color wheels, HSL secondary, vignette.
- [ ] 181. **LUTs**: apply input and look LUTs, export a `.cube`.
- [ ] 182. **Color Match** between shots.
- [ ] 183. **Scopes**: waveform, vectorscope, histogram, parade.
- [ ] 184. **Color management**: log auto-detect, HDR timelines, tone mapping.

## M17. Titles and graphics

- [x] 185. **Titles** on the timeline with text and stroke.
- [ ] 186. **Type tool** (`T`) to type straight on the Program monitor.
- [ ] 187. **Typography**: font, size, tracking, kerning, leading, faux italic and slant.
- [ ] 188. **Multiple strokes, depth stroke, shadows, background box**.
- [ ] 189. **Shapes** (rectangle, ellipse, pen).
- [ ] 190. **Responsive design**: pin layers to the frame or each other.
- [ ] 191. **Essential Graphics panel**.
- [ ] 192. **Motion graphics templates** with editable fields.
- [ ] 193. **Text styles** that live in the bin, and **Replace Fonts** across the project.
- [ ] 194. **Rolling and crawling credits**.

## M18. Captions and transcription

- [ ] 195. **Speech to text** transcription of clips and sequences.
- [ ] 196. **Transcript search** to find sound bites across hours of footage.
- [ ] 197. **Text-based editing**: cut the sequence by editing the transcript.
- [ ] 198. **Caption track and styles**, with an opaque or translucent background.
- [ ] 199. **Import and export SRT, VTT, SCC**.
- [ ] 200. **Align a pasted script** to the audio for exact captions.
- [ ] 201. **Convert captions to graphics** so they can animate and fade.
- [ ] 202. **Burn-in captions on export** and translate them.

## M19. Workspaces and UI

- [x] 203. **Editing workspace** laid out like Premiere's.
- [x] 204. **Shortcut overlay** (`?`).
- [x] 205. **Undo history panel**.
- [ ] 206. **Dockable panels** across several monitors.
- [ ] 207. **Save, switch and export workspaces**.
- [ ] 208. **Jump to a panel by shortcut** even when closed (Project, Effect Controls, Effects).
- [ ] 209. **Maximize the panel under the cursor** (`` ` ``).
- [ ] 210. **Keyboard shortcut editor** (`Ctrl+Alt+K`): keyboard map, search, drag a command onto a key, conflicts, presets, right-click any command to bind it.
- [ ] 211. **Preferences dialog**: appearance brightness, highlight color, timeline and playback settings.

## M20. Export

- [x] 212. **H.264 and H.265** on NVENC, x264 or x265.
- [x] 213. **ProRes 422 HQ**.
- [x] 214. **Whole sequence or In to Out**.
- [x] 215. **Headless CLI export** with `--json`.
- [ ] 216. **Bitrate controls**: CBR, VBR one and two pass.
- [ ] 217. **More formats**: ProRes 4444, DNxHR, AV1 and VP9 in WebM, GIF, image sequences.
- [ ] 218. **Audio-only export**: WAV, MP3, AAC.
- [ ] 219. **Loudness normalization on export** (LUFS targets for broadcast).
- [ ] 220. **Export overlays**: LUT, timecode, watermark.
- [ ] 221. **Save and share export presets**.
- [ ] 222. **Render queue** for batch exports.
- [ ] 223. **Export Frame** shortcut (`Ctrl+Shift+E`).

## M21. AI-assisted features

- [ ] 224. **Scene Edit Detection**: cut an already-edited file at its cuts.
- [ ] 225. **Auto Reframe** for 9x16 and 1x1 versions.
- [ ] 226. **Generative Extend** of a clip's head or tail.
- [ ] 227. **Object masking and tracking**.
- [ ] 228. **Auto color** and shot matching.

## M22. Timeline panel chrome (match Premiere's look)

- [x] 229. **Sequence tab** above the timeline.
- [x] 230. **Timeline Display Settings** menu: thumbnails, waveforms, clip names, track heights.
- [ ] 231. **Tab close button and panel menu** (≡) on each sequence tab.
- [ ] 232. **Several sequence tabs at once**: drag to reorder, middle-click to close.
- [ ] 233. **Timecode in Premiere's blue**, not white.
- [ ] 234. **Scrub the timecode**: drag on it left or right to move the playhead.
- [ ] 235. **Type into the timecode**: `500` means 00:00:05:00, `+30` moves 30 frames ahead, `-1.` one second back.
- [ ] 236. **Toolbar order like Premiere**: nest toggle, Snap, Linked Selection, Add Marker, Display Settings, Caption options.
- [ ] 237. **"Insert or overwrite sequences as nests or individual clips"** toggle.
- [ ] 238. **Zoom on the bottom scrollbar**: round end handles to drag-zoom, middle to scroll, replacing the top slider.
- [ ] 239. **Vertical scrollbars with zoom handles**, one for the video half and one for the audio half.
- [ ] 240. **Draggable divider between video and audio tracks**, so each half scrolls on its own.
- [ ] 241. **Mouse wheel**: scroll time, Alt+wheel zooms at the cursor, Shift+wheel scrolls tracks.
- [ ] 242. **Zoom keeps the playhead on screen** with `=` and `-`.
- [ ] 243. **Zoom down to single frames**, with a tick per frame.
- [ ] 244. **Gaps are selectable**: click empty space between clips to highlight it, `Delete` closes it.
- [ ] 245. **Resizable track header column**.
- [ ] 246. **Blue focus outline** on whichever panel has keyboard focus.
- [ ] 247. **Premiere's grays** for lanes, headers, ruler and scrollbar, and its type sizes.
- [ ] 248. **Thumbnail modes**: head only, head and tail, continuous.
- [ ] 249. **Show through edits**: mark Add Edits that changed nothing, with Join Through Edits.
- [ ] 250. **Show duplicate frame markers** for clips used twice in a sequence.
- [ ] 251. **Show video / audio keyframes** toggles in Display Settings.
- [ ] 252. **Customize Video Header / Audio Header** button editors.
- [ ] 253. **Hide the "1920 × 1080 · 30 fps" readout** into Sequence Settings, as Premiere does.

## M23. Ruler and playhead

- [x] 254. **Ruler with timecode labels** and click-to-scrub.
- [ ] 255. **Blue shield-shaped playhead head** with a blue line, instead of the white square.
- [ ] 256. **Playhead line through every track**, down past the audio scrollbar.
- [ ] 257. **Adaptive tick spacing** at every zoom level.
- [ ] 258. **In/Out range bar** with draggable ends and a draggable middle to move the whole range.
- [ ] 259. **In/Out shading** across all tracks.
- [ ] 260. **Markers with color and duration bars**; drag to move, double-click to edit.
- [ ] 261. **Marker hover tooltip** with name and comment.
- [ ] 262. **Render bar** under the ruler: red, yellow, green.
- [ ] 263. **Snap indicator**: vertical line with arrowheads where a clip snaps.
- [ ] 264. **Shift while scrubbing** snaps the playhead to edits and markers.
- [ ] 265. **Time display formats**: timecode, frames, feet+frames, audio samples.
- [ ] 266. **Drop-frame timecode** for 29.97 and 59.94.
- [ ] 267. **Darker area after the sequence end**.

## M24. Track headers

- [x] 268. **Lock, eye, mute and solo** buttons.
- [x] 269. **Add video / audio track** buttons.
- [ ] 270. **Separate source patch column** (left V1/A1) and track target column, like Premiere.
- [ ] 271. **Drag source patches** to remap which source track feeds which sequence track.
- [ ] 272. **Targeted tracks in Premiere's blue**.
- [ ] 273. **Sync lock** button on every track.
- [ ] 274. **Locked tracks drawn with diagonal stripes**.
- [ ] 275. **Voice-over record button** (microphone) on each audio header.
- [ ] 276. **Expanded audio header**: volume knob, pan, keyframe add and previous/next buttons.
- [ ] 277. **Expanded video header**: opacity keyframe add and previous/next buttons.
- [ ] 278. **Drag a header border** to resize one track; double-click to expand or collapse.
- [ ] 279. **Shift+= / Shift+-** for track heights, Ctrl variants for all tracks.
- [ ] 280. **Track meter** inside each audio header.
- [ ] 281. **Track type badge**: mono, stereo, 5.1, adaptive.
- [ ] 282. **Mix (master) track** at the bottom with its own volume and keyframes.
- [ ] 283. **Add Tracks dialog**: how many, where, which audio type.
- [ ] 284. **Delete Tracks dialog** and **Delete Empty Tracks**.
- [ ] 285. **Shift-click a header toggle** to flip it on every track.
- [ ] 286. **Thicker divider between V1 and A1**.
- [ ] 287. **Drop above the top track** to make a new track.

## M25. Clips on the timeline

- [x] 288. **Head thumbnail** on video clips.
- [x] 289. **Waveform** on audio clips.
- [x] 290. **fx badge**, yellow when keyframed.
- [x] 291. **Label color menu** on clips.
- [ ] 292. **Premiere's default label colors**: video Iris, audio Caribbean, stills Lavender, nests Forest, adjustment layers Lavender, titles Mango.
- [ ] 293. **Premiere's 16 label swatches** with names (Violet, Iris, Caribbean, Lavender, Cerulean, Forest, Rose, Mango and the rest).
- [ ] 294. **Still images get their own label color** (today the JPEG and the MP4 share purple).
- [ ] 295. **Still image thumbnails**: show the picture, not an empty dark box.
- [ ] 296. **Rectified waveform** filling the clip height, per channel on tall tracks (today it is a thin line).
- [ ] 297. **fx badge colors**: grey none, yellow Motion/Opacity changed, purple effect added, both.
- [ ] 298. **Selected clip**: brighter body and white outline.
- [ ] 299. **Linked clip names underlined**.
- [ ] 300. **Out-of-sync badge** with the frame offset in red, and Move/Slip into Sync.
- [ ] 301. **Media-end triangles** in clip corners when the clip reaches the media's first or last frame.
- [ ] 302. **Speed in the clip name**: `[200%]`, `[-100%]` for reverse.
- [ ] 303. **Offline media** drawn red with "Media Offline".
- [ ] 304. **Transitions drawn as a shaded block** with the name, trimmable from either edge.
- [ ] 305. **Clip markers** drawn on the clip.
- [ ] 306. **Keyframe dots on rubber bands**: drag to change, Ctrl-click to add.
- [ ] 307. **Disabled clips dimmed**.
- [ ] 308. **Trim cursors like Premiere**: red bracket trim, yellow ripple, roll, slip, slide.
- [ ] 309. **Trim tooltip** with the delta (+00:00:00:12) and new duration.
- [ ] 310. **Move tooltip** with the time offset while dragging.
- [ ] 311. **Insert arrows** on the ghost while Ctrl-dragging.
- [ ] 312. **Short clips** hide names and thumbnails cleanly instead of clipping text.

## M26. Copy, paste and duplicate with effects

- [x] 313. **Copy and cut** keep effects and keyframes.
- [x] 314. **Paste and Paste Insert** at the playhead.
- [ ] 315. **Paste Attributes dialog**: checkboxes for Motion, Opacity, Time Remapping, Volume, Channel Volume, Panner and each effect.
- [ ] 316. **Scale Attribute Times** option to stretch keyframes to the target clip's length.
- [ ] 317. **Paste to the lowest targeted track**, as Premiere does by default, or to the same track.
- [ ] 318. **Paste Insert** shortcut (`Ctrl+Shift+V`).
- [ ] 319. **Alt-drag to duplicate** a clip with its effects.
- [ ] 320. **Alt-drag one half of a linked clip** without the other.
- [ ] 321. **Ctrl+Alt-drag to swap** two clips (rearrange edit).
- [ ] 322. **Copy between sequences** keeping track layout and offsets.
- [ ] 323. **Copy one effect** in Effect Controls and paste onto many clips.
- [ ] 324. **Copy and paste keyframes** between clips at the playhead.
- [ ] 325. **Copy a transition** and paste it onto other edits.
- [ ] 326. **Drag an effect from Effect Controls** onto another clip.
- [ ] 327. **Copy and paste markers**.
- [ ] 328. **Paste keeps link groups** between video and audio.

## M27. Timeline selection and mouse behavior

- [x] 329. **Clip context menu**: cut, copy, paste attributes, enable, link, nest, label, speed, reveal, rename.
- [x] 330. **Right-click a gap** for Ripple Delete and Paste.
- [x] 331. **Deselect all** (`Ctrl+Shift+A`).
- [ ] 332. **Marquee selection** by dragging in empty space.
- [ ] 333. **Alt-click** selects one half of a linked clip.
- [ ] 334. **Linked Selection toggle** decides whether linked clips select together.
- [ ] 335. **Select edit points**: click an edit for a red bracket, Ctrl-click for yellow ripple, several at once.
- [ ] 336. **Double-click a clip** to open it in the Source monitor.
- [ ] 337. **Shift-drag** moves a clip between tracks without changing time.
- [ ] 338. **Fuller context menu**: Group, Synchronize, Merge Clips, Make Subsequence, Multi-Camera, Frame Hold, Time Interpolation, Scale/Set to Frame Size, Link Media, Make Offline, Properties.
- [ ] 339. **Drop ghost from the bin** at the clip's real length.
- [ ] 340. **Drop onto the Program monitor**: Insert, Overwrite, Overlay, Replace, Place on Top, Append at End.

## M28. Audio editing in depth

- [ ] 341. **Audio Track Mixer panel** with a fader, pan knob, meter, mute/solo/record and name per track.
- [ ] 342. **Effects inserts (5 slots)** and **sends** per track in the mixer.
- [ ] 343. **Automation modes**: Off, Read, Latch, Touch, Write.
- [ ] 344. **Audio Clip Mixer** that writes clip volume keyframes while playing.
- [ ] 345. **Voice-over recording**: pick input, countdown, pre-roll, record onto the targeted track at the playhead.
- [ ] 346. **Punch-in recording** between In and Out.
- [ ] 347. **Audio Hardware preferences**: input/output device, sample rate, buffer size, latency.
- [ ] 348. **Audio Track Meters** with peak hold, clip indicators and dB scale choice.
- [ ] 349. **Clip channel editing**: Modify > Audio Channels to split stereo into two mono clips.
- [ ] 350. **Fill Left / Fill Right**, **Swap Channels**, **Channel Volume**.
- [ ] 351. **Panner** effect on every clip with keyframes.
- [ ] 352. **Volume keyframes with the Pen tool** and Ctrl-click on the rubber band.
- [ ] 353. **Pull a whole clip's level** by dragging the rubber band up or down.
- [ ] 354. **Audio Gain dialog**: set gain, adjust gain, normalize max peak, normalize all peaks.
- [ ] 355. **Audio-only Source edits** and audio-only drag from the Source monitor.
- [ ] 356. **Expanded waveform editing**: zoom into samples, edit audio at sub-frame precision.
- [ ] 357. **Audio time units** in the ruler for sample-accurate edits.
- [ ] 358. **Render and Replace** an audio clip with its effects baked in.
- [ ] 359. **Edit in an external audio editor** and see the change come back.
- [ ] 360. **Extract audio** from video clips to new WAV files.
- [ ] 361. **Essential Sound panel**: tag clip type, then Loudness, Repair, Clarity, Creative and Volume per type.
- [ ] 362. **Audio presets** (podcast voice, phone call, radio, underwater, large room).
- [ ] 363. **Audio Effects category** in the Effects panel: Amplitude, Delay, Filter and EQ, Modulation, Noise Reduction, Reverb, Special, Stereo Imagery, Time and Pitch.
- [ ] 364. **Single effects**: Amplify, Channel Mixer, Hard Limiter, Tube-modeled Compressor, Analog Delay, Notch Filter, High/Low Pass, Bass, Treble, Chorus/Flanger, Phaser, Vocal Enhancer, Pitch Shifter, Stereo Expander.
- [ ] 365. **Audio effect editor windows** with curves and presets, not only sliders.
- [ ] 366. **Track effects** applied in the mixer that affect every clip on the track.
- [ ] 367. **Loudness meter** (Loudness Radar) with LUFS and true peak.
- [ ] 368. **Audio crossfade types**: Constant Power, Constant Gain, Exponential Fade.
- [ ] 369. **Synchronize clips by waveform** (camera audio to recorder audio).
- [ ] 370. **Merge Clips** of separate video and audio into one clip.

## M29. Still images

- [x] 371. **Import stills** with a default 5-second duration.
- [ ] 372. **Still image default duration** preference in seconds or frames.
- [ ] 373. **Scale stills to frame size** on import (preference).
- [ ] 374. **Keep full resolution** of large stills when zooming in, instead of the downscaled frame.
- [ ] 375. **Layered PSD import** as a sequence, merged image or chosen layers.
- [ ] 376. **Transparent PNG / PSD** with correct alpha over lower tracks.
- [ ] 377. **Image sequence import** from numbered files at a chosen frame rate.
- [ ] 378. **Ken Burns pan and zoom** presets for photos.
- [ ] 379. **Rotate and flip** stills without opening Effect Controls.
- [ ] 380. **Edit Original** opens the image in an external image editor and reloads it.
- [ ] 381. **Export Frame** as JPEG, PNG, TIFF, BMP, DPX.
- [ ] 382. **Freeze frame to a still** in the bin.
- [ ] 383. **Photo slideshow**: Automate to Sequence with default transitions between stills.
- [ ] 384. **EXIF orientation** respected on import.
- [ ] 385. **Image-control effects on stills**: Brightness & Contrast, Color Balance, Levels, Curves, Unsharp Mask.

## M30. Effect Controls, Project and monitor UI

- [x] 386. **Effect reorder** by drag.
- [x] 387. **Color swatches** on color parameters.
- [x] 388. **Mini scrubber** under the monitors.
- [ ] 389. **Effect Controls mini-timeline** beside the parameters, with the clip range, playhead and keyframes.
- [ ] 390. **Blue stopwatch** when a parameter is animated, and previous / add / next keyframe buttons per row.
- [ ] 391. **Eyedropper** on color parameters.
- [ ] 392. **Fine and coarse drags**: Ctrl for fine, Shift for coarse on scrubbable numbers.
- [ ] 393. **Source / Sequence clip dropdown** at the top of Effect Controls.
- [ ] 394. **New Item menu** in the Project panel: Sequence, Adjustment Layer, Bars and Tone, Black Video, Color Matte, Counting Leader, Transparent Video.
- [ ] 395. **Thumbnail size slider** and **poster frame** setting in icon view.
- [ ] 396. **Usage column**: how many times a clip is used in sequences.
- [ ] 397. **Double-click a sequence in the bin** to open it in the timeline.
- [ ] 398. **Monitor button editor** (+) to add or remove transport buttons.
- [ ] 399. **Monitor settings menu**: paused resolution, high quality playback, display mode (composite, alpha, waveform), overlays.
- [ ] 400. **Monitor zoom with scrollbars**.

## M31. Menus, panels and dialogs

- [x] 401. **Shortcut shown beside every menu item**.
- [ ] 402. **Full menu bar** in Premiere's order: File, Edit, Clip, Sequence, Markers, Graphics and Titles, View, Window, Help.
- [ ] 403. **Panel menu** (≡) on every panel: close, undock, close others in group, panel group settings.
- [ ] 404. **Dialogs in Premiere's layout**: Sequence Settings, Speed/Duration, Add Tracks, Clip Properties.
- [ ] 405. **Status bar** with progress for proxies, renders and exports running in the background.
- [ ] 406. **Undo menu names the action**: "Undo Paste Attributes".
