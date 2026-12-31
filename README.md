# Polygame

A low-poly, dark and rustic 3D mage game in C with Raylib: a deterministic
simulation, a fixed 60 Hz tick, replays, and the Sigil Hunt — recover three
Lord Sigils from crypts, then face the Hollow King.

## Build (Windows)

Needs CMake 3.20+, Git, and Visual Studio 2022 (or MinGW / clang). Raylib 6.2
is downloaded automatically on the first configure.

```
cmake -S . -B build
cmake --build build --config Release
build\Release\polygame.exe
```

Run the tests:

```
ctest --test-dir build -C Release --output-on-failure
```

## Release (GitHub)

`.github/workflows/release.yml` builds and tests the game for Linux and Windows
and packs each with its assets. Pushing a tag makes a release with both
packages:

```
git tag v0.1.0
git push origin v0.1.0
```

"Run workflow" on the Actions page makes the packages without a release. Only
the file types the game loads go in; a new type must be added there. The Linux
package needs Ubuntu 24.04 or as new (glibc 2.38).

## Build (browser)

`sh web/release.sh` on Linux or WSL (emscripten, cmake, zip, ffmpeg) packs the
game as a web page, `build/web/polygame-web-VERSION.zip`; hosting is explained
in `web/LIESMICH.md` (German). The code is the same as on the desktop. What
differs is small and marked with `__EMSCRIPTEN__`:

- shaders get another first line (`render/shader.c`)
- Windows turns the shaders into Direct3D ones and copies a function into every
  place that calls it. The start of the game waits for that, so the patterns
  of the small blocks are looked up in one single place there (`fineLate` in
  `render/fine_blocks.h`): with ten places it took minutes, now seconds. Call
  `fineAt` nowhere else in browser code
- the connection is a WebSocket (`net/net_websocket.c`)
- chunk jobs run on the main thread (`platform/jobs_inline.c`), so any web
  space will do; building a village can cost a visible frame there
- files the game writes go to the browser's storage (`platform/save_path.h`)

## Controls

| Key | Action |
| --- | --- |
| WASD | move (camera relative) |
| Mouse | look and aim: the crosshair stays in the middle, spells go where it points |
| Q / E | turn the camera |
| V or middle mouse | swap the camera to the other shoulder |
| Space or Shift | dash; hold Right mouse during the dash for a long, wide dash-slash (once per dash) |
| Left mouse | Grave Bolt (ranged projectile; bounces off trees, rocks and slopes) |
| Right mouse | Hex Slam: chain three casts within the combo window; the third is a 360° finisher with knockback |
| 1 | forged spell in slot 3 (empty at run start) |
| 2 | forged spell in slot 4 (empty at run start) |
| 3 | forged spell in slot 5 (empty at run start) |
| 4 / 5 / 6 | choose the offered perk; once its window has folded, the first press opens it again |
| H | show for a moment what the HUD has put away: goals, quests, gold, page scraps, bounty |
| M | map of the land explored this run (mouse wheel zooms) |
| J | journal: open and finished quests (mouse wheel scrolls) |
| C | character panel: stats, gear, accessories, runes, bag (pauses the game) |
| B | crafting: recipes, the material pouch, trading at a market (pauses the game); making things takes a workbench or an anvil |
| F | at an altar or camp: carve spell runes / forge spells (pauses the game) |
| F | near a camp settler: talk, trade, work runes (F or Esc ends the talk; pauses the game) |
| F | at a puzzle: touch the stone in front of you (a spell does the same) |
| F2 | restart the run with the same seed |
| F3 | start a new run with a new seed |
| Esc | pause menu (the run stops: menu time is not run time) |
| F5 | save the current run into `replays/` |
| F9 | watch the replay saved last |
| Tab | release / capture the mouse |
| F1 | show / hide the keys, frame rate, damage and state hash |
| F6 / F7 / F8 | ambient occlusion / FXAA anti-aliasing / ground mist on or off |

Press the next spell while a cast is still playing and it is buffered for a
moment, then cast in the order pressed. Different spells cast close together
form a **weave**: the second spell gets a 20 % cooldown refund and, for the
named pairs below, a hybrid effect. Holding a button still repeats that spell
when ready.

## Quests and puzzles

Quests are plain text in `assets/quests/quests.txt`. Add a block, save, press
F2: the new run plays it. A mistake is shown top left with its line number,
and `polygame --check-quests FILE` checks a file without playing. Every word
is explained in [docs/quests.md](docs/quests.md) (German).

Five kinds of puzzles stand on clearings and beside ruins and settlements:
a ring of fire bowls, singing stones, mirrors and a beam of light, elemental
seals, and a stone that asks riddles. Look for the thin golden light.

## The Sigil Hunt

Concept: the mage is not chasing generic quest items. Each sigil is a lost
memory torn out by a Crypt Lord; recovering it makes you stronger and more
yourself again. The Hollow King is the version of you that stayed behind —
he fights with your perks, your forged spells and your dominant essence.
Camp graves are the run's quiet record of what you have actually done.

A run now has a goal shown on the HUD: **recover 3 Lord Sigils** by slaying
Crypt Lords in crypt dungeons. Each sigil also returns a memory perk
(Vitality, then Haste, then Lifedrinking). With three sigils, the next crypt
you descend becomes the Hollow King's dungeon; he mirrors your build
(perks, forged spells and dominant essence) and killing him wins the run.
Dying or ending
the run still records a summary and updates your persistent journal
(`profile.cfg` next to the executable: victories, titles, discoveries,
best kills/Bloodrush, spells forged). Aldric's persistent **Legacy Book**
(`legacy_book.cfg`) also records the places, spell runes, monster genes, weave
recipes and forged spell shapes you have found. It is collection knowledge only
for now: it never changes a live run, seed, or replay. Cleared grounds and Crypt Lords leave
grave markers at camp.

**Villages and towns** grow on crossroads of the seeded road net. A village has
cottages, farmhouses and barns along its roads, a well on the green, a field
or two, and often a tavern, a smithy, a chapel or a library; a town has
half-timbered houses packed along its streets, a market and a gallows inside
a wall with towers and four gates. Every building can be walked into, up to
the last bedroom ("Buildings" below). About a quarter of the settlements are
deserted: dark windows, fallen roofs, cobwebs. Their names show on screen as
you walk in, and they appear on the map. Stalls, carts, fences and lanterns
are models made in Blender (`tools/gen_settlement_assets.py` ->
`assets/settlement`). `settlement_preview.exe <folder> [seed]` saves
screenshots of a village, a town and a castle without playing.

Short-term **bounties** appear on the HUD with a distance readout: destroy an
elite hunting pack, descend/slay in a marked crypt, or kill a corrupted foe in
corrupted land. Completing one pays gold and can drop a spell rune.

Every birthday offers **3 perks** (press 4/5/6). The spawn camp is also a
return point: open the character panel there to buy **Forge**, **Ward** and
**Rest** upgrades with gold. Finally, the world pushes back as you age:
corruption packs grow likelier, corruption surges affect spawns, wandering
elite packs roam, and cultists may raid you at altars/camp.

Command line:

```
polygame                      open the main menu
polygame --seed 1234          skip the menu, start with a fixed seed (same seed, same world)
polygame --play run.pgr       watch a replay
polygame --verify run.pgr     re-simulate a replay without a window, print time and VALID / DESYNC
polygame --check-quests a.txt  read a quest file and name its first mistake, if any
polygame --screenshot a.png   save a screenshot after two seconds and quit
polygame --bench              fly through the world, print how long chunk building holds up frames
polygame --bench --threads 1  the same with one worker thread (default: one per core, less one)
polygame --bench-game         let a bot play at 1920x1080 and print where the time of a frame goes, CPU and GPU
polygame --bench-view         triangles, draw calls, CPU and GPU time of a frame in five places: all drawn, culled, and with the river's mirror
```

## Architecture

```
src/core     fixed-point math, RNG, hashing     (no Raylib, no floats in sim math)
src/sim      the game rules: SimState + sim_step (pure, deterministic)
              spells.c is the spell table: spells are data rows, not code
              aethran.c is the Phase 1 mathematical-language prototype:
              lexer, parser, bounded AST, semantic checks and transformations
             stats.c   modifier formula, age.c ageing, items.c gear and affixes,
             runes.c   runes, character.c gathers all modifiers for the player
             spellcraft.c spell runes and synergies, altar.c where altars stand,
             sim_craft.c what spell runes do when a spell hits
             sim_spells.c casting, sim_mobs.c monsters, minions and corpses,
             mobs.c the creature table (also data rows),
             sim_sites.c crypt guardians and going down into dungeons
             puzzle.c where puzzles stand and how they are laid out,
             sim_puzzles.c their rules, quest_book.c the quest file as data,
             sim_quests.c what moves quests along,
             party.h one to four mages in a run and which one is active
             materials.c what each monster carries, armor.c the crafted sets,
             accessories.c trinkets and sim_accessories.c the ones that act on
             their own, crafting.c recipes, the bench and trading
src/replay   record / save / load / verify runs
src/net      messages and connection to the server
web          the page around the browser version, its release script and hosting files
server       the dedicated Linux server: lobbies, leaderboard; see server/README.md (German)
src/game     fixed-timestep driver: live, playback, and co-op over a server (coop.c)
src/platform devices -> FrameInput              (Raylib)
src/render   SimState -> pixels                 (Raylib, floats are fine here)
             mage_render.c animates the player, mob_render.c the creatures,
             vfx.c spell effects and particles, sky.c the sky,
             daylight.c the light of the hour,
             site_render.c ruined walls and what stands about in settlements,
             building_render.c and block_mesh.c the buildings, dungeon_render.c the dungeon,
             mesh_build.c low-poly meshes made in code
src/ui       ui_art.c loads assets/ui; ui.c draws HUD + panel; altar_ui.c the altar;
             clicks become SimCommands (Raylib)
src/world    the endless seeded forest: terrain height, props, collision (no Raylib)

### ÆTHRAN prototype

The first executable language slice is available through `src/sim/aethran.h`.
It uses the canonical hybrid formula structure, with glyphs and transliterated
section names carrying the same token identity:

```
⟐ RAK'VEL
    ◇ AETH { RAK }
    △ VRA { SAETH RAK }
    ✧ VAER
⟡
```

The desk includes three structured starter inscriptions. Press `1` for the RAK
projectile, `2` for the VOR cone, or `3` for the THYR strike. Each preset has an
identity block, a transformation block, a KAEL guard and a VAER result; release
it at an altar with `F10` to create the corresponding forged spell.

Compilation performs lexing, formula parsing, property validation and bounded
AST construction. Glyph sections and their transliterations are equivalent.
Execution evaluates against `SimState`, checks an explicit ÆTHRAN energy
budget, and sends valid spell constructions through the deterministic forged
spell pipeline. `RAK`, `VOR`, `THYR`, `NETH` and `MOR` select projectile, cone,
strike, summon and corpse spell forms. `NARA`, `NARA_MAX` and `KOR` are the
current arcanic terms; they map
internally to player health, maximum health and currency. They are standalone
terms, not dot-qualified English properties. All three are read-only to
ÆTHRAN, so formulas cannot directly heal, damage, or create currency. English
state names are not valid language terms.
This is intentionally a
runtime/API prototype, not yet the in-game ÆTHRAN editor or the complete six-
domain language described by the design specification.
             sites.c roads, ruins, crypts; settlements.c villages and towns;
             buildings.c, building_parts.c, houses.c, castle.c the buildings block by block,
             bridges.c, bridge_build.c where roads cross rivers and on what;
             plots.c buildings as ground, walls and ceilings; dungeon.c the crypts' dungeons
src/main.c   command line, window, meta keys
tests        determinism and replay tests, no window needed
```

Data flows one way: **devices -> SimInput -> sim_step -> SimState -> render**.
The renderer only reads state, so nothing it does can change a run.

## Why runs are reproducible

The simulation is a pure function of the seed and the input stream:

1. **Fixed tick.** The sim always advances in 1/60 s steps. The frame rate
   only affects how often we draw, and rendering interpolates between the last
   two ticks. A 30 fps and a 240 fps player play the same game.
2. **Fixed-point math.** Positions, velocities and angles are integers (Q16.16
   and 16-bit binary angles). Float results can differ between compilers and
   CPUs; integer results never do. Trig uses a checked-in lookup table.
3. **Explicit RNG.** PCG32 with state stored inside `SimState`. Subsystems
   derive their own streams from the run seed (`rng_derive_seed(seed, "loot")`)
   so adding randomness to one system never shifts another.
4. **Plain-data state.** `SimState` has no pointers and no heap, entities are
   updated in array order, and there is no wall clock in the sim.
5. **Hashes.** `sim_hash` hashes the state field by field. Replays store a hash
   every second, so verification reports the exact tick where a run diverged.
6. **Versioned rules.** `SIM_VERSION` in `sim.h` is stored in every replay.
   Any change to gameplay rules or tuning bumps it, and old replays are rejected
   with a clear message instead of silently playing out differently.

In-game time is `tick / 60`, so lag or a slow PC can never change a run's time.

### Rules for adding gameplay code

- Code under `src/sim` uses `fx`, `Vec3fx` and `Angle`. No `float`, `double`
  or `<math.h>`.
- Randomness only from an `Rng` that lives in `SimState`.
- Never two dice in one call or expression: `f(rng_range(..), rng_range(..))`
  leaves the order to the compiler, and Windows and the browser disagree.
- Seeds from cell numbers go through `cell_bits` (`core/hash.h`).
- New state goes into `SimState` and into `sim_hash`.
- New spells are rows in `src/sim/spells.c`. A new kind of behaviour gets a new
  `SpellShape`.
- The sim tells the renderer what happened through `SimEvent`s (damage, casts,
  knockdowns). Never have the sim call drawing or audio code.
- Changed outcomes? Bump `SIM_VERSION` and update `GOLDEN_HASH` in the tests.
  If the golden hash differs between two compilers, that is a determinism bug.

### Threads

The sim runs on the main thread, one tick after another, and stays there.
Worker threads (`src/platform/jobs.c`, one per core less one) only build what
the renderer shows: terrain chunks, forest decor, ruins and castles. Each job
reads the seed and the `world.h` functions, which keep no state, and fills its
own buffers; the main thread uploads the result to the GPU. So the thread
count changes how soon a chunk appears, never what it looks like or what the
sim does: 1, 3 and 8 threads give bit-identical chunk meshes. Rules:

- Never put sim work on the job pool, and never give `world.h` a shared static
  cache or scratch buffer: the workers call it at the same time. A cache of a
  pure function may be per thread (`PG_TLS`) and must be keyed by everything the
  answer depends on, the seed included; `chunk_props_cached` in `world.c` is the
  one there is. Felled trees are not in it, they are masked out afterwards.
- A job touches only its own data, read-only shared data (the forest models)
  and per-worker scratch indexed by its `worker` argument.
- GPU calls (`UploadMesh`, `LoadModelFromMesh`, `UnloadModel`) only in the
  `done` callback, which runs on the main thread.

Cutting models into voxels takes seconds of processor time in all. While the
main menu is open `renderer_prepare` (`render.c`) hands the forest, the
creatures, the mages, the altars and the puzzle stones to the pool, so that a
run starts at once; a player who is faster waits only for what is still
missing. New models that are cut into voxels belong in there. In the browser,
which has no threads, the menu cuts one thing per frame. Mind the grid: half
the block size is eight times the memory, and a tree at 5 cm once took the
browser to 1.7 of its 2 GB. Kinds that `decor.c` bakes are listed in
`decor_uses`; only they get the finer cut.

## The world

The forest is endless and generated from the run seed. It is never stored:
terrain height and every tree, rock and mushroom are pure integer functions
of (seed, position) in `src/world/world.c`. The sim asks them for collision,
the renderer asks the same functions and caches 32 m chunks, so what you see
is exactly what you bump into, on every machine. The spawn clearing (14 m)
stays free of trees.

Four broad biomes vary the walk: open rocky **moors**, bright deciduous
**groves**, mixed **woodland**, and close conifer **thickets** with brambles.
They change tree density, ground cover, terrain colour and the map, while
roads and corrupted land remain separate layers.

Seeded **hunting grounds** are clear arenas marked by a ring and bone totem.
Walking close wakes a pack that defends its clearing. Ordinary grounds award
bonus gold when the whole pack dies; rare elite grounds add a tougher,
larger champion, better drops and a guaranteed spell-rune reward. Cleared
grounds stay cleared for the run. Abandoning a fight lets it reset instead of
giving a reward. The map marks hunting grounds amber and elite grounds red.

Models live in `assets/forest` (see its README). The build copies `assets/`
next to the executable; a missing model is drawn as a purple placeholder.
To add a prop: add a `PropKind`, a row in `PROPS`, and put it in one of the
placement tables in `world.c`.

## Mountains, valleys and cliffs

`src/world/highlands.c` shapes the land the way water would have left it:

1. **Big shape** (`uncut_land`): ranges up to about 220 m high along winding
   ridge lines of gradient noise, hills between them, and a broad gentle
   swell (`upland`) under both. All of it rises away from the rivers.
2. **Erosion** (`erosion`): four sizes of gullies run down the slopes. Each is
   a pattern of stripes along the steepest direction, and each size is turned
   by the ones before it, so small gullies run into the big ones and leave
   ribs and ridges standing. Simulated rain would need the whole map at once;
   this answers for a single point, on any machine alike.
3. **Ways**: roads and brooks let the land down to the upland, sites stand on
   level ground. The reach grows with the height beside them, so a valley's
   sides stay near 45 degrees. Few roads and sites lie inside a range.

The result is kept on a 2 m lattice per thread. One range always stands in
sight of the camp, gentler country on its other sides. Roads never get steeper
than one to one.

`src/world/rivers.c` lays the water: main rivers wind from west to east half a
kilometre apart, and tributaries rise as thin headwaters in the high ground
between them and join one main river each. All rivers lie at one level, so
inside a range they run at the bottom of deep valleys. Brooks keep to the low
country and never climb.

The ground is solid blocks of 25 cm (`world_block_top` in `world.c`), and mage and
monsters stand on them. In `sim.c`, `walk_axis` compares the column ahead with
the feet:

- **One block higher** is a step, taken without slowing down.
- **Two blocks or more** are a wall. It stops a run; a jump clears about a metre.
- **Pushing against a wall** climbs it slowly (`TUNE_CLIMB_SPEED`), so no pit can
  trap a mage, and monsters can follow anywhere.
- **Up to two blocks lower** the feet stay on the ground; beyond that they fall.
  There is no fall damage.

Only the column under the middle of the body can lift the feet. If the columns
beside it could too, a mage would run up any cliff on the stagger of its rows.
The camera and the crosshair follow `view_y`, the same height with the steps
smoothed out; it is part of the state because spells aim along it. The woods thin out between 72 and
100 m, snow lies from about 120 m.

The land is a height field, one height per spot, so it has no overhangs or
tunnels of its own. Caves are therefore entrances into places of their own,
like crypts (below).

## The voxel look

The land, rocks and trees are drawn in small blocks (`src/render/voxel.c`);
Options, Graphics, Voxel world switches back to low-poly facets at any time, and
`--low-poly` starts that way. The switch changes the look only: the simulation
walks on the blocks either way, so replays and co-op do not care who has it on.
Low-poly draws figures on the smooth land between the steps.

The ground is cut into columns of 25 cm near the mage, 1 m out to 200 m and
2 m beyond. Level runs share one rectangle and faces between blocks are never
made. The forest models are filled into blocks when they load, once at full
detail and once at twice the size for more than 45 m away.

Everything else follows the same switch. Still models (altars, puzzles) are a `LookModel`, which holds both looks. Creatures are a
`VoxelSkin`: the model at rest is cut into blocks, and the corners of every
block hang on the bones that moved the surface there, so all clips and the
procedural motion work unchanged; past 45 m a coarser cut is
drawn. Each side of
a block takes the colour of the surface in front of it, never a mix, so eyes and
hems stay clean. The mage has blocks of 1.8 cm, so that there is a face; they
are cut anew on a worker once a year of age. Houses are
baked into the site meshes with their atlas read into the block colours, and
crypts and caves turn their finished surface into blocks of a third of a metre.
Blocks cost triangles: mind `site_render_new_look`, `undergrowth_size` and
`block_tuft` before making any of them finer.

People and the book of the intro have the mage's density, everything else has its own:

- **People** are described in "People" below. Things that stand still or are
  held are `FigurePart`s (`figure_render.c`): a model from `assets/`, cut into
  blocks of `FIGURE_BLOCK` (`voxel.h`) on the job pool when it is first seen, at
  one, two and four times that size by distance.
- **Faces and clothes** come from `figure_paint.c`: while a person is cut, every
  side of a block is painted for them, from the stuff the generator gave it
  (`FigureStuff`) and their seed, sex, age and trade (`FigurePaint`): beards,
  freckles and scars, dyes that have been washed too often, seams, patches, mud.
- **Buildings** keep their 25 cm blocks, which the simulation walks on. Real
  small ones would be many times the faces, so the fog shader makes them, 5 cm
  each: `fine_blocks.h` divides each block by `BUILT_PER_BLOCK` and gives every kind of
  `Block` a pattern of small blocks, some sunk by one to three, which the view
  ray is walked through. Far off it fades to their mean. A face's alpha holds
  the `Block`. What must have a shape of its own is built from small boxes in
  `block_mesh.c`: roof slopes, candles, lanterns, ivy, crops, cobwebs.
  Nothing about a building may look new. The patterns lose plaster, stones and
  slates, bend their courses and beams, and `fineAge` lays rain, damp and moss
  over all of it, visible from afar too. `swell_at` and `wear` in `block_mesh.c`
  do the same to the shape: roofs sag, eaves fray, single stones stand out.
  No wall ends in a ruled line on the ground: `fineFoot` lets earth, moss and
  damp creep up its lowest 25 cm, `ground_bank.c` heaps small blocks of the
  ground against it, and `decor.c` grows tall grass along it, doors left free.
- **The ground, trees, rocks and bushes** have blocks of their own size, 8.3 cm:
  at 1.8 cm a meadow looks like sand. `LAND_PER_BLOCK` in `fine_blocks.h` is the
  one number to change; patterns, banks, cuts and grass follow it.
- **The ground** keeps its 25 cm steps for the same reason as houses and gets its small
  blocks in the same way. `fineGround` reads from the colour of a place whether
  it is grass, earth or rock and draws that. Within 18 m of the mage each single
  step also gets a real bank of small blocks against it (`ground_bank.c`), made
  on the job pool when the mage comes near; steps of two blocks or more stay
  walls, because they are walls to the simulation. The browser has no workers
  and goes without the banks (`BANKS_REACH`).
- **Trees, rocks and bushes** (`fine_props.c`) are cut again, finer, for the ones
  within 13 m, on the job pool. Every face carries in its colour's alpha what it
  is made of (`FineStuff`: bark, leaves, stone), and `fineThing` in the shader
  divides blocks that are still too large. What a colour means on which model is
  decided in `fine_prop_stuff`.
- **Creatures** within 12 m are cut as fine as the mage (the troll half as fine),
  altars and puzzles in blocks of 3.6 cm.
- **The book** (`tome.c`) is laid out by hand in blocks of the same size.

Figures stand on the blocks, not on the land they were cut from.
`world_render_block_top` gives the drawn top of a column with its bank, and render code gets
it through `Ground.block_top` (`ground.h`), which is NULL in the low-poly look.
The mage's feet (`tread` in `mage_render.c`) look ahead while they swing, rise
before a step and stay on the block they came down on; his body follows the
lower foot; so do the villagers' within `NEAR` of the camera (`tread_step` in
`body_pose.c`). Monsters have no foot IK, they ease onto the mean height
of the blocks under them (`settle` in `mob_render.c`); settlers and the mages of
the intro stand on their block. On a bridge, a stair or in a room the ground is not
the land: whoever asks says at what height the body stands, and gets the floor
there (`world_render_floor`, `_tread` for a foot, `_ride` for a body). Asking the
land instead lets a figure sink through the deck. Crypt and cave floors are cut so that the top of
their blocks is the height the simulation walks on.

### What is not drawn

`src/render/cull.c` decides each frame which parts of the world can be seen at
all. The land hides what stands behind it: the ground around the camera is
walked outward in 1440 directions, remembering how high the horizon has risen,
and a box that lies below the horizon in every direction it covers is left out.
The land is read coarser and lower than it is, so the test errs on the side of
drawing. It runs on the CPU from the same land the chunks hold, waits for
nothing from the GPU and is right in the first frame after a turn. Boxes outside
the view and mesh parts that face away are dropped too, and the rest is drawn
nearest first. Only land hides things; trees and houses do not.

Baked geometry is a `StaticMesh` (`src/render/static_mesh.c`): 20 bytes for a
vertex, four vertices for a block face, no copy left in main memory. It is
packed on a worker and uploaded in `done`. New scenery should come with a box
and ask `culler_sees` before it draws. Creatures outside the view keep their
state but are not posed (`view_has_sphere`).

Faces that lie side by side and look alike are one rectangle (greedy meshing):
the ground in `voxel_ground`, buildings in `block_mesh.c`, trees, rocks, bushes
and people in `voxel_merged_mesh` and `voxel_figure_mesh`. The shade that every
block has of its own would keep them apart, so it is not baked in: the shader
works it out from the place in the mesh (`BLOCK_TONE_VS_GLSL`, `StaticGrid.block`).
What bends in the wind keeps its rectangles short, or gaps would open between
them. Crypts, caves and creatures with bones still have a face for every block.

A building's box is mostly air, a castle's to four fifths. `block_mesh.c` sorts it
into cubes of 8 blocks first and passes over those that are empty or lie inside of
stone. Meshes of which nothing is in sight cost no call and no uniform.

`polygame --bench-view` prints what all of this saves on the machine at hand.

## Wind and water

`src/render/wind.h` is one wind for all that grows: gusts roll over the land as
waves, and grass, reeds, bushes and trees bend as a wave reaches them. It lives
in the vertex shaders, so it costs no memory and no CPU time, works on blocks
and facets alike, and the simulation never hears of it: a trunk stands still for
whoever walks into it. `PROP_BEND` in `world_render.c` says how much each kind
of plant gives (stem, boughs). The movement depends on the place alone, never on
the face, so the blocks of a tree do not come apart. It fades out before the far
forest begins, which stands still.

Rivers mirror the scene. If a river is in sight, `render_frame` first draws the
sky, the land, the forest, creatures within 45 m and the mages from a camera
mirrored below the water, at half the resolution (`draw_reflection`). Only the
part of that picture the river covers is drawn, only out to 180 m, with the
coarse blocks from 12 m on and without grass. This comes before anything else in
the frame, never in the middle of the scene. It is still about half as much
geometry again while a river is in view; Options, Graphics, Water reflections
switches it off. All rivers lie at one level, so one mirror does for all. Brooks
lie higher: they, and rivers without the mirror, look their reflection up in the
picture of the scene behind the water, which knows only what is on the screen.

## Roads, ruins, castles, crypts and caves

The land is cut into 128 m site cells (`src/world/sites.c`). Every cell has
a road node at a spot jittered from the seed, and a road joins it to the node
east and south of it with a chance of 60 %. That gives a loose net of old cart
tracks with bends and dead ends. The start clearing is always a crossroads:
four roads lead out of it. Roads are kept free of trees and rocks, and the
ground there turns to trodden earth and gravel. A crossroads keeps clear of rivers, and
a road that only brushes one goes round the bend; where it has to cross, it does
so on a bridge ("Bridges" below).

About half of the cells also hold a site, a little off the crossroads with
its gate facing it and a short track leading in:

| Site | Share of cells | What it is |
| --- | --- | --- |
| Ruin | 16 % | the broken walls of a chapel or farmstead, a nave of pillars, sometimes a churchyard |
| Castle | 5 % | curtain walls with towers, a gatehouse, a keep and a great hall round a courtyard ("Buildings") |
| Crypt | 12 % | a mausoleum over stairs into a dungeon, with headstones around it |
| Cave | up to 16 % | a dark mouth in a crag that leads into caverns below |

A site is a list of pieces (walls as turned boxes, towers and pillars as
circles, rubble, lintels, headstones), generated from the site's own seed.
Each wall is cut into segments that are standing, worn down, a heap of rubble,
or gone, so every ruin is breached differently. Where a road runs through a
wall, that part has crumbled, so a road is never blocked. No site is closer
than 90 m to the start. The sim collides with the same pieces the renderer
draws, as masonry in courses of stone with moss creeping up from the ground.
The map (M) shows roads as pale tracks and sites as stone; crypts are red, caves violet.

### Buildings

Houses, libraries, town walls and castles are built of the world's 25 cm
blocks, inside and out. A `Building` (`src/world/buildings.h`) is a kind, a
place, a quarter turn, a seed and how far it has decayed; `building_cut`
turns that into a `BlockGrid`, always the same one. Nothing is stored.

- **Parts.** Windows, doors, tables, shelves, beds and hearths are small
  drawings in text (`building_parts.c`), one letter a block. The builders
  (`houses.c`, `castle.c`) set out rooms, storeys and stairs and hang the parts
  on them through a `Cut`, a view of the grid that can be turned, so a wall is
  written once and used on all four sides.
- **Age.** After building, `weather` stains, cracks and overgrows what is
  seen from outside, and `let_fall` breaks holes from the top down in the
  buildings of deserted places. Ridges sag and upper floors lean out.
- **The land comes first.** `settlements.c` walks along the streets and sets each
  house where its front meets the ground, at its own height; where the slope
  is too steep, or would lift the road, nothing is built. The ground runs level under a
  house and back into the slope within four metres (`plots_level`).
- **In the sim** the blocks are solid one by one (`plots.c`): walls, ceilings,
  stairs and floors above each other. `sim_ground_at` is the ground floor,
  `sim_floor_at` the floor under somebody at a height. Built walls cannot be
  climbed, spells stop at them, and monsters do not appear indoors.
- **Bodies.** On the land the feet are a point; among buildings a body has its
  width (`body_fits` in `sim.c`). Shoulders stay 36 cm off a wall and turn to
  24 cm only where the way goes on behind a gap, so two free blocks let a mage
  through and one does not. Wider monsters keep further off. Whoever is
  pushed into a wall is eased out of it (`ease_out`).
  `test_bodies_stay_out_of_walls` runs a mage at every kind of building.
- **Things that stand about** (trees, rocks, stalls, fences, graves) are columns
  without an end to whoever walks on the land. Bolts, and feet on a bridge or
  an upper floor, pass over them at their real height
  (`world_resolve_circle_above`; the height is in `PropDef`).
- **The camera** leans out beside the mage only as far as the room goes
  (`plots_lean`), in the sim's aim as in the picture.
- **For residents**, `building_spots` lists places to stand (doorstep, bed, table,
  counter, lectern, field ...) and `building_path` the way between two of them.
  Both know what has fallen in. `test_buildings_are_open` walks a mage from the
  street to every spot.
- **Drawn** by `building_render.c` as one mesh a building, made on the job pool in three
  details: all of it within 26 m, the outside within 110 m, blocks twice the
  size up to 420 m. Light from candles and windows is spread through the
  rooms once, when the mesh is made (`block_mesh.c`).

`building_preview` draws a single building. The idea of building from prepared
parts comes from VoxelArchitecture; no code of it is used.

### Bridges

Nearly nine out of ten river crossings of a road have a bridge; the rest, mostly where
two rivers meet, stay fords. `bridges.c` looks for the narrowest and straightest
place within 24 m up and down the river, bends the road to it and lays the
bridge square over the channel. Every bridge is a `Building`, so everything
said above holds: solid block by block, drawn like a house, never stored.

| Kind | Where |
| --- | --- |
| Stone arches | near towns, on moors, and here and there as a relic in the woods; uneven spans, cutwaters, a passing bay with a shrine |
| Covered timber bridge | kept up by villages; stone piers, plank floor, a sagging roof |
| Trestle | in the woods; tarred piles, a railing that has partly come down |
| Stone slabs | over narrow water in open country |
| Felled trunks | over narrow water under trees |

- **Decay** follows who looks after it (town, village, nobody), the gloom of the
  woods and the corruption of the land. Parapets lose stones, planks rot off at
  their ends, and past 125 the crown of an arch has come down and is patched with
  beams. The middle 1.75 m always hold: `test_bridges` walks a mage over every
  bridge of eight worlds.
- **Deck.** `bridge_deck` gives its height block by block: the hump of an arch, the
  climb between two unequal banks, and how far it has sunk. It never rises more
  than one block at a time. The land is lifted to it only at both ends
  (`ramp_at` in `plots.c`), the river below runs on.
- **Who uses it.** Houses go on along the street beyond a village's bridge and
  villagers cross it. A monster that hunts somebody up there goes round to
  the end of the bridge (`plots_way`). One can also fight, or hide, below it.

`bridge_preview <folder> <seed>` takes pictures of the bridges near the camp,
`bridge_preview --list <seed>` says where they are.

### Caves

A cave uses the crypts' machinery with other rules: nobody guards the mouth,
walking in takes the mage down. Its map has wide caverns and winding tunnels
instead of rooms and corridors, lit only by glowing crystals and the daylight
under the way in. Beasts live there (wolves, ghouls, wisps, trolls), and a rare
elite troll keeps the deepest cavern. Its death opens the portal out. Caves
give no sigils and never replace a crypt in the campaign.

### Crypts and dungeons

When the mage comes within 28 m of a crypt, its guardians rise: Grave Guards
(2 at first, one more every two years, at most 6) and a Barrow Wight at the
door. They keep to their post instead of roaming. While one of them stands
near the door it is sealed (a red glow); with all of them slain it opens (a
pale light), and stepping onto the stairs takes the mage down. Leaving the
area for 75 m forgets the guardians; they stand up again on return.

Below is the crypt's dungeon (`src/world/dungeon.c`): a 96 m grid of 2 m
tiles with up to ten rooms joined by corridors, generated from the crypt's
seed. The layout is the collision truth, but a cave-shaping pass clips room
corners and some edge teeth, removes one-tile spurs, and digs scalloped
alcoves into the walls, with a connectivity check that falls back to
expansion-only alcoves if erosion would ever sever a passage. The stairs
room lies right under the crypt; the room the longest walk
away belongs to the Crypt Lord. Every other room holds a pack of Grave Guards,
ghouls or wisps, the same ones every time for the same seed. The forest's
packs stay above, monsters only notice the mage when they can see it, and
they follow the walking distance around corners (a flow field rebuilt every
tick from the mage's tile). The staff lights the dark around the mage, and
torches burn in the rooms and corridors.

The renderer (`src/render/dungeon_render.c`) turns that shaped grid into a
cave: irregular half-metre floor facets, six-column/six-band bulging rock
walls with corner pillars, a low uneven stone ceiling, stalagmites,
stalactites, boulders and glowing growths. Torch and glow light is baked
into the vertex colours; the tile grid still owns collision and monster
pathing, so the extra polygons cannot change a run.

The Crypt Lord's death drops extra loot and opens the portal in its room.
The portal, or the stairs, lead back up to the crypt's door, with every item
that was lying on the dungeon floor. A cleared crypt stays sealed.

| Monster | Where | Plays like |
| --- | --- | --- |
| Grave Guard | crypt doors, dungeons | sturdy skeleton, shrugs off necrotic (50 %) |
| Barrow Wight | crypt doors | big pale ghoul with necrotic blows, weak to lightning |
| Crypt Lord | the dungeon's last room | giant skeleton boss: 900 health, long reach |

All of this follows the sim rules: sites and dungeons are pure integer
functions of the seed; what the mage did there (guardians raised, crypts
cleared, which dungeon it is in) lives in `SimState` and is hashed.

## Rendering effects

`src/render/postfx.c` draws the 3D scene into an offscreen target with a depth
texture, then runs three full-screen passes before the HUD:

1. **Ambient occlusion (HBAO)**: each pixel is rebuilt as a view-space
   point from depth, with a normal from its closest neighbours. Eight
   directions are marched in screen space (5 steps, 1.2 m radius), and the
   higher the surrounding surface rises above the pixel's tangent plane, the
   more sky is hidden. Samples fade with distance, so nothing gets a dark halo.
   A 4x4 depth-aware blur removes the sampling noise without smearing the
   shadow across edges. The result is contact shadows where trunks, bushes,
   rocks and the mage meet the ground.
2. **Ground mist**: each pixel's world position is rebuilt from depth, and a
   thin, slowly drifting mist is added that is thickest near the ground and
   far away. It sits on top of the distance fog in `world_render.c`.
3. **Colour correction** (`src/render/tone_map.h`), at the end of the same pass
   as the mist: Off, Reinhard, Reinhard with a white point, Filmic (Hable),
   ACES (Narkowicz' fit), AgX or Neutral (Khronos, without its toe). With one
   chosen the scene is drawn in half floats, so fire and spells brighter than
   white keep their shape instead of being cut off. `TONE_EXPOSURE` sets how
   much light goes into each curve. Off is the default
   and leaves the picture exactly as it was before. The HUD is never touched.
   A new curve: append it to `ToneMap`, then add its formula in `toneMap`, its
   exposure and its name in `menu.c`.
4. **FXAA** anti-aliasing on the final image.

With all of them off, the scene is drawn straight to the screen with 4x MSAA.
The **sky** (`src/render/sky.c`) is drawn first, on a cube around the
camera that writes no depth. It starts at the fog colour on the horizon, so the
fogged forest melts into it. At night it has twinkling stars, a low moon with a
halo, and thin clouds drifting across; by day the clouds close, and only a pale
smudge shows where the sun must be. It is all procedural.

**Day and night** (`src/render/daylight.c`): the light runs from a dull,
overcast day to a night that is nearly black, and never gets bright. One table,
`KEYS`, holds the light, fog, mist and sky at nine hours; everything between is
mixed. The hour is the villagers' own (`village_hour`: six minutes a day, a run
begins at seven in the morning), so they sleep when it is dark, and co-op
players and replays see the same sky. `world_render_set_daylight` hands the
light to every world shader (`dayLit` in `DAYLIGHT_GLSL`). Lamps, windows,
runes and spells keep their own light: buildings bake how much of each corner's
light is the sky's (`skyShare`), and models that glow say so with
`world_render_set_own_light`. At night the staff lights the ground around the
mage, fireflies come out, and owls and wolves are heard. Crypts, caves and the
story's opening always have the same dark (`daylight_timeless`). Only looks and
sounds depend on it, so it needs no `SIM_VERSION`. To see it:
`polygame --seed 7 --shot-at 10 -30 332 --day-shots DIR`.

**Film grain** (`postfx_grain`) is drawn last, over the scene, the HUD and
the menus: fresh noise 24 times a second, like old film stock. It can be
switched off under Options, Graphics.

Trees and bushes whose branches surround the camera, and trunks between the
camera and the mage, are not drawn, so the forest never fills the screen.
All of it is visual only and cannot affect the simulation.

## UI art

The HUD and character panel use the Aseprite pixel art in `assets/ui`
(sources in `assets/ui/src`). `src/ui/ui_art.c` loads every PNG with point
filtering and draws it at a whole-number scale (screen height / 360, so 2x at
720p and 3x at 1080p) so pixels stay crisp. Animated pieces are 4-frame strips
at 140 ms per frame; frames come from wall-clock time, never from the sim.
Panels and tooltips are nine-patches. If a PNG is missing the game still runs
and draws a plain rectangle in its place.

## HUD and popups

Only health, the spells and the needle to the next boss are always on screen;
run time and seed are told on the run summary. Everything else comes up when it changes and goes by itself
(`src/ui/popup.h`):

| Form | For | Call |
| --- | --- | --- |
| toast | finds, gold, small news; equal ones add up ("x3") | `popup_toast` |
| banner | quests, bosses, omens; one at a time, urgent ones first | `popup_banner` |
| prompt | what can be done here, without the key | `popup_prompt` |
| reveal | a line with its own place that shows after its value changed; H shows them all | `popup_reveal` |

`src/ui/hud_notices.c` turns sim events into toasts and banners: a new event
gets its line there. Read events with `popup_next_event`, never by their age.
Popup time stands still behind panels and the pause menu. A text that would
stay on the HUD for good needs a strong reason. Choices (a perk, a spell page)
fold into one line after 12 seconds. The HUD never changes `SimState`.

The HUD shows no keys: they are in Options > Controls and, on request, in the
F1 window. The one exception are the numbers of the choices inside an open
perk or spell window.

All text is in the two pixel fonts from `tools/gen_font.lua` (assets/ui/README):
`ui_text` size 1 for reading, size 2 for headings, `ui_label` where the size is
given in screen pixels. Do not call raylib's `DrawText`.

## Menus

The game opens on the main menu (`src/ui/menu.c`), drawn with the pixel art
and the fonts in `assets/ui`: a parallax forest, Continue, New Run,
Enter Seed, Replays, Options and Quit. Esc in a run opens the pause menu.
Everything works with the mouse, the arrow keys with Enter and Esc, or a
gamepad.

- **Replays** lists `replays/*.pgr` next to the game, newest first. Picking
  one re-simulates it once and shows the seal: valid run or desync.
- **Options** are saved in `settings.cfg` next to the game: graphics toggles,
  fullscreen, VSync, interface size and mouse speed. The audio sliders are
  greyed out until the game has sound.
- **Legacy Book** turns persistent discoveries into a grimoire: World, Runes,
  Genes, Weaves and Forging pages show recorded knowledge and useful hints for
  entries still unseen. It is read-only and never changes a run.
- **Run summary** (the headstone) shows time, age, damage, dps, seed, gear,
  runes and the validity seal. It appears when the mage dies, and when you
  leave a run through Pause, then Main Menu.

While a menu is open the simulation does not tick and nothing is recorded,
so pausing can never change a run.

## Story intro

A new run (New Run or Enter Seed) opens with the intro in
`src/render/intro.c`: Meister Aldric, dying, gives his apprentice the book and
the staff by the fire of the spawn camp. His last words are a spell in a
forgotten tongue: the fire dies, a rune circle burns into the ground, the
chains break one by one, the eye on the cover opens, and the book bursts open.
Those who carried it before stand between the trees and kneel, and when the
master is still, the forest opens its eyes.

- The script is the table `SCRIPT` at the top of the file: one row per beat
  with its German line and its camera move. A row without text plays for its
  shot's length. What happens on stage hangs on the `BEAT_` indices above it.
- `run_stage` moves the clocks of the scene (`gift`, `ritual`, `awake`,
  `silence`) and starts effects and sounds; everything drawn is a function of
  these clocks, so skipping ahead always lands in a valid picture.
- `src/render/tome.c` is the book (built in code: hinged cover, turning
  leaves, chain links, the eye), `src/render/intro_fx.c` the effects.
- The stage looks for clear ground near the camp fire, so no boulder stands in
  the picture, whatever the seed.
- It follows the Voxel world option like the rest of the game: `intro_create`
  sets the look before it lays out the stage, because people stand on what is
  drawn.
- The old master is the mage model at age 90 in a frame of the death clip; the
  arms reach for the book with `mage_render_draw_puppet`.
- Sounds are `IntroSound`s that main.c hands to `audio_intro`, which layers
  existing effects.

The intro plays before the first tick, so the run timer stands at 00:00.000
until it is over, and nothing of it is in the replay. Space, Enter or a click
shows the next line; Esc skips it. Restart / Same Seed never shows it, and it
can be switched off under Options, then Controls, then Story intro.

## The mage

`src/render/mage_render.c` draws the rigged mage from `assets/character`
(see the README there). Every frame it poses him from the simulation state:

- **Idle, walk and run** are blended by ground speed and share one stride
  phase, so the feet never skip when he speeds up.
- **Grave Bolt and Hex Slam** play on the upper body while the legs keep
  running. They blend in over 2.5 frames, because the sim applies the spell
  on the tick it is cast.
- **Dash and death** take over the whole body. **Hit** plays as a flinch.
- **Age:** the two age stages around the run's current age are blended once
  a month (vertices, colours and every clip), so he greys and stoops
  gradually instead of in 8 jumps.

Cast and dash start ticks are worked out from the sim's counters, so the
animation lines up in replays too. Idle breathing and the stride use
wall-clock time, which only affects how he looks. If the files are missing,
the old placeholder mage is drawn.

### What he wears

`src/render/mage_gear.c` puts the equipped items on him. It sews a new mesh from
the bare body: dyed cloth, hoods in place of the hat, shoulders, horns, wings and
charms as more triangles on the same bones. The voxel look cuts that mesh into
blocks on a worker, so new clothes show about a tenth of a second after they are
put on. The low-poly look draws the mesh itself.

- **Shape and cloth** say which armor set or relic it is.
- **The trim** (hems, hat band, staff binding) says how rare it is: green, blue or
  violet. Staffs also change shape: feathers, an iron cage, a crown of horn.
- **Accessories** each have a place of their own, so any five fit together.
- **Weaves** (fur, scales, bark, rust ...) are painted block by block while
  cutting; what a surface is made of travels in the alpha of its vertex colour.

A new set needs a row in `SET_CLOTH` and a case in `sew_hood`, `sew_robe` and
`sew_boots`; a new accessory a case in `sew_accessories`. `outfit_preview` draws
everything on contact sheets and prints how many block sides an outfit has (the
limit is 65532; above it the blocks grow). Presentation only: no SIM_VERSION.

## Bouncing bolts

Grave Bolts fly level until they touch a tree, rock or hillside, then reflect
off its surface (`update_projectile` in `sim.c`). Each bounce keeps 70 % of
the speed and 80 % of the damage, and a bounced bolt falls under gravity. It
fizzles below 7.2 m/s or after 4 bounces, so a bolt never lives long. Movement
is split into sub-steps no longer than the bolt's radius, so it cannot slip
through a trunk. Everything is fixed point; the numbers are in `tuning.h`.

## Spells

Every base spell is a row in `spells.c` with a `SpellShape` that says how it
works (`sim_spells.c`). Gear and runes change the numbers through the stat
layer. A new run starts with only **Grave Bolt** and **Hex Slam**; the other
shapes are forged procedurally into empty slots (see Spell crafting below).

| Spell | Key | Shape | What it does |
| --- | --- | --- | --- |
| Grave Bolt | LMB | projectile | bouncing bolt (below) |
| Hex Slam | RMB | cone / chain | hits everything in front; cast again within 50 ticks for a wider second cut, then a 175 % damage 360° finisher that staggers and knocks back survivors. Dash + RMB adds 50 % damage and 40 % reach, once per dash |
| Bolt / Cone / Strike / Minion / Burst (forged) | 1-3 | any shape | procedural spells generated from an element rune or dominant essence, the land/biome at the forge, your age, elite/boss history and camp Forge level; see below |

### Melee chains and Bloodrush

Hex Slam has a three-cast chain. The first cut is the normal cone, the second
is wider and deals 115 % damage, and the third deals 175 % damage in a full
circle, interrupts windups and knocks survivors back. The chain window is 50
ticks; casting another spell does not break it. A finisher kill restores
health, so diving into a pack and finishing it is a real sustain option.

Every monster kill grants one **Bloodrush** stack, up to five. Each stack gives
+10 % spell damage and +4 % movement speed for five seconds; taking a hit
removes one stack. The HUD shows the current stacks and bonuses. This is a
short combat surge, not a permanent replacement for age, gear and runes.

### Spell weaving and hybrid combos

Direct casts have a short 4-tick cadence so animations overlap instead of
snapping every tick. Any spell pressed during that cadence or during a dash is
put into a two-slot buffer for 22 ticks and fires as soon as its own cooldown
and the cadence allow. The queue is cast in press order, not slot order, and
the HUD shows the buffered spell and the current weave chain.

Casting a *different* spell within 42 ticks of the previous direct cast is a
weave. Every weave refunds 20 % of the second spell's cooldown and increments
the weave chain shown in the HUD. Named recipes add real hybrid effects:

| First spell | Second spell | Weave | Combined effect |
| --- | --- | --- | --- |
| Grave Bolt | Hex Slam | **Gravefire** | Hex Slam deals +40 % damage and +25 % reach; every target hit bursts for 35 % necrotic damage in 2 m (also hits foes outside the cone) |
| Hex Slam | Lightning Strike | **Storm Conduit** | Lightning deals +25 % damage and +30 % radius; the strike chains to up to two nearby foes for 60 % damage with visible arcs |
| Lightning Strike | Hex Slam | **Thunderclap** | Hex Slam deals +35 % damage and releases a 35 % lightning nova around the mage |
| Raise Skeleton | Corpse Explosion | **Bone Bloom** | The explosion deals +50 % damage in +50 % radius and raises another skeleton at the corpse |
| Corpse Explosion | Raise Skeleton | **Soul Harvest** | Raise Skeleton deals +25 % minion damage and summons two skeletons at once |

Every other different-spell pair is an **Arcane Weave**: +12 % damage and the
same 20 % cooldown refund. Same-spell casts do not weave; Hex Slam keeps its
separate three-cast chain from the previous section.

Every spell deals one damage type: Grave Bolt is necrotic, Lightning Strike
is lightning, Hex Slam, skeletons and Corpse Explosion are physical. The
type's tag (`TAG_NECROTIC` ...) is added to the spell's tags, so
"increased Necrotic Damage" gear only helps necrotic spells.

### Aiming

The camera looks over the mage's shoulder and is part of the sim
(`tuning.h`): yaw, pitch and shoulder side are sim state, and mouse up/down is
recorded in replays like turning. Spells follow the camera's centre ray, from
a pivot beside the mage's shoulder up to the first foe or the ground, so what
is under the crosshair is what gets hit. The renderer puts its camera on that
same ray; a hill behind the mage pulls the camera in along the ray instead of
lifting it, so the crosshair stays true.

The mage's own spells, forged ones included, follow one rule in
`render/spell_fx.c`: a spell is soft light in three tones of its element's
colour, nothing hard and no foreign colour. A spell circle opens at the staff
(`vfx_sigil`), threads of light wind about the bolt (`vfx_stream`), what lands
swirls outwards. Damage decides the size, the tier (forged spells) the threads
and the points of the star, and every rune rides along as a small light. `SpellLook`
is read from the run; the camera kick (`feel.c`) uses it too. Bolt and strike
events carry element and loadout slot in their flags (`sim_event_spell_flags`).
That changes no outcome, events are not hashed.

Effects (`render/vfx.c`) are started by sim events and are presentation only:
jagged, flickering lightning with a ground telegraph and a flash, shockwave
rings that follow the terrain, bolt and orb trails, bone shards, souls rising
from the dead, and a red vignette when the mage is hurt.

## Monsters

Packs come out of the dark 24 to 32 m away, every 5 s after a quiet first
6 s, and roam towards the mage until they notice it. Hunting-ground packs
instead wake at their marked arena and leash to its centre. More monsters are
allowed and they get tougher (+20 % health, +12 % damage) with every year the
mage has lived. Monsters drop items and gold, and leave a corpse for 12 s.

| Monster | From | Plays like |
| --- | --- | --- |
| Ghoul | start | melee, packs of 2 to 4 |
| Wolf | start | fast, weak, packs of 3 to 5 |
| Will-o'-the-wisp | year 1 | keeps 6 m away and spits orbs |
| Boar | year 1 | charges in fast, hits hard |
| Troll | year 2 | slow elite, huge health, crushing blows, 95 % drop chance |
| Stillwalker | black woods | comes only with a hunt, walks only unseen (see "The forest's malice") |

One AI (`sim_mobs.c`) runs monsters and the mage's skeletons: idle, chase,
windup, recover. Every windup is exactly as long as the model's attack clip
takes to reach its hit frame (`assets/mobs/README.md`), and the blow only lands
if the target is still in reach then, so a dash at the right time always gets
out. A Hex Slam finisher adds a separate stagger/knockback timer that
interrupts that windup. A red claw mark on the ground shows the blow coming; a
wisp's light swells.
Monster decisions draw from their own RNG (`spawn_rng`), so crits never
reshuffle where packs appear. The mage regenerates 1 health every 0.75 s, and
when health reaches zero the run ends and the summary shows the monsters slain.

The models in `assets/mobs` are drawn by `render/mob_render.c`. The pose comes
from the sim state alone (AI state, timers, velocity), so replays and seeks
always show the same animation; a missing model falls back to a simple shape.

### The forest's malice

The open forest is dangerous to linger in (`sim/dread.h`, `dread.c`; the look in
`render/dread_render.c`). Every mage carries a hidden **dread** (0 to 1000). It grows
off the roads in dark woods (`world_gloom`), about 40 s to 2 minutes from nothing to full, the
darker the faster. It sinks within seconds on **safe ground** (a road, the camp, a
village or town), slowly in friendly woods, and a little with every monster slain.
While something fights the mage it stands still.

| Dread | What happens | The way out |
| --- | --- | --- |
| 350 | the woods fall silent, pale mist rises, eyes open at the edge of the picture and close when looked at | none needed |
| 700 | **snares**: roots come up where the mage is heading, a red circle for one second, then they hurt and hold | jump, turn aside, or stop |
| 1000 | **a hunt**: a howl and a red glow at the edge of the picture say where it will come from, eight seconds later the pack is there | reach safe ground in time, or stand and fight |

In the blackest woods a **Stillwalker** comes with the hunt, from behind. It is a tree
that walks only while no mage looks its way. Held by a gaze it is bark, and only fire
gets through; after five seconds of staring its eyes kindle and it walks all the
same for a moment, slowly. Its steps creak: listen for it. It does not see your gaze
when it stands at your back, between you and the camera.

All numbers are `TUNE_DREAD_*`, `TUNE_SNARE_*`, `TUNE_HUNT_*` and `TUNE_STILLWALKER_*`
in `tuning.h`. `polygame --dread-shots DIR N` films it (1 snares, 2 a hunt, 3 the
Stillwalker, 0 all). Tests: `polygame_dread_tests`.

## Resistances and corrupted land

Every target resists each damage type by a percentage (`Entity.resist`):
`damage = hit * (100 - resistance) / 100`, at least 1. Resistance is capped
at 90 %; below 0 the target is weak and takes extra. Penetration lowers a
positive resistance, never below 0. The mage's resistances come from gear
(`+% Physical / Necrotic / Lightning Resistance` on armour and rings, at most
75 %); penetration (`Hits ignore % of Resistances`) rolls on staves and
amulets. Damage numbers take the type's colour; a `+` means a weakness, small
grey numbers mean half or more was resisted.

Some monsters resist by nature: wisps shrug off physical blows (50 %) and
are weak to lightning, trolls resist physical (25 %), ghouls necrotic (25 %).

Blobs of corrupted land, 30 to 55 m across, are scattered over the world from
the seed (`world_corruption`, never within 70 m of the start). The ground and
trees take the land's colour, most trees are dead and motes drift in the air.
A pack born deep inside one (strength 35 % or more) is corrupted:

| Land | Colour | Monsters | Hit with | Resist | Weak to |
| --- | --- | --- | --- | --- | --- |
| Blight | green | mostly ghouls and wisps | necrotic | necrotic +75, physical +10 | lightning -30 |
| Hex | violet | mostly wolves, wisps, boars, trolls | lightning | lightning +75, physical +20 | necrotic -30 |

Corrupted monsters ("Blighted Ghoul", "Hexed Wolf") have 40 % more health,
20 % more damage and 15 % more loot chance, and glow in their land's colour.
A build that melts the plain forest with Grave Bolts stalls in the blight and
wants lightning there; the hex is the other way round.

## The map

`M` opens a map of what the mage has seen this run: every 8 m cell within
40 m of the mage is revealed and coloured from the world functions (biome,
woods, height, corruption), north up, the mage as an arrow, the start
clearing as a ring. Hunting grounds are amber and elite grounds red. It is
presentation only (`render/explore_map.c`) and starts blank for every new run.

## Spell crafting at altars

Design and numbers: `docs/spell_crafting.md`. In short:

- Every spell in the loadout has its own **spell rune slots**: 3, then 4 at
  age 22 and 5 at age 31. Spell runes drop from monsters (green, blue, violet,
  with a rolled power that grows with age, uncapped) into a 16-place pouch.
- Runes are carved in at **altars**. One stands at the edge of the spawn
  clearing, then one in most 160 m squares of the forest, on a free spot
  chosen from the seed (`altar.c`; never stored, like the trees). A faint beam
  of rune-light shows where. Press **F** within 3 m.
- A change costs gold (monsters drop it, more with age and in corrupted land):
  `50 * (1 + n(n+1)/2)` for the n-th change of that spell. The carved rune is
  used up; a replaced or removed rune is destroyed.
- 14 runes in five groups, each an **element** (converts the damage type and
  adds a condition), a **form** or a **trigger**:

| Group | Element | Form | Trigger |
| --- | --- | --- | --- |
| Storm | Storm Sigil: lightning, shocks (+15 % damage taken) | Chain: arcs to 2 more foes | Stormcall: kills call lightning |
| Necromancy | Grave Sigil: necrotic, 5 % leech | | Raise the Fallen: kills raise skeletons |
| Ember | Ember Sigil: fire, burns 40 % over 2 s | Detonate: 50 % blast in 2 m | Pyre: kills set foes alight |
| Frost | Rime Sigil: cold, slows 30 % | Splinter: 2 more bolts or strikes | Deep Freeze: hits on slowed foes freeze |
| Shadow | | Umbral Haste, Ambush | Shadowstep: the dash casts the spell |

- Two runes of a group in one spell give its **bonus**, three its
  **milestone** (Storm: Chain arcs to 4 at full damage; Frost: longer freezes,
  frozen foes take 50 % more; ...). Necromancy has only two runes, so two are
  enough for both. Mixed spells get no bonus.
- Every rune costs some cast speed, so a full spell is never free.
- An echo (Hood of the Tolling Bell, Hollow set) comes 0.4 s after the cast, for fast spells half way to the next one,
  so holding the button never swallows it. It leaves the mage alone: no turn, no
  second step of Umbral Rift (the shadow bursts again where the mage stands), no
  full skeleton or totem crumbles for it, and it adds to a burning Ember Mantle.

Fire and cold are new damage types; nothing resists them yet. Arcs and blasts
are secondary hits: they carry the conditions but never arc or blast again,
so a cast always ends. Carving goes through two recorded commands
(`CMD_ALTAR_SPELL`, `CMD_ALTAR_INSCRIBE`), and the sim itself checks the
altar is in reach and the gold is there, so replays and co-op
can trust it.

### Procedural spell forging

At any altar — or at the spawn camp's forge — the altar panel can **forge a
real new spell** into an empty loadout slot. It is not a rename of a base
spell: the forge generates a stored `GeneratedSpell` (shape, damage type,
damage, cooldown, range and shape-specific numbers, tier and name) from
indicators in the current run:

- **Element indicator:** an element spell rune held in the pouch (consumed),
  otherwise your dominant monster essence. Kills grant essence by the
  victim's damage type — necrotic, lightning and physical from corrupted
  packs, fire/cold only once such spells exist in the world through runes.
  Forging spends 4 essence of the chosen element (your first forged spell
  costs only 2 essence and 10 gold, and you start with 150 gold
  (`TUNE_INFINITE_GOLD` 0; 1 brings the endless purse back), so it is
  reachable in the first minutes).
- **Gene indicator:** kills also teach monster genes by kind. The dominant
  gene (at least 2 kills of that kind) is bred into the spell and changes
  behaviour, not just numbers: Wolf bolts fly faster, Wisp hits shock,
  Boar hits knock back and stagger, Troll hits chill, Skeleton hits can
  raise a skeleton, Grave Guard/Wight hits leech, and Lord/King hits detonate
  around the target. The generated name carries the gene, e.g.
  *Ember Wolf Lance*.
- **Shape indicator:** the button you press — Bolt, Cone, Strike, Minion or
  Burst — maps to projectile, cone, strike, summon and corpse shapes, so a
  forged spell plugs straight into weaving, Bloodrush and carved spell runes.
- **Land/biome indicators:** forging in Blight/Hex or in moor/thicket/grove
  bends damage, cooldown, speed, range or skeleton lifetime and enters the
  generated name (for example *Blight Lance Minor* or *Storm Sigil Prime*).
- **Power indicators:** elite/boss history, rich essence, age and violet
  runes raise the tier (0–3); gold cost starts at 90 and falls with camp
  Forge upgrades. The altar tooltip previews the exact generated stats
  before you commit.

Forged spells are deterministic `SimState` data and are hashed like gear, so
replays reproduce them. There are three forgeable spell-book slots; slots
3–5 stay empty until you forge into them, and the classic Lightning /
Raise / Corpse shapes exist only as forged equivalents.

## Builds and theorycrafting

Every source of power is a list of modifiers on a stat. One formula:

```
final = (base + sum of flat) * (1 + sum of increased) * product of (1 + more)
```

"Increased" bonuses add up with each other, "more" bonuses multiply. Modifiers
can require spell tags (projectile, melee, area), so "+20% increased melee
damage" only counts for Hex Slam. Hover a stat in the character panel to see
every modifier that feeds it, and the spell section shows hit, crit and
average DPS computed by the same code the game uses.

- **Age.** The mage starts at 16 and ages one year per 3 minutes of play.
  There is no experience. Each year adds damage and crit chance with no cap;
  youth gives a fading speed bonus; past 40 health and speed slowly decline.
  A new rune socket opens every 3 years (up to 6). Numbers are in `age.c`.
- **Gear.** Green (1-2 affixes), blue (2-3) and violet (4-5). Item level rises
  with age, and affix values scale with item level without a cap. Item rarity
  makes blue and violet drops more likely.
- **Relics.** A violet drop carries a relic 20% of the time (+5% per world
  stage; bosses can drop one for sure with `sim_drop_relic`). A relic is a
  named rule that changes how spells behave, not a bigger number, and costs
  the item one affix. Twelve relics, two per item slot (`src/sim/relics.c`):
  The Fourth Bell (every 4th cast: double damage, no cooldown), Rimecall Rod
  (lightning chills and freezes), Hood of the Tolling Bell (everything echoes,
  slower casting), Crown of Splinters (bolts, strikes and zones split),
  Pyrekeeper's Shroud (kills spread fire), Gravewarden's Shroud (necrotic kills
  raise skeletons), Shadowstride Boots (dashing casts the primary spell),
  Stillwater Treads (standing still hits harder), Thunderbound Coil
  (projectiles arc), Shattered Mirror (crits burst), Sanguine Covenant (twice
  the cast rate for health) and Converging Lens (splinters melt into the main
  hit). They fold into the same `SpellEffects` the altar resolves, so they stack
  with spell runes and with each other: Crown + Lens turns a spray into one
  heavy shot, Coil + Rimecall freezes a whole pack, Covenant + leech pays for
  itself. A relic shows a gold diamond on its tile and a gold pillar on the
  ground.
- **Crafted armor and accessories.** See "Crafting" below.
- **Loot filter.** In the character panel (left column): the lowest rarity to
  pick up and which slots to leave lying. Filtered items stay on the ground as
  dull chips without a pillar; relics are always picked up. The filter is sim
  state set by `CMD_LOOT_FILTER`, so replays pick up exactly what the run did.
- **Runes.** Eight fixed runes, most with a trade-off (Witch Rune: 25% more
  damage, 20% less cast speed). Each can be socketed once.
- **Bloodrush.** A temporary combat surge from kills, shown on the
  HUD rather than in the permanent modifier list. Melee chains and finishers
  add burst damage, knockback and healing on top of gear and rune builds.
- **Perks.** Each birthday offers three permanent choices (keys 4/5/6):
  health, speed, potency, haste, crit, reach, greed, ward, leech or deeper
  Bloodrush. They enter the same modifier list as gear, so tooltips stay true.
- **Camp.** Back at spawn, gold buys Forge (cheaper forging), Ward
  (resistances) and Rest (faster healing at camp) up to level 3 each.
- **Journal and Legacy Book.** Finished runs update `profile.cfg`: victories,
  titles (First Blood ... Kingslayer ... Spellwright), discoveries and bests.
  `legacy_book.cfg` separately keeps the broader collection of places, spell
  runes, genes, weaves and forged spell shapes. Both are profile-only and never
  change a run's simulation.

Menu actions (equip, socket, discard) are recorded in replays like keys.

## Sound and music

Everything you hear is made by `tools/gen_audio.py` (Python + numpy, no samples):
it writes `assets/audio/music/*.ogg` (or `.wav` without ffmpeg), `assets/audio/sfx/*.wav`
and `assets/audio/midi/*.mid`. Run it again after changing a sound; `--name ghoul_attack`
remakes just one, `--list` shows them all. Each sound has its own seed, so the output
never changes unless its code does.

- **Music**: `menu` (lute by the fire, a flute later), `forest` (drone, wind, far bells),
  `crypt` (stone, drips, a heartbeat) and `combat` (drums and a low ostinato). Forest, crypt
  and combat share one tempo, key and 16-bar length: the game crossfades forest and crypt
  at the same position and lays combat over either, louder the more awake monsters are near.
- **MIDI**: the same notes as `.mid` files, one track per instrument, to re-orchestrate
  in LMMS or Reaper. Render the result to `assets/audio/music/<name>.ogg` and the game uses it.
- **Effects**: spells, hits, every monster's attack and death, footsteps (forest floor or
  stone), loot by rarity, crafting, world events and the menu. The mix (loudness, pitch
  wobble, minimum gap) is the `SFX_DEFS` table in `src/audio/audio.c`.

- **Ambience**: `assets/audio/ambience` holds seamless beds of a place: `forest_night`
  (wind, leaves, crickets), `forest_deep` (the old black woods where nothing sings),
  `mountain` (wind whistling over ridges), `cave` (air, drips, settling stone) and
  `corrupted` (a low throb). The game blends them by the ground under the mage
  (`world_gloom`, `highlands_height`, corruption, dungeon) and scatters the `amb_*`
  critters (crows, owls, snapping branches, creaking trees, a far wolf) around the
  listener. They ride the effects slider and duck under fights.
- **Dread**: beds, critters and the forest's music fall silent while the woods hunt the
  mage; what is left is a heartbeat, the howl from the side the pack comes from, and the
  creaking steps of a Stillwalker (`dread_voice`, `dread_event`).

`src/audio/audio.c` reads sim events like `vfx.c` does and never writes to the sim, so
sound cannot change a run. Its randomness is local. Without a sound device the game runs
silent. Options > Audio has master, music and effects volume.

### The mage's voice

The mage calls out spells in Meister Aldric's tongue, grunts, cries out and dies in a voice
that ages with them. `src/audio/mage_voice.c` decides what is said (chance, minimum gap and
rank per line are its `LINES` table; one mouth, so pain cuts a spell short and grunts are never
queued). `assets/audio/voice/<age>/` holds the same lines for the ages of the character models;
between two ages the pitch glides. Options > Audio > Voice sets its volume.

`tools/gen_voice.py` makes the files: it ages the recordings in `tools/voice_takes` (pitch,
throat length, breath, roughness, tremor, pace: the `AGES` table) and is reproducible. New lines
are spoken with `--record <model.onnx>`. The recordings come from Piper's `thorsten_emotional`
voice, trained on Thorsten Mueller's Thorsten-Voice dataset (CC0, public domain): free to ship.

## Replay file format

Campaign progress is stored as `campaign.cfg` beside the executable. A new run
starts a Stage 0 Sigil Hunt campaign; after the Hollow King falls, Continue
Campaign returns to the same seed in Stage 1, where the Drowned Wyrm can spawn.
The campaign file never affects replay playback: the replay format records its
stage alongside the seed.

Little endian: `"PGRP"`, format version, sim version, seed, input count,
checkpoint interval, checkpoint count, final hash, then 10 bytes per tick of
input, then one 64-bit hash per checkpoint. About 35 KB per minute of play.

## Spell pages and the choice of three

A mage knows two spells at first and learns the other nine from pages
(`src/sim/spell_pages.c`). A page is bound from **scraps**: a champion leaves
1, a rare elite 2, a troll 1 in 20 % of cases, a boss out of its turn 4. The
pages cost 2, 7, 12, 20, 30, 42, 56, 72 and 90 scraps, one after the other. A
ladder boss slain in its turn leaves a whole page. The count stands under the
gold.

A bound page offers **three spells** (keys 7/8/9, `CMD_CHOOSE_SPELL`), which
wait until one is chosen. The offer is a pure function of the seed, the seat
and the spells already known, so a race on one seed shows everyone the same
cards and no replay needs to store them. In co-op every mage has scraps and
pages of their own.

Measured with a bot that hunts in the open forest and kills no ladder boss:
six pages in about 34 minutes. Before, all nine spells were known after
4.5 to 14 minutes.

## Boss ladder and world stages

Six bosses stand in a fixed order (src/sim/ladder.h). Each one slain in its
turn raises `SimState.world_stage` by one (0..6; read it with
`sim_world_stage(sim)`); out of turn a boss drops its loot and moves nothing.

| tier | boss | where | world stage after |
|---|---|---|---|
| 0 | Crypt Lord | below any crypt; the light stands over the nearest | I The Graves Stir |
| 1 | Hollow King | below a crypt, three sigils; the light again | II The Crownless Wood |
| 2 | Drowned Wyrm | lair in a river | III The Drowned Age |
| 3 | Rot Mother | lair deep in the blight | IV The Bleeding Marches |
| 4 | Storm Crone | lair deep in the hex, fights from range | V The Witching Storm |
| 5 | Elder Troll | lair in the thicket | VI The Ashen Crown: the run is won |

The first Crypt Lord is a lesson: at world stage 0 it has 65 % of its health
and 75 % of its damage (`TUNE_FIRST_LORD_*`), the line under the timer leads
step by step (light, guardians, stairs, boss, portal) and each of its moves
comes with a hint on how to answer it. A crypt left cleared hands the light on
to the next one (`ladder_find_crypt`).

Lairs are pure functions of (world seed, tier): same seed, same lairs. The
boss wakes when the mage comes within 46 m; a beacon marks the lair in the
world and on the map (M). Each stage: monsters +20 % health, +12 % damage,
+15 % gold, +5 item levels, +20 % blue/violet weight, one more monster alive
at once, corruption bleeds 10 % further for packs. New monsters join the
packs: Grave Hound (stage I), Storm Wisp (III), Barrow Troll (V). The
Hollow King no longer ends a run: the Elder Troll does. Every ladder kill in
turn also drops two items and a relic.

Debug runs (Shift+F12): Ctrl+I makes the mage invincible and back (no hit
lands; every new run starts mortal), Ctrl+Shift+7 Rot Mother, +8 Storm Crone, +9 Elder
Troll, Ctrl+Shift+0 cycles the world stage (0..6).

### Boss moves

No two bosses share a move. Each has its own list in one table
(`src/sim/boss_moves.c`: name, pose, windup, act, rest, cooldown and the phase
it joins in), and what a move leaves in the arena is a hazard
(`src/sim/hazards.h`: one entity kind, one table of numbers).

| boss | idea | moves |
|---|---|---|
| Crypt Lord | bones and the dead | Grave Reap (safe at his feet), Bone Spine, Cage of Ribs (break out or find the gap), Open Graves, Marrow Feast (kill his guards first) |
| Hollow King | orders and ghosts | Royal Cut, Kneel (stand still when the bell tolls), Crown of Blades, The Hollow Court, Unseen Step |
| Drowned Wyrm | water and weight | Jaws, Black Tide (jump it), Whirlpool, Drowning Jet, Coil (dash out before it shuts) |
| Rot Mother | brood and bile | Rake, Brood Sacs (burst them), Spore Rain, Bile Spew, The Cord (run until it tears), Carrion Flies |
| Storm Crone | sky and hex | Storm Lash, Storm Mark, Hex Stones (break one of three), Witch Winds, Storm Ride, Gale |
| Elder Troll | earth and wood | Splitting Blow, Earthbreaker (jump the rings), Hurled Rock, Rootgrasp, Rampage (lure him into a tree), Barkskin (break it or it bursts) |

- `src/sim/sim_bosses.c` picks a move that fits the distance and is not the last
  one, winds it up, runs it and rests. A new move is an enum value, a row in the
  table and a case in `land_move()`; a new hazard is a row and a case in
  `hazards.c`. Both change outcomes: bump SIM_VERSION.
- Every hazard arms before it hurts. Red outlines are where it will hurt, the
  fill inside shows how soon.
- `src/render/boss_fx.c` draws what glows (warnings, water, lightning),
  `src/render/hazard_render.c` what is solid (bones, stones, sacs, the bell).
  Sounds are the tables BOSS_SOUNDS and HAZARD_SOUNDS in `src/audio/audio.c`,
  made by `tools/gen_audio.py`.
- An effect leaves the body: `boss_body` (mob_render.c) reads mouth, hands,
  weapon and chest from the posed bones into a `BossBody`, and boss_fx.c starts
  everything there. `vfx_light` lights the ground and the plants around a blow
  (`fx_light.h`, the four strongest at a time).
- `polygame_boss_tests` checks that each boss uses only its own moves, that
  every move warns before it hits, and each move's way out.
- `polygame --boss-shots DIR N` films the moves of the boss that owns BossMove
  N (0: all of them) and exits.

### Scars

Where a ladder boss falls in its turn, the land stays wounded for the rest of
the run: glowing veins crawl 82 m through the biome in 20 seconds. A boss
slain below a crypt wounds the land above it, and the growth waits until the
mages are back up to see it.

- `SimState.changes` (src/world/changes.h) is the hashed list of everything a
  run changes in the seeded world. A scar is one entry: tier, place, tick. The
  list is meant for other lasting changes too.
- `src/world/scar.c` grows the veins from (world seed, tier, place), integers
  only. The simulation asks it who stands on a vein; the renderer paints the
  same pieces into a texture, so what glows is what bites. No vein enters a
  settlement or the camp, crosses open water or lies on a road.
- `src/sim/scars.c`: inside a scar everything counts as two world stages later
  (health, damage, elites, item level, rarity, gold) and packs are corrupted.
  Every 6 seconds the heart beats: the pulse needs 4 seconds to the rim, burns
  a mage who stands on a vein for 12 % of their health (step aside, jump or
  dash) and makes monsters on it 30 % faster for 3 seconds. Numbers:
  `TUNE_SCAR_*` in tuning.h.
- `src/render/scar_render.c`: one texture, looked up by world position in the
  fog, grass and far shaders. No chunk is rebuilt and the ground keeps its
  shape. Colours and banner of each boss are in the `LOOKS` table.

In a debug run Ctrl+Shift+0 also opens the scar of the boss that would have
fallen for the new stage, 30 m ahead (from the camp: 110 m out).

## Crafting

Monsters carry materials, and what the mage wears is made from them. Every
kind of monster has its own drops (`materials.c`), so whoever wants a set knows
what to hunt: wolves for pelts, trolls for hide, wisps for wisplight, corrupted
land for resin and hex silver, bosses for a trophy that is enough for one whole
set. Materials go straight into the pouch of every mage of the party. Ordinary
monsters no longer drop finished armor, and other finished gear less often
(`TUNE_TRINKET_PERCENT`); elites and bosses still drop everything, relics too.

Wood, herbs, cloth, tools, iron and pelts are also goods of the villages'
markets (`economy.h`), bought and sold in the crafting panel while the mage is
in a settlement with a market. Wood, herbs, cloth and tools come from nowhere
else, so what a village produces decides what can be crafted.

Things are made at the workbench in the camp or at the anvil of a smithy.

- **Armor** (`armor.c`): eleven sets of hood, robe and boots. A piece gives
  health and the set's own stat, both growing with item level, and random
  affixes on top. All three pieces wake the set's bonus, which for most sets is
  something its spells do from then on. A relic in one of the three places costs
  the bonus: that is the choice.
- **Accessories** (`accessories.c`): eighteen trinkets that change what the mage
  can do, such as a second jump, gliding, a dash that tramples or a life in
  reserve. Eight are carried by one kind of monster each, five are crafted, and
  five join two others into one that does both. Three places are open at first,
  a fourth after the first Crypt Lord, a fifth in the third world stage. The same
  rule twice does not add up.

To add a material, set or accessory: a row in its table, an icon in
`tools/gen_craft_icons.py` (same order as the enum), and `tests/test_crafting.c`
says when a material is of no use or an accessory cannot be had. Bump
`SIM_VERSION`. Making, trading and wearing are the commands `CMD_CRAFT`,
`CMD_BUY_MATERIAL`, `CMD_SELL_MATERIAL`, `CMD_EQUIP` and `CMD_UNEQUIP`, so
replays contain them. The panel is `src/ui/craft_ui.c`, the bench
`src/render/workbench.c`.

## Camp settlers

Three settlers move into the spawn camp as the run progresses (rules in
src/sim/camp_npc.h, figures in src/render/npc_render.c, German dialogue in
src/ui/npc_ui.c, their workplaces from tools/gen_npc_assets.py; they themselves
are people like all others, dressed in `person_look_settler`).

| settler | arrives after | service |
|---|---|---|
| Grete, pedlar | the first elite, a cleared hunting ground or 30 kills | sells 4 items, buys bag items for a fifth of their price; restocks every 4 minutes and when a boss falls |
| Bertolt, runesmith | the first Crypt Lord | raises a pouch rune by one rarity, or recasts it into another kind |
| Brother Anselm, chronicler | the first spell page or dungeon | seals one bounty at a time for +50 % gold and a fresh deadline; tells where the ladder leads next |

Places, stock and results come from the run seed; every trade is a
`CMD_CAMP_NPC` command in the replay. In debug runs all three are there from
the start.

## People

Villagers and settlers have the mage's kind of body (render only, nothing here
feeds back into the sim):

- **Pieces**: `tools/gen_people_assets.py` makes `assets/people`: legs, torsos,
  aprons, arms, faces, hair, beards and hats, all skinned to one skeleton of 43
  bones, with what each face is made of in the alpha of its colours. The mage's
  own modelling kit (`gen_character_assets.py`) is what it is made with.
- **Looks**: `person_look.c` picks the pieces for a trade, and a face, hair and
  dyes for a seed. A new trade is a case there and a row in `TRADES`
  (`villager_render.c`).
- **Clips**: the same script makes `clips.glb`, 36 of them: standing, walking,
  talking, quarrelling, every trade, eating, praying, dancing, sleeping, and what
  the hands do with a load while the legs walk. A new clip is a line in the
  script's table and in `PersonClip`, in the same order.
- **Motion**: `person_render.c` blends clips and adds what no clip can know, with
  the tools of the mage (`body_pose.c`): steps follow the ground covered, feet
  the blocks under them, a start leans, a turn begins with head and shoulders,
  eyes follow who speaks, skirts lie over the legs and hang on springs with
  sleeves, hair and beards.
- **Drawing**: each person is cut into blocks once (`voxel_person_mesh`) in three
  parts at three sizes by distance; the graphics card bends them
  (`SKIN_VS_GLSL` in `static_mesh.h`), so only 43 matrices go out each frame.
- `people_preview` draws all looks, all clips as strips, or one clip as a film.

## Living villages and towns

Every settlement that is not deserted has inhabitants (`src/sim/village.c`): as
many as there are beds, up to 21 in a village and 44 in a town. Each has a bed,
a trade, four traits and four needs. An idle villager does what they need most:
eat, sleep, work or look for company. How a talk goes depends on liking,
likeness, temper and whether there is food at home, and it changes what the two think of
each other. Nobody writes these stories.

- **Waking**: people live while a mage is within 90 m of the edge of their
  settlement and doze beyond 130 m. `Villages` in `SimState` remembers the last
  eight settlements with all feelings; `pass_time` tells in short what happened
  meanwhile. An older one starts afresh with the same people.
- **Sim**: integers only, an own `Rng` per settlement, about 4 us a tick for a
  village and 10 us for a town. Villagers are not entities: they cannot be hurt
  and block nobody. Monsters drive them indoors, and whoever kills those is
  thanked.
- **Ways**: `src/world/village_plan.c` is a pure function of seed and site. It
  knows the places (doorsteps, well, stalls, gates, ...) and for each one a map
  of which way to step from every half metre. Places in buildings (beds, tables,
  counter, anvil, altar, field rows) hang on a doorstep, with the points to
  walk from there, stairs included (`building_path`). A plan takes 0.1 to 0.5 s,
  so `villager_render_prepare` has a worker make it from 230 m on; without
  workers (browser, server) the sim makes it when it needs it.
- **Homes**: a household is never larger than the beds of its house, the
  hearth counting as one. Smith, innkeeper, librarian and priest exist where
  their building does, merchants where there is a stall; weavers work at home.
- **Commands**: `CMD_VILLAGER` reads the notice board, steps back from it, or
  reads one villager's slip there (`VILLAGE_OP_READ`, for quests). The argument
  holds operation and villager.
- **Figures**: `src/render/villager_render.c` says what each of them does this
  frame (`act_of`: deed, trade and load to a clip, tools and what the hands
  carry); how that looks is in "People" below.
- **Words**: `src/ui/village_ui.c`, German. Every sentence follows from what the
  simulation holds. No language model is involved.

Since SIM_VERSION 56 they keep a day and have lives of their own (in the
manner of Gothic's schedules and Morrowind's errands):

- **The day**: a village day is `VILLAGE_DAY_TICKS` (6 minutes), the hour
  `village_hour`. Each person has a rise and a length of day by trade and
  quirk (early risers, night owls, drinkers, children, the night watch). They
  work, eat at noon, spend the evening in the tavern, the chapel, with friends
  or at home, and sleep in their own bed.
- **Work in steps**: a farmer carries grain to the store, a woodcutter wood to
  the smith, a herbalist herbs to the altar, a washer water to the houses, the
  innkeeper serves mugs to guests (`Carry`, `DEED_CARRY`). What reaches the
  store fills the larder; nothing grows there by itself.
- **Somebody**: `give_lives` hands each an origin, a quirk and a wish (love,
  a lost one, peace with a foe, a letter, to leave, ...). Couples who like each
  other enough marry at the evening bell, with a feast; somebody who wants away
  leaves through the gate with a bundle, one a day at most. Both become news.
- **Reactions**: spells cast inside a settlement, a mage in a house at night,
  and kills seen nearby change regard and renown, and get called out (`Bark`).
- **Renown**: `Villages.renown` per settlement, half of each change told
  everywhere as `fame`. Regard of people met for the first time starts from it.
- **Errands**: `village_errand_offer` makes what somebody asks from their wish
  and trade: a hunt near the fence, a letter to the watch of a neighbouring
  place, a lost relative at a ruin or crypt, peace with a foe (talked round or
  threatened), a hunting ground to clear. Up to six run at once
  (`Villages.errand`), `CMD_ERRAND` takes, settles or chooses the other way.
  Some have a choice with a price: keeping a dead man's amulet pays better
  than the truth, and the giver never learns.
- **Story**: `start villager <trade>` and `goal talk <trade>` in
  `assets/quests/quests.txt` let villagers tell quests; the six chapters about
  Aldric's seals are told by eldest, librarian, innkeeper, herbalist, priest.
- **Props**: `src/render/villager_props.c` builds what they carry from boxes and
  puts it where their hands are (`person_hold`).

Since SIM_VERSION 57 nobody talks to the mage, and every settlement is an
economy of its own (`src/sim/economy.c`, the bookkeeping, and the trade hooks
in `village.c`):

- **Goods**: grain, wood, planks, tools, herbs, cloth, ale, iron, pelts, each
  with an outside price (`GOOD_BASE`). Farmers, woodcutters and herbalists
  gather; the carpenter makes planks of wood, the smith tools of iron and wood,
  the weaver cloth (twice as much with a pelt), the innkeeper four ales of a
  sack of grain. Iron and pelts come only from merchants and mages.
- **The market**: `Market` in `VillageState`: stock, price, the common chest.
  Makers carry what they made to the stall, the yard, the anvil or the counter
  and are paid four fifths of the price, as long as the chest has it; buyers pay
  the full price. The chest pays the watch, priest, librarian and washer.
  `market_hour` moves each price a third of the way to what a day's need and
  the stock say, between a third and four times the outside price.
- **Households**: the head's books (`village_household`): purse, pantry in
  meals, firewood, cloth, roof, herbs; every worker wears out a tool. Who runs
  short walks to market (`DEED_BUY`) and carries it home. An empty pantry
  sours talks, and somebody hungry and broke for long enough leaves.
- **Merchants** trade one unit with the world outside after each spell of
  work, buying in what pays and selling out what is cheap; at noon carts carry
  the good whose prices differ most between remembered settlements within
  1.4 km (`NEWS_TRADE`).
- **The mage changes it**: `VillageState.wild` rises with every monster round
  a settlement and falls by 7 for each one slain there. From 55 on gatherers
  stay home now and then, from 80 they come back empty-handed half the time;
  below 20 they bring a full load more. `village_market_buy` and
  `village_market_sell` let other systems (crafting) trade for gold.
- **Words**: bargains are heard over their heads (`Deal`: "2 Sack Korn,
  bitte." "Macht 20 Heller."), and talk turns to dear goods and the woods.
- **The notice board** beside the well (`village_board_at`) carries the
  errands as signed slips, the answers to them, the story chapters and the
  notes that quests ask for (`goal talk`), with the day's prices and the state
  of the woods. Errands and story are taken there (`CMD_ERRAND` only while
  reading it).
