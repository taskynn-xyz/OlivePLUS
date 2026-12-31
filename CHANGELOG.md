# Changelog

Release summary for OlivePLUS. The in-app copy of the full list lives in **Help → Changelog**
(`Olive/changelog/changelog.html`), and the implementation notes in **Help → Build Notes**
(`Olive/changelog/buildnotes.txt`).

## 1.2.4 — December 2026

### Fixes and improvements

- **Exported audio speed** — exported audio no longer runs ahead of the video when rendering at
  high bitrate. Export now waits for every audio track to finish mixing each frame, and the audio
  output thread no longer reads the shared audio buffer during export.
- **Loading screen** — opening a project now shows the loading progress window until the sequence
  is ready, so the empty timeline no longer looks like the sequence is gone.
- **Packages** — Windows and Linux only. macOS is not included for now.

## 1.2.3 — December 2026

### Fixes

- **Linux sequence crash** — opening or creating a sequence no longer crashes the render thread.
  The offscreen render surface now uses the viewer context format, and the render thread checks
  that its OpenGL context is current before drawing.

## 1.2.2 — December 2026

### Fixes and improvements

- **Elastic easing** — Amplitude now controls only the bounce. Zero keeps a smooth ease-out curve
  instead of turning linear, and higher values add more bounce to that ease.
- **Wider easing limits** — Amplitude now goes from 0 to 10 and Decay from 0 to 5 for the Elastic
  and Bounce presets.
- **Motion blur trails** — Transform and Shake motion blur now run after the transform in sequence
  space, so the blur trail can extend outside the image edges. Parent motion and combined Transform
  and Shake motion are included.

## 1.2.1 — December 2026

### Fixes

- **Extruded Text motion blur** — 3D Extruded Text now follows the 3D Transform's Motion Blur
  shutter settings (Shutter Angle, Shutter Phase and Blur Samples). The 3D mesh is sampled at
  sub-frame times and averaged, so extrusion, rotation and perspective motion blur together.

## 1.1.2 — December 2026

### Features

- **Effect and generator presets** — save parameter values as named presets, then choose and apply
  them from the effect header. The chooser opens in a compact window. Presets include keyframes and
  stay available between projects.

### Fixes and improvements

- **Text tracking and kerning** — tracking now changes the space between characters. Kerning keeps
  letter pairs aligned, and negative tracking stops before letters overlap.
- **OpenFX GPU rendering** — use an OFX plug-in's OpenGL renderer when available, with CPU rendering
  as a fallback. Restore Olive's OpenGL context after plug-ins that switch it.
- **Red Giant Universe hang** — handle older OFX plug-ins that read one-value properties at index 1,
  so Universe effects do not receive a zero frame rate and stall rendering.

## 1.1.1 — December 2026

### Fixes

- **Collapse animation** — hiding and showing parameters in Effect Controls no longer jitters.
  Collapsible sections and effect headers stay in place while the section height changes, so
  effect rows do not jump down and snap back. Collapsing or expanding again mid-animation
  continues from the current height and fade instead of restarting.

## 1.1 — December 2026

### Plug-ins and effects

- **OpenFX (OFX) plug-in support** — video OFX effects and generators load from `OFX_PLUGIN_PATH`,
  bundled `ofx` / `effects/ofx` folders, and the standard OFX locations on Windows, Linux and
  macOS. CPU rendering supports RGBA float and byte images, preview-quality scaling, generators
  without input, and OFX effects on adjustment layers. OFX parameters map to effect rows: Double,
  Integer, Boolean, Choice, RGBA/RGB, String, 2D/3D vectors, with hidden parameters skipped.
  Animated OFX parameters read Olive keyframes, so motion-dependent plug-ins work. OFX groups and
  pages become collapsible sections in Effect Controls, including Sapphire-style section grouping.
  OpenFX transitions, paint and retimer plug-ins, OpenGL OFX plug-ins and custom OFX overlay UI are
  not supported.
- **Effect picker window** — Add Effect and Add Transition open a searchable floating window with a
  category tree instead of a cascading menu. Type to filter, then double-click or press Enter.
- **Mask effect** (Distort) — Bezier mode with a closed path you can drag in the viewer with
  keyframable anchors and handles, plus Auto Subject mode that estimates the foreground from the
  border colours, edges, centre bias, sensitivity, feathering and temporal smoothing. New
  MaskPathField and EffectGizmo Bezier support.
- **Variable font axes** — the Text and Title effects list sliders for each axis of a variable font
  (for example weight and width). Title also wraps and aligns text using the variable font metrics.
- **Effect ordering** — plain image effects and OFX effects now run in sequence space after the
  clip's Transform / 3D Transform, so they are not transformed twice. Nested sequences keep the
  normal chain. CPU image effects receive the real frame width, height and stride.
- **Thread-safe effect fields** — effect field values and keyframes are guarded by a mutex while
  the UI edits them and render threads read them. Keyframe undo/redo, NaN guards, keyframe lookup
  fallbacks and effect value clamping reduce crashes and invalid values during editing.
- **Text and value safety** — text rendering clamps invalid padding, position, outline and shadow
  values; Title and Rich Text guard against bad sizes and NaN; the timecode effect applies its
  prepend text; label sliders ignore NaN, avoid overflow and never display `-0`.

### Playback cache and performance

- **Automatic playback cache** — preview frames are cached as they render in RAM up to the
  configured limit, then in a temporary disk cache up to the disk limit. Cached frames are reused
  for playback and for prerendering. Editing a clip marks old frames stale instead of showing them;
  changing sequence or preview quality clears the cache. Limits are set in Preferences → Playback
  and in the prerender dialog.
- **Cache bar** — a bar above the timeline shows cached frames in green and stale frames in blue.
- **Prerender dialog** (Playback → Prerender..., Ctrl+Shift+R) — prerenders into the playback cache
  for the entire sequence, work area, playhead to end, start to playhead, selected clips or a custom
  range. Options include preview quality, frame step, skip or overwrite existing frames, retries,
  reverse order and clearing the cache first. Shows progress, counts, elapsed/remaining time, and
  supports pause, resume, stop and clear. It renders a private sequence copy on a shared OpenGL
  context, so it does not move the playhead and stops if the project changes.
- **CPU Threads** (*Preferences → General*, formerly Preview Threads) — controls decoding and CPU
  effects (OFX, Mask, blur and shape feathering) through a shared thread pool. Automatic uses all
  cores. GPU compositing still runs on the render thread.
- **Rendering and UI performance** — cached timeline base layer and ruler, viewer mipmaps built
  only when the image is minified, cached viewer timecodes and sequence end frame, faster keyframe
  drawing and graph curve caching, and reduced per-frame copies.

### Interface and themes

- **25 colorways** — Olive Dark and Olive Light (default), Midnight, Nord, Forest, Ocean, Dusk,
  Ember, Wine, Graphite, Cobalt, Solarized Dark/Light, Gruvbox Dark/Light, Dracula, Tokyo Night,
  Monokai, Catppuccin Mocha/Latte, Rose Pine, Paper, Sand, Mint and Lavender, plus native Windows
  styling. Pick them from the new **Settings → Colorway** menu or Preferences → Appearance, with a
  live preview and Cancel restoring the previous colorway. Custom-painted panels use the theme
  colours too.
- **Settings menu and Preferences redesign** — the old Preferences menu item moved to the new
  Settings menu. Preferences now has a sidebar (General, Behavior, Appearance, Animations,
  Playback, Audio, Keyboard), grouped controls and a colorway preview.
- **Project panel and controls** — cleaner toolbar spacing, exclusive checkable Tree/Icon/List view
  buttons, and refreshed check, chevron and control styling across menus, combo boxes, sliders and
  checkboxes. Styles and palettes apply application-wide, so dialogs, menus and floating panels
  follow the theme.
- **Timeline clip badges** — clips show type icons and labels for Video, Audio, Image, Sequence,
  Text, Shape, Solid, Camera, Null, Adjustment and 3D Transform; tooltips show the types and the
  clip's parent name.
- **Range Select tool** (R, or Tools → Range Select Tool) — drag in the timeline or ruler to set
  the work area (In/Out range) with a visible accent overlay; a zero-length drag clears it.
- **Effect Controls** — OFX groups and pages appear as collapsible sections, layout and keyframe
  navigator alignment were corrected, and effects animate in and out with the shared motion
  system.

### Animations, scrolling and zooming

- **New Preferences → Animations page** — Enable UI Animations, Animation Speed and Motion Blur
  strength; Smooth Scrolling with duration and wheel speed; Smooth Zooming with duration and wheel
  speed; and Zoom Around Mouse Pointer. All settings are saved in the configuration file.
- **Smoother scrolling** — eased wheel scrolling in the timeline, viewer waveform and picture,
  effect controls, keyframe view and graph editor. New wheel input retargets from the current
  position, so motion does not jump or snap back between frames.
- **Smoother zooming** — eased wheel zooming in the timeline, viewer, effect keyframes and graph
  editor, anchored to the mouse pointer when enabled (or the playhead/view centre when disabled).
  Viewer zoom keeps its scroll position instead of recentering, and zoom buttons use the same
  smooth path.
- **UI motion system** — shared fluid motion for menus, effect panels and collapsing sections,
  with configurable speed, blur and an instant-change mode when animations are disabled.
  Collapsing and expanding again mid-animation continues from the current height and opacity
  instead of restarting or snapping.
- **Playback snap fix** — the viewer no longer resets its playback clock when audio wakes up, which
  could make the playhead step back to the previous frame. Playback timing uses a monotonic timer
  and precise update timer; the timeline auto-scroll keeps repainting while smooth-scrolling.

### Graph editor and keyframes

- **Rebuilt Graph Editor** — header with the selected clip/effect/property and keyframe count,
  Linear / Bezier / Hold / Ease In/Out buttons, Fit Selection / Fit All / Reset View buttons,
  keyframe navigator, a value bar with per-curve show/hide buttons and drag sliders, and an empty
  state with hints.
- **Curve editing** — click a curve to add a key; drag keys or Bezier handles; marquee and
  Shift-select keys; middle-drag to pan; wheel scroll and Ctrl+wheel zoom. Shift locks handles to
  one axis and Ctrl breaks handle symmetry. Easing context menu offers Ease In/Out, Sharp In/Out,
  Ease In and Ease Out. Handles can cross the segment midpoint to make S-curves.
- **Shortcuts and nudging** — arrow keys nudge selected keys in time/value (Shift moves 10), 0 fits
  all, 1 fits selection, R resets view, Esc clears selection. Fit/reset also work from the toolbar.
- **Keyframe view** — offset-curve/cached keyframe drawing, smooth cursor-anchored zoom, and shared
  easing commands.
- **Graph view smooth motion** — eased pan/zoom that retargets from the current view and cancels
  smoothing on direct pans or external setters.

### Fixes and compatibility

- Parenting choices in the timeline Parent menu and Clip Properties are limited to the tracks
  directly above and below each selected clip's own track, keep an existing parent listed, and
  reject cycles.
- Project loading accepts both wrapped (`<sequences><sequence>...`) and older flat project XML
  layouts, fixes progress division by zero, and only opens a sequence whose `open` flag is 1.
- Copying a sequence for prerendering preserves parent links and shared transitions.
- Fixed stale preview frames after changes, cache invalidation on sequence/quality changes, and
  viewer scroll reset on zoom.
- Build: variable fonts require FreeType; CI installs FreeType on Windows, Linux and macOS. OpenFX
  headers are bundled under `include/openfx` (BSD-3-Clause).

## 1.0.2 — November 2026

### GPU and performance

- **GPU Acceleration level** (*Preferences → General*) — Light, Balanced or Aggressive. The level
  picks the viewer's multisampling and vsync, and now also caps the preview resolution: Light never
  previews above half resolution, which is the setting that actually decides how hard the GPU works.
  Applied at start-up.
- **Preview Threads** (*Preferences → General*) — how many CPU threads each decoder may use while
  caching preview frames, or Automatic to use every core. Compositing stays on the single GPU render
  thread.
- **GPU picker** (*Preferences → General*) — on a machine with more than one graphics adapter, choose
  the one Olive runs on. Adapters are listed with their memory, integrated ones are marked, and the
  choice is handed to Windows and the driver through the same per-application preference the Display
  settings write (with the NVIDIA Optimus / AMD PowerXpress request as a fallback). Takes effect on
  the next launch.

### Export

- **AMD AMF and Intel QuickSync** join **NVIDIA NVENC** in the Export dialog's Encoder row, for
  H.264/H.265. Only vendors present in the machine are listed, and every hardware encoder is probed
  with a throwaway context first, so an export falls back to the software encoder instead of failing
  when the GPU, driver or FFmpeg encoder is missing.

## 1.0.1 — November 2026

- 3D parenting for adjacent tracks, including 3D nulls that pivot their children around the null's
  own centre, and camera rigs driven by a 3D null.
- Glow effects (Deep Glow, Neon Glow, Inner Glow, Bloom) gained method pickers and a jittered kernel,
  removing the spoke-like streaking in the halo.
- Text stylisers moved into the Stylize category; colour swatch fixes; Gradient Ramp removed.
- Help → Changelog and a bundled Build Notes tab.
- Playback Quality menu (Full, 1/2, 1/4, 1/8, 1/16) and export fixes.

## 1.0.0 — November 2026

First OlivePLUS release, forked from Olive 0.1.2.
