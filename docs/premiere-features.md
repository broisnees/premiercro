# Premiere Pro feature inventory (24.x / 25.x baseline)

Implementation checklist for premiercro. Target is Premiere Pro 2024 (24.x) and 2025 (25.x), the Windows build. Shortcuts use Ctrl/Alt.

## Conventions

- **[D]** confirmed in an Adobe help page I fetched (see Sources).
- **[U]** from my knowledge of the 24.x/25.x app, not confirmed in a fetched doc. Verify before relying on exact wording or defaults.
- **Core** marks what matters for a first usable editor.
- Version drift. Adobe's help site now documents "Premiere" 26.x and 27.x (2026). Relevant changes after 25.x, noted where they apply:
  - 25.0: many Essential Graphics editing controls moved to a new **Properties** panel [D].
  - 26.0: Effects panel reorganized into task-based categories, about 90 former Film Impact effects and transitions added, older ones moved to a Legacy folder, some marked Obsolete or Removed [D]. Menus were reorganized into submenus (beta 25.6, Aug 2025), averaging 40% shorter [D].
  - 27.0: Color mode added, the Lumetri Color panel retired, Lumetri controls moved into Properties, a new Color Management panel [D].
- Where defaults are not documented, I say so instead of guessing.

---

## 1. Menus

Layout below is the 24.x/25.x (pre-26.0) menu bar. Shortcuts marked [D] come from Adobe's "Default keyboard shortcuts" page (Windows column). Commands without a shortcut have no default binding unless noted. Command membership is [U] unless the command appears in the shortcut doc.

### 1.1 File

| Command | Shortcut | Notes |
|---|---|---|
| New > Project... | Ctrl+Alt+N [D] | |
| New > Production... | | [U] |
| New > Sequence... | Ctrl+N [D] | Opens New Sequence dialog |
| New > Sequence From Clip | | [U] |
| New > Bin | Ctrl+/ [D] | Also Project panel Ctrl+B [D] |
| New > Bin From Selection | | [U] |
| New > Search Bin | | [U] |
| New > Project Shortcut | | [U] |
| New > Linked Team Project / Team Project | | [U], Team Projects being phased out |
| New > Offline File... | | [U] |
| New > Adjustment Layer... | | [D] (File > New > Adjustment Layer) |
| New > Bars and Tone... | | [D] via New Item; also File > New [U] |
| New > HD Bars and Tone... | | [U] |
| New > Black Video... | | [U] |
| New > Captions... | | [U] |
| New > Color Matte... | | [D] via New Item |
| New > Universal Counting Leader... | | [D] via New Item |
| New > Transparent Video... | | [U] |
| Open Project... | Ctrl+O [D] | |
| Open Production... | | [U] |
| Open Team Project... | | [U] |
| Open Recent | | Submenu [U] |
| Close | Ctrl+W [D] | Closes active panel item |
| Close Project | Ctrl+Shift+W [D] | |
| Close Production | | [U] |
| Close All Projects | | [D] (mentioned in media cache doc) |
| Close All Other Projects | | [U] |
| Refresh All Projects | | [U] |
| Save | Ctrl+S [D] | |
| Save As... | Ctrl+Shift+S [D] | |
| Save a Copy... | Ctrl+Alt+S [D] | |
| Save All | | [U] |
| Revert | | [U] |
| Capture... | F5 [U] | Tape capture |
| Batch Capture... | F6 [U] | |
| Link Media... | | [U] |
| Make Offline... | | [U] |
| Edit Offline... | | [U] |
| Project Settings > General / Scratch Disks / Ingest Settings | | [U] |
| Production Settings > ... | | [U] |
| Project Manager... | | [U] |
| Import from Media Browser | Ctrl+Alt+I [D] | |
| Import... | Ctrl+I [D] | |
| Import Recent File | | Submenu [U] |
| Export > Media... | Ctrl+M [D] | Opens Export mode |
| Export > Send to Media Encoder | Alt+Shift+M [D] | Listed in 26.x doc; in 25.x this is a button in Export mode [U] |
| Export > Motion Graphics Template... | | [U] |
| Export > Tape (DV/HDV)... / Tape (Serial Device)... | | [U] |
| Export > EDL... | | [D] (direct export format list) |
| Export > OMF... | | [D] |
| Export > Markers... | | [U] |
| Export > Selection as Premiere Project... | | [U] |
| Export > AAF... | | [D] |
| Export > Avid Log Exchange... | | [U] |
| Export > Final Cut Pro XML... | | [D] |
| Export > Captions... | | [D] (export captions topic) |
| Get Properties for > File... / Selection... | Ctrl+Shift+H (Selection) [D] | 26.x doc names it "Get Media File Properties for Selection" |
| Exit | Ctrl+Q [D] | |

### 1.2 Edit

| Command | Shortcut | Notes |
|---|---|---|
| Undo | Ctrl+Z [D] | |
| Redo | Ctrl+Shift+Z [D] | |
| Cut | Ctrl+X [D] | |
| Copy | Ctrl+C [D] | |
| Paste | Ctrl+V [D] | |
| Paste Insert | Ctrl+Shift+V [D] | Pastes on lowest targeted track [D] |
| Paste Attributes... | Ctrl+Alt+V [D] | Dialog with checkboxes per fixed/added effect [U] |
| Remove Attributes... | | [U] |
| Clear | Delete [D] | |
| Ripple Delete | Shift+Delete [D] | Timeline panel also Alt+Backspace [D] |
| Duplicate | Ctrl+Shift+/ [D] | |
| Select All | Ctrl+A [D] | |
| Select All Matching | | [U] |
| Deselect All | Ctrl+Shift+A [D] | |
| Find... | Ctrl+F [D] | |
| Find Faces | | [U] |
| Label > Select Label Group, plus one entry per label color | | [U] |
| Remove Unused | | [U] |
| Consolidate Duplicates | | [U] |
| Generate Media Intelligence | | [U], 25.x+ |
| Edit Original | Ctrl+E [D] | |
| Edit in Adobe Audition > Clip / Sequence | | [U] |
| Edit in Adobe Photoshop | | [U] |
| Keyboard Shortcuts... | Ctrl+Alt+K [D] | |
| Preferences > (one entry per category, see section 5) | | [D] (Windows location) |

### 1.3 Clip

| Command | Shortcut | Notes |
|---|---|---|
| Rename... | | [U] |
| Make Subclip... | Ctrl+U [D] | |
| Edit Subclip... | | [U] |
| Edit Offline... | | [U] |
| Source Settings... | | [U], for RAW formats |
| Modify > Audio Channels... | Shift+G [D] | |
| Modify > Interpret Footage... | | [U] |
| Modify > Timecode... | | [U] |
| Video Options > Frame Hold Options... | | [U] |
| Video Options > Add Frame Hold | | [U] |
| Video Options > Insert Frame Hold Segment | | [U] |
| Video Options > Field Options... | | [U] |
| Video Options > Time Interpolation > Frame Sampling / Frame Blending / Optical Flow | | [D] (option names) |
| Video Options > Scale to Frame Size | | [U] |
| Video Options > Set to Frame Size | | [U] |
| Audio Options > Audio Gain... | G [D] | Dialog: Set Gain to, Adjust Gain by, Normalize Max Peak to, Normalize All Peaks to [U] |
| Audio Options > Breakout to Mono | | [U] |
| Audio Options > Render and Replace | | [U] |
| Audio Options > Extract Audio | | [U] |
| Speed/Duration... | Ctrl+R [D] | See 4.10 |
| Scene Edit Detection... | | [U] |
| Capture Settings > Set / Clear Capture Settings | | [U] |
| Insert | , [D] | |
| Overwrite | . [D] | |
| Replace Footage... | | [U] |
| Replace With Clip > From Source Monitor / From Source Monitor, Match Frame / From Bin | | [U] |
| Render and Replace... | | [D] (topic exists) |
| Restore Unrendered | | [D] (topic exists) |
| Enable | Shift+E [D] | Toggles clip enabled state |
| Link / Unlink | Ctrl+L [D] | |
| Group | Ctrl+G [D] | |
| Ungroup | Ctrl+Shift+G [D] | |
| Synchronize... | | [D] (topic: synchronize clips) |
| Merge Clips... | | [D] (topic) |
| Nest... | | [U] |
| Create Multi-Camera Source Sequence... | | [U] |
| Multi-Camera > Enable / Flatten / Camera 1..n | | [U] |
| Label > (colors) | | [U] |

### 1.4 Sequence

| Command | Shortcut | Notes |
|---|---|---|
| Sequence Settings... | | [D] |
| Render Effects In to Out | Enter [D] | Renders red-bar sections only [D]. 25.x label was "Render Effects in Work Area/In to Out" depending on work area mode [D] |
| Render In to Out | | Renders red and yellow sections [D] |
| Render Selection | | [U] |
| Render Audio | | [D] |
| Delete Render Files | | [D] (topic: delete preview files) |
| Delete Render Files In to Out | | [U] |
| Match Frame | F [D] | Uses highest targeted track [D] |
| Reverse Match Frame | Shift+R [D] | |
| Add Edit | Ctrl+K [D] | |
| Add Edit to All Tracks | Ctrl+Shift+K [D] | |
| Trim Edit | Shift+T [D] | Opens trim mode in Program Monitor |
| Extend Selected Edit to Playhead | E [D] | |
| Apply Video Transition | Ctrl+D [D] | |
| Apply Audio Transition | Ctrl+Shift+D [D] | |
| Apply Default Transitions to Selection | Shift+D [D] | |
| Lift | ; [D] | |
| Extract | ' [D] | |
| Zoom In | = [D] | |
| Zoom Out | - [D] | |
| Close Gap | | [U] |
| Go to Gap > Next in Sequence | Shift+; [D] | |
| Go to Gap > Previous in Sequence | Ctrl+Shift+; [D] | |
| Go to Gap > Next in Track / Previous in Track | | [U] |
| Snap in Timeline | S [D] | |
| Linked Selection | | [U] (toggle; also Timeline button) |
| Selection Follows Playhead | | [U] |
| Show Through Edits | | [U] (also in Timeline Display Settings) |
| Normalize Master Track... | | [U] |
| Make Subsequence | Shift+U [D] | |
| Auto Reframe Sequence... | | [U] (Auto Reframe effect is [D]) |
| Simplify Sequence... | | [U] (24.x+) |
| Scene Edit Detection | | [U] |
| Add Tracks... | | [D] (Add Tracks dialog) |
| Delete Tracks... | | [D] (topic) |
| Captions > Add New Caption Track | Ctrl+Alt+A [D] | 26.x doc; [U] for 25.x |
| Captions > Add Caption at Playhead | Ctrl+Alt+C [D] | 26.x doc |
| Captions > Go to Next Caption Segment | Ctrl+Alt+Down [D] | 26.x doc |
| Captions > Go to Previous Caption Segment | Ctrl+Alt+Up [D] | 26.x doc |

### 1.5 Markers

| Command | Shortcut | Notes |
|---|---|---|
| Mark In | I [D] | |
| Mark Out | O [D] | |
| Mark Clip | X [D] | |
| Mark Selection | / [D] | |
| Mark Split > Video In / Video Out / Audio In / Audio Out | | [U] |
| Go to In | Shift+I [D] | |
| Go to Out | Shift+O [D] | |
| Go to Split > (same four) | | [U] |
| Clear In | Ctrl+Shift+I [D] | |
| Clear Out | Ctrl+Shift+O [D] | |
| Clear In and Out | Ctrl+Shift+X [D] | |
| Add Marker | M [D] | |
| Go to Next Marker | Shift+M [D] | |
| Go to Previous Marker | Ctrl+Shift+M [D] | |
| Clear Selected Marker | Ctrl+Alt+M [D] | |
| Clear All Markers | Ctrl+Alt+Shift+M [D] | |
| Edit Marker... | | [U] (also double-click marker) |
| Add Chapter Marker | | [U] |
| Add Flash Cue Marker | | [U] |
| Ripple Sequence Markers | | [U] (toggle) |
| Copy Paste including Sequence Markers | | [U] (toggle) |

### 1.6 Graphics and Titles (24.x/25.x)

| Command | Shortcut | Notes |
|---|---|---|
| Install Motion Graphics Template... | | [D] (topic) |
| New Layer > Text | Ctrl+T [D] | |
| New Layer > Vertical Text | | [U] |
| New Layer > Rectangle | Ctrl+Alt+R [D] | |
| New Layer > Ellipse | Ctrl+Alt+E [D] | |
| New Layer > Polygon | | [U], 24.x+ |
| New Layer > From File... | | [U] |
| Align > Left / Center horizontal / Right / Top / Center vertical / Bottom | | [D] (topic: align and distribute); exact names [U] |
| Arrange > Bring to Front | Ctrl+Shift+] [D] | |
| Arrange > Bring Forward | Ctrl+] [D] | |
| Arrange > Send Backward | Ctrl+[ [D] | |
| Arrange > Send to Back | Ctrl+Shift+[ [D] | |
| Select > Select Next Layer | Ctrl+Alt+] [D] | |
| Select > Select Previous Layer | Ctrl+Alt+[ [D] | |
| Upgrade Caption to Graphic | | [U] |
| Export As Motion Graphics Template... | | [D] (topic) |
| Replace Fonts in Projects... | | [U] |

### 1.7 View

All [U] for exact labels; the features exist per the monitor docs [D].

| Command | Notes |
|---|---|
| Playback Resolution > Full / 1/2 / 1/4 / 1/8 / 1/16 | Options depend on media |
| Paused Resolution > Full / 1/2 / 1/4 / 1/8 / 1/16 | |
| High Quality Playback | [D] (topic: enable high-quality playback) |
| Display Mode > Composite Video / Alpha / All Scopes / Vectorscope / YC Waveform / YCbCr Parade / RGB Parade / Vect/YC Wave/YCbCr Parade / Vect/YC Wave/RGB Parade | [D] topic "choose a display mode"; list [U] |
| Magnification > Fit / 10% / 25% / 50% / 75% / 100% / 150% / 200% / 400% | [D] topic "adjust the magnification" |
| Show Transparency Grid | |
| Safe Margins | [D] topic "view safe zones" |
| Show Rulers | Ctrl+R in Program Monitor [D] (clashes with Speed/Duration; panel shortcut wins when monitor has focus) |
| Show Guides | Ctrl+; [D] |
| Lock Guides | Ctrl+Alt+Shift+R [D] |
| Add Guide... | [D] topic "add or remove guides" |
| Snap in Program Monitor | Ctrl+Shift+; [D] |
| Guide Templates > Edit Guides / Import / Export / presets | [D] topic "save, export, import custom guides" |

### 1.8 Window

Panel toggles. Shortcuts [D] unless noted. Panel descriptions are in section 3.

| Command | Shortcut |
|---|---|
| Workspaces > (built-in list, see 3.0) | Alt+Shift+1..9 select the first nine in menu order [D] |
| Workspaces > Reset to Saved Layout | Alt+Shift+0 [D] |
| Workspaces > Save as New Workspace... | [D] |
| Workspaces > Edit Workspaces... | [D] |
| Workspaces > Import Workspace from Projects | [D] |
| Find Extensions on Exchange... | [U] |
| Extensions > | [U] |
| Maximize Frame | ` (backtick) [D]; Shift+` for active frame [D] |
| Audio Clip Effect Editor | [U] |
| Audio Clip Mixer | Shift+9 [D] |
| Audio Meters | [U] |
| Audio Track Effect Editor | [U] |
| Audio Track Mixer | Shift+6 [D] |
| Capture | [U] |
| Comments | [U] (Frame.io) |
| Effect Controls | Shift+5 [D] |
| Effects | Shift+7 [D] |
| Essential Graphics | [U] |
| Essential Sound | [U] |
| Events | [U] |
| Frame.io | [U], 25.x |
| Graphics Templates | [U], 25.0+ |
| History | [U] |
| Info | [U] |
| Learn | [U] |
| Libraries | [U] |
| Lumetri Color | [U] |
| Lumetri Scopes | [U] |
| Markers | [U] |
| Media Browser | Shift+8 [D] |
| Metadata | [U] |
| Production | [U] |
| Program Monitor > (one per open sequence) | Shift+4 [D] |
| Progress | [U] |
| Projects > (one per open project/bin) | Shift+1 [D] |
| Properties | [D] 25.0+ |
| Reference Monitor | [U] |
| Source Monitor > (clip list) | Shift+2 [D] |
| Text | [U] |
| Timecode | [U] |
| Timelines > (one per open sequence) | Shift+3 [D] |
| Tools | [U] |
| Workspaces (panel) | [U] |

### 1.9 Help

| Command | Shortcut |
|---|---|
| Premiere Pro Help... | F1 [D] |
| Premiere Pro Learn / Tutorials | [U] |
| Keyboard... | [U] |
| What's New / Release Notes | [U] |
| System Compatibility Report... | [U] |
| Updates... | [U] |
| Manage My Account... / Sign Out | [U] |
| Provide Feedback... | [U] |
| About Premiere Pro... | [U] |

---

## 2. Keyboard shortcuts not in menus

All [D] unless marked. Adobe's page has an "Application" style table mislabeled "Multi-camera" in the 2025 version; those are global shortcuts.

### 2.1 Tools (Core)

| Tool | Key | Source |
|---|---|---|
| Selection | V | [D] tools doc names it the default tool; key per Syracuse list and Adobe CS5.5 table |
| Track Select Forward | A | same |
| Track Select Backward | Shift+A | same |
| Ripple Edit | B | same |
| Rolling Edit | N | Adobe table (CS5.5), unchanged [U] |
| Rate Stretch | R | [U] (CS5.5 used X; X is Mark Clip in current set) |
| Razor | C | |
| Slip | Y | |
| Slide | U | [U] for current |
| Pen | P | |
| Rectangle / Ellipse / Polygon (shape group) | none | [U] |
| Hand | H | |
| Zoom | Z | [U] |
| Type (Text) | T | |
| Vertical Type | none | [U] |
| Object Mask (Selection Mask) | none | 25.x+ per Syracuse list |
| Generative Extend | none | 24.4+ [D] |

Tool behaviors [D]: Track Select picks the clicked clip and all to its right in that track; Shift-click selects across all tracks. Razor Shift-click cuts all tracks. Pen Ctrl-click on a rubber band adds a keyframe. Zoom tool: click or marquee to zoom in, Alt-click to zoom out. Tool groups in 24.x Tools panel: Selection; Track Select (forward/backward); Ripple Edit (Ripple, Rolling, Rate Stretch); Razor; Slip (Slip, Slide); Pen (Pen, Rectangle, Ellipse, Polygon); Hand (Hand, Zoom); Type (Type, Vertical Type) [U for grouping].

### 2.2 Application (global, panel focus independent)

| Command | Windows |
|---|---|
| Play-Stop Toggle | Space |
| Shuttle Left | J |
| Shuttle Stop | K |
| Shuttle Right | L |
| Shuttle Slow Left | Shift+J |
| Shuttle Slow Right | Shift+L |
| Play Around | Shift+K |
| Play In to Out | Ctrl+Shift+Space |
| Play In to Out with Preroll/Postroll | Shift+Space |
| Play from Playhead to Out Point | Ctrl+Space |
| Step Back | Left |
| Step Forward | Right |
| Step Back Five Frames (Units) | Shift+Left |
| Step Forward Five Frames (Units) | Shift+Right |
| Go to Next Edit Point | Down |
| Go to Previous Edit Point | Up |
| Go to Next Edit Point on Any Track | Shift+Down |
| Go to Previous Edit Point on Any Track | Shift+Up |
| Go to Selected Clip Start | Shift+Home |
| Go to Selected Clip End | Shift+End |
| Go to Sequence-Clip Start | Home |
| Go to Sequence-Clip End | End |
| Increase Clip Volume | ] |
| Increase Clip Volume Many | Shift+] |
| Decrease Clip Volume / Many | [ and Shift+[ [U] |
| Maximize or Restore Frame Under Cursor | ` |
| Maximize or Restore Active Frame | Shift+` |
| Toggle Full Screen | Ctrl+` |
| Minimize All Tracks | Shift+- |
| Expand All Tracks | Shift+= [U] |
| Reveal Nested Sequence | Ctrl+Shift+F |
| Ripple Trim Previous Edit to Playhead | Q |
| Ripple Trim Next Edit to Playhead | W |
| Trim Previous Edit to Playhead | Ctrl+Alt+Q |
| Trim Next Edit to Playhead | Ctrl+Alt+W |
| Select Camera 1..9 | 1..9 |
| Toggle Multi-Camera View | Shift+0 |
| Select Find Box | Shift+F |
| Select Clip at Playhead | D |
| Select Next Clip | Ctrl+Down |
| Select Previous Clip | Ctrl+Up |
| Select Next Panel | Ctrl+Shift+. |
| Select Previous Panel | Ctrl+Shift+, |
| Set Poster Frame | Shift+P |
| Clear Poster Frame | Ctrl+Shift+P (proj-icon doc) |
| Toggle All Audio Targets | Ctrl+9 |
| Toggle All Video Targets | Ctrl+0 |
| Toggle All Source Audio | Ctrl+Alt+9 |
| Toggle All Source Video | Ctrl+Alt+0 |
| Toggle Audio During Scrubbing | Shift+S |
| Toggle Control Surface Clip Mixer Mode | none |
| Toggle Trim Type | Shift+T |
| Trim Backward | Ctrl+Left |
| Trim Backward Many | Ctrl+Shift+Left |
| Trim Forward | Ctrl+Right |
| Trim Forward Many | Ctrl+Shift+Right |
| Workspaces 1..9 | Alt+Shift+1..9 |
| Reset to Saved Layout | Alt+Shift+0 |

"Many" step counts come from Playback preference "Step forward/back many" (default 10 frames [D], although the Shift+arrow command names say Five Frames). Trim "Many" uses Trim preference "Large Trim Offset" [D].

### 2.3 Timeline panel (Core)

| Command | Windows |
|---|---|
| Clear Selection | Backspace |
| Ripple Delete | Alt+Backspace |
| Nudge Clip Selection Left One Frame | Alt+Left |
| Nudge Clip Selection Right One Frame | Alt+Right |
| Nudge Clip Selection Left Five Frames | Alt+Shift+Left |
| Nudge Clip Selection Right Five Frames | Alt+Shift+Right |
| Slide Clip Selection Left One Frame | Alt+, |
| Slide Clip Selection Right One Frame | Alt+. |
| Slide Clip Selection Left Five Frames | Alt+Shift+, |
| Slide Clip Selection Right Five Frames | Alt+Shift+. |
| Slip Clip Selection Left One Frame | Ctrl+Alt+Left |
| Slip Clip Selection Right One Frame | Ctrl+Alt+Right |
| Slip Clip Selection Left Five Frames | Ctrl+Alt+Shift+Left |
| Slip Clip Selection Right Five Frames | Ctrl+Alt+Shift+Right |
| Increase Video Tracks Height | Ctrl+= |
| Decrease Video Tracks Height | Ctrl+- |
| Increase Audio Tracks Height | Alt+= |
| Decrease Audio Tracks Height | Alt+- |
| Set Work Area Bar In Point | Alt+[ |
| Set Work Area Bar Out Point | Alt+] |
| Show Next Screen | Page Down |
| Show Previous Screen | Page Up |
| Zoom to sequence (toggle) | \ (doc says Roman and Russian keyboards) |

Mouse modifiers [D]:

| Action | Source patching | Track targeting |
|---|---|---|
| Click | Toggle selected state | Toggle selected state |
| Ctrl+Drag | Toggle on/off while dragging, based on first track | Same |
| Drag | Swap tracks | n/a |
| Shift+Drag | Move whole set of tracks up or down | n/a |
| Shift+Scroll | Change all video or all audio track heights | Same |
| Alt+Click | Toggle "Gap" | n/a |
| Alt+Scroll | Change height of single track | Same |
| Ctrl+Alt+Drag | Toggle "Gap" | n/a |

Other timeline mouse behaviors [D]: Ctrl while dragging a clip enters Insert mode; Shift-drag the playhead snaps to edits and markers; Shift-click Eye or Mute affects all tracks of that type; Shift-click Sync Lock toggles all tracks of that type; Alt+wheel scrolls horizontally on Windows; mouse wheel default is horizontal on Windows (Ctrl switches to vertical).

### 2.4 Program Monitor panel

| Command | Windows |
|---|---|
| Show Rulers | Ctrl+R |
| Show Guides | Ctrl+; |
| Snap in Program Monitor | Ctrl+Shift+; |
| Lock Guides | Ctrl+Alt+Shift+R |
| Nudge Selected Object Up/Down/Left/Right by one | Ctrl+Up / Ctrl+Down / Ctrl+Left / Ctrl+Right |
| Nudge Selected Object by five | Ctrl+Shift+Arrow |

Nudge applies to graphic layers when a layer is selected and the Program Monitor (or Essential Graphics) has focus [D]. Source Monitor uses the application transport keys plus I/O, , and . [D].

### 2.5 Project panel

| Command | Windows |
|---|---|
| New Bin | Ctrl+B |
| Delete | Backspace |
| Delete Selection with Options | Ctrl+Delete |
| List view | Ctrl+Page Up |
| Icon view | Ctrl+Page Down |
| Toggle View | Shift+\ |
| Hover Scrub | Shift+H |
| Open in Source Monitor | Shift+O |
| Move Selection Up/Down/Left/Right | Arrow keys |
| Extend Selection | Shift+Arrow |
| Move Selection Home / End | Home / End |
| Move Selection Page Up / Page Down | Page Up / Page Down |
| Next / Previous Column Field | Tab / Shift+Tab |
| Next / Previous Row Field | Enter / Shift+Enter |
| Thumbnail Size Next / Previous | Shift+] / Shift+[ |
| Zoom In / Zoom Out | = / - |

During hover scrub: I and O set In/Out; J/K/L shuttle; double-click loads the clip at the hovered frame [D].

### 2.6 Effect Controls panel

| Command | Windows |
|---|---|
| Remove Selected Effect | Backspace |
| Loop During Audio-Only Playback | Ctrl+L |

### 2.7 Effects panel

| Command | Windows |
|---|---|
| New Custom Bin | Ctrl+/ |
| Delete Custom Item | Backspace |

### 2.8 Audio Track Mixer panel

| Command | Windows |
|---|---|
| Show/Hide Tracks | Ctrl+Alt+T |
| Loop | Ctrl+L |
| Meter Input(s) Only | Ctrl+Shift+I |

### 2.9 History panel

| Command | Windows |
|---|---|
| Step Backward | Left |
| Step Forward | Right |
| Delete | Backspace |

### 2.10 Media Browser panel

| Command | Windows |
|---|---|
| Open in Source Monitor | Shift+O |
| Select Directory List | Shift+Left |
| Select Media List | Shift+Right |

### 2.11 Metadata panel

| Command | Windows |
|---|---|
| Loop | Ctrl+L |
| Play | Space |

### 2.12 Captions / Text panel

| Command | Keys |
|---|---|
| Move between caption segments | Up / Down |
| Navigate menu or feedback items | Tab / Shift+Tab |
| Open menu items, Caption Translation dialog, feedback dialog | Shift+Enter |
| Activate next / previous caption track | No default; rules: base track is the highest active caption track; "next" activates the track above it (wraps), "previous" loops backward to the first muted track |

### 2.13 Essential Graphics / graphics layers

Uses Graphics and Titles menu shortcuts (Ctrl+T, Ctrl+Alt+R, Ctrl+Alt+E, arrange and select-layer keys) and Program Monitor nudge keys [D].

### 2.14 Keyboard Shortcuts dialog (feature to clone)

[D]: visual keyboard layout; purple keys = application shortcuts, green = panel shortcuts, both = panel shortcut overrides an application shortcut. Command list filter by Application / Panels / Tools. Search field. Multiple shortcuts per command (editable chips with x to delete). Drag a command onto a key, hold modifiers during drop to bind with modifiers. Conflict warning at the bottom with Undo and Clear; clicking the conflicting command selects it. Presets dropdown (Adobe Premiere Pro Default, Avid Media Composer, Final Cut Pro 7, Custom), Save As, Delete. Ctrl+Shift while opening the dialog adds a Clipboard button that copies the list as text. Numpad + and - are reserved for relative timecode entry. Shortcut file format .kys, stored in Documents/Adobe/Premiere Pro/<version>/Profile-<user>/Win/.

---

## 3. Panels

### 3.0 Workspaces

Header bar [D]: Home button, Import / Edit / Export mode tabs, project name, Workspaces menu, Quick Export button, Maximize video output button.

Built-in workspaces in 24.x/25.x (15 per the Oct 2024 doc; 16 in the 2026 doc) [D for names listed in docs, U for the rest]: Essentials, Starter (24.x only), Vertical, Learning, Assembly, Editing, Color, Effects, Audio, Captions and Graphics, Text-Based Editing, Review, Production, Libraries [U], Metalogging [U], All Panels.

Workspace features [D]: docking zones and grouping zones, Ctrl-drag to float, Undock Panel / Undock Panel Group, Panel Group Settings (stacked vs tabbed), resize dividers, maximize panel under cursor (`), Save as New Workspace, Edit Workspaces dialog (reorder, hide, delete custom), Reset to Saved Layout, Import Workspace from Projects.

### 3.1 Panel list

| Panel | What it shows / main controls | Core |
|---|---|---|
| Project | Assets and bins. List, Icon, Freeform views; zoom slider; Sort Icons; Automate to Sequence; New Bin; New Item; Clear; Find field; panel menu (see section 8) [D] | Core |
| Source Monitor | Plays a single clip. Timecode, playhead, Fit/zoom scaling, zoom scroll bar, Drag Video / Drag Audio handles, settings (wrench) menu, In/Out duration readout, Insert and Overwrite buttons, button editor, clip dropdown of recent clips [D] | Core |
| Program Monitor | Plays active sequence. Playhead, timecode, scaling dropdown, playback resolution dropdown, settings menu, button editor, Lift and Extract buttons, Compare View, Trim mode, multi-camera view, direct manipulation of Motion/graphics in frame [D] | Core |
| Timeline (Timelines) | Sequences as tabs. See section 4 [D] | Core |
| Tools | Tool buttons (section 2.1); can orient horizontal or vertical [D] | Core |
| Effect Controls | Fixed effects (Motion, Opacity, Time Remapping, Volume, Channel Volume, Panner) and applied effects for the selected clip, mini timeline with keyframes, value/velocity graphs [D]. See 9.3 | Core |
| Effects | Tree of Presets, Lumetri Presets, Audio Effects, Audio Transitions, Video Effects, Video Transitions; search field; filter toggles Accelerated, 32-bit, YUV [U]; New Custom Bin; drag or double-click to apply [D] | Core |
| Audio Track Mixer | One strip per audio track plus Mix/Master: automation mode (Off, Read, Latch, Touch, Write), pan/balance knob, mute/solo/record, volume fader, meters, track name, output routing, effects and sends rack (show via arrow), submixes [D] | Core |
| Audio Clip Mixer | Per-clip faders under playhead, pan, mute/solo, write keyframes toggle [D topic] | Nice to have |
| Audio Meters | Master output meters, solo per channel, dB scale, panel menu for ranges and peak hold [U] | Core |
| History | Undo states list; step back/forward; delete [D] | Core |
| Info | Selected item data (Video: frame rate, size, PAR; Audio: rate, bit depth, channels; Tape, In, Out, Duration) and timecode of every track item under playhead, stacked to match timeline order [D] | Core |
| Markers | List of clip and sequence markers with thumbnail, name, In/Out, duration, comments, color filter, search [U] | Core |
| Media Browser | File system browser with ingest, file type filter, directory viewer type, open in Source [D shortcuts] | Core |
| Metadata | Clip, File, XMP schemas, speech analysis (older) [D topic] | Later |
| Essential Graphics | 24.x: Browse (templates) and Edit (layers, align, text, appearance, responsive design) tabs. 25.0+: browsing in Graphics Templates panel, editing in Properties [D] | Core for titles |
| Properties (25.0+) | Context-sensitive controls for selection: transform, crop, opacity, audio volume/pan, text, shapes, captions; multi-select with dash for mixed values [D] | Core (25.x) |
| Text | Transcript tab (speech to text, text-based editing), Captions tab (caption track editing), Graphics tab (list of text layers) [U] | Later |
| Essential Sound | Audio type assignment (Dialogue, Music, SFX, Ambience) with task groups (see 9.4) [D] | Later |
| Lumetri Color | Color grading panel (see 9.1); retired in 27.0 [D] | Core for grading |
| Lumetri Scopes | Waveform, Parade, Vectorscope, Histogram (see 9.2) [D] | Core for grading |
| Libraries | Creative Cloud Libraries assets [D] | Skip |
| Capture | Tape capture with device control, logging [U] | Skip |
| Events | Warnings and errors log [U]; the event indicator toggled by General pref [D] | Nice to have |
| Progress | Background jobs: proxy, render and replace, transcription [U] | Nice to have |
| Production | Production folder of projects with lock status [D] | Skip |
| Reference Monitor | Second program-style monitor, can gang to Program, show scopes [U] | Later |
| Timecode | Floating large timecode display with configurable overlays [U] | Later |
| Audio Track Effect Editor / Audio Clip Effect Editor | Floating editors for effect UIs [U] | Later |
| Learn | In-app tutorials [U] | Skip |
| Comments / Frame.io | Review comments, import as markers [D topic] | Skip |
| Graphics Templates (25.0+) | Browse MOGRTs, Adobe Stock templates [D] | Later |
| Workspaces | Workspace switcher bar [U] | Later |
| Search / Media Intelligence (25.x beta, 26) | Visual and transcript search over media [D topic] | Skip |
| Color Management (27.0) | Log/RAW to SDR/HDR transforms, pipeline choice [D] | Out of scope |

### 3.2 Monitor details

Source and Program Monitor (both) [D]: time ruler, zoom scroll bar, playhead, timecode (Ctrl-click toggles timecode vs frame count), Set In, Set Out, Add Marker, Go to In/Out, Step Back/Forward, Play-Stop, button editor (drag buttons in, up to two rows, spacers), safe margins, overlays (configurable metadata overlays with import/export settings), dropped frame indicator, high quality playback, playback resolution, transparency grid, display modes (composite, alpha, scopes), magnification, interlaced display options, gang Source and Program, guides (add, lock, snap, templates), rulers, units of measurement.

Source-only: Insert, Overwrite, Drag Video Only, Drag Audio Only, Show audio waveform view for audio clips, Source clip menu (recent clips, Close, Close All) [D].

Program-only: Lift, Extract, Export Frame (camera button) [D topic: export still frame], Compare View [D], Comparison (shot or frame), trim mode with Large Trim Offset buttons [D].

---

## 4. Timeline features

### 4.1 Timeline panel controls [D unless noted]

- Sequence tabs with panel menu (three lines next to name): Work Area Bar toggle, Show/hide time ruler numbers, Close, Close Others in Panel Group, panel group settings [D for work area bar].
- Playhead position timecode field: typed entry supports omitted leading zeros, omitted separators, overflow values, +N / -N relative, .N absolute frame number [D].
- Buttons, left to right [U for order]: Insert and overwrite sequences as nests or individual clips, Snap in Timeline (S), Linked Selection, Add Marker, Timeline Display Settings (wrench), Caption track options.
- Time ruler, work area bar (optional), playhead (blue), zoom scroll bar, vertical scroll bar.
- Render bar above the ruler (4.8).

### 4.2 Track headers

Per video track [D for listed controls, U for button-customization items]:
- Source patch indicator (V1 etc. on the far left)
- Track target toggle (track name label, e.g. V1)
- Toggle Sync Lock
- Toggle Track Lock
- Toggle Track Output (eye)
- Track name (editable when expanded)
- Customize Video Header options [U]: Track Keyframes, Go to Previous/Next Keyframe, Add-Remove Keyframe, Track Name, Toggle Track Output, Sync Lock, Track Lock. A proxy toggle button may also exist (unsure)

Per audio track:
- Source patch, target toggle, Sync Lock, Track Lock
- Mute (M), Solo (S), Voice-over record (microphone) [D topic: record voice-over from timeline]
- Track meter, volume knob, pan knob in expanded header [U]
- Customize Audio Header options [U]: Track Meter, Track Volume, Left/Right Balance, Track Keyframes, Mute, Solo, Voice-over Record, Track Name, Keyframe navigation

Mix / Master track at the bottom with its own keyframes and volume.

Track header context menu [U]: Rename, Add Track, Add Tracks..., Delete Track, Delete Tracks..., Delete Empty Tracks, Customize..., Add Audio Submix Track.

Track resizing [D]: drag between tracks; header width draggable (about 2x minimum max); Shift+wheel all tracks; Alt+wheel single track; Ctrl/Alt +/- keyboard.

Add Tracks dialog [D topic]: number of video tracks and placement (Before first, After last, etc.), number of audio tracks with placement and track type (Standard, 5.1, Adaptive, Mono), number of audio submix tracks with type [U for field list].

### 4.3 Targeting, patching, locking [D]

- **Source patching**: decides which tracks receive Source Monitor clips on Insert/Overwrite. Drag indicator to another track. Alt-click to set a "gap" (insert empty space instead of that channel).
- **Track targeting**: decides tracks used by Paste/Paste Insert (lowest targeted track), Match Frame (highest targeted), Up/Down edit navigation, Add Edit, etc.
- **Sync Lock**: tracks with it on shift during insert, ripple delete, ripple trim even when not part of the edit.
- **Track Lock**: no edits possible; hatched display.
- **Track Output / Mute**: excluded from previews and export.
- Keyboard: Ctrl+0 / Ctrl+9 toggle all video / audio targets; Ctrl+Alt+0 / Ctrl+Alt+9 toggle all source video / audio.

### 4.4 Linked selection, snapping, groups

- Linked Selection toggle: when on, clicking a linked A/V clip selects both; Alt-click overrides temporarily [U for Alt]. Link/Unlink Ctrl+L [D].
- Out-of-sync indicators (red frame offset badges) when unlinked A/V drift; can be hidden via Timeline preference [D].
- Snapping (S) [D]: clip edges snap to clip edges, markers, playhead; vertical snap line shows. Preference "Snap playhead in Timeline when Snap is enabled" [D].
- Group / Ungroup (Ctrl+G / Ctrl+Shift+G) [D].

### 4.5 Timeline Display Settings (wrench)

[D] that the menu exists; items [U]:
- Show Video Thumbnails
- Show Video Keyframes
- Show Video Names
- Show Audio Waveform
- Show Audio Keyframes
- Show Audio Names
- Show Duplicate Frame Markers
- Show Through Edits
- Show Clip Markers
- Show Effect Badges (fx badges colored when effects applied)
- Show Source Clip Name and Label [unsure]
- Show Comment Markers (Frame.io) [unsure]
- Rectified Audio Waveforms
- Logarithmic Waveform Scaling
- Dynamic Waveforms (24.x live update with volume) [D topic: dynamic audio waveforms]
- Composite Preview During Trim
- Animate Track Height Changes
- Minimize All Tracks / Expand All Tracks
- Save Preset... / Manage Presets... / preset list
- Customize Video Header... / Customize Audio Header...

### 4.6 Clip context menu (Timeline, 24.x/25.x) [U, labels]

Cut, Copy, Paste Attributes..., Remove Attributes..., Clear, Ripple Delete, Edit Original, Edit Clip in Adobe Audition, Replace With After Effects Composition, Replace With Clip >, Render and Replace..., Restore Unrendered, Restore Captions from Graphic, Enable, Unlink / Link, Group, Ungroup, Synchronize, Merge Clips..., Nest..., Make Subsequence, Multi-Camera >, Label >, Speed/Duration..., Scene Edit Detection..., Audio Gain..., Audio Channels..., Remix > (music clips) [D topic Remix exists as Essential Sound duration option], Frame Hold Options..., Add Frame Hold, Insert Frame Hold Segment, Field Options..., Time Interpolation >, Scale to Frame Size, Set to Frame Size, Adjustment Layer (toggle), Link Media..., Make Offline..., Rename..., Make Subclip..., Reveal in Project, Reveal in Explorer..., Properties..., Show Clip Keyframes > (Motion, Opacity, Time Remapping, effects), Generative Extend [U].

Gap context menu: Ripple Delete [D behavior], Close Gap [U].

Transition context menu [U]: Set Selected as Default Transition, Set Duration..., Clear, Cut, Copy. Possibly more items (unsure).

Keyframe context menu [D]: Linear, Bezier, Auto Bezier, Continuous Bezier, Hold, Ease In, Ease Out, Delete, Copy, Paste; spatial vs temporal interpolation submenus in Effect Controls [D].

### 4.7 Rubber bands and keyframes in the timeline

- Each clip shows one property line (default Opacity for video, Volume for audio) selectable via Show Clip Keyframes or the fx badge context [U].
- Drag the line vertically to change the whole value; Ctrl-click or Pen tool adds a keyframe; Shift-click selects multiple; marquee with Pen selects contiguous [D].
- Ctrl-click a keyframe toggles Linear and Auto Bezier [D].
- Track keyframes (track volume, pan, mute) shown when header keyframe mode set to Track Keyframes [U].
- Audio track mixer automation writes track keyframes [D].

### 4.8 Rendering, render bar, work area

Render bar colors [D]:
- **Red**: unrendered, likely will not play in real time.
- **Yellow**: unrendered, may play in real time.
- **Green**: rendered preview file exists.
- No bar: plays from original media.

Commands [D]: Render Effects In to Out (Enter, red only), Render In to Out (red and yellow), Render Audio, Render Selection [U], Delete Render Files, Delete Render Files In to Out. Preview files move with edits and get trimmed when a segment changes [D]. "Play after rendering previews" preference [D]. Export can "Use Previews" [D].

Work area bar [D]: off by default since 2015; enable from the sequence panel menu; Alt+[ and Alt+] set its In/Out; hover tooltip shows start, end, duration. When enabled, render commands operate on work area instead of In/Out [U].

### 4.9 Nesting, subsequences, adjustment layers

- Nest (Clip menu) replaces selection with a nested sequence clip; double-click to open; "Insert and overwrite sequences as nests or individual clips" button controls drop behavior [U for exact label]. Reveal Nested Sequence Ctrl+Shift+F [D]. Ctrl-double-click a nest opens it in Source Monitor [D].
- Make Subsequence (Shift+U) [D].
- Adjustment layer [D]: File > New > Adjustment Layer, Video Settings dialog (width, height, timebase, PAR), place above clips; effects apply to all tracks below.

### 4.10 Speed and time

Clip Speed/Duration dialog [D]: Speed %, Duration (linked to Speed via chain icon), Reverse Speed, Maintain Audio Pitch (25.x label; 26.x doc says "Lock pitch and speed"), Ripple Edit Shifting Trailing Clips, Time Interpolation (Frame Sampling, Frame Blending, Optical Flow). 26.x adds audio stretching quality (Rendered Medium, Rendered High, Legacy) and algorithm (Monophonic, Polyphonic) [D, 26.x only].

Also: Rate Stretch tool (R), Time Remapping (speed keyframes in Effect Controls and the clip rubber band), Frame Hold options [D topics].

### 4.11 Multi-camera basics

- Create Multi-Camera Source Sequence [U fields]: name, synchronize point (In Points, Out Points, Timecode, Clip Marker, Audio), sequence preset, audio settings (camera 1, all cameras, switch audio), offset, camera names, processed clips bin, create in bin.
- Program Monitor Toggle Multi-Camera View (Shift+0) shows camera grid; press 1-9 during playback to cut [D].
- Clip > Multi-Camera > Enable, Flatten, Camera N [U].
- Project panel multi-camera thumbnail options [D topic].

### 4.12 Trimming [D]

- Selection tool trims edges; Ctrl changes to ripple (or always with Trim preference "Allow Selection tool to choose Roll and Ripple trims without modifier key").
- Ripple Edit (B), Rolling Edit (N), Slip (Y), Slide (U), Rate Stretch (R).
- Trim mode in Program Monitor: Shift+T opens/toggles trim type, Ctrl+Left/Right trims by one, Ctrl+Shift by Large Trim Offset, loop playback around edit.
- Q/W ripple trim to playhead, Ctrl+Alt+Q/W trim to playhead without ripple, E extend edit.
- Trimming actions are logged in History [D topic].

### 4.13 Markers

Marker types [U]: Comment, Chapter, Segmentation, Web Link, Flash Cue. Marker dialog fields [U]: Name, Duration, Comments, Color (8 colors), type, URL/Frame target. Clip markers vs sequence markers; Ripple Sequence Markers option; Markers panel lists them [D for panel existence].

---

## 5. Preferences

Location [D]: Edit > Preferences (Windows). Stored in Documents/Adobe/Premiere Pro/<version>/Profile-<user>. Scratch disk settings are per-project, the rest are app-wide [D].

Types: CB = checkbox, DD = dropdown, NUM = number field, BTN = button, RADIO, SLIDER.

Defaults: the Adobe docs rarely state them. I list documented defaults as [D]. Anything else shows "default not documented" or a [U] value from the stock install that needs verification.

### 5.1 General

| Setting | Type | Default |
|---|---|---|
| At Startup (Show Home / Open Most Recent) | DD | Show Home [U] |
| When Opening a Project (Show Open dialog / Show Home) | DD | Show Open dialog [U] |
| Bins: Double-click | DD (Open in new window / Open in place / Open new tab) | Open in new tab [U] |
| Bins: + Ctrl | DD | Open in place [U] |
| Bins: + Alt | DD | Open in new window [U] |
| Projects: Double-click / + Alt | DD (open in new tab / in place / new window) | not documented |
| Show Event Indicator | CB | on [U] |
| Show Tool Tips | CB | on [U] |
| Show Project Load Error dialog | CB | not documented |
| Show Workspace Reset Warning dialog on double click | CB | not documented |
| GPU accelerated UI rendering (restart required) | CB | not documented (26.x doc) |
| Display Color Management (requires GPU acceleration) | CB | off [D] (Oct 2024 doc: "By default, color management is disabled"). Moved to Color category in newer builds [D] |
| Extended Dynamic Range Monitoring | CB | not documented (Color category, 25.x/26.x) |

[U] Older 24.x General also had: Video/Audio transition and still durations (moved to Timeline long ago), "Default scale to frame size" (moved to Media).

### 5.2 Appearance

| Setting | Type | Default |
|---|---|---|
| Theme: Darkest / Dark / Light | RADIO or DD | Darkest [U] |
| High contrast / Low contrast mode | Toggle | not documented |
| Brightness (pre-24.x) | SLIDER | default position [U], replaced by themes |
| Interactive Controls / Focus Indicators (pre-24.x) | SLIDER | [U] |

### 5.3 Audio

| Setting | Type | Default |
|---|---|---|
| Automatch Time | NUM (seconds) | 1.000 s [U] |
| 5.1 Mixdown Type | DD (Front Only, Front + Rear, Front + LFE, Front + Rear + LFE) | Front + Rear + LFE [U] |
| Sum multichannel outputs to mono in Source Monitor | CB | not documented |
| Play audio while scrubbing in Source and Program Monitors | CB | on [U] |
| Maintain pitch while shuttling | CB | on [U] |
| Mute input during timeline recording | CB | off [U] |
| Generate waveforms automatically during import | CB | on [U] |
| Render audio when rendering video | CB | off [U] |
| Extend buffer for audio playback (fixes dropouts) | CB | off [D] (Oct 2024 doc) |
| Auto-tag audio types in the timeline | CB | not documented (25.x+) |
| Always override audio tags | CB | not documented |
| Automation Keyframe Optimization: Linear keyframe thinning | CB | on [D] |
| Automation Keyframe Optimization: Minimum time interval thinning | CB + NUM ms (1 to 2000) | off, 20 ms [U] |
| Large Volume Adjustment | NUM dB | 3 dB [U] |
| Render Edit in Audition files to | DD (Scratch disk location for Captured Audio / Next to original media files) | Scratch disk [U] |
| Manage Audio Plug-ins... | BTN | Opens Audio Plug-in Manager (VST3, AU on macOS) [D] |

### 5.4 Audio Hardware

| Setting | Type | Default |
|---|---|---|
| Device Class (Windows: MME, ASIO; macOS: CoreAudio) | DD | MME on Windows [U] |
| Default Input | DD | system default [U] |
| Default Output | DD | system default [U] |
| Clock | DD | not documented |
| Latency (Windows) | NUM/DD ms | not documented |
| Sample Rate | DD | not documented |
| Settings... | BTN | opens driver dialog [D] |
| Output Mapping: Map Output for (Adobe Desktop Audio / DV / devices), channel to speaker mapping | DD + matrix | [D] |
| I/O Buffer Size (macOS) | DD | 512 [D] |
| Clock Source (macOS) | DD | [D] |
| Attempt to force hardware to document sample rate (macOS) | CB | not documented |

For a Linux build, map Device Class to PipeWire/PulseAudio/ALSA/JACK.

### 5.5 Auto Save

| Setting | Type | Default |
|---|---|---|
| Automatically save projects | CB | on [D] |
| Automatically Save Every | NUM minutes | 15 [U]. Adobe doc text says "every five minutes", but the field default I know is 15; verify |
| Maximum Project Versions | NUM | 20 [D] |
| Save backup project to Creative Cloud | CB | off; no longer supported for individual accounts [D] |
| Auto Save also saves the current project(s) | CB | off [D] |
| Team Projects auto-save Location | path + BTN | [D] |

Behavior [D]: auto save triggers only when project changed; runs regardless of manual saves; forced after idle beyond interval. Versions named `ProjectName-yyyy-mm-dd_hh-mm-ss.prproj` in an Auto-Save folder. One emergency backup file per project, no suffix, overwritten each interval.

### 5.6 Capture

Tape capture prefs [U, all]: Abort capture on dropped frames (CB, off), Report dropped frames (CB, on), Generate batch log file only on unsuccessful completion (CB, on), Use device control timecode (CB, on). Low priority for Linux.

### 5.7 Collaboration

| Setting | Type | Default |
|---|---|---|
| Unshared Team Project Changes: Share reminder every N hours | CB + NUM | not documented |
| Warn when closing the Team Project | CB | not documented |
| Enable project locking | CB | not documented |
| User Name | text | [D] |

### 5.8 Color (24.x/25.x, newer builds)

| Setting | Type | Default |
|---|---|---|
| Display Color Management | CB | off [D] |
| Extended Dynamic Range Monitoring | CB | not documented |
| 25.2+ color management defaults (input LUT, log auto-detect, tone mapping) | various | [U] |

### 5.9 Control Surface

| Setting | Type | Default |
|---|---|---|
| Device Class list | list | empty [U] |
| Add (EUCON, Mackie) | BTN | [D] |
| Edit (MIDI Input Device, MIDI Output Device) | BTN | [D] |
| Remove | BTN | [D] |

### 5.10 Device Control

[U, may not exist in 24.x/25.x]: Devices (None, DV/HDV Device Control), Options..., Preroll (NUM s), Timecode Offset (NUM quarter frames). Not documented in current Adobe docs. Skip for Linux.

### 5.11 Graphics

| Setting | Type | Default |
|---|---|---|
| Text: Ligatures | CB | not documented |
| Text: Hindi digits | CB | off [U] |
| Text: Smart quotes | CB | on [U] |
| Text: Default paragraph direction (Left to right / Right to left) | DD | Left to right [U] |
| Text: Stroke line join (Miter + Miter limit / Round / Bevel) | DD + NUM | Round [U] |
| Text: Stroke line cap (Butt / Round / Square) | DD | Butt [U] |
| Text: Background fill (All lines / Per-line) | DD | All lines [U] |
| Default Subtitle and text font | DD | not documented |
| Missing font replacement | DD | not documented |
| Default emoji font | DD | not documented |
| Shapes: Stroke line join / Stroke line cap | DD | separate from text [D] |
| Closed Captions: Default closed caption font | DD | not documented |
| Always import embedded CEA-708 closed captions with wide aspect | CB | not documented |

### 5.12 Labels

| Setting | Type | Default |
|---|---|---|
| Label Colors: 16 named swatches (editable name + color) | text + color | Default preset names [U]: Violet, Iris, Caribbean, Lavender, Cerulean, Forest, Rose, Mango, Purple, Blue, Teal, Magenta, Tan, Green, Brown, Yellow |
| Label Defaults: Bin, Sequence, Video, Audio, Movie, Still, Dynamic Link, and other item types | DD each | Bin = Mango, Sequence = Forest, Video = Iris, Audio = Caribbean, Movie = Violet, Still = Lavender [U, verify]; Dynamic Link default not known |
| Label color preset: Save / Import / folder | BTN | Presets: Default, Classic, Vibrant, Editorial [D] |

### 5.13 Media

| Setting | Type | Default |
|---|---|---|
| Indeterminate Media Timebase | DD (fps) | 29.97 [U] |
| Timecode (Use Media Source / Generate) | DD | Use Media Source [U] |
| Frame Count (Start at 0 / Start at 1 / Timecode Conversion) | DD | Start at 0 [U] |
| Default Media Scaling (None / Scale to frame size / Set to frame size / Fit to frame) | DD | None [U] |
| Write XMP ID to files on import | CB | not documented |
| Write clip markers to XMP | CB | not documented |
| Enable clip and XMP metadata linking | CB | not documented |
| Show iXML metadata in audio clip headers and Source Monitor | CB | not documented (newer) |
| Include captions on import | CB | on [U] |
| Enable proxies | CB | off [U] |
| Allow duplicate media during project import | CB | not documented |
| Create folder for imported projects | CB | not documented |
| Automatically Hide Dependent Clips | CB | not documented |
| Growing Files: Automatically refresh growing files | CB | [D] |
| Growing Files: Refresh growing files every N seconds | NUM | not documented |
| Growing Files: Automatically resume playback for growing files in Source monitor | CB | [D] |
| Enable hardware accelerated decoding (requires restart) | CB | on [D] |
| Enable ProRes hardware accelerated encoding, if available | CB | not documented |

### 5.14 Media Cache

[D for features; U for defaults]

| Setting | Type | Default |
|---|---|---|
| Media Cache Files location | path + Browse | Common/Media Cache Files under user AppData [U] |
| Media Cache Database location | path + Browse | Common/Media Cache [U] |
| Remove Media Cache Files: Delete... | BTN | dialog: Delete unused media cache files / Delete all media cache files from the system [D] |
| Save .cfa and .pek files next to originals when possible | CB | off [U] |
| Media Cache Management: Do not automatically delete cache files | RADIO | selected [U] |
| Automatically delete cache files older than N days | RADIO + NUM | 90 [U] |
| Automatically delete oldest cache files when cache exceeds N GB | RADIO + NUM | [U] |

Cache contents [D]: peak files (.pek), conformed audio (.cfa).

### 5.15 Memory

| Setting | Type | Default |
|---|---|---|
| Installed RAM | readout | [D] |
| RAM reserved for other applications | NUM GB | depends on installed RAM [U] |
| RAM available for Premiere Pro | readout | [D] |
| Optimize rendering for (Performance / Memory) | DD | Performance [U], older builds |

### 5.16 Playback

| Setting | Type | Default |
|---|---|---|
| Player (Adobe Player / third-party) | DD | Adobe Player [U] |
| Preroll | NUM seconds | 3 [U] |
| Postroll | NUM seconds | 2 [U] |
| Step forward/back many | NUM frames | 10 [D] |
| Pause Media Encoder queue during playback | CB | off [U] |
| Enable Mercury Transmit | CB | on [U] |
| Audio Device / Primary Audio Device | DD | [D] |
| Audio offset | NUM ms | 0 [U] |
| Video Device list: Device Name, Video Stream on/off, Video Offset, Audio Stream on/off, Setup | per device | [D] |
| Disable video output when in the background | CB | on [U] |

### 5.17 Sync Settings

[U, all] Sync Settings Now button, Use Settings From a Different Account..., Clear Settings..., checkboxes for what to sync (Preferences/Settings, Workspace Layouts, Keyboard Shortcuts), When syncing (Ask my preference / Always upload / Always download), Automatically clear settings on app quit. Doc exists ("Sync Settings in Premiere Pro") but I did not fetch it. Skip for Linux or replace with export/import of settings.

### 5.18 Timeline

| Setting | Type | Default |
|---|---|---|
| Video Transition Default Duration | NUM + DD (Frames / Seconds) | 1.00 seconds [U] |
| Audio Transition Default Duration | NUM + DD | 1.00 seconds [U] |
| Still Image Default Duration | NUM + DD | 5.00 seconds [U] |
| Timeline Playback Auto-Scrolling (No Scroll / Page Scroll / Smooth Scroll) | DD | Page Scroll [U] |
| Timeline Mouse Scrolling (Vertical / Horizontal) | DD | Horizontal on Windows, Vertical on macOS [D] |
| Default Audio Tracks: Mono Media | DD (Use File, Mono, Stereo, 5.1, Adaptive) | Use File [U] |
| Default Audio Tracks: Stereo Media | DD | Use File [U] |
| Default Audio Tracks: 5.1 Media | DD | Use File [U] |
| Default Audio Tracks: Multichannel Mono Media | DD | Use File [U] |
| Set focus on the Timeline when performing Insert/Overwrite edits | CB | off [U] |
| Snap playhead in Timeline when Snap is enabled | CB | on [U] |
| At playback end, return to beginning when restarting playback | CB | on [U] |
| Display out of sync indicators for unlinked clips | CB | on [U] |
| Play after rendering previews | CB | off [U] |
| Show Clip Mismatch Warning dialog | CB | on [U] |
| Match frame sets in point | CB | off [U] |
| Restore open sequences when opening projects | CB | on [D] ("Enabled by default") |
| Add tracks automatically when editing source clips onto the Timeline | CB | not documented (newer) |
| Reset Fit Clip dialog | BTN | [D] |

Track compatibility rules [D]: mono and stereo tracks hold mono and stereo clips; 5.1 tracks hold only 5.1 clips; adaptive tracks hold mono, stereo, adaptive (not 5.1). Adaptive max N = 32 channels [D]. Per-format mapping rules are in the Adobe Timeline preferences page (Use File keeps source layout; Mono splits stereo into two mono; Stereo pairs channels; 5.1 pads with silent channels).

### 5.19 Trim

| Setting | Type | Default |
|---|---|---|
| Large Trim Offset | NUM frames (plus audio ms field [U]) | 5 frames [U] |
| Allow Selection tool to choose Roll and Ripple trims without modifier key | CB | off [U] |
| Shift clips that overlap trim point during ripple trimming | CB | not documented |
| Ripple trim adds edits to keep both sides of trim in sync | CB | not documented |
| Playhead position determines trim monitor loop playback | CB | not documented |

### 5.20 Transcription (Media Analysis and Transcription in 25.x+)

| Setting | Type | Default |
|---|---|---|
| Cache analysis results for re-use (sidecar next to media / in Media Cache / do not cache) | DD | not documented |
| Analyze all imported media to visually search your projects | CB | not documented (25.x+) |
| Automatically transcribe clips | CB | not documented |
| Transcription preferences (Auto-transcribe all imported clips / only clips in sequence) | RADIO | not documented |
| Speaker Labeling (Yes, separate speakers / No) | DD | not documented |
| Enable language auto-detection | CB | not documented |
| Default language | DD | not documented |

### 5.21 AI Models (26.x)

Only links: Learn more about the AI models, User Guidelines for generative AI [D]. Not needed.

### 5.22 Reset options dialog (launch-time)

Shown when holding a modifier during launch [D]. Items (checkboxes) [D, from Adobe PM post]:

| Item | Preselected by |
|---|---|
| Reset app preferences (keeps custom keyboard shortcut sets) | Alt |
| Clear media cache | none |
| Reset plugin loading cache | Shift |
| Disable third-party plugins (one time only) | Ctrl+3 |

Alt+Shift preselects both preferences and plugin cache. Buttons: Continue (apply and launch), Cancel/Quit [U]. Older equivalent: hold Alt at launch to reset prefs, Shift+Alt for prefs and plugin cache [D].

---

## 6. Effects and transitions (Effects panel, 24.x/25.x)

Top-level folders: Presets, Lumetri Presets, Audio Effects, Audio Transitions, Video Effects, Video Transitions [U for exact order]. Lumetri Presets subfolders [U]: Cinematic, Creative, Filmstocks, SpeedLooks, Technical.

### 6.1 Video Effects (25.x categories)

Category membership confirmed by the Adobe per-category pages [D] unless marked.

- **Adjust**: Extract, Levels, Lighting Effects, ProcAmp. (Auto Color, Auto Contrast, Auto Levels, Convolution Kernel, Shadow/Highlight were in Obsolete by 25.x [D: later removed].)
- **Blur & Sharpen**: Camera Blur (Windows only), Directional Blur, Gaussian Blur, Reduce Interlace Flicker, Sharpen, Unsharp Mask.
- **Channel**: Invert. (Arithmetic, Blend, Calculations, Compound Arithmetic, Set Matte, Solid Composite in Obsolete [D removed list].)
- **Color Correction**: ASC CDL, Brightness & Contrast, Color Balance, Lumetri Color, Tint, Video Limiter, Broadcast Colors [U, page did not list items; Color Balance and Video Limiter confirmed as later-obsoleted/legacy items].
- **Distort**: Corner Pin, Lens Distortion, Magnify, Mirror, Offset, Spherize, Turbulent Displace, Twirl, Wave Warp, Rolling Shutter Repair, Warp Stabilizer.
- **Generate**: 4-Color Gradient, Lens Flare, Lightning, Ramp. (Cell Pattern, Checkerboard, Circle, Ellipse, Eyedropper Fill, Grid, Paint Bucket, Write-on in Obsolete [D removed list].)
- **Image Control**: Black & White, Color Balance (RGB) [U], Color Pass, Color Replace, Gamma Correction.
- **Immersive Video**: VR Blur, VR Chromatic Aberrations, VR Color Gradients, VR De-Noise, VR Digital Glitch, VR Fractal Noise, VR Glow, VR Plane to Sphere, VR Projection, VR Rotate Sphere, VR Sharpen.
- **Keying**: Alpha Adjust, Color Key, Luma Key, Track Matte Key, Ultra Key. (Difference Matte, Image Matte Key, Non Red Key, Remove Matte in Obsolete.)
- **Noise & Grain**: Noise. (Dust & Scratches, Median, Noise Alpha, Noise HLS, Noise HLS Auto in Obsolete.)
- **Perspective**: Basic 3D, Drop Shadow. (Bevel Alpha, Bevel Edges, Radial Shadow in Obsolete.)
- **Stylize**: Alpha Glow, Brush Strokes, Color Emboss, Find Edges, Mosaic, Posterize, Replicate, Roughen Edges, Strobe Light. (Emboss, Solarize, Texturize, Threshold in Obsolete.)
- **Time**: Echo, Posterize Time.
- **Transform**: Auto Reframe, Crop, Edge Feather, Horizontal Flip, Transform, Vertical Flip. (Camera View, Horizontal Hold, Vertical Hold in Obsolete.)
- **Transition**: Block Dissolve, Gradient Wipe, Linear Wipe. (Radial Wipe, Venetian Blinds in Obsolete [U for Venetian Blinds].)
- **Utility**: Cineon Converter.
- **Video**: Metadata & Timecode Burn-in, SDR Conform, Simple Text. (Clip Name, Timecode in Obsolete [D removed list].)
- **Obsolete**: folder holding the older effects listed in parentheses above plus Change Color, Change to Color, Channel Blur, Channel Mixer, Compound Blur, Fast Blur, Fast Color Corrector, Ghosting, Leave Color, Luma Corrector, Luma Curves, RGB Color Corrector, RGB Curves, Three-Way Color Corrector, Equalize [D: these names appear on Adobe's 26.0 removed list].

Fixed (intrinsic) video effects on every clip [D]: Motion (Position, Scale, Scale Width, Uniform Scale, Rotation, Anchor Point, Anti-flicker Filter [U for sub-params]), Opacity (Opacity, Blend Mode, masks), Time Remapping (Speed).

Blend modes [U]: Normal, Dissolve, Darken, Multiply, Color Burn, Linear Burn, Darker Color, Lighten, Screen, Color Dodge, Linear Dodge (Add), Lighter Color, Overlay, Soft Light, Hard Light, Vivid Light, Linear Light, Pin Light, Hard Mix, Difference, Exclusion, Subtract, Divide, Hue, Saturation, Color, Luminosity.

26.0 changes [D]: Legacy folder (Alpha Glow, Block Dissolve, Camera Blur, Color Emboss, Crop, Edge Feather, Gaussian Blur, Gradient Wipe, Linear Wipe, Magnify, Mosaic, Noise, Posterize, Ramp, Replicate, Twirl get "(Legacy)" suffix); renamed Motion Tile (was Clone To Transform), Color Mixer (was Channel Mix); hidden Obsolete (Advanced Lightning, Color Balance, Directional Blur, Lens Flare, Lightning, Rolling Shutter Repair, Echo, SDR Conform); removed list as above.

### 6.2 Video Transitions (25.x)

[D] from Adobe's list of video transitions, plus 3D Motion [D: appear in the 26.0 removed list].

- **3D Motion**: Cube Spin, Flip Over.
- **Dissolve**: Additive Dissolve, Cross Dissolve (default transition), Dip to Black, Dip to White, Film Dissolve, Morph Cut, Non-Additive Dissolve.
- **Immersive Video**: VR Chroma Leaks, VR Gradient Wipe, VR Iris Wipe, VR Light Leaks, VR Light Rays, VR Mobius Zoom, VR Random Blocks, VR Spherical Blur.
- **Iris**: Iris Box, Iris Cross, Iris Diamond, Iris Round.
- **Page Peel**: Page Peel, Page Turn.
- **Slide**: Band Slide, Center Split, Push, Slide, Split, Whip.
- **Wipe**: Band Wipe, Barn Doors, Checker Wipe, CheckerBoard, Clock Wipe, Gradient Wipe, Inset, Paint Splatter, Pinwheel, Radial Wipe, Random Blocks, Random Wipe, Spiral Boxes, Venetian Blinds, Wedge Wipe, Wipe, Zig-Zag Blocks.
- **Zoom**: Cross Zoom.

Transition Effect Controls [U]: Duration, Alignment (Center at Cut, Start at Cut, End at Cut, Custom Start), Start/End sliders with A/B previews, Show Actual Sources, Border Width, Border Color, Reverse, Anti-aliasing Quality, direction selector for directional transitions.

Dissolve semantics [D]: Additive adds B color to A then subtracts; Dip to Black affects lower tracks; Film Dissolve blends in linear (gamma 1.0) space; Morph Cut uses face tracking and interpolation, needs analysis; Non-Additive avoids brightening.

### 6.3 Audio Effects (25.x)

[D] from Adobe's Audio effects library page.

- **Amplitude and Compression**: Amplify, Channel Mixer, Channel Volume, DeEsser, Dynamics, Dynamics Processing, Hard Limiter, Multiband Compressor, Single-band Compressor, Tube-modeled Compressor.
- **Delay and Echo**: Analog Delay, Delay, Multitap Delay.
- **Filter and EQ**: Bandpass, Bass, FFT Filter, Graphic Equalizer (10, 20, 30 bands [U]), Highpass, Lowpass, Notch Filter, Parametric Equalizer, Scientific Filter, Simple Parametric EQ [U], Simple Notch Filter [U], Treble.
- **Modulation**: Chorus/Flanger, Flanger, Phaser.
- **Noise Reduction/Restoration**: Automatic Click Remover, DeHummer, DeNoise, DeReverb, Adaptive Noise Reduction [U].
- **Reverb**: Convolution Reverb, Studio Reverb, Surround Reverb.
- **Special**: Distortion, Fill Left with Right, Fill Right with Left, Guitar Suite, Invert, Loudness Radar, Mastering, Swap Channels, Vocal Enhancer, Binauralizer - Ambisonics [U], Panner - Ambisonics [U], Loudness Meter [D topic].
- **Stereo Imagery**: Stereo Expander, Balance [U].
- **Time and Pitch**: Pitch Shifter.
- Uncategorized at top level [U]: Balance, Mute, Volume.
- **Obsolete Audio Effects**: prompt to replace when opening projects [D].

Fixed audio effects on every clip [D]: Volume (Bypass, Level), Channel Volume, Panner (Balance/Pan).

Each audio effect has a Custom Setup UI (opens editor) and Individual Parameters, plus built-in presets [U].

### 6.4 Audio Transitions

[U, standard set]: **Crossfade**: Constant Gain, Constant Power (default), Exponential Fade.

---

## 7. Sequence settings and export

### 7.1 New Sequence dialog

Tabs [D]: Sequence Presets, Settings (labeled "General" in some docs), Tracks, VR Video [U].

**Sequence Presets tab** [D]: tree of preset groups: ARRI [U], AVC-Intra, AVCHD, Canon XF [U], Digital SLR, DNxHD/DNxHR [U], DV-24p, DV-NTSC, DV-PAL, DVCPRO50, DVCPROHD, HDV [U], Mobile and devices, RED [U], Social Media [U], XDCAM EX, XDCAM HD422, XDCAM HD; Custom folder for saved presets; description box on the right; Delete Preset, Import presets [U]. Sequence name field at bottom.

**Settings tab** [D]:

| Field | Type | Notes |
|---|---|---|
| Editing Mode | DD | Custom unlocks all fields |
| Timebase | DD | 10, 12, 12.5, 15, 23.976, 24, 25, 29.97, 30, 48, 50, 59.94, 60, 100, 119.88, 120 fps [U list] |
| Video: Frame Size H x V | NUM x NUM | max 10240 x 8192 [D] |
| Video: Pixel Aspect Ratio | DD | Square Pixels (1.0), D1/DV NTSC (0.9091), D1/DV NTSC Widescreen 16:9 (1.2121), D1/DV PAL (1.0940), D1/DV PAL Widescreen 16:9 (1.4587), Anamorphic 2:1 (2.0), HD Anamorphic 1080 (1.333), DVCPRO HD (1.5) [U list] |
| Video: Fields | DD | No Fields (Progressive Scan), Upper Field First, Lower Field First |
| Video: Display Format | DD | 30 fps Drop-Frame Timecode, 30 fps Non Drop-Frame Timecode, Frames, Feet + Frames 16mm, Feet + Frames 35mm [U list]; changing it does not change frame rate [D] |
| Video: Working Color Space | DD | Rec. 709, Rec. 2100 HLG, Rec. 2100 PQ [U list] |
| Video: Auto Tone Map Media | CB | [D] |
| Scale motion effects proportionally when changing frame size | CB | Sequence Settings only [D] |
| Audio: Sample Rate | DD | 32000, 44100, 48000, 88200, 96000 Hz [U list] |
| Audio: Display Format | DD | Audio Samples / Milliseconds [D] |
| Video Previews: Preview File Format | DD | e.g. QuickTime; I-Frame Only MPEG [U] |
| Video Previews: Codec | DD | e.g. Apple ProRes 422 LT [D] |
| Video Previews: Width / Height | NUM + Reset | [D] |
| Maximum Bit Depth | CB | [D] |
| Maximum Render Quality | CB | [D] |
| Composite in Linear Color (requires GPU or max render quality) | CB | [D] |
| Save Preset... | BTN | name and description [D] |

**Tracks tab** [U fields]: Video: number of tracks (default 3 [U]); Audio: Mix (Stereo, 5.1, Multichannel, Mono), number of channels for multichannel; audio track table (Track Name, Track Type: Standard / Mono / Adaptive / 5.1, Pan/Balance); Add, Delete; default 3 Standard audio tracks [U]; Save Preset.

**VR Video tab** [U]: Projection (None / Equirectangular), Layout (Monoscopic / Stereoscopic Over/Under / Stereoscopic Side by Side), Captured View horizontal and vertical degrees.

### 7.2 Export mode (File > Export > Media, Ctrl+M)

Layout (22.x+) [D for listed parts; U for layout detail]:
- Left column: Destinations list with toggles (Media File, plus social: YouTube, Vimeo, X, TikTok, Facebook, Behance, FTP, Frame.io) [U for list]; Quick Export from header bar [D].
- Settings: File Name, Location, Preset (with Preset Manager, More presets, Save preset) [D topics], Format.
- Collapsible sections: Video, Audio, Multiplexer, Captions, Effects, Metadata, General [D].
- Right: Preview player with Range dropdown (Entire Source, Source In/Out, Work Area, Custom) [U, Custom and Entire Sequence confirmed in Media Encoder doc], Scaling dropdown (Scale To Fit, Scale To Fill, Stretch To Fill) [U], Estimated file size [U].
- Buttons: Send to Media Encoder, Export [D].

**Video section** [D]:

| Field | Type | Notes |
|---|---|---|
| Match Source | BTN/CB | Supported for Animated GIF, BMP, Apple ProRes MXF OP1a, DPX, GIF, H.264, HEVC, JPEG, JPEG 2000 MXF OP1a, MPEG-2, OpenEXR, PNG, QuickTime, Targa, TIFF |
| Frame Size | DD | 4K, UHD, Quad HD, Full HD, HD, SD NTSC Wide, SD NTSC, Custom (W, H, lock aspect) |
| Frame Rate | DD | |
| Field Order | DD | Progressive, Upper First, Lower First |
| Aspect | DD | pixel aspect ratio |
| Render at Maximum Depth | CB | 32-bit float processing |
| Transparency (GIF) | DD | None, Dithered, Hard Edges |
| Performance (H.264/HEVC) | DD | Hardware Encoding (default), Software Encoding |
| Profile | DD | Baseline, Main, High, High10 (H.264); Main, Main10 (HEVC) |
| Level | DD | |
| Export Color Space | DD | Rec. 709 default; more options with High10/Main10 or ProRes max depth |
| HDR Graphics White (Nits) | DD | |
| Include HDR10 Metadata | CB | Color Primaries (Rec.709, P3D65 default, Rec. 2020), Luminance Min (default 0.0050, 0.0005 to 0.05), Luminance Max (default 1000, 100 to 4000), Content Light Level Maximum, Average |
| Bitrate Encoding | DD | CBR, VBR 1 pass, VBR 2 pass |
| Target Bitrate [Mbps] / Maximum Bitrate | SLIDER/NUM | |
| Key Frame Distance | CB + NUM | |
| Use Maximum Render Quality | CB | auto on with GPU renderer |
| Render Alpha Channel Only | CB | |
| Time Interpolation | DD | Frame Sampling, Frame Blending, Optical Flow |
| VR: Video Is VR, Frame Layout, Horizontal/Vertical Field of View | CB + DD | |

**Audio section** [D]: Audio Format (for H.264/HEVC/MPEG: AAC, Dolby Digital, MPEG), Audio Codec, Sample Rate, Channels (Mono, Stereo, 5.1; downmix only for 5.1 to stereo and stereo to mono), Audio Quality [U], Bitrate [kbps], Precedence (Bitrate / Sample Rate) [U].

**Multiplexer** [D]: Multiplexer (MP4, None for separate streams, MPEG standards), Stream Compatibility (Standard default).

**Captions** [D]: Export Options (None, Create Sidecar File, Burn Captions Into Video, Embed In Output File), File Format for sidecar (.scc, .mcc, .xml Timed Text, .stl EBU N19, .srt), Frame Rate.

**Effects** [D for section; U for list]: Lumetri Look/LUT, SDR Conform, Image Overlay, Name Overlay, Timecode Overlay, Time Tuner, Video Limiter, Loudness Normalization; Export Tone Mapping (three methods); master on/off switch on section header [D].

**Metadata** [D]: Export Options (Create Sidecar File, Embed in Output File, Embed and Create Sidecar, Minimum required, None [U]), Export Template (New, Edit), Include markers, Set Start Timecode, Metadata dialog button.

**General** [D]: Import into Project, Use Previews, Use Proxies (default off), Export Content Credentials (25.x+).

**Formats** [U for full list; D for direct-only items]: AAC Audio, AIFF, Animated GIF, Apple ProRes MXF OP1a, AS-10, AS-11, AV1 [unsure, recent builds], BMP (Windows), DNxHR/DNxHD MXF OP1a, DPX, GIF, H.264, H.264 Blu-ray, HEVC (H.265), JPEG, JPEG 2000 MXF OP1a, MP3, MPEG2, MPEG2 Blu-ray, MPEG2-DVD, MPEG4, MXF OP1a, OpenEXR, P2 Movie, PNG, QuickTime, Targa, TIFF, Waveform Audio, Windows Media, Wraptor DCP. Direct export (not via AME) [D]: AAF, BMP, DPX, EDL, JPEG, OMF, PNG, ProRes, TGA, TIFF, Final Cut Pro XML.

**Presets** [D]: Match Source - Adaptive High/Medium/Low Bitrate (H.264); Match Source (Rewrap) for MXF OP1a, QuickTime, DNxHR. Format-specific presets per destination [U].

Still frame export (camera button in Program/Source Monitor) [D topic]: name, format (BMP, DPX, JPEG, OpenEXR, PNG, Targa, TIFF), path, Import into Project [U].

---

## 8. Project panel

### 8.1 Views [D]

- **List View**: sortable columns, editable fields, Name column cannot be removed. Icon/label colors, nested bin twirl-downs.
- **Icon View**: thumbnails with hover scrub (Shift+H toggles, Shift held to enable temporarily), poster frame (Shift+P, clear Ctrl+Shift+P), usage badge with context menu to jump to sequence uses, drag to reorder, J/K/L and I/O on the thumbnail slider, Sort Icons menu (User Order, List View Sort, Metadata Sort ascending/descending).
- **Freeform View** (2023+): free placement, Alt+wheel or +/- zoom, Alt-drag snap edges, Align to Grid, Clip Size (Small/Medium default/Large/...), stacks, hover scrub, save/restore/delete layouts, metadata display customization.
- Bottom bar: Project writable/read-only lock, List, Icon, Freeform, zoom slider, Sort Icons (icon view), Automate to Sequence, Find (search bin), New Bin, New Item, Clear [D].

### 8.2 List View columns

[D for listed definitions; others U]: Name, Label, Frame Rate, Media Start, Media End, Media Duration, Video In Point, Video Out Point, Video Duration, Audio In Point, Audio Out Point, Audio Duration, Video Info, Video Usage, Audio Usage, Tape Name, Description, Comment, Log Note, Capture Settings, Status, Offline Properties, Scene, Shot, Client, Good, Media File Path, Media Type, Captured, Audio Info, Proxy, Proxy Media File Path, Color Space? (unsure), Subclip start/end [U]. Column chooser: panel menu > Metadata Display.

### 8.3 New Item menu [D for Bars and Tone, Color Matte, Universal Counting Leader, Adjustment Layer; U for rest]

- Sequence...
- Shared Project... [U]
- Offline File...
- Adjustment Layer... (Video Settings dialog: Width, Height, Timebase, Pixel Aspect Ratio)
- Bars and Tone... (dialog: Width, Height, Timebase, PAR, Audio sample rate [U]; default tone 1 kHz at -12 dB referenced to 0 dBFS [D])
- HD Bars and Tone... [U]
- Black Video...
- Captions... (format: CEA-608, CEA-708, Teletext, Open Subtitling, Australian OP-47, Subtitle [U])
- Color Matte... (size/timebase/PAR, then Color Picker, then name) [D]
- Universal Counting Leader... (size/timebase/PAR/sample rate, then setup: Wipe Color, Background Color, Line Color, Target Color, Numeral Color, Cue Blip on Out, Cue Blip on 2, Cue Blip at all Second Starts; 11 seconds long; double-click to re-edit) [D]
- Transparent Video...

### 8.4 Bins and organization [D topics]

New Bin (Ctrl+B), Bin from selection, Search Bin (saved query), Project Shortcut, open bin in place/new tab/new window (per General prefs), label colors, Find, Remove Unused, Consolidate Duplicates, Automate to Sequence dialog (Ordering: Sort Order / Selection Order; Placement: Sequentially / At Unnumbered Markers; Method: Insert Edit / Overwrite Edit; Clip Overlap N frames; Still Clip Duration: Use In/Out range or N frames per still; Apply Default Audio/Video Transition; Ignore Audio; Ignore Video [U for field list]).

### 8.5 Project panel context and panel menu [U]

New Bin, New Search Bin, New Item >, Import..., Find..., Rename, Make Subclip, Edit Subclip, Edit Offline, Label >, Speed/Duration, Audio Gain, Modify > (Audio Channels, Interpret Footage, Timecode), Proxy > (Create Proxies, Attach Proxies, Reconnect Full Resolution Media), Make Offline, Link Media, Replace Footage, Merge Clips, Create Multi-Camera Source Sequence, Disable Masterclip Effects, Reveal in Explorer, Properties, New Sequence From Clip, Sequence Settings (on sequences), Duplicate, Set Poster Frame, Clear Poster Frame. Panel menu adds: Close Panel, Undock, View > List/Icon/Freeform, Thumbnails, Hover Scrub, Refresh Sort, Metadata Display..., Font Size, Preview Area.

---

## 9. Color, graphics, effect controls

### 9.1 Lumetri Color panel (24.x/25.x)

Sections, top to bottom. Section names [D for Lumetri effect existence and scopes; U for control lists]. The panel was retired in 27.0 and its controls moved to Properties [D].

Header: target clip name, Lumetri effect instance dropdown (multiple Lumetri effects per clip, rename, add new) [D topic], on/off checkbox per section.

**Basic Correction** [U]:
- Input LUT (dropdown, Browse) (moved to Settings/Color Management in 25.2+ [U])
- HDR White (when HDR)
- White Balance: WB Selector eyedropper, Temperature, Tint
- Tone: Exposure, Contrast, Highlights, Shadows, Whites, Blacks, HDR Specular
- Auto, Reset buttons
- Saturation

**Creative** [U]:
- Look (dropdown, Browse, thumbnail preview with arrows), Intensity
- Adjustments: Faded Film, Sharpen, Vibrance, Saturation, Shadow Tint wheel, Highlight Tint wheel, Tint Balance

**Curves** [U]:
- RGB Curves: master (white) plus Red, Green, Blue channel buttons; click to add points, Ctrl-click delete, HDR Range slider
- Hue Saturation Curves: Hue vs Saturation, Hue vs Hue, Hue vs Luma, Luma vs Saturation, Saturation vs Saturation, each with eyedropper and reset

**Color Wheels & Match** [U]:
- Comparison View toggle, Apply Match, Face Detection checkbox
- Shadows, Midtones, Highlights wheels each with brightness slider; HDR Range

**HSL Secondary** [U]:
- Key: Set color eyedropper, add color, remove color; H, S, L range sliders with feather; Color/Gray toggle (preview mode: Color/Gray, Color/Black, White/Black); Invert Mask; Reset
- Refine: Denoise, Blur
- Correction: single wheel or three-way (Shadows/Midtones/Highlights) toggle, Temperature, Tint, Contrast, Sharpen, Saturation

**Vignette** [U]: Amount, Midpoint, Roundness, Feather.

Masks on the Lumetri effect via Effect Controls (ellipse, 4-point polygon, pen) with tracking [D topic].

Export: Save .cube / .look from the Lumetri panel menu [D topic].

### 9.2 Lumetri Scopes

[D]: Vectorscope YUV (saturation radial, hue angular, color target boxes), Histogram (per channel, min/max values), Parade (RGB, plus YUV variants via Parade Type), Waveform (RGB, Luma IRE -20 to 120, YC, YC No Chroma).
[U]: Vectorscope HLS, presets menu, colorspace (Automatic, Rec. 601, Rec. 709, Rec. 2100), 8-bit / Float / HDR scale, brightness slider, Clamp Signal, multiple scopes at once.

Program Monitor Display Mode also shows legacy scopes (YC Waveform, Vectorscope, YCbCr Parade, RGB Parade) [U].

### 9.3 Effect Controls panel features

[D]:
- Header: sequence name, clip name (Master/clip toggle for master clip effects [U])
- Show/Hide Timeline View button; mini timeline zoomed to clip In/Out when Pin to Clip is on
- Current time display, Filter Properties (show only keyframed/edited properties), Play only the audio for this clip, Toggle looping audio playback
- Each effect: twirl, fx bypass toggle, Reset Effect, masks (Create ellipse mask, Create 4-point polygon mask, Free draw bezier)
- Each property: stopwatch (Toggle Animation), value hot-text (drag or type), Add/Remove Keyframe, Go to Previous/Next Keyframe, Reset Parameter
- Expand property to see Value graph and Velocity graph; drag Bezier handles
- Summary keyframes on collapsed effect headings
- Markers in Effect Controls time ruler [D topic]

Mask controls [D topics]: Mask Path (track backward/forward one frame, track backward/forward; tracking method Location, Location and Scale, Location Scale and Rotation; Preview toggle), Mask Feather, Mask Opacity, Mask Expansion, Inverted.

Keyframe interpolation [D]:

| Type | Behavior |
|---|---|
| Linear | Uniform rate of change; abrupt start/stop |
| Bezier | Manual handles, independent per side (can make a corner) |
| Auto Bezier | Smooth, handles update automatically when value changes; default spatial method |
| Continuous Bezier | Smooth, manual handles locked together on both sides |
| Hold | Value jumps at next keyframe; temporal only; graph is a flat line |
| Ease In | Slows the approach into a keyframe |
| Ease Out | Accelerates leaving a keyframe |

Temporal vs spatial interpolation are set separately; spatial applies to Position-like properties with a motion path in the Program Monitor [D]. Ctrl-click a keyframe toggles Linear and Auto Bezier [D]. Copy/paste keyframes, delete, select (Shift, marquee), move playhead to keyframe, snap keyframes to playhead [D topics].

Panel menu [U]: Pin to Clip, Snap, Show Audio Time Units, Loop, Audio Playback, Effect Enabled, Remove Effects..., Save Preset..., Undock, Close.

Effect presets [D topics]: Save Preset dialog with type Scale / Anchor to In Point / Anchor to Out Point; presets appear in Presets bin.

### 9.4 Essential Sound panel

[D for types and goals; U for control list]
- Assign type: Dialogue, Music, SFX, Ambience; Clear Audio Type; preset dropdown; Save preset.
- Dialogue: Loudness (Auto-Match), Repair (Reduce Noise, Reduce Rumble, DeHum 50/60 Hz, DeEss, Reduce Reverb), Clarity (Dynamics, EQ preset + amount, Enhance Speech male/female tone; 24.x AI Enhance Speech), Creative (Reverb preset + amount), Clip Volume (Level, Mute).
- Music: Loudness, Duration (Remix: target duration, Stretch), Ducking (duck against Dialogue/Music/SFX/Ambience/Unknown, Sensitivity, Reduce by, Fades, Generate Keyframes), Clip Volume.
- SFX: Loudness, Creative (Reverb), Pan, Clip Volume.
- Ambience: Loudness, Creative (Reverb, Stereo Width), Ducking, Clip Volume.

### 9.5 Essential Graphics (24.x) and Properties text controls (25.x)

24.x Essential Graphics: **Browse** tab (My Templates, Adobe Stock, local MOGRT folders, search, install) and **Edit** tab [D for existence; U for details]:
- Layer list (text, shape, clip layers, groups), new layer button, show/hide, reorder, responsive design
- Responsive Design - Position (pin to video frame or another layer, edges)
- Align and Transform: align buttons (left/center/right/top/middle/bottom, distribute), Position, Anchor Point, Scale (lock), Rotation, Opacity
- Styles: Track Style / Linked Style / Master Style dropdown, create, push, sync [D topics]
- Text: Font family, Font style, Size, alignment (left/center/right, justify last line left/center/right/all), Tracking, Kerning, Leading, Baseline Shift, Tsume, Tab widths, Faux Bold, Faux Italic, All Caps, Small Caps, Superscript, Subscript, Underline
- Appearance: Fill (solid, gradient linear/radial in 24.x [U]), Stroke (multiple, Outer/Inner/Center, width), Background (opacity, size, corner radius), Shadow (multiple; color, opacity, angle, distance, size, blur), Mask with Text
- Responsive Design - Time: Intro Duration, Outro Duration, Roll (Start off screen, End off screen, Preroll, Postroll, Ease In, Ease Out)

Graphics preferences that seed new layers: section 5.11.

25.x [D]: editing moved to **Properties** panel (multi-select edits shared properties, dashes for mixed values), template browsing moved to **Graphics Templates** panel.

Captions styling [D topics]: caption tracks, styles for captions, single-word captions, translate captions, import .srt/.scc etc., upgrade caption to graphic.

---

## Gaps and uncertainty

- Adobe does not publish a full menu reference. Section 1 is my 25.x knowledge, cross-checked only where the shortcut doc names a command. The 26.0 menu reorganization moved many items into submenus.
- Most preference defaults are undocumented; I marked them [U] or "not documented". The doc states Auto Save "every five minutes" while the field default I remember is 15 minutes; verify in the app.
- Color Correction video effect category contents were not listed on the fetched page.
- Lumetri Color panel and Essential Graphics control lists are [U]; the 2024/2025 versions of those Adobe pages were not retrievable (Adobe now serves 26.x/27.x content, and the Wayback copy was missing).
- Device Control and Capture preferences may no longer exist in 25.x.
- Sync Settings preferences not fetched.
- Tool keys for Rolling Edit (N), Rate Stretch (R), Slide (U), Zoom (Z) come from older Adobe tables and third-party lists.

## Sources

- https://helpx.adobe.com/premiere-pro/using/default-keyboard-shortcuts.html (Wayback copy, updated Jun 9 2025)
- https://helpx.adobe.com/premiere/desktop/get-started/keyboard-shortcuts/default-keyboard-shortcuts.html
- https://helpx.adobe.com/premiere-pro/using/preferences.html (Wayback copy, updated Oct 23 2024)
- https://helpx.adobe.com/premiere/desktop/get-started/preferences-and-settings/preferences-overview.html and the per-category pages under the same folder (general, appearance, audio, audio-hardware, auto-save, collaboration, color, control-surface, graphics, labels, media, memory, playback, timeline, transcription, trim, ai-models)
- https://helpx.adobe.com/premiere/desktop/troubleshooting/preferences-and-settings-issues/reset-preferences-at-launch.html
- https://helpx.adobe.com/premiere/desktop/troubleshooting/media-issues/clear-media-cache-using-preferences.html
- https://community.adobe.com/t5/premiere-pro-beta-discussions/discuss-reset-options-at-launch/td-p/13345073
- https://community.adobe.com/t5/premiere-pro-beta-discussions/now-in-beta-cleaner-more-organized-menus-across-premiere-pro/td-p/15471699
- https://helpx.adobe.com/premiere/desktop/add-video-effects/effects-and-transitions-library/list-of-effects-and-transitions.html
- https://helpx.adobe.com/premiere/desktop/add-video-effects/effects-and-transitions-library/effects-and-transitions-reorganization.html
- https://helpx.adobe.com/premiere/desktop/add-video-effects/effects-and-transitions-library/ (adjust, blur-and-sharpen, channel, color-correction, distort, generate, image-control, immersive-video, keying, noise-and-grain, perspective, stylize, time, transform, transition, utility, video-effects, list-of-video-transitions, list-of-video-dissolve-transitions)
- https://helpx.adobe.com/premiere/desktop/add-audio-effects/apply-audio-effects/audio-effects-library.html
- https://helpx.adobe.com/premiere-pro/using/workspaces.html (Wayback copy, updated Oct 14 2024)
- https://helpx.adobe.com/premiere/desktop/get-started/tour-the-workspace/what-are-workspaces.html
- https://helpx.adobe.com/premiere/desktop/get-started/tour-the-workspace/tools-panel-and-options-panel.html
- https://helpx.adobe.com/premiere/desktop/get-started/tour-the-workspace/change-create-reset-workspaces.html
- https://helpx.adobe.com/premiere/desktop/get-started/tour-the-workspace/clip-details-in-the-info-panel.html
- https://helpx.adobe.com/premiere-pro/using/creating-changing-sequences.html (Wayback copy)
- https://helpx.adobe.com/premiere/desktop/edit-projects/change-clip-sequence/ (sequence-settings-reference, sequence-presets-and-settings, change-sequence-settings, edit-track-appearance, snap-clips, navigation-controls-in-the-timeline, sync-lock-to-prevent-changes)
- https://helpx.adobe.com/premiere/desktop/edit-projects/intro-to-editing/ (work-with-clips-on-the-timeline-using-track-targeting, add-media-to-the-timeline-using-source-patching)
- https://helpx.adobe.com/premiere/desktop/edit-projects/change-clip-speed/change-clip-speed-using-the-speedduration-option.html
- https://helpx.adobe.com/premiere/desktop/render-and-export/render-sequences-for-playback/ (render-a-section-of-a-sequence, use-preview-files-when-rendering)
- https://helpx.adobe.com/premiere/desktop/render-and-export/export-files/ (overview-of-export-settings, basic-video-settings, video-encoding-settings, export-video-and-audio-files, export-options-in-premiere, supported-export-file-formats)
- https://helpx.adobe.com/premiere/desktop/add-video-effects/control-effects-and-transitions-using-keyframes/ (change-keyframe-interpolation-method, control-effect-changes-using-keyframe-interpolation, view-keyframes-in-the-effect-controls-panel)
- https://helpx.adobe.com/premiere/desktop/add-video-effects/apply-video-effects/ (about-effect-controls-panel, create-adjustment-layers)
- https://helpx.adobe.com/premiere/desktop/add-video-effects/commonly-used-effects/ (calibrate-audio-and-video-using-bars-and-tone, create-a-counting-leader, create-color-matte-clips, apply-motion-effect)
- https://helpx.adobe.com/premiere/desktop/correct-color/color-mode-fundamentals/lumetri-color.html
- https://helpx.adobe.com/premiere/desktop/correct-color/add-color-effects/available-lumetri-scopes.html
- https://helpx.adobe.com/premiere/desktop/get-started/customize-the-project-panel/ (list-view-columns, customization-options-for-the-project-panel, customize-icon-view-in-project-panel, customize-freeform-view-in-project-panel)
- https://helpx.adobe.com/premiere/desktop/get-started/source-and-program-monitor-adjustments/ (about-source-monitor-and-program-monitor, display-controls-in-the-source-and-program-monitors)
- https://helpx.adobe.com/premiere/desktop/add-audio-effects/adjust-volume-and-levels/audio-editing-with-essential-sound-panel.html
- https://helpx.adobe.com/premiere/desktop/add-audio-effects/advanced-audio-techniques/about-audio-track-mixer.html
- https://helpx.adobe.com/premiere/desktop/add-text-images/stylize-text/about-properties-panel.html
- https://nhtraining.syr.edu/premiere-hotkeys-shortcuts/ (tool keys)
