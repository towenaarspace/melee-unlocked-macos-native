# Native Stage Builder Module (`MuGrStage`)

This directory contains the complete, rollback-safe C implementation for running **every feature from the console/ISO edition** natively in [Melee Unlocked](https://github.com/hero88go/melee-unlocked)'s Source Port:

- **Crumble shapes**: 90-frame shake on fighter contact, gravity fall, collision disable, and 240-frame regrow once no fighter overlaps the shape.
- **Bounce shapes**: launches grounded fighters upward through `Fall` with configurable `power` (default `4.5`).
- **Conveyor shapes**: slides grounded fighters along the shape's rotation angle `(cos θ, sin θ) × speed` (default `0.6`).
- **Breakable shapes**: OBB hitbox strike detection against active fighter hitboxes, break + collision disable, configurable `period` respawn once clear of fighters.
- **Stage objects**: stage-fixed **Flippers** (using anchor joints under map gobj 6) and timed **Item Spawners** (respawn after pickup or > 30 units displacement, configurable `period` default 600 frames).
- **In-match Title Card**: 180-frame (3 s) fade-in / hold / fade-out stage name banner.
- **Swing shapes**: hang from a pivot above them and swing back and forth with a rope (a looping animation, like move and spin).
- **Pendulum shapes**: Pendulum Pit's physics. Attacks push the shape around its pivot; once it moves faster than 1.6 units per frame it hits fighters through the game's stage hazard check, except the last fighter to hit it (whose costume colour and stock icon it then shows), and a raised shield bounces it back. See `docs/stage_builder.md`, *Swing and pendulum*.

## Baking a stage for the native module

Pass `--native` to `mu_export.py` (or `bake.py`):

```bash
python3 stagebuilder/mu_export.py examples/behaviours.json --iso melee.iso --native
```

This writes the big-endian `SBB2` table into the stage `.dat` file's `sb_behaviours` root symbol, places `crumble`/`breakable` shapes on individual joints under map gobj 6 with linked collision groups, and creates anchor joints for flipper objects.

## Binary table format (`SBB2`)

Header (36 bytes, big-endian):

| Offset | Size | Field |
|---|---|---|
| `0x00` | 4 | Magic `'SBB2'` (`0x53424232`) |
| `0x04` | 2 | Version (`2`) |
| `0x06` | 2 | `behav_count` (`0..64`) |
| `0x08` | 2 | `obj_count` (`0..32`) |
| `0x0A` | 2 | `flags` (`bit0` = show title card) |
| `0x0C` | 24 | `name` (ASCII, NUL-padded) |

Behaviour entry (`36` bytes each, starting at `0x24`):

| Offset | Size | Field |
|---|---|---|
| `+0x00` | 1 | `kind`: `3` crumble, `4` bounce, `5` conveyor, `6` breakable, `8` pendulum (`param_a` starting angle in degrees, `param_b` length) |
| `+0x01` | 1 | `flags` |
| `+0x02` | 2 | `group_idx`: `coll_data` line group index (`0xFFFF` if none) |
| `+0x04` | 2 | `jobj_idx`: parent joint index in map gobj 6 (`0xFFFF` if static) |
| `+0x06` | 2 | `period`: respawn frames (`0` → 240) |
| `+0x08` | 16 | `x, y, w, h` (`f32`) |
| `+0x18` | 4 | `rot` (`f32`, radians) |
| `+0x1C` | 8 | `param_a, param_b` (`f32`) |

Object entry (`16` bytes each, immediately following behaviours):

| Offset | Size | Field |
|---|---|---|
| `+0x00` | 1 | `kind`: `0` flipper, `1` timed item spawner |
| `+0x01` | 1 | `item_kind`: `ItemKind` (`0..34`) |
| `+0x02` | 2 | `jobj_idx`: anchor joint index in map gobj 6 |
| `+0x04` | 2 | `period`: respawn frames (`0` → 600) |
| `+0x06` | 2 | `reserved` (`0`) |
| `+0x08` | 8 | `x, y` (`f32`) |

## In-game Stage Builder (`sb_editor.h` / `sb_editor.c` / `sb_live_pool.c`)

Full-parity stage building is supported directly inside Melee Unlocked (Linux, macOS & Windows), including **simultaneous 2-to-4-player online editing**:

- **Online Multiplayer Architecture**:
  - Each player (`P1`–`P4`) has their own independent cursor, active tool, selection, grid-snap toggle, in-progress polygon vertex buffer, and **private text menu** (`SbPlayerState players[4]`).
  - Inputs are stepped deterministically in port order (`0..3`) via `sb_editor_step_multi()`, keeping Slippi / YouGame rollback 100% deterministic. Grabbed items are locked to the grabbing player until released.
  - Private text menus are built strictly for the local player's port via `sb_editor_hud_layout(ed, local_port, ...)` (`sb_editor_hud_text_for_player` gives the same as text), so **your menu is invisible to the other online player**, while both players see each other's cursors and all shared stage edits in real time.
- **HUD**: a title line and up to five rows of two entries, each the buttons to press, drawn as the controller's own shapes and colours (A green circle, B red circle, X and Y grey tilted ovals, Z purple wide oval, L and R grey ovals, C-Stick yellow circle, the D-Pad as a cross with the pressed arm lit, the Left Stick as a grey gate), and a short label. A small plus between buttons means hold them together, a slash means either one. It sits on a dark box so it can be read over the stage. The text's SisLib render callback draws the box and shapes (`sb_hud_render`), and each label and button letter is its own sub-text.
- **Toggle editor**: `L + R + D-Pad Up` (same combo as the ISO edition) toggles between editing and live playtest. Melee pauses the match on `Start`, so the editor does not rely on it.
- **Cursor, Snap & Camera**: Left Stick moves your cursor; `Z` toggles 5-unit grid snap. The camera frames the cursor alone (the frozen fighters stop being camera subjects, and the stage's camera limits are widened to its blast zones while editing), and with nothing selected the C-Stick zooms it (up in, down out). Moving the cursor off a selected shape or object lets it go.
- **Place / Grab**: `A` grabs the shape/prop/object/spawn/item-point/polygon-vertex under your cursor (or places the active tool).
- **Tools (`D-Pad Left / Right`)**: `box`, `wedge`, `circle`, `slab`, **`polygon`** (click vertices with `A`, `B` removes last vertex, `X` commits after a self-intersection check; a crossing outline keeps the draft; corners and edges are drawn while you place them), `prop`, `flipper`, `item spawner`, `item spawn point`.
- **Edit selected shape**: C-Stick resizes (`w`/`h`), `L`/`R` rotates ±15°, `X` cycles solidity (or item kind), `Y` cycles behaviour (`none`/`move`/`spin`/`crumble`/`bounce`/`conveyor`/`breakable`/`swing`/`pendulum`), `D-Pad Down` cycles texture, `L + X` mirrors across `X = 0`, and holding `D-Pad Up` makes the C-Stick set the depth (towards and away from the camera, 5 to 500, default 20; saved as `depth`) and `X` turn the shape's **ledges** on or off (saved as `ledges`). While `D-Pad Up` is held the HUD shows that layer. Ledges work on Solid shapes, as baked: in playtest every line of the shape's box slot or outline loop gets the ledge bit (`LINE_FLAG_LEDGE` in the line's `lo_flags`, through the pool's `set_ledges`), and fighters grab the ends of its floors. So that a floor keeps its own two corners, an outline loop is filled out to its corner count by splitting walls and ceilings before floors. Move and spin play in playtest (move eases out 30 units and back every 240 frames, spin turns once every 360), as the baked joint animation does. Bounce, conveyor, crumble and breakable work on shapes placed in a match too: the editor's `SBB2` table carries `SB_ED_SHAPE_KEY(shape)` in each behaviour's group and joint fields, the pool reports which shape every box slot belongs to (`set_slot_owner`), so a fighter standing on a slot's collision is matched to the shape's behaviour, and a crumbled or broken shape's slots are hidden (with their collision) through `SbPoolLive` while a crumbling one shakes and falls by its offset. Outline loops share one always-visible joint, so the game never hides their lines; instead, whenever a box slot or outline loop changes owner (a shape crumbles, breaks or is deleted and the next shape takes over its slots), fighters standing on it are dropped into a fall before it moves.
- **Flippers and item spawners**: placed with their tools, shown as a metal (flipper) or lava (item spawner) diamond while editing, and spawned when you playtest. A flipper placed in the editor has no anchor joint, so it is spawned stage-fixed at its position. Each playtest removes the previous copies first.
- **Baked shapes**: after `mu_export.py --install` puts a stage into the game folder, the stage's own shapes, flippers and item spawners are in the editor as well (read from `Mods/StageBuilder/base_stage.json`, which says where each was baked). One left alone is drawn and collides as baked; once moved, resized, retextured, given ledges or deleted, the baked copy is hidden and the live pool draws the change, and undo brings it back. See `docs/stage_builder.md`, *Editing the baked stage in a match*.
- **Private Text Menus (`Y` with nothing selected; not `Z + D-Pad Up`, which opens Melee Unlocked's lobby chat)**: three pages, gone through with `D-Pad Left/Right`: `Stage Settings` (host: Battlefield, Final Destination, or the backdrop hosts Dream Land, Yoshi's Story and Fountain of Dreams, which keep their own scenery, see `docs/stage_builder.md`, *Backdrop hosts*; music, light, sky, title card, **Name** and **Export**, see below), `Templates` (Starter, Battlefield, Final Destination, Yoshi's Story, Pokémon Stadium, Fountain of Dreams, Dream Land; loading one replaces your stage) and `Load stage` (the `.sbstage` files in `Mods/StageBuilder/imports/` and the game's exports; loading one replaces your stage, offline only). `D-Pad Up/Down` picks a row (marked `>`), `A` changes or loads it, `B` closes. Nothing shows on the other player's screen.
- **Export**: the stage menu's last row. The game writes the shareable `Mods/StageBuilder/exports/<slug>.sbstage` itself when the stage has a name of the player's own (the **Name** row above it opens a small on-screen keyboard under the menu, like the game's name entry: the control stick picks a key, `A` types it, `B` deletes the letter before the cursor, `X` or the Caps key switches case, `D-Pad Left/Right` moves the cursor, `Y` or the Done key is done; up to 23 characters: letters, digits, spaces and `- _ ' & . !`; exporting again replaces that file), else `<date>_<time>_<slug>.sbstage` (e.g. `2026_12_09_14_55_stage-builder.sbstage`; never overwrites an earlier export) (stage.json and meta.json in a stored zip, no game data; `sb_editor_export_sbstage`) and saves `ingame_stage.json`; the HUD title shows `Exported <slug>.sbstage` or why it failed. Only the machine of the player who picked Export writes anything.
- **Delete / Undo / Redo**: `B` deletes the selected item (or undoes when nothing is selected); `Z + L` undoes, `Z + R` redoes.
- **Live Pool & Persistence**: every baked stage ends map gobj 6 (3 on Final Destination) with 64 box slots, 112 triangle slots, the cursor, a texture palette joint (one DObj per bank texture), an outlines joint (empty and fixed at the origin; six outline collision groups, each a closed loop of 16 linked dynamic lines, are linked to it) and an info joint whose translation is (box slots, triangle slots, 4) and scale (box slot 0's collision group, outline count, corners per outline). Every slot has its own MObj and TObj sharing the bank images, so the native module shows each shape's own texture (it points the slot's TObj at the palette image) tiled every 32 units like baked shapes. `sb_live_pool_sync_frame()` draws each shape placed in a match from them: solid boxes and slabs take a box slot, whose dynamic collision square moves, scales and turns with it, so you can stand on it in playtest; circles (the baker's 16-gon), wedges, polygons (ear clipped) and decoration are filled with triangle slots (two right triangles per triangle), and solid circles, wedges and polygons get an outline loop: the native module writes the shape's corners into the loop's vertices (clockwise, longest edges split until the corner count fits), the game's per-frame joint update copies them to the live positions and sorts each line into floor, wall or ceiling by slope, and because the lines are linked like a baked shape's, fighters walk from one edge onto the next. When all six loops are taken, a shape falls back to a collision bar per edge, exactly as long as the edge and set inside the shape. Corners where an outline doubles back on itself are dropped, here and in `stagebuilder/bake.py` (`prune_spikes`), so a polygon saved with a spike has no overlapping lines to catch fighters. A solid circle takes 28 triangle slots and 16 box slots. Edit mode saves `Mods/StageBuilder/ingame_stage.json` whenever the stage changes, and again on the way out (loaded again at the next match) and rebuilds the live `SBB2` table; the title card plays only at match start. The match clock stays hidden.

## How it ships

Players get this module built into the game library of
[melee-unlocked-stagebuilder](https://github.com/GHCANX/melee-unlocked-stagebuilder), a fork of Melee Unlocked.
The fork keeps a copy of this directory in `sourceport/game/mexstages/stagebuilder/`, and its `UPSTREAM` file names
the melee-stagebuilder commit it was copied from. Change the module here first, then sync it into the fork (see
the repository README).

## Building it into plain Melee Unlocked (development)

To try the module against another Melee Unlocked checkout without the fork:

```bash
git clone https://github.com/hero88go/melee-unlocked.git
python3 scripts/install_native_module.py ./melee-unlocked --build
```

This copies the C/H files (`gr_stagebuilder.h/.c`, `sb_editor.h/.c`, `sb_live_pool.h/.c`, `mu_gr_stagebuilder.c`)
into `sourceport/game/mexstages/stagebuilder/`, adds the decomp hooks the editor needs, and builds Melee Unlocked
with `-DMU_MEX_STAGES=ON`. Melee Unlocked's CMake finds `const MuGrStage mu_gr_stagebuilder = { ... };` by itself.
This is also what `scripts/mu_check.sh` does for each new Melee Unlocked release. The fork's own menus (VS Mode
row, Custom stage tile, online stage transfer, base stage overlay) are not part of this build.

## License

The files in this directory are licensed under the GNU General Public License v3.0 or later (see [LICENSE](LICENSE)), because they are compiled into Melee Unlocked, which is GPL-3.0-or-later. The rest of the Stage Builder is under the [PolyForm Noncommercial License 1.0.0](../../LICENSE.md).
