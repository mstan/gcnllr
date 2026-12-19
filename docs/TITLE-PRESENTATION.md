# Title presentation data

The shared launcher reads optional `application` defaults from the title profile:

| Field | Meaning | Default for existing profiles |
| --- | --- | --- |
| `native_fps` | Game's native frame rate with interpolation off | 30 |
| `internal_scale` | Initial internal rendering scale, 1 through 4 | 2 |
| `interpolation_fps` | Native cadence (off), `"display"`, or a higher target from 60, 120, 144, 165 and 240 fps | 60 |

The **Display refresh** setting resolves the primary monitor's current
refresh rate on Play, up to 360 Hz, with a 60 Hz fallback.
The launcher only lists fixed targets above the declared native cadence.
Turn **Frame interpolation** off for native presentation. A default or saved
target equal to the native rate also selects Off. The launcher keeps other
saved choices and only generates frames above the game's native rate.
These settings leave simulation speed unchanged.

For a 60 fps title starting at native resolution with 120 fps presentation:

```json
"application": {
  "native_fps": 60,
  "internal_scale": 1,
  "interpolation_fps": 120,
  "widescreen": false
}
```

`widescreen: false` hides the widescreen mod and keeps the original aspect path.
Declare widescreen support only when the title supplies its framing data/hooks.
With widescreen on, the renderer draws at the presented aspect:
round(640 x scale x expansion) by 480 x scale host pixels. A window resize
applies after 250 ms (frozen once a rollback build takes its first EFB
snapshot). Guest viewports, copy sizes and memory stay 640 by 480.
Off keeps the original 4:3 target. `GCNLLR_WIDE_TARGET=0` restores the
stretched 4:3 target for comparison.
No launcher or presentation implementation belongs in the title repository.

## Mouse and keyboard

Titles with a native relative aim hook can declare `application.mouse_actions`
and `application.mouse_help` to opt into a rebindable GameCube pad layout.
The player selects Keyboard in Controls and enables Mouse + Keyboard in Mods.
The shared input layer supplies movement, buttons and trigger pressure on
that port. The title hook reads relative motion through
`gcn_native_keyboard_mouse` during gameplay. Stop requesting motion or use
`GCNLLR_MOUSE_NO_ACTIVATE` while scripted input or a menu owns the player.

Provide one entry for each of `up down left right a b x y z start l r soft-l
soft-r confirm cancel aim-modifier`. Each contains a label, group and up to three SDL
scancodes or mouse buttons, for example
`"a": {"label":"Interact","group":"Actions","bindings":"key:8,key:44"}`.
Use `none` for an empty binding. Confirm and cancel apply to menus. The
soft trigger actions supply analog pressure without the digital click.
The aim modifier is recorded in the mouse sample's `lock_on` field.
Vertical inversion applies only while holding it so directional gestures
continue to match the screen. The title defines the gesture response.
This layout starts disabled. Existing titles without these fields retain
their original bindings and defaults.

First-person titles can keep the default relative mouse controls and
specialize the four C-stick choices with `application.mouse_beams`. Supply
`up`, `right`, `left` and `down` entries with the same label, group and bindings
fields, plus `application.mouse_help`. This layout starts enabled for the
keyboard player. Existing user bindings take precedence. The two layouts are
mutually exclusive. The helper in `gcnllr/native_mouse_look.h` applies relative
yaw to a Z-up actor basis without moving its origin.

## Linked handhelds

Set `application.handheld_scale` to an integer from 1 to 4 and
`application.handheld_interpolation` to a boolean for the initial linked
display settings. They default to 2 and true. A fresh profile can start at
native resolution and cadence with 1 and false. Saved choices take precedence.

For titles with `build.gba_link`, set `application.handheld_widescreen` to
`true` to expose an independent Handheld widescreen mod. When both are
supported the console control is named Main screen widescreen. Each mod
defaults to Fit to screen and remembers its own choice of Fit to screen,
16:9, 21:9 or 32:9 even while disabled. Off uses the original framing.

The single handheld setting applies to every linked display. Fit to screen
uses each drawable's pixel dimensions independently and retains the full
native 240 by 160 area in narrower windows. The handheld renderer consumes
the frame's original raster inputs, including each row's registers and
tile data, at the expanded width. These dimensions belong to presentation
and do not change the client program or the console clock.

An embedded client with a fixed status layer can declare
`"hud": {"background": 0, "top_rows": 32}` under `build.gba_link`.
The optional `build.gba_link.hud` describes a single background (0 through
3). The upper strip (1 through 160 scanlines) splits at the native midpoint
and anchors to the left and right edges. Remaining rows of this layer stay
centered. The layer appears only once even when the window is wider than
its tilemap. Other backgrounds retain their own scrolling coordinates.
Off and native-width windows keep the original geometry.

For contiguous 512-pixel text maps, list the scrolling world layers in
`build.gba_link.camera_backgrounds`. The presentation camera keeps those
layers and sprites together and anchors at map edges. The two hardware
pages form one map. Empty columns can separate smaller interiors. A view
wider than the full map continues the outer terrain tiles without duplicating
sprites. Other layers, including prompts, stay on the native canvas.

Linked titles can enable `application.netplay` without a split-screen draw
hook. Recomp Net synchronizes the assigned seats at the same field boundary
used for local handheld input. The host chooses **Only my GBA** (default)
or **All GBAs** in the lobby. The match identity includes the rule and the
linked runtime libraries. Every peer still runs all handhelds and shares
the main screen. Local aspect preferences and window positions stay local.


Function-native titles needing no custom hook bodies may omit `build.hooks`.
The shared generator still consumes their symbols, native binding declarations
and optional decomp overlay; no empty game-owned hook file is required.
