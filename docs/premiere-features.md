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

