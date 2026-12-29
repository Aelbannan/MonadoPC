# Randomized Dungeons — Architecture & Tileset Feasibility

> **Status**: Early design & feasibility exploration.
> Everything technical below is grounded in the current Replica Monado engine (`CfObjectMap`, `CScnColiHandle`/`IDDE`, `CWalkGraph`/`WPOI`, `CTaskLOD`, and `nw4r::g3d::ScnProc`).

## 1. Approaches Compared

There are three viable ways to build randomized dungeons in Replica Monado, depending on the biome:

| Approach | Best For | Difficulty | Summary |
| :--- | :--- | :--- | :--- |
| **A. Warp-linked room slices** | Any existing map | **Easy–Medium** | Keep vanilla maps intact; define bounded room regions + exit warps (`CfGimmickWarp` / `CfResBuffer::changeMap`) and custom `CfPopManager` spawns. |
| **B. Load-time stitched rooms** | Rectilinear indoor maps (High Entia Tomb, Galahad Fortress, Central Factory, Agniratha, Prison Island) | **Medium–Hard** | Pre-carve modular rooms on a **90° / 0.5-unit grid**, stitch `IDDE` collision + `WPOI` walkgraph into one combined blob on load, render chunks as transformed `CScnItemModelNw4r`s (with optional connector archways). |
| **C. Procedural mesh generation** | Outdoor areas & caves (Bionis' Leg, Satorl Marsh, Tephra Cave, Ether Mine) | **Easy–Medium** | Generate visual mesh + `IDDE` collision + `WPOI` walkgraph together from a heightfield / 2.5D cave / 3D SDF on load; render via `nw4r::g3d::ScnProc` using vanilla textures & `LODTypeDesc` props. |

A **hybrid** works best: **Approach B** for architectural indoor dungeons (stone tombs, Mechonis facilities) and **Approach C** for organic outdoor areas and caves.

---

## 2. Engine Architecture for Load-Time Stitching (Approach B)

Replica Monado's map subsystems assume **one active map at a time**:
- `CfObjectMap` (`src/kyoshin/cf/object/CfObjectMap.cpp`) unpacks one map into shared `KyoshinHeap` buffers.
- `CScnItemId::create` (`libs/monolib/src/scn/CScnItemId.cpp`) allows only one collision ID item per scene.
- `CScnColiHandle` (`libs/monolib/src/scn/CScnColiHandle.cpp`) parses one `IDDE` file into the global `sColiMoverState`.
- `CWalkGraph` (`libs/monolib/src/scn/CWalkGraph.cpp`) holds one global `sWalkGraph` from the `WPOI` wrapper.

By stitching collision and navigation into **one combined `WPOI`+`IDDE` blob on load**, the entire rest of the game (physics, camera, AI, battle targeting) works unchanged.

### Key Grid Constraint
**Snap every chunk placement to 90° rotations (0° / 90° / 180° / 270°) and 0.5-unit XZ translations.**
This avoids re-voxelizing `WPOI` and makes doorway stitching exact.

### 2.1 Navigation (`WPOI` / `CWalkGraph`)
Defined in `libs/monolib/include/monolib/scn/CWalkGraph.hpp`:
- `WalkNode` is an axis-aligned rectangle on a **0.5-unit XZ grid** (`x`, `z` as `s16`, `width`/`depth` as `u8`, `y` as `f32`, `edgeOffset`, `flags`).
- `WalkRegion` groups nodes into squares; `WalkLink` connects two regions; `WalkRegionTree` is a 2D grid KD-tree (`WalkKdNode`) over regions.
- **Load-time stitching:**
  1. Rotate `(x, z, width, depth)` by 90° increments and translate by `(dx, dy, dz)`.
  2. Rotate the top 4 bits of `WalkNode::flags` on `FLAG_STEP` nodes (downhill direction).
  3. Remap `nodeBase`, `edgeOffset`, and `region` indices across chunks.
  4. Insert `WalkLink` / neighbor edges between doorway boundary `WalkNode`s where two rooms meet.
  5. Rebuild the 2D `WalkRegionTree` KD-tree over the combined `WalkRegion`s.
- **Format limit:** `WalkRegion::nodeBase` and `WalkLink::node` are `be_u16` (max 65,535 walk nodes total — plenty for a dungeon).

### 2.2 Collision (`IDDE` / `CColiTriTree`)
Defined in `libs/monolib/include/monolib/coli/CColiMoverState.hpp` and `libs/monolib/src/coli/CColiTriTree.cpp`:
- Two spatial trees:
  - `ColiTreeNode`: N-ary AABB BVH over static faces and `CColiVolume`s.
  - `ColiBvhNode`: binary KD-tree (`axis`, `splitPos`) over sight-blocking quads.
- **Option 1 — Flat merge:** Transform each chunk's `mVerts`, `mNormals`, `mEdgeNormals`, and `CColiFace::planeDist` into world space, concatenate, and rebuild `ColiTreeNode` (median/SAH split, ~100–200 LOC, a few ms on PC) and `ColiBvhNode`.
  - *Limit:* `vertIdx`, `normalIdx`, `edgeIdx`, and `treeIndices` are `be_u16` (max 65,535 per table). Widen on PC if a large dungeon exceeds this.
- **Option 2 — Built-in `CColiVolume`s:** `IDDE` natively supports placed sub-meshes (`CColiMesh` + `CColiVolume` with 3×4 transform, inverse matrix, and AABB). Each chunk keeps its local tree, and only the top-level `ColiTreeNode` over `CColiVolumeRef`s is rebuilt.

### 2.3 Visual Meshes (`.map` BRRES)
- Synthesizing/merging Wii `nw4r::g3d` BRRES archives at load time is brittle (GX display lists, quantized vertex formats, TEV stages, texture/palette pools).
- **Recommended:** Keep each carved room as its own `CScnItemModelNw4r` placed via its transform matrix, preserving all vanilla textures, materials, shaders, and animations. Disable incompatible per-map systems (`.lod` distant terrain, `MAP_FILE_OCC` occlusion frustums, `MpfMapPart` grass) and use a single `LGT` lighting profile per dungeon.
- **Doorway seams:** Use a short **connector corridor / doorframe mesh** between rooms to hide slight width/angle mismatches where organic or differently-styled rooms meet.

---

## 3. Procedural Generation for Outdoor Areas & Caves (Approach C)

Instead of slicing organic maps, **outdoor areas and caves can be generated from scratch on load** and drawn directly through `nw4r::g3d::ScnProc` (the same hook used by `MpfMapPart` in `libs/monolib/src/mpfsys/MpfMapPart.cpp` and debug collision in `libs/monolib/src/scn/CScnColiHandle.cpp`).

### 3.1 Outdoor Terrain
- **Geometry:** Heightfield / displaced clearings + cliff faces + paths, submitted as a pre-built `GXCallDisplayList` inside a `PRIORITY_SCENERY` `ScnProc`.
- **Single source of truth:** Visual triangles, `IDDE` collision triangles, and 0.5-unit `WPOI` walk nodes are all emitted from the same heightfield — zero seam stitching.
- **Native look:**
  - Pull real vanilla textures (grass, dirt, cliff rock) from existing map BRRES `ResTex` entries.
  - Use 2-texture GX TEV splatting via vertex alpha + box/triplanar UVs on steep cliffs.
  - Run a fast load-time vertex-color AO + sun-direction bake (matching `BakedShading.hpp`).
  - Keep a vanilla skybox, weather, and `LGT` day/night controller, and scatter real vanilla `LODTypeDesc` props (trees, rocks, ruins) on top.

### 3.2 Procedural Caves
**Almost as easy as outdoor terrain**, with two options:
1. **2.5D Floor + Ceiling Heightfield (Easiest):**
   - Generate a 2D cave layout (cellular automata, drunkard's walk, or room-and-corridor graph with Perlin/simplex wall displacement).
   - Emit a floor heightfield $y_{\text{floor}}(x, z)$ and an inverted ceiling heightfield $y_{\text{ceil}}(x, z)$ that pinches down to meet the floor at walls.
   - Floor remains a single 2D surface → **`WPOI` walkgraph generation is identical to outdoor terrain**.
   - No skybox, no distant `.lod`, no grass needed; short fog hides draw bounds naturally.
2. **True 3D SDF + Marching Cubes / Dual Contouring (More variety):**
   - Supports arches, overhangs, spiraling tunnels, and multi-level caverns (~300 LOC for Marching Cubes + smooth normals + triplanar UVs).
   - `IDDE` collision handles arbitrary 3D meshes directly; `WPOI` only needs upward-facing walkable triangles rasterized onto 0.5-unit `WalkNode` layers with step links.
- **Cave dressing:** Pull rock/moss/crystal textures, `LGT` lighting, and `LODTypeDesc` props (glowing mushrooms, stalactites, ether veins, mine beams) from Tephra Cave (`ma0201`) or Ether Mine (`ma0402`), and bake point-light vertex colors around glowing props.

---

## 4. Indoor Map "Room Tileset" Candidates

Map IDs follow `include/monado/maps.hpp` (`map * 100 + area`, e.g. `ma0901` = `901`).

### Tier 1 — Best Rectilinear Room Tilesets (Approach B)

#### High Entia Tomb (`ma0901`)
- **Visual & spatial fit:** **Best overall dungeon-crawler tileset.** Symmetrical stone/marble halls, rectangular corridors, ceremonial circular/octagonal chambers, clean stairs, and well-defined doorways.
- **Grid friendliness:** **Excellent.** Flat floors and orthogonal walls align naturally to 90° rotations and a 0.5-unit grid.
- **Lighting:** Completely self-contained indoor lighting (no day/night cycle; doesn't even require `LAMP_LOOKS` overrides in `maps.hpp`). Uniform palette means any two rooms blend seamlessly.
- **Watch out for:** Several rooms contain puzzle/elevator/warp gimmicks (`CfGimmickElv`, `CfGimmickWarp`, `CfGimmickLock`) — strip these for pure combat rooms or repurpose locks as key-gated doors.

#### Galahad Fortress (`ma1501`)
- **Visual & spatial fit:** **Best tight Mechonis dungeon tileset.** Structured industrial corridors, rectangular/hexagonal control rooms, catwalks, and ether-pillar chambers.
- **Grid friendliness:** **Very good.** Clean rectilinear architecture with consistent ceiling heights and corridor widths.
- **Lighting & props:** Uniform industrial lighting (shares lamp style with Central Factory). `SceneryLamps.cpp` notes reusable `LODTypeDesc` props like glowing orange screens (`13`, `29`, `45`) and ether pillars (`27`, `32`).

#### Central Factory (`ma2001`)
- **Visual & spatial fit:** Mixed — the main central shaft is huge and vertical (poor for small room slicing), but the **side corridors, maintenance bays, and control rooms** make strong rectilinear industrial tiles.
- **Bonus:** Very rich catalog of modular `LODTypeDesc` wall panels, lit signs, and machinery (`SceneryLamps.cpp` lists numerous panel/wall types like `8`, `22`, `132`, `143`, `235`–`239`) that can also be used to build or dress custom Mechonis rooms/connectors.

#### Agniratha (`ma1901`)
- **Visual & spatial fit:** Bright, clean geometric Machina city interiors, shrine chambers, and straight walkways with glowing blue tubes (`LODTypeDesc` `86`, `147`).
- **Grid friendliness:** **Good** for the indoor shrine/tower rooms and straight bridge/street segments. Feels more like a grand sci-fi temple/city than a cramped dungeon.

#### Prison Island Interior (`ma1202`) *(Bonus)*
- **Visual & spatial fit:** Gothic ruined stone halls, corridors, and arena chambers lit by flickering blue flames (`SceneryLamps.cpp` `129`, `132`, `135`), with no day/night cycle (`isOutdoors = false`).
- **Grid friendliness:** **Good.** Strong dark-fantasy counterpart to High Entia Tomb.

---

### Tier 2 — Better as Procedural Palettes or Special Rooms

#### Tephra Cave (`ma0201`)
- **As a sliced room tileset:** **Poor.** Winding, sloped organic rock tunnels and uneven cavern floors have irregular cross-sections that don't stitch cleanly on a 90° grid without obvious geometric seams.
- **Recommended role:** Use as a **procedural cave palette (Approach C)** — harvest its rock/moss textures, `LGT` lighting, glowing mushrooms, water springs, and enemy pools to dress procedurally generated 2.5D/3D caves.

#### Ether Mine (`ma0402`)
- **Hybrid:** Its timbered mine shafts and circular drill/elevator chambers are slightly more rectilinear than Tephra Cave, so select chambers could be sliced, while connecting tunnels work better procedurally generated with Ether Mine textures/beams.

#### Mechonis Field (`ma1701`)
- **As a sliced room tileset:** **Low.** Dominated by sprawling vertical shafts, sloped ramps, moving machinery, and damaging water (`Water.cpp`). Better used as a texture/prop source (wall panels `64`, red bridge signs `68`, orange screens `42`/`43`) or for bespoke vertical set-piece rooms.

#### Mechonis Core (`ma2301`)
- **Recommended role:** Small interior climax arena — ideal as a **fixed boss room tile** at the end of a Mechonis-themed dungeon run.

#### Bionis' Interior (`ma2101`)
- **As a sliced room tileset:** **Poor** (highly organic biological curves and glowing crystals), better suited as a procedural cave theme if ever desired.

---

## 5. Suggested Next Steps

1. **Inspect actual room geometry & bounds** in-game (via `tests/scenarios/live.py`) for **High Entia Tomb (`ma0901`)** and **Galahad Fortress (`ma1501`)** to identify 6–10 concrete candidate rooms and measure their doorway widths/heights.
2. **Prototype the simplest end-to-end proof of concept first:**
   - Either a **procedural 2.5D cave / outdoor test** via `ScnProc` + generated `IDDE`/`WPOI` (fastest way to prove custom mesh + collision + AI walkgraph working together on load), OR
   - A **2-room High Entia Tomb stitch** proving `IDDE` + `WPOI` merging across a doorway seam.
3. **Keep everything behind a toggle** (per `AGENTS.md`) so vanilla maps and behavior remain completely untouched.
