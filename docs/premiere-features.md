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

