# UI art

Pixel art for the HUD and menus: worn wood, iron, bone, and the staff's green
glow. Drawn in Aseprite by `tools/gen_ui_assets.lua`. The game loads the
`.png` files; `src/*.aseprite` are the layered sources.

```
Aseprite --batch --script-param out=F:/Polygame/assets/ui --script tools/gen_ui_assets.lua
```

Running it overwrites every file here, including the sources.

## Drawing it

- Draw at 2x at 1280x720, integer scales only, with `TEXTURE_FILTER_POINT`.
- All numbers below are in art pixels: multiply by the scale.
- Animated files are horizontal strips of 4 frames, 140 ms each.
- No text is baked in. Labels and numbers come from the game.

## Health bar

Draw in this order, relative to the top left of the 176x42 frame:

| File | Position | Notes |
| --- | --- | --- |
| `healthbar_back` | 40, 17 | empty tube, 118x8 |
| `healthbar_fill` | 40, 17 | 4 frames of 118x8; crop the width to the health fraction |
| `healthbar_edge` | right end of the fill, minus 3 | 3x8; skip it when full or empty |
| `healthbar_orb` | 7, 8 | 4 frames of 26x26; centre at 20, 21 has room for the age |
| `healthbar_frame` | 0, 0 | 176x42, on top of everything |

## Action bar

`actionbar_left`, one `actionbar_slot` per ability, `actionbar_right`. Any
number of slots works.

| File | Size | Notes |
| --- | --- | --- |
| `actionbar_left`, `actionbar_right` | 44x68, 4 frames | start 24 px above the slots because of the candles |
| `actionbar_slot` | 34x44 | icon at 5, 6 (24x24); key label centred at 17, 38 |
| `actionbar_ready` | 34x44, 4 frames | over the slot when the ability is off cooldown |
| `icon_dash`, `icon_grave_bolt`, `icon_hex_slam` | 24x24 | |

For a cooldown, draw a dark rectangle over the part of the icon still waiting.

## Menus

Nine-patch files (`NPatchInfo`, same border on all four sides):

| File | Size | Border |
| --- | --- | --- |
| `panel` | 64x64 | 20 |
| `button_normal`, `_hover`, `_pressed`, `_disabled` | 48x20 | 7 |
| `tooltip` | 24x24 | 6 |

`DrawTextureNPatch` does not scale borders. For 2x borders, draw at half size
inside an `rlScalef(2, 2, 1)` or a `Camera2D` with zoom 2.

| File | Size | Notes |
| --- | --- | --- |
| `panel_crest` | 64x34 | centred on the panel's top edge, about 24 px above it |
| `divider` | 120x9 | under headings |
| `row_hover` | 24x11 | stretch to the row width |
| `slot_empty`, `_green`, `_blue`, `_violet` | 28x28 | gear slots, icon at 2, 2 |
| `item_staff`, `_hood`, `_robe`, `_boots`, `_ring`, `_amulet` | 24x24 | one per `ItemSlot` |
| `socket_empty`, `_hover`, `_locked` | 28x28 | rune sockets, rune at 2, 2 |
| `rune_ember`, `_bone`, `_hollow`, `_wolf`, `_raven`, `_witch`, `_hearth`, `_moon` | 24x24 | one per `RuneId` |
| `cursor` | 18x18 | hot spot 0, 0 |
| `crosshair` | 15x15 | centre 7, 7 |

## Full menu

Mockups of every screen: `screenshots/menu_*.png`. Positions below are art
pixels on a 640x360 canvas (1280x720 at 2x), taken from those mockups.

### Fonts

Drawn by `tools/gen_font.lua` in Aseprite, sources in `src/`. ASCII, ÄÖÜäöüß,
`·`, `–`, `…`; the body font also has `×`, `Æ` and quotation marks. White, to be
tinted.

| File | Line | For |
| --- | --- | --- |
| `font_body.fnt` + `.png` | 11 px | everything one reads |
| `font_title.fnt` + `.png` | 22 px | names and headings; not for words in capitals only |

Always at whole multiples and with `TEXTURE_FILTER_POINT`. In the game `ui_text`
(size 1 body, size 2 title) and `ui_label` (any pixel size, snaps to a whole
multiple) do that; raylib's `DrawText` is not used.

### Nine-patches

| File | Size | Border |
| --- | --- | --- |
| `title_plate` | 64x30 | 14; draw it 30 high, text width + 52 |
| `field_normal`, `field_focus` | 32x20 | 6 |
| `list_row`, `_hover`, `_selected` | 32x22 | 5 |
| `tab_normal`, `tab_active` | 40x22 | 6 |
| `keycap` | 20x20 | 6 |
| `slider_track` | 24x10 | 4 |
| `scroll_track`, `scroll_thumb` | 10x24, 10x16 | 3, 5 |
| `row_hover` | 24x11 | 3; plain stretching smears its green edge on wide rows |

### Single pieces

| File | Size | Notes |
| --- | --- | --- |
| `menu_logo` | 244x84, 4 frames | working title; change `TITLE` in the script |
| `menu_beam` | 160x30 | holds the first pair of chains |
| `menu_chain` | 7x8 | one link between two buttons, at x + 24 and x + width - 31 |
| `menu_marker` | 16x16, 4 frames | left of the selected button, for keyboard and gamepad |
| `toggle_off`, `toggle_on`, `_hover` | 34x18 | |
| `slider_fill` | 8x4 | stretch sideways, at 2, 3 inside the track |
| `slider_knob`, `_hover` | 14x18 | centred on the end of the fill, 4 above the track |
| `arrow_left`, `arrow_right`, `_hover` | 14x16 | for values with more than two choices |
| `mouse_left`, `mouse_right`, `mouse_move` | 18x20 | controls list |
| `menu_icon_*` | 18x18 | `continue new_run seed replays options quit restart save main_menu graphics audio controls time age damage dps gear runes dice delete` |
| `summary_headstone` | 100x100, 4 frames | blank face for text: 54x34 at 22, 30 |
| `seal_valid`, `seal_desync` | 28x34 | result of `replay_verify` |
| `aethran_focus` | 32x32 | formula desk focus sigil, point-filtered at panel scale |

### Main menu

Back to front, all at 0, 0 unless noted: `menu_bg_sky`, `menu_bg_far`,
`menu_bg_mist` (y 214), `menu_bg_mid`, `menu_mage` (450, 166, 4 frames),
`menu_bg_mist` (y 262), `menu_bg_near`. The mist repeats sideways, so scroll
the two strips at different speeds. If the layers drift with the mouse, scale
them up slightly so no edge shows, and move the mage with `menu_bg_mid`.

Logo 34, 10. Beam 76, 98. Buttons 152x24 at x 80, first at y 134, 32 apart,
icon at 12, 3 inside the button. Order: Continue, New Run, Enter Seed,
Replays, Options, Quit.

### Other screens

| Screen | Backdrop | Layout |
| --- | --- | --- |
| Enter seed | `overlay_pause` | panel 170, 100, 300x160; field 206, 150, 196x26; dice button 408, 150, 28x26 |
| Replays | `overlay_pause` | panel 110, 40, 420x290; rows 350x28 from 136, 74, 32 apart; scroll bar at x 492 |
| Pause | `overlay_pause` | title at y 40; buttons 152x24 at x 244 from y 106, 32 apart |
| Options | `overlay_pause` | panel 110, 62, 420x268; tabs 120x26 from 136, 42, 124 apart, drawn over the panel edge |
| Run summary | `overlay_death` | panel 76, 44, 488x284; headstone 102, 76; stats from y 72, 23 apart; buttons at y 280 |

Overlays are 640x360 with alpha: stretch them over the whole screen.
