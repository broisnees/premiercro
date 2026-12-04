# Premiere features A1Edit is missing

This is my second TODO. `TODO.md` and `docs/todo.md` track what A1Edit already does against Premiere 24.x and 25.x; this file lists what Premiere has that A1Edit still lacks, up to Premiere 27.0 (November 2026). It has 1003 items in 11 macro sections.

I built it on 2026-12-04 from 768 pages of Adobe's Premiere help (helpx.adobe.com, the Premiere user guide table of contents), the 26.x and 27.0 "What's new" and release notes, and the Film Impact effect and transition lists. I then checked every item against `docs/todo.md` and the `src` tree and dropped the ones A1Edit already has. Where A1Edit has part of a feature, the item says what is missing.

**Legend.** `[ ]` not built, `[~]` partly built, `[x]` done. Items are numbered once across the whole file so I can refer to them by number.

| Section | Items |
|---|---|
| P1. Video effects | 101 |
| P2. Transitions | 114 |
| P3. Color Mode | 176 |
| P4. Color management, masks, Properties panel and speed | 136 |
| P5. Text-based editing, captions, graphics and templates | 87 |
| P6. Audio | 54 |
| P7. AI Assistant, generative media and search | 110 |
| P8. Collaboration and round trips | 77 |
| P9. Export, streaming and output | 60 |
| P10. Formats, cameras and hardware | 46 |
| P11. Projects, timeline, touch and accessibility | 42 |
| **Total** | **1003** |

## P1. Video effects (101)

The modern GPU effects Premiere added from 25.5 to 27.0 (most built with Film Impact), plus the Effects panel changes.

### P1.1 Modern video effects: Blur & Sharpen (25.5 to 27.0)

*Source: Adobe "Modern effects in Premiere" (Nov 2026), "List of effects and transitions"*

- [ ] 1. **Bokeh Blur** effect under that name in Blur & Sharpen (Camera Blur already gives round bokeh)
- [ ] 2. Bokeh Blur iris shapes: circle, hexagon and other polygon shapes
- [ ] 3. Bokeh Blur custom shape taken from a layer or image
- [ ] 4. **Channel Blur** (modern): blur each channel on its own, alpha included
- [ ] 5. Channel Blur color modes: RGB, HSV and YUV
- [ ] 6. Channel Blur uses a Gaussian kernel and replaces the legacy Channel Blur in place
- [ ] 7. **Compound Blur** (modern) that takes any timeline layer (depth map, matte or clip) as the blur source
- [ ] 8. **Directional Blur** (modern, GPU) with the legacy one moved to the Legacy folder
- [ ] 9. **Focus Blur** effect: blur the frame edges to fake depth
- [ ] 10. Focus Blur width and height of the sharp area
- [ ] 11. Focus Blur point type (round focus area)
- [ ] 12. Focus Blur Tilt Shift mode (a sharp band across the frame)
- [ ] 13. **Gaussian Blur** (modern) with horizontal, vertical or custom-angle direction
- [ ] 14. **Radial Blur** effect: rotational blur around a center point
- [ ] 15. Radial Blur anchor point
- [ ] 16. Radial Blur feathering
- [ ] 17. Radial Blur Slices option for a segmented look
- [ ] 18. **Zoom Blur** effect: blur toward a point
- [ ] 19. Zoom Blur anchor and feathering
- [ ] 20. **Sharpen** (modern) edge contrast control in the new category

### P1.2 Modern video effects: Color Correction

- [ ] 21. **Color Mixer** effect (27.0 rename of Channel Mix): remix channels
- [ ] 22. Color Mixer works in RGB, HSV or YUV space
- [ ] 23. **Gradient Tint** effect: tint the clip through a gradient
- [ ] 24. Gradient Tint colors, angle and feathering
- [ ] 25. Gradient Tint type: Linear, Radial or Luma
- [ ] 26. **Hue/Saturation** effect: hue, saturation and lightness
- [ ] 27. Hue/Saturation Colorize option for a single-color tint
- [ ] 28. Color Correction category order and names as in Premiere 26+ (ASC CDL, Alpha Adjust, Black & White, Brightness & Contrast, Color Mixer, Color Pass, Color Replace, Gamma Correction, Gradient Tint, Hue/Saturation, Invert, Levels, Lumetri Color, ProcAmp, Tint, Video Limiter, Vignette)

### P1.3 Modern video effects: Distort and Generate

- [ ] 29. **Magnify** (26.3 modern version): lens size control
- [ ] 30. Magnify magnification amount
- [ ] 31. Magnify edge softness
- [ ] 32. Magnify border (width and color)
- [ ] 33. Magnify drop shadow
- [ ] 34. Magnify position handle in the Program Monitor
- [ ] 35. **Fill** effect: solid color that keeps alpha
- [ ] 36. Fill color, opacity and invert
- [ ] 37. **Gradient** effect (26.2): linear or radial
- [ ] 38. Gradient tone color and ambient color
- [ ] 39. Gradient repeats
- [ ] 40. Gradient feathering
- [ ] 41. Gradient grain and texture to stop banding
- [ ] 42. Gradient color depth option
- [ ] 43. Generate category shows only 4-Color Gradient, Fill and Gradient (others move to Legacy)

### P1.4 Modern video effects: Lights & Glows

- [ ] 44. **Echo Glow** effect: glow with echoing light trails
- [ ] 45. **Edge Glow** effect: glow on outlines and contours
- [ ] 46. **Glint** effect: short sparkles on highlights
- [ ] 47. **Lens Flare** (26.5): flare shape choice
- [ ] 48. Lens Flare streak intensity
- [ ] 49. Lens Flare color
- [ ] 50. **Light Leaks** effect (Lights & Glows, modern) with occasional flare
- [ ] 51. **RGB Split** effect: channel offset for chromatic distortion
- [ ] 52. **Volumetric Rays** effect: light rays from bright areas
- [ ] 53. **Wonder Glow** effect: bright radiant glow

### P1.5 Modern video effects: Noise, Perspective, Stylize, Time

- [ ] 54. **Bevel Alpha** back as a current GPU effect (27.0), out of Obsolete
- [ ] 55. **Long Shadow** effect: long flat shadow behind graphics
- [ ] 56. **Mosaic** (modern): polygonal and grid segmentation
- [ ] 57. Mosaic Softness control (26.5)
- [ ] 58. **Posterize** (27.0 modern): step intervals
- [ ] 59. Posterize amount and phase shift for color splits
- [ ] 60. Posterize built-in saturation and exposure
- [ ] 61. Posterize blend with original
- [ ] 62. **Posterize Alpha** option for stepped transparency
- [ ] 63. **Strobe Light** (modern): duration, gap and easing per flash
- [ ] 64. Strobe Light intensity and base color
- [ ] 65. Strobe Light variation and hue variation for random colors
- [ ] 66. **Emboss** (27.0 modern): amount, edge lighting and angle
- [ ] 67. Emboss refraction and distortion for surface warp
- [ ] 68. Emboss softness, custom color and built-in blend modes
- [ ] 69. **Bevel & Emboss** effect (27.0)

### P1.6 Modern video effects: Transform and animation

- [ ] 70. **3D Rotate** effect: full 3D rotation of the clip
- [ ] 71. **Spin** effect: continuous rotation
- [ ] 72. **Spacer** effect: deliberate spacing between elements
- [ ] 73. **Shrink** effect: animate the element smaller over time
- [ ] 74. **Move** effect: smooth motion across the frame
- [ ] 75. **Grow** effect: animate the element larger
- [ ] 76. **Wiggle** effect: random lively motion
- [ ] 77. **Camera Shake** effect: handheld shake on a locked shot
- [ ] 78. **Auto Align** effect: place titles or logos in the layout automatically
- [ ] 79. **Motion Tile** effect (27.0 rename of Clone To Transform): duplicate and animate copies with offset timing
- [ ] 80. **Rounded Crop** effect: crop with rounded corners
- [ ] 81. **Stroke** effect: outline text, shapes or footage
- [ ] 82. Animation presets bin from 25.5 (grow, pop, wiggle and light sweep on titles)

### P1.7 Effect workflow added in 25.5 to 27.0

- [ ] 83. **Surprise Me** button on every modern effect and transition: random new look per click
- [ ] 84. Surprise Me in the Effect Controls header of the applied effect
- [ ] 85. **Film Impact Dashboard** style panel: live previews of all modern effects (Window > Extensions)
- [ ] 86. Effects panel **thumbnail images** for every video effect and transition (27.0)
- [ ] 87. Effects panel **preview videos** on hover (27.0)
- [ ] 88. **Preview from source**: see an effect on my own footage before applying it (27.0)
- [ ] 89. Improved Effects panel search with synonyms and fuzzy matching (27.0)
- [ ] 90. **Legacy** folder in the Effects panel holding replaced effects, each named "(Legacy)"
- [ ] 91. Removed effects (26.0 list) shown as "will not render" with a warning on old projects
- [ ] 92. Effects panel categories reorganized by task (26.0 layout)
- [ ] 93. Effect and transition renames carried in projects (Channel Mix to Color Mixer, Clone To Transform to Motion Tile)
- [ ] 94. Accelerated, 32-bit and YUV badges on each effect, with a filter for each
- [ ] 95. List of accelerated, 32-bit and YUV effects kept in the app
- [ ] 96. Effect cards in the Properties panel: video effects, audio effects and masks as cards (27.0)
- [ ] 97. Drag effect cards to reorder processing order in Properties
- [ ] 98. Enable, disable and reset from the effect card header
- [ ] 99. Show or hide source-clip effects in Project panel thumbnails
- [ ] 100. Effect Controls: keyframe on the last frame stays on the clip (no jump to the next clip)
- [ ] 101. Manage incompatible plug-ins: list, disable and re-enable plug-ins that crash

## P2. Transitions (114)

The modern transition sets and the on-clip transition workflow.

### P2.1 Modern transitions: Motion

*Source: Adobe "Modern transitions in Premiere on desktop" (Nov 2026)*

- [ ] 102. **Block Motion**: the frame breaks into a rotating 3D block between shots
- [ ] 103. **Flip Motion**: flip A into B vertically or horizontally
- [ ] 104. Flip Motion direction choice (vertical or horizontal axis)
- [ ] 105. **Fold Motion**: fold and unfold the clips like paper layers
- [ ] 106. **Pop Motion**: snap pop in or out between clips
- [ ] 107. **Pull Motion**: zoom pull of one scene into the next
- [ ] 108. **Spin Motion**: spin across the cut with momentum
- [ ] 109. **Spring Motion**: bouncy spring movement across the cut
- [ ] 110. **Travel Motion**: slide out and push in from any direction
- [ ] 111. Travel Motion direction choice

### P2.2 Modern transitions: Dissolve

- [ ] 112. **Blur Dissolve**: blur while dissolving
- [ ] 113. Blur Dissolve blur amount
- [ ] 114. **Burn Alpha**: parts of A burn away to reveal B
- [ ] 115. **Dip To Color**: fade A to a chosen color, then to B
- [ ] 116. Dip To Color color picker
- [ ] 117. Dip To Color optional blur (blur-to-color look)
- [ ] 118. **Luma Fade**: fade by brightness, light to dark or dark to light
- [ ] 119. Luma Fade direction (light first or dark first)
- [ ] 120. **Mosaic** transition: geometric tiles bridging the cut
- [ ] 121. Modern Cross Dissolve, Dip To Black, Dip To White, Film Dissolve, Additive Dissolve as GPU versions with the old ones under Legacy

### P2.3 Modern transitions: Grunge & Distort

- [ ] 122. **Chaos**: random distortion that collapses or explodes into B
- [ ] 123. **Earthquake**: heavy camera shudder across the cut
- [ ] 124. Earthquake shake strength
- [ ] 125. **Flicker** transition: light flashes and exposure pulses
- [ ] 126. Flicker transformation, distortion and color controls
- [ ] 127. **Glass**: grid of refracting glass blocks
- [ ] 128. Glass block count and refraction amount
- [ ] 129. **Glitch** transition: digital artifacts, RGB split and signal tears
- [ ] 130. **Grunge**: film scratches, distressed textures and strobing
- [ ] 131. **Kaleidoscope**: rotating radial symmetry and mirrored facets
- [ ] 132. Kaleidoscope segment count
- [ ] 133. **Liquid Distortion**: fluid displacement that smears A into B
- [ ] 134. Liquid Distortion amount and scale
- [ ] 135. **TV Power**: CRT bright-line flash and tube distortion
- [ ] 136. **VHS Damage**: rolling frame slip, magnetic snow and tape color loss
- [ ] 137. VHS Damage noise and color-loss amounts

### P2.4 Modern transitions: Lights & Blurs

- [ ] 138. **Burn Chroma**: colorful burned edges with chromatic distortion
- [ ] 139. **Chroma Leaks** transition (non-VR): colored light leaks between shots
- [ ] 140. **Directional Blur** transition: blur along horizontal, vertical or custom angle
- [ ] 141. Directional Blur transition angle
- [ ] 142. **Flare** transition: lens flare hides the cut
- [ ] 143. **Flash** transition: bright burst over the cut
- [ ] 144. Flash color and brightness
- [ ] 145. **Glow** transition: brightening glow into B
- [ ] 146. **Lens Blur** transition: optical depth-of-field blur with bokeh shapes
- [ ] 147. Lens Blur bokeh pattern choice
- [ ] 148. **Light Leak** transition (non-VR): film burn and leak
- [ ] 149. **Light Sweep**: a beam sweeps across and reveals B
- [ ] 150. Light Sweep angle and width
- [ ] 151. **Phosphor**: phosphor glow fade with light trails
- [ ] 152. **Radial Blur** transition: spin blur toward or away from center
- [ ] 153. **Ray** transition: light rays burst across the cut
- [ ] 154. **Solarize** transition: solarized high-contrast pass
- [ ] 155. **Stripe**: bands of light across the cut
- [ ] 156. **Zoom Blur** transition: warp-speed zoom blur
- [ ] 157. Modern Cross Zoom (GPU) alongside the Legacy one

### P2.5 Modern transitions: Slide and Transformers

- [ ] 158. **3D Roll**: roll the frame in 3D perspective
- [ ] 159. **Film Roll**: film rolling through a projector
- [ ] 160. **Roll** transition: rolling spin from A to B
- [ ] 161. Modern **Push** with any direction and easing
- [ ] 162. Modern **Slide**: motion style choice
- [ ] 163. Modern Slide speed control
- [ ] 164. Modern Slide bounce control
- [ ] 165. Modern Slide direction
- [ ] 166. Modern **Split** with sliding sections
- [ ] 167. **Stretch** transition: pull and warp into B
- [ ] 168. Modern **Whip** with high-quality motion blur
- [ ] 169. **3D Spin**: spin the clip in 3D into B
- [ ] 170. **3D Spinback** (26.2): stylized 3D spin with motion blur
- [ ] 171. 3D Spinback adjustable easing
- [ ] 172. **Frame** transition: an animated border slides or scales between clips
- [ ] 173. **Louver**: horizontal or vertical blinds
- [ ] 174. Louver orientation and blade count
- [ ] 175. **Mirror** transition: mirrored reflections during the cut
- [ ] 176. Modern **Page Peel** (GPU)
- [ ] 177. **Slice**: slices slide, stagger or shift away
- [ ] 178. Slice count and stagger
- [ ] 179. **Wave** transition: rippling wave distortion

### P2.6 Modern transitions: Wipe and Smart Tools

- [ ] 180. Modern **Clock Wipe** (GPU)
- [ ] 181. Modern **Linear Wipe** with horizontal, vertical or diagonal angle
- [ ] 182. **Neon Wipe**: wipe with a glowing neon edge
- [ ] 183. Neon Wipe edge color and glow
- [ ] 184. **Panel Wipe**: sliding glass panels
- [ ] 185. **Plateau Wipe**: frames become tilting 3D planes
- [ ] 186. Modern **Radial Wipe** with polygon or round reveal
- [ ] 187. **Soft Wipe**: lens-style soft out-of-focus wipe
- [ ] 188. **Star Wipe**: star-shaped reveal
- [ ] 189. Star Wipe point count
- [ ] 190. **Stretch Wipe**: elastic stretch wipe
- [ ] 191. **Motion Camera**: camera-move transition pulling one scene into the next
- [ ] 192. **Motion Tween**: automatic in-between animation for position, scale and rotation
- [ ] 193. **Shape Dissolve** (26.3): patterned dissolve
- [ ] 194. Shape Dissolve shape choice
- [ ] 195. Shape Dissolve direction
- [ ] 196. Shape Dissolve motion
- [ ] 197. Shape Dissolve feathering
- [ ] 198. Shape Dissolve timing
- [ ] 199. **Shape Flow**: flowing shape animation for transitions, backgrounds or accents
- [ ] 200. **Text Animator**: preset text animations with alpha-based character isolation
- [ ] 201. **Typewriter**: reveal text or visuals one character at a time
- [ ] 202. Typewriter speed
- [ ] 203. Obsolete transitions folder for Checker Wipe, Checkerboard, Paint Splatter, Pinwheel, Random Blocks, Random Wipe, Spiral Boxes, Venetian Blinds, Wedge Wipe, Zig-Zag Blocks, Page Turn, Band Wipe, Band Slide, Page Peel

### P2.7 Transition workflow

- [ ] 204. **Transition handles on clips** (26.0): create a transition by dragging a handle on the clip edge
- [ ] 205. Adjust transition length by dragging its on-clip handle
- [ ] 206. Timeline Display Settings toggle to show or hide video transition handles
- [ ] 207. Timeline Display Settings toggle to show or hide audio transition handles
- [ ] 208. Keyboard shortcuts to show or hide transition handles
- [ ] 209. Add or adjust fades on many selected clips at once by dragging one fade handle (25.5)
- [ ] 210. Cross-fade several selected edit points at once from the fade handles
- [ ] 211. Generative frames for a transition that needs more handle than the clip has (27.0)
- [ ] 212. Clip handle diagram in the "insufficient media" warning (shows how many frames are repeated)
- [ ] 213. Move a cut and its transition together with one drag
- [ ] 214. Replace a transition by dropping another on it, keeping alignment and duration
- [ ] 215. Reposition the center of a transition (Center X/Y handle in the A/B preview)

## P3. Color Mode (176)

Premiere 27.0's Color Mode, which replaced the Lumetri panel workflow: the Clip Grid, Color Controls, Style modules, Custom Groups, the Color Monitor and its HUDs.

### P3.1 Color Mode: the mode and its workspace (27.0)

*Source: Adobe "Color Mode in Premiere", "Work in Color Mode", "Color Mode workflow"*

- [ ] 216. **Edit / Color mode tabs** in the app header to switch the whole UI into Color Mode
- [ ] 217. Color Mode workspace layout: Color Management, Color Controls, Clip Grid, toolbar and Color Monitor
- [ ] 218. Workspaces kept per mode: each mode has its own workspace list
- [ ] 219. Selecting the active mode tab again opens that mode's workspace menu
- [ ] 220. Mode workspace menu: Reset to Saved Layout, Save Changes to this Workspace, Save as New Workspace, Edit Workspaces
- [ ] 221. Clip Grid, Color Controls and Video Scopes panels each have horizontal and vertical orientations
- [ ] 222. Color Mode keeps the sequence playhead and selection in step with Edit mode
- [ ] 223. Warning when a sequence's color setup was set from the first clip (such as iPhone HLG) and may be wrong
- [ ] 224. Lumetri Color panel retired: Lumetri effects edited in Properties and Effect Controls only (keep for old projects)

### P3.2 Color Mode: Clip Grid

- [ ] 225. **Clip Grid** panel: every clip of the sequence as a color-accurate thumbnail with effects, in sequence order
- [ ] 226. Clip Grid flattens all video tracks into one row in record order
- [ ] 227. Superimposed clips that start at the same frame stack in track order
- [ ] 228. Disabled clips and clips on disabled tracks are left out of the grid
- [ ] 229. Current clip outlined in white, always the one under the playhead
- [ ] 230. Click a thumbnail to make it current and move the playhead to its first frame
- [ ] 231. Up and Down arrows: previous and next clip in the grid
- [ ] 232. Left and Right arrows: one frame back and forth
- [ ] 233. J-K-L shuttle in Color Mode
- [ ] 234. Row mode (single row or column) and Grid view (many rows and columns)
- [ ] 235. Drag the panel edge to resize every thumbnail in Row mode
- [ ] 236. Thumbnail size slider in Grid view
- [ ] 237. Set Clip Thumbnails: First Frame, Middle Frame or Last Frame
- [ ] 238. Show Hidden Clips button with a hidden badge
- [ ] 239. Show Metadata button: up to two lines under each thumbnail
- [ ] 240. Metadata choices: Label, Clip Name, Sequence Start Frame, Codec, Color Space, Shot Number, Track Number
- [ ] 241. Marker badge on thumbnails of clips that carry markers
- [ ] 242. Visibility badge on thumbnails
- [ ] 243. Metadata hides on its own when thumbnails get too small
- [ ] 244. Filter: All Clips, Selected, Graded, Ungraded
- [ ] 245. Filter by Label
- [ ] 246. Sort by Source, Date Created, Frame Rate, Resolution, Scene, Sequence Timecode, Clip Timecode, Name, Codec
- [ ] 247. Right-click a thumbnail: Copy, Paste grade
- [ ] 248. Right-click: Add to Selected Groups, Remove From Group, Select Group Operations
- [ ] 249. Multi-select thumbnails to build a group or compare
- [ ] 250. Clip Grid placement on the right as a column, or along the bottom or middle as a row

### P3.3 Color Mode: Color Controls and operations

- [ ] 251. **Color Controls** panel showing every control of the selected operation with no scrolling of collapsed groups
- [ ] 252. Operations area across the top of Color Controls
- [ ] 253. **Operation levels**: Clip, Custom Group and Sequence
- [ ] 254. Fixed order of operations: Clip first, then Custom Group, then Sequence
- [ ] 255. **Adjust** operations (corrective) and **Style** operations (creative)
- [ ] 256. Default **Adjust 1** clip operation on every clip
- [ ] 257. Add Operation (+) menu at each level
- [ ] 258. Rename an operation
- [ ] 259. Duplicate operations
- [ ] 260. Rearrange operations by dragging
- [ ] 261. Toggle one or more operations off and on
- [ ] 262. Reset one or more operations
- [ ] 263. Move operations to a different level
- [ ] 264. Delete operations
- [ ] 265. Only Clip operations can be keyframed, masked and tracked
- [ ] 266. Edit-mode Properties Color section drives the first Clip Adjust operation; deleting it hands control to the next one
- [ ] 267. Color Controls options: Show Labels on or off
- [ ] 268. Layout: Automatically Choose Layout, Wrapping panel (tall), Centered panel (wide)
- [ ] 269. Color Control Options: link horizontal and vertical sensitivity
- [ ] 270. Color Control Options: horizontal sensitivity
- [ ] 271. Color Control Options: lock to angle or axis
- [ ] 272. Color Control Options: directional stability
- [ ] 273. Color Control Options: sensitivity modifier key and multiplier
- [ ] 274. Color Control Options: Nudge and Shift Nudge step sizes

### P3.4 Color Mode: two-dimensional controls

- [ ] 275. Latching controls: click once to latch, drag to adjust, click again or press Return or Escape to accept
- [ ] 276. Click-and-hold drag to adjust without latching
- [ ] 277. 2D controls: vertical drag is the main adjustment, horizontal drag the secondary one
- [ ] 278. Arrow keys nudge a latched control in fine steps
- [ ] 279. Hold Option/Alt to slow the adjustment rate
- [ ] 280. Hold Shift to constrain a 2D drag to one axis
- [ ] 281. Keyboard shortcuts to latch each Adjust control
- [ ] 282. Transmit Device Playback shows the change on the external display while adjusting

### P3.5 Color Mode: Adjust operation controls

- [ ] 283. **Auto Color** button: sets global Exposure, Temperature and Tint from the frame at the playhead
- [ ] 284. Auto Color submenu: Auto Exposure only, Auto White Balance only
- [ ] 285. Auto Color works in SDR and HDR output color spaces
- [ ] 286. **Global** button targeting the whole tonal range
- [ ] 287. **Zones**: automatically analyzed Shadow zone
- [ ] 288. Zones: Highlight zone
- [ ] 289. Zones: Midtone zone
- [ ] 290. Zone-specific Exposure, Temperature, Balance and Saturation
- [ ] 291. Contrast as a 2D control: amount vertically, pivot horizontally
- [ ] 292. Shadows roll off smoothly into black with Contrast
- [ ] 293. Exposure control with Black tweak
- [ ] 294. Temperature control
- [ ] 295. Balance control (tint axis as a 2D control)
- [ ] 296. Saturation control
- [ ] 297. White Balance eyedropper
- [ ] 298. **Color Shift** group: Sat Shift, Color Shift (hue) and Lum Shift
- [ ] 299. Hue swatches to pick the color a Shift control targets
- [ ] 300. Sat/Hue/Lum Shift: vertical drag changes the value, horizontal drag widens or narrows the hue range
- [ ] 301. **Texture** control (2D)
- [ ] 302. **Sharpness** control (2D): amount vertically, threshold horizontally
- [ ] 303. Texture and Sharpness slider mode
- [ ] 304. Advanced Texture/Sharpness: Amount, Radius, Threshold

### P3.6 Color Mode: Style operations and modules

- [ ] 305. **Style Browser** with Style Presets and Modules tabs
- [ ] 306. Style preset categories with live preview in the monitor
- [ ] 307. Shift-click to add several modules at once
- [ ] 308. Swap button: replace the whole style
- [ ] 309. Add (+) button: add modules or another preset to a style
- [ ] 310. Collapse or expand one module or all modules
- [ ] 311. **Pin controls** inside a style
- [ ] 312. Replace Module from the right-click menu
- [ ] 313. Drag modules to reorder
- [ ] 314. Mute all controls of a module
- [ ] 315. Copy and paste all Style Modules
- [ ] 316. Delete all Style Modules
- [ ] 317. Save Style Preset
- [ ] 318. Manage Style Presets on disk (macOS and Windows locations)
- [ ] 319. Default **Sequence Style** operation on every new sequence
- [ ] 320. Omit video tracks from Sequence operations
- [ ] 321. Module: **Color & Contrast** (global-only Contrast, Exposure, Temperature, Balance, Saturation)
- [ ] 322. Module: **Color Shift** (Sat Shift, Color Shift, Lum Shift with hue swatches)
- [ ] 323. Module: **Contrast Kit**: Compression
- [ ] 324. Contrast Kit: Range
- [ ] 325. Contrast Kit: Highlights and Shadows
- [ ] 326. Module: **Detail** (Texture and Sharpness with Amount, Radius, Threshold)
- [ ] 327. Module: **Film Color**: Negative
- [ ] 328. Film Color: Print
- [ ] 329. Film Color: Strength
- [ ] 330. Module: **Flare**: Flare amount
- [ ] 331. Flare: Midtone Protection and Highlight Protection
- [ ] 332. Flare: Highlight Balance, Shadow Protection and Shadow Balance
- [ ] 333. Module: **Midtones**: Slope
- [ ] 334. Midtones: Compensation and Range/Pivot
- [ ] 335. Module: **Variable Vibrance** (50% default, 0-49% and 51-100% bands)
- [ ] 336. Module: **Vignette**: Amount/Feather
- [ ] 337. Vignette module: Size/Roundness and Aspect
- [ ] 338. Vignette module: Center and Angle
- [ ] 339. Vignette module: Color B/W, Softness and Opacity
- [ ] 340. Look (LUT) operation in Color Mode

### P3.7 Color Mode: Custom Groups and grade management

- [ ] 341. **Custom Groups**: one operation shared by many clips
- [ ] 342. Overlapping groups: a clip in several groups at once
- [ ] 343. Build a group from Clip Grid filter and sort results
- [ ] 344. Add a clip to a group by drag and drop
- [ ] 345. Add a clip to grouped operations by copy and paste
- [ ] 346. Remove clips from a group
- [ ] 347. Rename groups
- [ ] 348. Copy and paste of grades organized by level, operation, control group, control and zone
- [ ] 349. **Paste and Replace**
- [ ] 350. **Paste and Append**
- [ ] 351. **Paste as Clip Operations**
- [ ] 352. **Paste to Preserve Group Relationships**
- [ ] 353. Paste Grade to This Clip and Paste Grade to Selection submenus
- [ ] 354. Copy and paste operations with their keyframes
- [ ] 355. Copy a single control or zone between clips

### P3.8 Color Mode: Color Monitor and comparison

- [ ] 356. **Color Monitor** with Sequence mode and Clip mode on the time ruler
- [ ] 357. Clip mode limits the ruler to the current clip and loops it
- [ ] 358. **Solo mode**: hide overlays and composited layers to see only the current clip
- [ ] 359. Mask controls stay editable while Solo is on
- [ ] 360. RGB channel selection (view R, G or B alone)
- [ ] 361. Monitor buttons: Previous/Next Marker, Previous/Next Edit Point (clip), Play, Loop
- [ ] 362. Toggle Proxies button
- [ ] 363. **Global FX Mute** button (effects off, color management stays on)
- [ ] 364. Audio Mute button on the Color Monitor
- [ ] 365. **Add Color Reference Marker**
- [ ] 366. Comparison View of a graded clip against its ungraded original
- [ ] 367. Comparison of two clips picked in the Clip Grid
- [ ] 368. Comparison against a Color Reference Marker frame
- [ ] 369. Reference List with Show All Markers and Ignore Selection in Timeline
- [ ] 370. Remove from Comparison and Clear Pinned Reference
- [ ] 371. Swap Sides button
- [ ] 372. Drag the split edge; double-click resets it to the middle
- [ ] 373. Split Horizontal and Split Vertical buttons
- [ ] 374. Scrub the reference thumbnail to change the comparison frame

### P3.9 Color Mode: HUDs and Video Scopes panel

- [ ] 375. **Heads-Up Displays**: a scope drawn over the image for the control being adjusted
- [ ] 376. HUD Video Scope Graph picked per control
- [ ] 377. HUD Min and Max lines on Waveform and Parade HUDs
- [ ] 378. HUD Reference White line on HDR outputs
- [ ] 379. HUD Hue Angles graticule on vectorscope HUDs
- [ ] 380. HUD Texture graphs for Texture controls
- [ ] 381. Show a control's HUD without adjusting (click once without moving)
- [ ] 382. Preference: Show HUDs when using Color Controls
- [ ] 383. HUD positioning: Anchor to Program Monitor, Freeform, Anchor to Tools Tray
- [ ] 384. HUD Size and Placement
- [ ] 385. HUD Scope Opacity and Overlay Opacity
- [ ] 386. HUD Saturation setting
- [ ] 387. HUD Show number values
- [ ] 388. **Video Scopes** panel layout: Automatic, Grid, Horizontal, Vertical
- [ ] 389. Add Scopes menu: Vectorscope, Waveform Monitor, Parade, Overlay
- [ ] 390. Scope scales: 10-bit code values, Percentage, HDR nits
- [ ] 391. Video Scope Settings: Scope Opacity and Overlay Opacity

## P4. Color management, masks, Properties panel and speed (136)

Color spaces and tone mapping, the 26.0 mask redesign, AI Object Mask details, HSL and Luminance masks, Properties panel cards and the 27.0 Speed/Duration changes.

### P4.1 Color Management: color spaces and setups

*Source: Adobe "Color Management options", "Customize color setup presets", "Tone mapping in Premiere"*

- [ ] 392. Input color space: **ACEScct**
- [ ] 393. Input color space: Leica L-Log / Rec. 2020
- [ ] 394. Input color space: ARRI LogC4 / Wide Gamut 4
- [ ] 395. Input color space: Canon Log / Cinema Gamut
- [ ] 396. Input color space: Canon Log2 / Cinema Gamut
- [ ] 397. Input color space: Canon Log3 / Cinema Gamut
- [ ] 398. Input color space: DJI D-Log / D-Gamut
- [ ] 399. Input color space: Red Log3G10 / Wide Gamut
- [ ] 400. Input color space: Sony S-Log / S-Gamut
- [ ] 401. Input color space: Sony S-Log2 / S-Gamut
- [ ] 402. Input color space: Sony S-Log3 / S-Gamut3 (the non-Cine gamut)
- [ ] 403. Input color space: Fuji F-Log on a Rec. 2020 gamut (Premiere's naming) as well as F-Gamut
- [ ] 404. Input color space: DCDM X'Y'Z'
- [ ] 405. Input color space: P3-D65 HLG
- [ ] 406. Input color space: P3-D65 PQ
- [ ] 407. Standard color spaces: Rec. 601 NTSC and Rec. 601 PAL as separate choices
- [ ] 408. Scene-referred variants: Rec. 709 (Scene), Rec. 2020 (Scene), Rec. 2100 HLG (Scene), Rec. 2100 PQ (Scene)
- [ ] 409. sRGB as an override color space
- [ ] 410. Camera raw color management for ProRes RAW, ARRI, Canon, RED and Sony raw
- [ ] 411. **Wide Gamut (Tone Mapped)** color setup
- [ ] 412. Working Color Space choice: Rec. 709, Rec. 2100 PQ, Rec. 2100 HLG, ACEScct
- [ ] 413. **Output Tone Mapping** with algorithm choice
- [ ] 414. Tone mapping algorithm: Hue Preservation
- [ ] 415. Tone mapping algorithm: By Channel
- [ ] 416. Tone mapping algorithm: Max RGB
- [ ] 417. **Apply Inverse Tone Mapping and Gamut Compression** so SDR graphics are not darkened in wide-gamut sequences
- [ ] 418. **Output Gamut Compression**
- [ ] 419. **Graphics White Override** per sequence
- [ ] 420. Color Space Aware Effects setting per sequence ("Same as Project")
- [ ] 421. List of color-space-aware effects with their awareness level
- [ ] 422. Save and reuse custom color setup presets
- [ ] 423. Color setup chosen in the New Sequence dialog's Color Management tab
- [ ] 424. Turn color management off entirely (passthrough of original values)
- [ ] 425. Look LUTs applied in a color-space-aware way
- [ ] 426. Lumetri working in the sequence working space (Lumetri color space note)
- [ ] 427. Premiere and After Effects shared color management settings for round trips

### P4.2 Masks: tools and drawing (26.0 redesign)

*Source: Adobe "Redesigned Rectangle, Ellipse, and Pen tools", "Modifiers and conditions for masking", "Refining and combining masks"*

- [ ] 428. **Mask tools in the toolbar**: Rectangle Mask, Ellipse Mask, Pen Mask, Object Mask, HSL Mask, Luminance Mask (long-press group)
- [ ] 429. Draw an **unassigned** mask on a selected clip with no effect selected
- [ ] 430. Draw an effect mask when an effect is selected in Effect Controls
- [ ] 431. Ellipse Mask Tool: Shift for a perfect circle
- [ ] 432. Ellipse masks start in bounding-box mode
- [ ] 433. Rectangle Mask Tool: Shift for a square
- [ ] 434. Rectangle masks start with editable corner points
- [ ] 435. **Rounded corner** control on rectangle and pen masks
- [ ] 436. Pen Mask Tool: click for corners, click-drag for Bezier, click the first point to close
- [ ] 437. Pen masks need at least three points
- [ ] 438. Graphics Pen tool can edit mask points too
- [ ] 439. **Bounding box** on any vector mask: double-click inside to toggle
- [ ] 440. Bounding box: drag a side to scale on one axis
- [ ] 441. Bounding box: drag a corner to squash or stretch
- [ ] 442. Bounding box: scale proportionally from center
- [ ] 443. Bounding box: rotate by hovering just outside a handle
- [ ] 444. Shift-drag a mask or points to constrain to horizontal or vertical
- [ ] 445. Constrained straight lines while drawing
- [ ] 446. Add an angle point by clicking a segment
- [ ] 447. Add a Bezier point by click-dragging a segment
- [ ] 448. Alt/Option-drag to adjust one side of a Bezier handle
- [ ] 449. Shift to constrain a Bezier handle to 45 degree steps
- [ ] 450. Click a point to convert between corner and Bezier
- [ ] 451. Ctrl/Cmd-click to delete a point
- [ ] 452. Multi-select control points by clicking each
- [ ] 453. Move the whole shape by dragging inside it
- [ ] 454. Mask shape values editable both numerically and visually

### P4.3 Masks: refining, combining and managing

- [ ] 455. **Mask Blend Mode** that combines a mask with the masks above it in the stack
- [ ] 456. Any number of object and vector masks combined into one
- [ ] 457. Mask overlay: semi-transparent fill showing the mask inside
- [ ] 458. Mask overlay display choices
- [ ] 459. Feather drag handle on vector masks in the Program Monitor
- [ ] 460. **Assign to Opacity** button on a mask
- [ ] 461. **Assign to Blur** button on a mask
- [ ] 462. **Assign to Effect** by menu or by dragging the mask card onto an effect
- [ ] 463. Assigned masks nest under their effect card
- [ ] 464. Apply an existing unassigned mask to an effect later
- [ ] 465. Cut, copy, clear and paste masks
- [ ] 466. Paste masks onto other clips
- [ ] 467. Move masks between effects
- [ ] 468. Drag and drop masks between effects
- [ ] 469. Mask cards in the Properties panel (Tracker, Sharpness, Feather, Opacity, Expansion, Blend Mode, Inverted)
- [ ] 470. **Clip-level** mask adjustments after tracking (offset the whole track)
- [ ] 471. **Frame-level** mask adjustments that add a keyframe on that frame only
- [ ] 472. Path keyframes on vector masks shown and edited
- [ ] 473. Mask Transform controls (position, scale, rotation of the whole mask)
- [ ] 474. Isolated color adjustments with masks in Color Mode (Color Controls panel mask list)

### P4.4 Masks: Object Mask (AI)

*Source: Adobe "Object masking in Premiere"*

- [ ] 475. **Object Mask Tool** hover highlight: detectable objects and people light up before the click (the current tool needs a click and a GrabCut pass)
- [ ] 476. Hover preview on or off
- [ ] 477. Select by click, by Rectangle or by Lasso around the object
- [ ] 478. Rectangle/Lasso dropdown at the bottom of the Program Monitor
- [ ] 479. Add (+) and subtract (-) buttons; hold Alt/Option to flip between them
- [ ] 480. Add or remove a section by drawing around it
- [ ] 481. **Sharp** mode (binary edge)
- [ ] 482. **Smooth** mode (soft edge for hair, fur and fabric)
- [ ] 483. Sharpness control for the Smooth mode fringe
- [ ] 484. Sharpness method S-Curve: Contrast and Midpoint
- [ ] 485. Sharpness method Levels: Input Black, Input White and Gamma
- [ ] 486. **Mask Expansion** centered at 0 to grow or shrink the boundary
- [ ] 487. Object tracking through the clip with an AI tracker
- [ ] 488. Tracking quality: Faster or Better Quality, set per mask
- [ ] 489. The chosen tracking quality shown while tracking
- [ ] 490. Model download on first use with a progress indicator in the Program Monitor
- [ ] 491. Fallback detection model on older hardware
- [ ] 492. Object mask data stored in a folder next to the project
- [ ] 493. Offline object mask prompt on open: Locate, Restore all masks, Not now
- [ ] 494. "Missing mask data" state in Effect Controls with Locate and Restore
- [ ] 495. Restore regenerates a mask by replaying its selection, corrections and tracking
- [ ] 496. Restore shows an estimated time and a progress bar with mask count
- [ ] 497. Automatic cleanup of unused mask files when the project closes
- [ ] 498. Notification when mask files go missing while the project is open
- [ ] 499. Mask quality feedback button

### P4.5 Masks: tracking and color masks

*Source: Adobe "Mask tracking tools", "Create masks using HSL and Luminance"*

- [ ] 500. **Perspective** tracking for vector masks (signs and screens seen at an angle)
- [ ] 501. Track any combination of Position, Scale and Rotation (independent check boxes)
- [ ] 502. Rebuilt vector tracker on classic computer vision
- [ ] 503. Track bi-directionally button
- [ ] 504. **HSL Mask Tool**: click a color in the Program Monitor to build a mask
- [ ] 505. HSL mask refined with Hue, Saturation and Luminance range controls
- [ ] 506. **Luminance Mask Tool**: click a bright or dark area to build a mask
- [ ] 507. Luminance mask range control
- [ ] 508. Invert and combine HSL and luminance masks with other masks
- [ ] 509. HSL and luminance masks usable in Edit and Color modes
- [ ] 510. **Generative Remove** (beta): remove a masked object and fill the area
- [ ] 511. Generative Remove: regenerate or revert a removal

### P4.6 Properties panel (25.0 to 27.0)

*Source: Adobe "Edit video using the Properties panel", "About the Properties panel"*

- [ ] 512. Properties panel works on several selected clips at once
- [ ] 513. Mixed values shown when selected clips differ (Matching, Different, Absolute values)
- [ ] 514. Effect cards for every applied video effect with all its parameters
- [ ] 515. Opacity card with Blend Mode
- [ ] 516. Motion card: Position, Scale, Rotation, Anchor Point, Uniform Scale, Anti-flicker Filter
- [ ] 517. Motion card crop: Crop Left, Top, Right, Bottom
- [ ] 518. Audio effect cards: Volume (Mute, Level)
- [ ] 519. Audio effect cards: Channel Volume (Bypass, Left, Right)
- [ ] 520. Audio effect cards: Panner (Balance)
- [ ] 521. Keyframe button next to each card parameter
- [ ] 522. Smart tool suggestions in the Properties panel for new users
- [ ] 523. Properties Color section in Edit mode: Temperature with White Balance eyedropper
- [ ] 524. Rename layers from the Properties panel

### P4.7 Speed and time

*Source: Adobe "Change clip speed and duration using the Speed/Duration command" (27.0)*

- [ ] 525. Pitch control in the Speed/Duration dialog (shift pitch while stretching)
- [ ] 526. Automatic stretching algorithm choice from Audio Auto-Tagging (dialogue to Monophonic, music to Polyphonic)
- [ ] 527. Rate Stretch with live waveform update

## P5. Text-based editing, captions, graphics and templates (87)

Paper Edit, source transcripts, caption tools, graphics styling and Motion Graphics templates.

### P5.1 Text-based editing and transcripts

*Source: Adobe "Overview of text-based editing", "Create a sequence with Paper Edit" (26.5), "Edit transcripts", "Remove all instances of one speaker"*

- [ ] 528. **Paper Edit** (26.5): pick sentences or parts of sentences in a transcript and build a rough cut
- [ ] 529. Paper Edit multiple selections from different parts of the transcript
- [ ] 530. Paper Edit panel shows the selected text and the total selected duration
- [ ] 531. Paper Edit Clear button
- [ ] 532. Paper Edit Preview of the selection before building
- [ ] 533. Paper Edit "Create new sequence" from the selection
- [ ] 534. **Source transcripts**: transcribe a clip from the Project panel and read it in the Text panel
- [ ] 535. Select text in a source transcript and Insert or Overwrite that range into the sequence
- [ ] 536. Set In and Out on the Source Monitor by selecting transcript text
- [ ] 537. **Edit the sequence through its transcript**: select text and cut, copy or paste to move clips
- [ ] 538. Delete transcript text to ripple-delete that stretch of the sequence
- [ ] 539. Sequence transcript used as a navigation tool (click a word to move the playhead)
- [ ] 540. Speaker filter: show only one speaker's dialogue
- [ ] 541. Delete all dialogue of one speaker from the sequence
- [ ] 542. **Edit speakers**: rename the speakers of a transcript
- [ ] 543. Speaker labeling choice per transcription (separate speakers or not) in the Transcribe dialog
- [ ] 544. Language choice per transcription
- [ ] 545. Multichannel transcription: transcribe one chosen channel or a mix of all channels
- [ ] 546. Export a transcript to a text file
- [ ] 547. Import a corrected transcript (.txt) that only fixes spelling
- [ ] 548. Spell check of transcripts
- [ ] 549. Find and replace in the transcript
- [ ] 550. Search transcripts across all source clips and the project (not just the sequence)
- [ ] 551. Transcript export formats: TXT, CSV and SRT
- [ ] 552. Transcribe only clips in sequences, or every imported clip, as a background job with a queue
- [ ] 553. Language packs downloaded from inside the app with a progress bar
- [ ] 554. Censored word list: add words, import and export the list
- [ ] 555. Filter the transcript to censored words
- [ ] 556. Apply a bleep tone or silence to one or all censored words

### P5.2 Captions

*Source: Adobe "Create captions", "Create single-word captions" (26.3), "Translate captions", "Export captions"*

- [ ] 557. Create Captions dialog: Caption preset menu (Subtitle default and others)
- [ ] 558. Create Captions dialog: Format choice (Subtitle, CEA-608, CEA-708, Teletext, EBU Subtitle, OP-42, OP-47)
- [ ] 559. Create Captions dialog: Stream choice for formats that need it
- [ ] 560. Create Captions dialog: Style choice from saved caption styles
- [ ] 561. Create captions from a selected range of the transcript only
- [ ] 562. **Translate captions** into another language as a new caption track (Premiere uses cloud services)
- [ ] 563. Translate from the Captions tab icon, the More menu, or the track context menu
- [ ] 564. Translation progress in the Progress panel and on the track
- [ ] 565. Show several language tracks at once with the eye icons
- [ ] 566. Apply a style to every caption track after styling one
- [ ] 567. Single-word captions exported exactly as styled
- [ ] 568. Split caption at the playhead
- [ ] 569. Merge selected captions
- [ ] 570. Shift all captions in time
- [ ] 571. Caption find and replace
- [ ] 572. Spell check in captions
- [ ] 573. Export captions as plain TXT
- [ ] 574. Export captions as CSV
- [ ] 575. Import a caption file by dragging it onto the timeline
- [ ] 576. Caption tracks for teletext and open captions with their own safe areas

### P5.3 Graphics, titles and text styles

*Source: Adobe "Create linked and track styles", "Check spelling", "Use color fonts", "Create source graphics", "Create credit rolls"*

- [ ] 577. **Style usage indicators**: how many graphics or caption tracks use a style
- [ ] 578. Usage indicator jumps to the first graphic or caption track using the style
- [ ] 579. Style dropdown entries list sequence, track, timecode and layer count
- [ ] 580. Save a style to **Local Styles** for use in other projects
- [ ] 581. Save a style to the project as a Project panel item
- [ ] 582. Style thumbnails in the Linked/Track style dropdown
- [ ] 583. Redefine a linked or track style from the current text
- [ ] 584. **Spell check** for graphics: Edit > Spelling > Check Spelling
- [ ] 585. Spell Check Settings: language
- [ ] 586. Learn and Forget words in the OS dictionary
- [ ] 587. Red underline on misspelled words with right-click suggestions
- [ ] 588. **Graphics tab** in the Text panel: every text layer of the sequence in one editable list
- [ ] 589. Find and replace text across all graphics
- [ ] 590. **Color fonts** (OpenType SVG/COLR) rendered in color
- [ ] 591. Emoji picker for titles
- [ ] 592. **Source Graphics**: upgrade Legacy Titler titles to editable graphics
- [ ] 593. Credit roll **Soften** option
- [ ] 594. Credit roll Document View: a scroll bar in the Program Monitor to scroll through the roll
- [ ] 595. Credit roll speed shown and set as a speed value
- [ ] 596. Gradient fill on text and shapes: solid, linear or radial with stops
- [ ] 597. Gradient angle and stop opacity on graphics
- [ ] 598. Pen tool shapes for graphics: open paths and straight lines
- [ ] 599. Stroke style options (dash, line cap, line join) on shapes
- [ ] 600. Stroke and background styles saved in linked styles
- [ ] 601. Markers in the Effect Controls panel timeline to time graphic animations

### P5.4 Motion Graphics templates

*Source: Adobe "Data-driven Motion Graphics templates", "Media Replacement", "Organize Motion Graphics templates"*

- [ ] 602. Open Adobe **.mogrt** files (After Effects and Premiere authored)
- [ ] 603. Export a graphic as .mogrt with all layers, effects and keyframes
- [ ] 604. **Data-driven templates**: map a CSV or TSV spreadsheet to template fields
- [ ] 605. Data types per column: Text, Color, Number
- [ ] 606. Unmapped Number fields as hot-text sliders, Color fields as hex with a swatch
- [ ] 607. Mapped fields shown as labels and locked
- [ ] 608. Charts (bar and line) driven by the spreadsheet
- [ ] 609. **Media Replacement** fields: swap a placeholder image or video inside a template
- [ ] 610. Template libraries: add, move and copy templates between locations
- [ ] 611. Keywords on templates for search
- [ ] 612. Sort templates by name, date or type in the Graphics Templates panel
- [ ] 613. Template thumbnails animate on hover
- [ ] 614. Templates with Essential Properties groups shown collapsed

## P6. Audio (54)

Global Mute, Enhance Audio v2, channel routing, metering details and generative audio.

### P6.1 Audio added in 25.5 to 27.0

*Source: Adobe "Global mute" (26.2), "Apply Enhance Audio to clips" (27.0), "Automatically duck audio" (27.0), "Live waveform editing", "What's new"*

- [ ] 615. **Global Mute** (26.2): Mute All Audio without touching clip or track settings
- [ ] 616. Global Mute: Mute Source Monitor only
- [ ] 617. Global Mute: Mute Program Monitor only
- [ ] 618. **Enhance Audio** (27.0) dialogue controls: Dialogue Volume
- [ ] 619. Enhance Audio: Enhancement amount
- [ ] 620. Enhance Audio: Reverb reduction amount
- [ ] 621. Enhance Audio: separate volume for music, ambience and sound effects found under the dialogue
- [ ] 622. Enhance Speech model choice: V1 on-device with source separation, V2 cloud
- [ ] 623. Edit an enhanced clip later (settings stay live)
- [ ] 624. **Split enhanced audio into separate clips** (dialogue, music, ambience, effects stems)
- [ ] 625. **Separate Crosstalk** (27.0 Firefly version): split two overlapping speakers on one mixed track into separate stems
- [ ] 626. Auto Ducking **Auto-update keyframes**: ducking redraws as I add, trim or mute clips
- [ ] 627. Waveforms drawn live on the timeline while recording a voice-over or mixer pass (27.0)
- [ ] 628. Show waveform while copying a clip (Alt-drag)
- [ ] 629. Waveform follows trim, roll, ripple, rate stretch, slip and slide live
- [ ] 630. Multithreaded audio conform and peak file building
- [ ] 631. Track mute and solo shortcuts that act on the targeted tracks (25.5)
- [ ] 632. Match Source export takes the source's audio channels and sample rate
- [ ] 633. Automatic downmix with a warning when the export format can't hold the source channel layout
- [ ] 634. Audio waveforms beside the video in the Source Monitor (26.2)

### P6.2 Audio routing, metering and mixing details

*Source: Adobe "Channelize effects", "Pan or balance an adaptive track", "Assign multiple audio channels", "Edit Loudness Meter settings"*

- [ ] 635. **Channelize effects**: Re-map button next to an effect's Channel Map
- [ ] 636. Request Layout dialog: pick the input type
- [ ] 637. Custom channel layout: assign and edit channel labels, add or remove channels
- [ ] 638. Save a custom channel layout as a preset
- [ ] 639. **Track Output Assignment** matrix for adaptive and multichannel tracks
- [ ] 640. Direct Output Assignment button on each mixer strip with the current mapping as labels
- [ ] 641. Map source audio channels automatically on import (preset per channel layout)
- [ ] 642. Map sequence channels to audio hardware output channels
- [ ] 643. Loudness Meter presets based on broadcast standards (EBU R128, ATSC A/85, streaming)
- [ ] 644. Loudness Meter Maximum True Peak setting colors the meter's red region
- [ ] 645. Loudness Meter channel map view showing in and out channels
- [ ] 646. Audio Clip Mixer automation modes: Touch and Latch writing clip keyframes
- [ ] 647. Copy and move track effects between mixer slots by dragging
- [ ] 648. Merged clips built with the audio clip's timecode (Use Audio Timecode)
- [ ] 649. Edit metadata of merged clips in the Metadata panel
- [ ] 650. Trim merged clips with gaps (component clip rules)
- [ ] 651. **Multi-clip link** edited in the Source Monitor
- [ ] 652. Remix: number of variations offered
- [ ] 653. Remix: segment length control
- [ ] 654. Remix: preserve a section by splitting the clip first
- [ ] 655. Remix: verification view of where the cuts and crossfades landed

### P6.3 Generative audio (27.0, Adobe Firefly)

*Source: Adobe "Generate music overview", "Add generated sound effects", "Add generated soundscape"*

- [ ] 656. **Generate Music**: select a timeline range and describe the music
- [ ] 657. Generate Music: Video to prompt (suggest a prompt from the clip above)
- [ ] 658. Generate Music: Enhance prompt
- [ ] 659. Generate Music: tempo setting
- [ ] 660. Generate Music: Loop option
- [ ] 661. Generate Music: compare variations against the picture
- [ ] 662. Generate Music: refine and regenerate
- [ ] 663. Generate Music: generation history
- [ ] 664. Generated music lands as a normal audio clip
- [ ] 665. **Generate Sound Effects** from a text prompt into a selected range
- [ ] 666. **Generate Soundscape**: analyze the video and build ambience and effect layers
- [ ] 667. Soundscape layers placed on separate audio tracks
- [ ] 668. Royalty-free, commercially safe output labeling

## P7. AI Assistant, generative media and search (110)

The AI Assistant panel, the Generative Media Tool, Generative Extend, Media Intelligence search and the Sequence Index panel. Most of the generative items run on Adobe Firefly, so building them here means picking a model I can run or call myself.

### P7.1 AI Assistant panel (27.0 beta)

*Source: Adobe "Premiere AI Assistant overview", "Add references to AI Assistant prompts", "Customize AI Assistant with skills", "Premiere AI Assistant FAQs" (Nov 2026)*

- [ ] 669. **AI Assistant panel** (Window > AI Assistant): a chat agent that runs multi-step edits in the open project
- [ ] 670. Prompt bar at the bottom of the panel with the conversation above
- [ ] 671. Sample prompts shown in an empty chat
- [ ] 672. New chat button
- [ ] 673. Chat tabs along the top of the panel to switch conversations
- [ ] 674. Chat history menu in the panel header
- [ ] 675. Chats stored with the project and listed only when that project is open
- [ ] 676. Assistant work runs in the background while I keep editing
- [ ] 677. Expandable **Reasoning** on each response: plan, steps, tools and models used
- [ ] 678. Assistant edits land in the normal Undo and History stacks
- [ ] 679. Undo button that resets everything the last conversational turn changed
- [ ] 680. **Permission mode**: Always ask permission
- [ ] 681. Permission mode: Only ask before disk and generative actions
- [ ] 682. Permission mode: Never ask permission
- [ ] 683. Assistant scratchpad folder on disk for working files (captions, intermediate renders)
- [ ] 684. Never changes the workspace layout or opens panels by itself
- [ ] 685. **References**: attach a TXT, PDF, PNG or JPG file to a prompt
- [ ] 686. Paste selected Project panel items as references in a prompt
- [ ] 687. Paste selected timeline clips as references in a prompt
- [ ] 688. **Custom skills**: SKILL.md files with name and description frontmatter in a per-skill folder
- [ ] 689. Skills menu and Open Skills folder button
- [ ] 690. Run a skill with /skill-name in the prompt or pick it from the prompt bar
- [ ] 691. Assistant picks relevant skills on its own during a chat
- [ ] 692. Thumbs up and thumbs down plus a feedback form on each response
- [ ] 693. Task: create and organize bins from a prompt
- [ ] 694. Task: move and rename clips (for example by scene and take)
- [ ] 695. Task: apply color labels by rule
- [ ] 696. Task: generate transcripts for selected media
- [ ] 697. Task: **detect slates** and read scene and take
- [ ] 698. Task: add markers from a description
- [ ] 699. Task: build a stringout from selected clips
- [ ] 700. Task: build a rough assembly on a new timeline
- [ ] 701. Task: create caption files
- [ ] 702. Task: add effects and reframe footage
- [ ] 703. Task: create masks from a description
- [ ] 704. Task: apply a color grade from a description
- [ ] 705. Admin switch to turn the assistant off for an organization

### P7.2 Generative Media Tool (26.5 to 27.0)

*Source: Adobe "Generate media with Generative Media Tool", "Generative Media Tool overview" and FAQ*

- [ ] 706. **Generative Media Tool** in the Tools panel: drag a range on a track to generate into it
- [ ] 707. Generative task bar that opens over the selected range
- [ ] 708. Task bar More options: Pin bar position, Reset bar position, Reset to defaults
- [ ] 709. Generate video from a text prompt into the range
- [ ] 710. Video model choice from a Model dropdown (Firefly and partner models)
- [ ] 711. Per-model settings: resolution, aspect ratio, seed, duration
- [ ] 712. Advanced settings panel per model
- [ ] 713. First frame reference taken from the sequence
- [ ] 714. First frame plus Last frame to generate a transition between two shots
- [ ] 715. Extra reference frames from the project for style and continuity
- [ ] 716. Generate audio with the video (Audio toggle) where the model supports it
- [ ] 717. Estimated generative credit cost shown before Generate
- [ ] 718. Generate, review in place, edit the prompt and generate again
- [ ] 719. Generate images into a video track range
- [ ] 720. Image model choice with resolution and aspect ratio
- [ ] 721. Reference images for image models
- [ ] 722. Gemini image models: Google Search grounding toggle
- [ ] 723. Generate sound effects into an audio track range
- [ ] 724. Audio type picker: Sound effects, Music, Soundscape
- [ ] 725. Generated media added as normal clips and project items
- [ ] 726. Generated files saved in the Captured and Generated scratch disk
- [ ] 727. Generated items marked so Content Credentials can follow them
- [ ] 728. **Sync to Video** button in Generate Sound Effects to time the effect to the picture
- [ ] 729. Record a vocal audio guide that shapes a generated sound effect
- [ ] 730. Live sampling preview while a generation runs
- [ ] 731. Placeholder clip on the timeline while a generation runs, removed on cancel
- [ ] 732. Image References bin that collects reference images used in generations
- [ ] 733. **Generative History** listing past generations with their prompts and reference frames
- [ ] 734. Generative credit balance shown from the header bar account icon
- [ ] 735. Range selection blocked on track types a model can't fill (5.1 tracks)
- [ ] 736. Range selection that plays well with Extract edits
- [ ] 737. Project Manager collects generated and extended media from the Captured and Generated folder
- [ ] 738. **Import from Firefly Boards** as a ready sequence in selection order
- [ ] 739. Import media generated in Adobe Firefly

### P7.3 Generative Extend (Adobe Firefly)

*Source: Adobe "Generative Extend overview" and FAQ*

- [ ] 740. **Generative Extend tool**: drag a clip's start or end to add generated frames
- [ ] 741. Extend audio clips (ambience and room tone, not dialogue or music)
- [ ] 742. Generate missing transition frames when the clip has no handle (27.0)
- [ ] 743. Source support from 360p to 4K UHD at any aspect ratio
- [ ] 744. Interlaced and non-square pixel sources extended as progressive square-pixel frames
- [ ] 745. Extensions over 30 fps generated at 30 fps; 8-bit SDR output
- [ ] 746. Dialogue muted in the extension; music clips not eligible
- [ ] 747. Generated part combined with the original as a new project item (H.264 MP4 or WAV)
- [ ] 748. Visible marker on the generated part of a clip
- [ ] 749. AI Models preferences page with the generative AI user guidelines link

### P7.4 Media Intelligence and the Search panel

*Source: Adobe "Media intelligence and the Search panel", "Search for similar visuals", "Search for audio using media intelligence", "Manage Media Intelligence metadata"*

- [ ] 750. **Search panel** opened from the magnifying glass at the top right of the main window
- [ ] 751. Search scope menu: Everything, Visuals, Audio, Metadata, Text
- [ ] 752. **Visual search** in natural language over all project video (semantic, not tags)
- [ ] 753. Visual results point at the matching section of a clip; several results per clip
- [ ] 754. Double-click a result to load that section in the Source Monitor
- [ ] 755. Drag a search result to the timeline
- [ ] 756. **Search Similar Frames** from the Program Monitor context menu
- [ ] 757. **Audio search**: find a described sound across clips
- [ ] 758. Transcript results grouped apart from visual results
- [ ] 759. Marker search by name, comment or color with jump to position (26.0)
- [ ] 760. Media Intelligence analysis job shown in the Progress panel
- [ ] 761. Media Intelligence index file per project
- [ ] 762. Analysis on the NPU or GPU when available
- [ ] 763. Turn media analysis on or off per project
- [ ] 764. Re-analyze selected clips

### P7.5 Sequence Index panel (26.0)

*Source: Adobe "Navigate timelines with Sequence Index"*

- [ ] 765. **Sequence Index panel** (Window > Sequence Index): every clip of the sequence as a table row
- [ ] 766. Search field across all columns
- [ ] 767. Filter: offline media
- [ ] 768. Filter: flash frames
- [ ] 769. Filter: transitions
- [ ] 770. Filter: clips with effects
- [ ] 771. Filter by label color
- [ ] 772. Filter by media type and clip status
- [ ] 773. **Flash frames** shown in red text
- [ ] 774. Flash frame detection rule (clips shorter than a set frame count)
- [ ] 775. Click a row to move the playhead to that clip
- [ ] 776. Sort by any column
- [ ] 777. Drag column headers to reorder; order kept across sessions
- [ ] 778. Export the filtered table to CSV with a column picker

## P8. Collaboration and round trips (77)

Productions and project locking (these work on local and shared storage), then the Adobe cloud pieces: Team Projects, Frame.io, Libraries, Stock, Dynamic Link and plug-ins. My main TODO marks most cloud items `[-]`; I list them so the gap is complete.

### P8.1 Productions (local and shared storage, no cloud needed)

*Source: Adobe "About Productions", "Configure Productions settings", "Change project lock status in a Production", "How clips, markers and labels work in a Production", "Move clips and sequences between projects"*

- [ ] 779. **Productions**: a folder of linked projects that act as one job
- [ ] 780. New Production command that creates the Production folder
- [ ] 781. **Production panel** (Window > Production) listing every project of the Production
- [ ] 782. Folders inside the Production panel mirrored as folders on disk
- [ ] 783. Add existing projects to a Production by dropping them in its folder
- [ ] 784. Production settings shared by every project (renderer, scratch disks, color)
- [ ] 785. Production scratch disk paths relative to the Production folder
- [ ] 786. Media referencing across projects: a sequence clip points to its source clip in another project
- [ ] 787. No duplicate master clips when a sequence moves between projects
- [ ] 788. Markers on a source clip follow the read/write state of its owning project
- [ ] 789. Move clips and sequences between projects by dragging onto a project name
- [ ] 790. Copy clips across projects with references kept
- [ ] 791. Find the source clip of a sequence clip in another project (Reveal in Project across projects)
- [ ] 792. Refresh one project or all projects to pull another editor's saved changes
- [ ] 793. Notification when someone saves a project I have open read-only
- [ ] 794. Several projects open at once, each closed with no memory cost
- [ ] 795. Production-wide Search across all projects
- [ ] 796. Convert an existing project into a Production

### P8.2 Project locking

*Source: Adobe "Change project lock status in Production", Collaboration preferences*

- [ ] 797. **Enable project locking** preference
- [ ] 798. User name shown to others when I hold a project lock
- [ ] 799. Lock states: Open Read/Write (green pen), Open Read Only, Closed
- [ ] 800. Red lock icon when another editor holds the lock, with their name
- [ ] 801. Toggle Read/Write and Read Only from the Project panel lock icon
- [ ] 802. Read-only projects still allow Source Monitor edits into another project, playback and export
- [ ] 803. Open a project read-only from the File menu
- [ ] 804. Read-only state shown on the Project panel tab
- [ ] 805. Import Workspaces from Projects toggle in Window > Workspaces

### P8.3 Team Projects (Adobe cloud)

*Source: Adobe "About Team Projects", "Sequence locking", "Visual cues during collaboration", "View versions of a Team Project", "Offline editing and cloud sync status". Needs an Adobe account and Adobe's service.*

- [ ] 806. New Team Project with invited collaborators
- [ ] 807. Invite individuals or groups; remove collaborators
- [ ] 808. Online collaborator list with presence status
- [ ] 809. **Sequence locking**: editing a sequence locks it to me; others get view-only
- [ ] 810. Publish changes with a note to unlock the sequence
- [ ] 811. Update available badge when a collaborator publishes
- [ ] 812. Asset status icons: white pen for editing, down arrow for update
- [ ] 813. Cloud sync icon in the header bar with last-synced tooltip
- [ ] 814. Offline editing with sync on reconnect
- [ ] 815. Auto Save History and Browse Versions in the Media Browser
- [ ] 816. Team Project Versions dialog and a Versions slider
- [ ] 817. Create a new Team Project from an older version
- [ ] 818. Archive, restore and delete archived Team Projects
- [ ] 819. Convert a project to a Team Project
- [ ] 820. Linked Team Projects for Productions-style splitting
- [ ] 821. Unlimited relink path history in Team Projects

### P8.4 Frame.io review

*Source: Adobe "Share for review with Frame.io", "Import comments as markers", "Add comments on shared projects", Frame.io V4 panel (25.6). Needs a Frame.io account.*

- [ ] 822. **Frame.io V4 panel** (Window > Frame.io > Frame.io V4)
- [ ] 823. Share for review from the header Share button: pick a Frame.io location and preset, upload the sequence
- [ ] 824. Shared review link for reviewers
- [ ] 825. Frame-accurate reviewer comments and annotations shown in the panel
- [ ] 826. Click a comment to jump to its frame
- [ ] 827. Link Playheads between the Frame.io player and the timeline
- [ ] 828. Purple badge on media linked to my sequence
- [ ] 829. Import comments as timeline markers with author and time
- [ ] 830. Reply, resolve and delete comments from the panel
- [ ] 831. Upload media to Frame.io from the Project panel
- [ ] 832. Camera to Cloud media arriving in the project
- [ ] 833. Workfront integration for review status

### P8.5 Creative Cloud Libraries and Adobe Stock

*Source: Adobe "About Creative Cloud Libraries", "Add looks to a library", "Add assets from Adobe Stock"*

- [ ] 834. **Libraries panel** with shared libraries
- [ ] 835. Save a Lumetri look to a library and apply it elsewhere
- [ ] 836. Graphics, colors, character styles and templates from libraries
- [ ] 837. Share a library and join a shared library
- [ ] 838. Adobe Stock search and licensing from the Libraries panel
- [ ] 839. Watermarked Stock previews replaced by licensed files in place

### P8.6 Round trips with other Adobe apps

*Source: Adobe "Work with Photoshop and Premiere", "Edit Premiere audio clips in Audition", "Create a dynamically linked composition"*

- [ ] 840. **Dynamic Link**: replace clips with an After Effects composition
- [ ] 841. Import an After Effects composition as a live clip
- [ ] 842. Make a linked composition offline and relink it
- [ ] 843. Copy clips from Premiere and paste into After Effects as layers
- [ ] 844. **Edit in Adobe Audition**: clip
- [ ] 845. Edit in Adobe Audition: whole sequence as a multitrack session with video
- [ ] 846. Edit in Adobe Photoshop for stills, with automatic update
- [ ] 847. New Photoshop file sized to the sequence (File > New > Photoshop File)
- [x] 848. Import a layered PSD as a sequence
- [x] 849. Import a layered PSD as merged, single layer or individual layers dialog
- [ ] 850. PSD layer comps chosen at import

### P8.7 Plug-ins

*Source: Adobe "Install plug-ins and extensions", "Plug-ins"*

- [ ] 851. **VST3** audio plug-ins
- [ ] 852. Audio plug-in manager entry for VST3 folders
- [ ] 853. Third-party video effect plug-in API (OpenFX as the open counterpart)
- [ ] 854. UXP extensions panel framework for scripted panels
- [ ] 855. Scripting API for automation (Premiere's UXP API)

## P9. Export, streaming and output (60)

Export overlay details, Content Credentials, smart rendering, SRT streaming, video output cards, social publishing and Media Encoder queue features.

### P9.1 Export overlays (details still missing from my Effects section of Export)

*Source: Adobe "Add a visual watermark during export"*

- [ ] 856. Image overlay **Absolute Sizing**: size in pixels instead of a percent of frame height
- [ ] 857. Text overlay **Prefix** field
- [ ] 858. Text overlay **Suffix** field
- [ ] 859. Text overlay Format: Prefix and Suffix Only
- [ ] 860. Text overlay Format: Source File Name
- [ ] 861. Text overlay Format: Source File Name (Without Extension)
- [ ] 862. Text overlay Format: Output File Name
- [ ] 863. Text overlay Format: Output File Name (Without Extension)
- [ ] 864. Text overlay Offset X/Y
- [ ] 865. Timecode overlay Time Source: Media File (the source clip's own timecode)
- [ ] 866. Timecode overlay Offset X/Y
- [ ] 867. Timecode overlay with frame count instead of timecode
- [ ] 868. Overlays saved as part of a custom export preset

### P9.2 Content Credentials (C2PA) on export

*Source: Adobe "Export videos with Content Credentials"*

- [ ] 869. **Content Credentials** section in Export settings
- [ ] 870. Automatic credentials when AI-generated or AI-edited media falls inside the export range
- [ ] 871. Opt-in identity credentials: verified name
- [ ] 872. Opt-in: linked social media accounts
- [ ] 873. Opt-in: generative AI training preference
- [ ] 874. "Content Credentials: Applied" line in the Output summary
- [ ] 875. C2PA manifest written into MP4 and MOV exports
- [ ] 876. Credentials kept through Media Encoder queue jobs

### P9.3 Smart rendering and render options

*Source: Adobe "Smart rendering supported formats", release notes 26.5 (XAVC-I smart rendering)*

- [ ] 877. **Smart rendering**: export untouched segments by copying the encoded frames when the sequence and export codecs match
- [ ] 878. Smart rendering for ProRes
- [ ] 879. Smart rendering for DNxHD/DNxHR MXF and MOV
- [ ] 880. Smart rendering for XAVC Intra Class 100 and Class 300
- [ ] 881. Smart rendering for AVC-Intra and XDCAM HD
- [ ] 882. Smart-rendered preview files reused for export of matching codecs
- [ ] 883. Render bar state for segments that will smart render

### P9.4 SRT streaming

*Source: Adobe "Overview of Secure Reliable Transport", "SRT modes", "SRT settings", "Enable SRT stream"*

- [ ] 884. **Adobe SRT** transmit device: stream the Program or Source Monitor over SRT
- [ ] 885. Video Stream and Audio Stream columns for SRT in Playback preferences
- [ ] 886. SRT mode: Listener
- [ ] 887. SRT mode: Caller
- [ ] 888. SRT mode: Rendezvous
- [ ] 889. Stream ID (Caller mode only)
- [ ] 890. Address field
- [ ] 891. Port field
- [ ] 892. Passphrase (10 to 79 characters) for an encrypted stream
- [ ] 893. Latency in milliseconds
- [ ] 894. Quality Settings to trade bandwidth for picture
- [ ] 895. Streaming indicator in the monitor while a client is connected

### P9.5 External video output

*Source: Adobe "Display video on a second monitor", "Previewing on a television monitor", Playback preferences*

- [ ] 896. Blackmagic DeckLink output on Linux (Desktop Video SDK)
- [ ] 897. AJA output
- [ ] 898. NDI output of the Program Monitor

### P9.6 Social and publishing

*Source: Adobe "Export videos for social media channels", "Best practices for exporting video for social media"*

- [ ] 899. Publish to YouTube from Export mode (title, description, privacy, playlist, thumbnail)
- [ ] 900. Publish to Vimeo
- [ ] 901. Publish to TikTok
- [ ] 902. Publish to X
- [ ] 903. Publish to Facebook pages
- [ ] 904. Publish to Behance
- [ ] 905. Upload progress and published link in the Progress panel
- [ ] 906. Social account sign-in managed in Export mode

### P9.7 Media Encoder queue features

*Source: Adobe "Export directly to Adobe Media Encoder", "Preset Manager overview"*

- [ ] 907. **Watch folders**: drop files into a folder and they encode with a set preset
- [ ] 908. Queue panel with several outputs per source
- [ ] 909. Parallel encoding of queue items
- [ ] 910. Encode log with per-item duration and errors
- [ ] 911. Post-encode actions (open folder, copy to location, shut down)
- [ ] 912. Ingest and transcode on import in the background while editing
- [ ] 913. **Preset Manager**: import and export .epr preset files
- [ ] 914. Preset groups and favorites in the Preset Manager
- [ ] 915. Preset Browser search

## P10. Formats, cameras and hardware (46)

Camera raw formats, still and legacy formats, and platform or GPU work.

### P10.1 Camera raw and camera formats

*Source: Adobe "What's new" 25.x to 27.0, release notes 26.5 and 27.0, "Supported file formats"*

- [ ] 916. **ARRIRAW** (.ari) decode with ARRI debayer settings
- [ ] 917. **ARRICORE** media from ALEXA 35 Xtreme without transcoding
- [ ] 918. ARRIRAW HDE (.arx) decode
- [ ] 919. **ProRes RAW** decode
- [ ] 920. ProRes RAW source settings on the timeline: ISO, exposure offset, color temperature, tint
- [ ] 921. **Canon Cinema RAW Light** (.crm) decode, including EOS C50, R6 Mark III, R6 V and C400 files
- [ ] 922. Canon RAW source settings (ISO, white balance, color space)
- [ ] 923. **Sony X-OCN** (LT, ST, XT) decode, including BURANO V3 5.8K anamorphic and 3.8K Super 35
- [ ] 924. Sony FX5 X-OCN LT, C1 and C2
- [ ] 925. Sony RAW source settings (ISO, white balance, gamma)
- [ ] 926. **CinemaDNG** image sequences
- [ ] 927. Phantom Cine (.cine)
- [ ] 928. Nikon N-RAW
- [ ] 929. RED R3D: source settings panel on the timeline (ISO, Kelvin, tint, exposure, IPP2 output transform)
- [ ] 930. Blackmagic RAW source settings panel (ISO, white balance, exposure, gamma)
- [ ] 931. Camera raw settings applied to many clips at once
- [ ] 932. RED and BRAW decoders bundled so they work without me setting SDK paths

### P10.2 Still image and other formats

- [x] 933. **Photoshop PSD** import (flattened)
- [x] 934. PSD import as layers, as a sequence, or merged (Import Layered File dialog)
- [ ] 935. **Illustrator AI and EPS** import, rasterized at import size
- [ ] 936. **HEIF/HEIC** in the folder import and media browser lists (the Import dialog already lists .heic)
- [ ] 937. **AVIF** stills
- [ ] 938. **JPEG XL** stills
- [ ] 939. 16-bit PNG decoded at full depth
- [ ] 940. Targa (.tga) and ICO import
- [ ] 941. DV and HDV (.dv, .m2t) streams
- [ ] 942. DVD VOB import
- [ ] 943. XDCAM and P2 card structures read as clips with spanned files joined
- [ ] 944. Sony XAVC S, XAVC HS and XAVC-I card structures
- [ ] 945. WMA audio
- [ ] 946. Broadcast WAV (BWF) timecode read from the bext chunk
- [ ] 947. Core Audio Format (.caf) import

### P10.3 Hardware and platform

*Source: Adobe technical requirements 26.x and 27.0, "Hardware accelerated decoding and encoding", "Set up Premiere for DirectX HDR"*

- [ ] 948. **Windows on ARM** native build
- [ ] 949. Linux ARM64 build (aarch64)
- [ ] 950. Hardware 4:2:2 10-bit decode for H.264 and HEVC (NVIDIA Blackwell NVDEC)
- [ ] 951. Hardware decode of H.264 and HEVC in MXF
- [ ] 952. Intel Quick Sync decode and encode on Linux (QSV/oneVPL)
- [ ] 953. On-device AI features accelerated on NVIDIA TensorRT
- [ ] 954. On-device AI features accelerated on an NPU
- [ ] 955. System Compatibility Report at launch with a minimum GPU memory check
- [ ] 956. Alert when the OS falls below the minimum supported version
- [ ] 957. **HDR UI and monitors on Linux** (Wayland color management, PQ output to an HDR display)
- [ ] 958. DirectX HDR on Windows: HDR in the Source and Program Monitors
- [ ] 959. Extended Dynamic Range monitoring on macOS (EDR)
- [ ] 960. HDR sequence working spaces (Rec. 2100 PQ, Rec. 2100 HLG) for sequences, not only for media
- [ ] 961. Lumetri HDR White, HDR Specular and HDR Range in an HDR sequence

## P11. Projects, timeline, touch and accessibility (42)

Relinking, several open projects, 26.x and 27.0 timeline preferences, Search panel extras, touch input, accessibility and diagnostics.

### P11.1 Relinking and project handling

*Source: Adobe "Relink offline media automatically" (26.0), release notes 26.5 and 27.0*

- [ ] 962. Historical path tracking: current path plus two earlier paths per media file
- [ ] 963. Two-pass search: project folder and subfolders, then the parent folder
- [ ] 964. Cross-platform relink (Windows drive letters to Linux and macOS mount paths)
- [ ] 965. Link Media dialog context menu: Locate, Make Offline, Reset
- [ ] 966. Relink to a file with fewer audio channels handled without orphan clips (Fewer Audio Channels dialog)
- [ ] 967. **Several projects open at once**, each with its own Project panel tab
- [ ] 968. Drag items between open projects
- [ ] 969. Close one project while others stay open
- [ ] 970. Adobe Stock previews with a cart icon to license in place

### P11.2 Timeline and trim (26.x to 27.0)

*Source: Adobe release notes 26.5 and 27.0*

- [ ] 971. **Live Ripple Edit** preference: turn off live timeline updates so a ripple trim applies on mouse release
- [ ] 972. Matching Trim preference to stop dynamic timeline updates during ripple trims
- [ ] 973. Timeline preference for **automatic track creation** when an edit needs a new track
- [ ] 974. Selection Follows Playhead button on the timeline header
- [ ] 975. Rounded clip corners and refreshed clip styling in the timeline (26.0 UI)
- [ ] 976. Separator lines between caption, video and audio content views drawn once
- [ ] 977. Generative Extend stripes over the generated part of a clip
- [ ] 978. Insufficient media warning drawn on a transition that repeats frames

### P11.3 Search panel extras

*Source: Adobe release notes 26.0, 26.3*

- [ ] 979. Search panel size slider for thumbnails, waveforms and transcript text
- [ ] 980. Make a subclip from a marker result in the Search panel
- [ ] 981. Search panel results update when transcribed clips leave the sequence
- [ ] 982. Voice Activity Detection model before speech-to-text for cleaner transcripts

### P11.4 Touch input

*Source: Adobe "Control Premiere through touch and gesture", "Use thumbnail controls in the Project panel"*

- [ ] 983. **Thumbnail controls** on Icon View clips: Frame Step, Shuttle, In and Out buttons
- [ ] 984. Shuttle button doubles speed up to 32x; drag for 1x to 32x
- [ ] 985. Drag on the In or Out button to scrub and set the point
- [ ] 986. "Thumbnail controls for all pointing devices" in the Project panel menu
- [ ] 987. One-finger tap to select and drag clips to the timeline or Program Monitor
- [ ] 988. Two-finger scroll in panels with scroll bars
- [ ] 989. Two-finger scrub in Icon View and the Program Monitor
- [ ] 990. Touch-only edits make overwrite edits

### P11.5 Accessibility

*Source: Adobe "Accessibility overview", "Navigate Premiere using the keyboard", "Screen reader, screen magnifier and OS accessibility support"*

- [ ] 991. **Screen reader** names and roles on buttons, fields and panels (Qt Accessible properties)
- [ ] 992. Panel focus ring that follows keyboard panel cycling
- [ ] 993. Dialogs fully usable with Tab, arrow keys and Enter
- [ ] 994. Ctrl+Tab moves focus to the category list in dialogs with one (Preferences, Keyboard Shortcuts)
- [ ] 995. Follows the desktop high-contrast setting
- [ ] 996. Follows the desktop text scale and cursor size
- [ ] 997. Screen magnifier friendly focus tracking
- [ ] 998. Audio description track on export (a second audio stream flagged as descriptive)
- [ ] 999. Reduce motion setting for UI animations

### P11.6 Updates and diagnostics

*Source: Adobe "Best practices for updating Premiere", technical requirements, release notes*

- [ ] 1000. GPU detection that avoids falling back to software rendering, with a notice when it does
- [ ] 1001. Feedback and bug report form inside the app with logs attached
- [ ] 1002. Beta channel next to the release build with its own preferences
- [ ] 1003. Long-term support build line with security fixes only
