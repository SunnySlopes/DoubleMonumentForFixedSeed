# Multi Monument Finder

**English** · [简体中文](README.md)

**Contents**

- [Requirements](#requirements)
- [Build from source](#build-from-source)
- [Run](#run)
- [JNI smoke test](#jni-smoke-test)
- [Solver validation](#solver-validation)
- [How to Use](#how-to-use)
  - [Common controls](#common-controls)
  - [Tab 1: Single seed search](#tab-1-single-seed-search)
  - [Tab 2: Batch seed search](#tab-2-batch-seed-search)
- [Project layout](#project-layout)
- [License](#license)

A GUI program for searching **double / triple / quadruple ocean monuments** in Minecraft Java Edition fixed seeds. Supports Minecraft Java Edition **1.18~26.3+**. All searches use the newest **26.3** generator, because monument placement and deep-ocean viability are shared across this range.

Search uses **cubiomes** via a native library (JNI): monument positions and **deep-ocean biome viability** (`isViableStructurePos` for monuments). Results may differ from older versions that used custom climate noise thresholds.

The UI supports **Chinese / English** switching (single-seed tab). Default language follows the system locale.

---

## Requirements

- **Java 17+**
- **Windows / Linux / macOS** (native library built per platform)
- To build the native library: **CMake**, **Ninja**, **MinGW gcc/g++** (e.g. MSYS2 `ucrt64`)

---

## Build from source

```bash
git submodule update --init --recursive
./gradlew buildNative MultiMonumentFinderJar
```

Output: `build/libs/MultiMonumentFinder-1.3.1.jar`

The native build needs the MSYS2 UCRT64 toolchain (`gcc`, `g++`, `ninja`, `cmake`) and a JDK 17+. Gradle looks for them in this order:

1. `local.properties` next to `build.gradle` (not committed) - the place to name them when they are not on `PATH`:

   ```properties
   msys2.bin=C:/msys64/ucrt64/bin
   java.home=C:/Users/<you>/jdk-17
   ```

2. The environment: `JAVA_HOME`, and the first directory on `PATH` that holds all four MSYS2 tools. A directory with only `gcc.exe`, such as the compiler bundled with an IDE, is skipped.

---

## Run

```bash
java -jar build/libs/MultiMonumentFinder-1.3.1.jar
```

Or use `run.bat` after building.

The JAR embeds native libraries under `/native/{windows|linux|macos}/`. You can also run with:

```bash
java -Djava.library.path=build/native -jar build/libs/MultiMonumentFinder-1.3.1.jar
```

---

## JNI smoke test

```bash
./gradlew buildNative compileTestJava
java -Djava.library.path=build/native -cp "build/classes/java/main;build/classes/java/test" project.MonumentNativeSmokeTest
```

Optional args: `seed minX maxX minZ maxZ pairLevel biomeCheck minGroupArea searchModes filterMode`
(`searchModes` is a bitmask: 1 = single dummy, 2 = dual dummy, 4 = single gate; `filterMode` is the area the threshold compares: 0 = single, 1 = dual, 2 = gate. e.g. `... 123 -2 2 -2 2 3 true 6728 2 1` = dual-dummy triple search filtered on the dual area; `minGroupArea 0` disables the filter; the parameter only applies to 3/4 groups, pairs are never filtered by it.)

---

## Solver validation

`tools/validate_afk.c` re-derives every reported number by brute force (per-block disk tests and per-window sums), so a regression in the field/sliding-window machinery is caught without trusting the solver. It also sweeps **all 729 16-aligned two-box distances exhaustively** (the prefilter bound is exact for two boxes) plus non-aligned samples:

```bash
# Windows (MSYS2), from the repository root:
C="gcc -O2 -I. -Icubiomes"; L="-Lbuild/cubiomes -lcubiomes_static -lm"
$C tools/validate_afk.c monument_search_core.c monument_pattern.c -o validate_afk $L
./validate_afk            # 400 random groups + fixed shapes + placement-table checks
./validate_afk 2000       # more groups
./validate_afk 400 full   # also compares EVERY table placement with the solver (~10 min)
```

Properties checked: single-point honest re-evaluation, `dual >= single`, the 256-span constraint, `reaches()` agreeing with the exact optimum, determinism, the dual value being the same whatever order the monuments are passed in, a hill climb never beating the solver, the ceiling equalling the brute-force 257-window maximum, `ceiling >= dual >= single`, the gate prefilter bound covering the brute ceiling (`ceiling <= monument_group_upper_bound <= n*ax*az`), the gate centre staying within half a window of the group extent, and the placement table (see below): every one of its 11,963 placements, in all 8 symmetries and both member orders, hits with its stored areas and hands back points that brute force re-evaluates to exactly those areas, non-placements miss, the single area equals the solver's, and the dual area never falls below what the solver finds. Exit code 0 = all hold.

---

## How to Use

### Common controls

| English | Description |
| --- | --- |
| **Start Search** | Start search |
| **Pause** | Pause search |
| **Resume** | Resume paused search |
| **Stop** | Stop search |
| **Reset Search Area** | Reset MinX/MaxX/MinZ/MaxZ to defaults |
| **Export** | Export single-seed results |
| **Sort** | Sort results by distance to origin |
| **Select File** | Import seed list (batch tab) |
| **Export Full Results** | Export full batch output |
| **Export Seed List** | Export seeds that had hits |

Click **Start Search** to start, **Pause** to pause, **Stop** to stop.

Default thread count is the number of CPU cores (capped at runtime). If you enter more threads than CPU cores, a confirmation dialog offers to adjust automatically.

The search area is measured in regions: `(MaxX - MinX) × (MaxZ - MinZ)`. Above **58594×58594 regions** (equal does not count) the tool asks whether to continue, and the search starts once you confirm. A range that reaches past the world border (region ±58594) asks as well; only the part inside the world is searched, since nothing generates beyond it.

---

### Tab 1: Single seed search

| Field | English |
| --- | --- |
| Seed | **Seed** |
| Threads | **Thread Count** |
| Version | **Version** (1.18~26.3+, single option) |
| Pair Level | **Group size** (2 / 3,4 / 4) |
| Min Area | **Min usable area (optional)** + area type (single / dual / gate min area) |
| Search mode | **Single dummy / Dual dummy / Single gate** (multi-select: which areas to compute, 3/4 only) |
| Region | **MinX / MaxX / MinZ / MaxZ (×512)** |
| Square side | **Square side length** (default 256, checked) |
| Language | **Language** (Chinese / English) |
| Option | **Pause immediately when a valid pair is found** |
| Option | **Biome check** |

> Pausing applies to every accepted result: for 2-monument pairs low-efficiency pairs are skipped, for 3/4-monument groups each accepted row triggers the pause. The pause is applied by the native search itself, so the UI switches to **Resume**.

- Coordinate hints show the block coordinate/length (`region × 512`) next to each input.
- Square mode fills Min/Max centered at `(0,0)` and disables manual Min/Max editing while checked; uncheck it to type Min/Max by hand.
- Single-seed and batch square sides both default to **256** regions, centered at `(0,0)`.
- Only one version option is available: **1.18~26.3+**. Searches use the **26.3** generator.

- Result format: the results panel is a **table** whose column header stays pinned while you scroll; **drag a header to reorder the columns** and use **Columns…** to show/hide them. One row per hit, nine columns by default in this order — `Single-dummy point / Single-dummy area / Ocean type / Level / Dummy 1 point / Dummy 2 point / Dual-dummy area / Single-gate usable area ceiling / Single-gate portal`. Points are plain `x z` numbers (no `/tp`, no `x 50 z`), the level is a bare number (no brackets), and there are no `area=`-style labels - the header names the columns. Cells that do not apply (single-point mode has no second dummy) show `-`. A search run without the biome check leaves the ocean-type cell **empty** and puts a green **Check** button in it — see *Biome check on demand* below. The batch tab prefixes a `Seed` column. The **Columns…** picker sets what the table shows, and the text/CSV exports follow it (including the dragged order); its "Include header row in CSV" option applies to CSV only. Select rows and press **Ctrl+C** to copy them as tab-separated text (the column header is prepended); right-click for Copy all / Select all.
- **CSV export**: **Export CSV** writes exactly the columns currently shown in the table (drag order included) plus an optional header row; use **Columns…** to change the set, so partial exports are one click away.
- **`Single-gate usable area ceiling` / `area_max`**: the largest spawning area the group can reach when the number of AFK dummies is unbounded **but the same max−min ≤ 256 footprint still applies** — i.e. the most box blocks any 257×257 block window contains (multiset counting, computed exactly with a 2D prefix-sum sliding window). It is a reference ceiling, not something one/two dummies can necessarily reach: `area_single ≤ area_dual ≤ area_max ≤ level×3364` (6728 / 10092 / 13456 for 2/3/4 groups; a group whose boxes already fit one footprint has `area_max = level×3364`). Pairs always fit one footprint, so their `area_max` is 6728.
- **`Single-gate portal`**: the nether-side `x z` for that ceiling footprint — the **centre of the winning 257×257 window**, converted with Minecraft's overworld→nether rule `nether = overworld / 8` (floor). Build/link the portal at these coordinates so its overworld exit lands in the middle of the ceiling farm; the table columns are `(x, z)` only (no `y`, no `/tp`).
- **AFK point hint**: the results panels show a hint that the marked AFK point is only the **geometric optimum**; when actually building the farm you also need to consider the jixue point (鸡血点).
- **Triple & quadruple search**: group members are at most 336 blocks apart (a prefilter of this tool, not a vanilla game rule) and must pass deep-ocean biome sampling before the shared AFK area is computed; the usable area must strictly exceed the "Min Usable Area" threshold or the group is dropped (threshold applies to level 3/4 only, allowed range 6728~13455, invalid input pops a dialog and blocks the search). A group is redundant, and dropped, when removing one of its monuments costs no area on the filter basis: a quadruple is compared with its triples, a triple with its pairs. In the **3,4** mode every maximal linked cluster is reported once (the count column says 3 or 4), triples inside a quad are not listed separately, and a redundant quad is reported as the triple that reaches its area. The **4** mode lists quadruples only.
- **Placement table**: Pair and triple optima come from the placement table, so the per-group solve becomes a lookup. Reference sample (measured on one machine, not a performance guarantee): a pair search over 9M regions with 4 threads takes about 0.2–0.3 s with the biome check off and about 1 s with it on, varying with machine and settings.
- **One-gate ceiling**: `Single-gate usable area ceiling` is the most spawning blocks one 257×257 window can hold — the largest farm a single nether portal can serve; the cap is 4*3364=13456.
- **Spawn-ring semantics**: every usable-area figure in this tool (single, dual and the per-row areas) counts a spawning block only when it lies in the **24 < distance ≤ 128** ring of the AFK point(s) — blocks within 24 blocks of every nearby dummy do not spawn. This matches All-In-One-Finder's convention. The solvers maximise the ring count exactly (the dual two-field identity holds per block under this convention), so reported areas are achievable as-is; note that ring areas are naturally lower than the old no-ring figures (e.g. a lone box is 2891, not 3364 — the point must sit ~25 blocks away from the box for a clear inner disk).
- **Search modes** (3/4 only, any combination): the switches decide **which areas are computed** — **Single dummy** the single-point optimum, **Dual dummy** the two-point union (span ≤ 256), **Single gate** the unlimited-dummy ceiling in one 257×257 footprint. The **area-type dropdown decides which of those areas the threshold applies to**; a group is reported only when *that* area passes (not "any of them"). The other computed areas are still filled into the row, e.g. with all three enabled and the dropdown on *single*, a group whose single area passes is reported with its dual points and ceiling alongside.
- **Dual-dummy mode**: tick **Dual dummy** (3/4 only) to search the optimal **two** AFK points instead of one: a spawning block counts when within 128 blocks of *either* dummy, and the reported area becomes the union of both. **The counted area must satisfy max−min ≤ 256 per axis** (a single 128-disk spans exactly 256, i.e. 257 block columns, so only dual pairs sprawled wider than one disk are excluded). Only groups where the dual pair beats the single optimum are reported; every result also carries the optimal **single-dummy** area and point (`Single-dummy area` / `Single-dummy point`; that point is one attaining cell of the optimum and may differ by a few blocks from the single-mode AFK point at the same area) plus the single-gate ceiling `Single-gate usable area ceiling` (`area_max`) and its nether portal `Single-gate portal`. The same min-area threshold applies to the two-point union — raise it accordingly (e.g. 8500+ for triples; 10092 = 3 full boxes is a natural target, 13456 the quad ceiling). Solver: alternating exact maximization on `union(a,b) = cov(a) + |disk(b)\disk(a)|` — each half-step is exact, the joint optimum is a seeded heuristic (checked against brute-force restarts: 39/40 random groups matched exactly, worst gap 1 block). Cost ≈7–10× a single-point solve per candidate group (measured over 400 random groups), so the whole search slows down only in proportion to how many groups pass the prefilter.
- **Biome check on demand**: with the biome check switched off the search never looks at biomes, so the ocean-type cell stays empty and a small green **Check** appears in it; one click fills that row in (dual groups are sampled at the midpoint of the two dummies, single groups at their point). **Check all biomes** fills every still-empty row of that tab, and **List all biomes** replaces the cell with every biome found in the group's **58×58 spawn boxes** — the box around each monument, the only place guardians spawn; the recorded point is merely where the player stands (4-block step, 1:4 biome resolution, about 1 ms per row for a pair and 2 ms for a quadruple, so 20–40 s for 20 000 rows) — only the selected rows, or all rows when nothing is selected. It asks first: it replaces the ocean type of those rows, and only a new search brings it back. Both run in the background and keep the window responsive. Biome names follow the UI language and use Minecraft's official translations. Rows that were never checked keep their empty cell, and that is what the exports write.

---

### Tab 2: Batch seed search

Import a text file (one seed per line), configure region and thread count, then click **Start Search**. The tool searches each seed in order and prints seeds with at least one valid group.

The batch tab also provides **Pair Level** and **Min Usable Area** settings (same meaning as Tab 1; the threshold applies to level 3/4 only).

---

## Project layout

| Path | Description |
| --- | --- |
| `src/main/java/project/` | Swing UI (`DoubleMonumentForFixedSeed`), JNI bridge (`MonumentFinderBridge`), runner (`MonumentSearchRunner`), on-demand biome check (`OceanCheck`) |
| `src/test/java/project/` | JNI smoke test (`MonumentNativeSmokeTest`) |
| `tools/validate_afk.c` | Brute-force property validation for the AFK solvers |
| `tools/gen_pattern_table.c`, `monument_pattern_table.h`, `monument_pattern.c` | Pair/triple placement table: generator, generated data, lookup |
| `src/main/resources/messages_*.properties` | UI i18n strings (zh_CN / en_US) |
| `monument_search.cpp` / `monument_search_core.c` | C++ search, cubiomes calls and the spawn-box biome list (`monument_list_biomes`) |
| `jni/` | JNI glue and CMake target `monumentFinderLibJ` |
| `cubiomes/` | git submodule ([xpple/cubiomes](https://github.com/xpple/cubiomes)) |

---

## License

Released under the [MIT License](LICENSE) (upstream DoubleMonumentForFixedSeed by SunnySlopes is MIT; bundled [cubiomes](https://github.com/xpple/cubiomes) is MIT).
