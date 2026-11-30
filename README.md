# Multi Monument Finder
# 固定种子多连海底神殿搜索工具

A GUI program for searching **double / triple / quadruple ocean monuments** in Minecraft Java Edition fixed seeds. Supports Minecraft Java Edition **1.18~26.3+**. All searches use the newest **26.3** generator, because monument placement and deep-ocean viability are shared across this range.

用于在 Minecraft Java 版固定种子中搜索**二连 / 三连 / 四连海底神殿**的图形界面工具。支持 **1.18~26.3+**。所有搜索均使用最新的 **26.3** 生成器，因为该版本区间内海底神殿位置与深海群系可行性一致。

Search uses **cubiomes** via a native library (JNI): monument positions and **deep-ocean biome viability** (`isViableStructurePos` for monuments). Results may differ from older versions that used custom climate noise thresholds.

搜索通过 **cubiomes** 原生库（JNI）实现：计算神殿位置并判定**深海群系是否可行**（`isViableStructurePos`）。与旧版基于自定义气候噪声阈值的实现相比，结果可能略有不同。

The UI supports **Chinese / English** switching (single-seed tab). Default language follows the system locale.

界面支持**中 / 英**切换（单种子搜索 Tab）。默认语言随系统 Locale 自动选择。

---

## Requirements / 环境要求

- **Java 17+**
- **Windows / Linux / macOS** (native library built per platform)  
  **Windows / Linux / macOS**（需按平台编译原生库）
- To build the native library: **CMake**, **Ninja**, **MinGW gcc/g++** (e.g. MSYS2 `ucrt64`)  
  编译原生库需要：**CMake**、**Ninja**、**MinGW gcc/g++**（如 MSYS2 `ucrt64`）

---

## Build from source / 从源码构建

```bash
git submodule update --init --recursive
./gradlew buildNative MultiMonumentFinderJar
```

Output / 输出：`build/libs/MultiMonumentFinder-1.3.1.jar`

The native build needs the MSYS2 UCRT64 toolchain (`gcc`, `g++`, `ninja`, `cmake`) and a JDK 17+. Gradle looks for them in this order:

1. `local.properties` next to `build.gradle` (not committed) - the place to name them when they are not on `PATH`:

   ```properties
   msys2.bin=C:/msys64/ucrt64/bin
   java.home=C:/Users/<you>/jdk-17
   ```

2. The environment: `JAVA_HOME`, and the first directory on `PATH` that holds all four MSYS2 tools. A directory with only `gcc.exe`, such as the compiler bundled with an IDE, is skipped.

原生构建需要 MSYS2 UCRT64 工具链（`gcc`、`g++`、`ninja`、`cmake`）和 JDK 17+。Gradle 按以下顺序查找：

1. `build.gradle` 旁的 `local.properties`（不入库）——工具不在 `PATH` 上时在这里指定，内容同上。
2. 环境变量：`JAVA_HOME`，以及 `PATH` 上第一个四个工具齐全的 MSYS2 目录。只有 `gcc.exe` 的目录（例如 IDE 自带的编译器）会被跳过。

---

## Run / 运行

```bash
java -jar build/libs/MultiMonumentFinder-1.3.1.jar
```

Or use `run.bat` after building.  
或构建后使用 `run.bat`。

The JAR embeds native libraries under `/native/{windows|linux|macos}/`. You can also run with:

JAR 内嵌原生库，路径为 `/native/{windows|linux|macos}/`。也可指定库路径运行：

```bash
java -Djava.library.path=build/native -jar build/libs/MultiMonumentFinder-1.3.1.jar
```

---

## JNI smoke test / JNI 冒烟测试

```bash
./gradlew buildNative compileTestJava
java -Djava.library.path=build/native -cp "build/classes/java/main;build/classes/java/test" project.MonumentNativeSmokeTest
```

Optional args / 可选参数：`seed minX maxX minZ maxZ pairLevel biomeCheck minGroupArea searchModes filterMode`
(`searchModes` is a bitmask: 1 = single dummy, 2 = dual dummy, 4 = single gate; `filterMode` is the area the threshold compares: 0 = single, 1 = dual, 2 = gate. e.g. `... 123 -2 2 -2 2 3 true 6728 2 1` = dual-dummy triple search filtered on the dual area; `minGroupArea 0` disables the filter.)
（`searchModes` 为位掩码：1 单假人、2 双假人、4 单门；`filterMode` 指定阈值比较的面积：0 单人、1 双人、2 单门。例如 `... 123 -2 2 -2 2 3 true 6728 2 1` 表示三连双假人搜索、按并集面积卡阈值；`minGroupArea` 传 0 表示不过滤。）

---

## Solver validation / 求解器验证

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

`tools/validate_afk.c` 用暴力法（逐格 disk 判定 + 逐窗口求和）独立重算每个输出，不依赖求解器自身：单点回代、`dual >= single`、256 跨度约束、`reaches()` 与精确值一致、确定性、成员传入顺序不影响双假人面积、爬山不超越求解器、上限等于 257 窗口暴力最大值、`ceiling >= dual >= single`、门剪枝上界覆盖暴力天花板（`ceiling <= monument_group_upper_bound <= n*ax*az`）、门中心落在组范围外半个窗口以内，以及摆位表（见下）：全部 11,963 个摆位在 8 个对称、两种成员顺序下都命中并返回表中面积，返回点经暴力复算恰好等于该面积，非摆位一律未命中，单假人面积与求解器相同，双假人面积不低于求解器的结果。退出码 0 表示全部成立。

---

## How to Use / 使用方法

### Common controls / 通用按钮

| 中文         | English                 | Description / 说明                                    |
|------------|-------------------------|-----------------------------------------------------|
| **开始搜索**   | **Start Search**        | Start search / 开始搜索                                 |
| **暂停**     | **Pause**               | Pause search / 暂停搜索                                 |
| **继续**     | **Resume**              | Resume paused search / 继续已暂停的搜索                     |
| **停止**     | **Stop**                | Stop search / 停止搜索                                  |
| **重置搜索区域** | **Reset Search Area**   | Reset MinX/MaxX/MinZ/MaxZ to defaults / 将区域坐标恢复为默认值 |
| **导出**     | **Export**              | Export single-seed results / 导出单种子搜索结果              |
| **排序**     | **Sort**                | Sort results by distance to origin / 按到原点距离排序       |
| **选择文件**   | **Select File**         | Import seed list (batch tab) / 导入种子列表（批量 Tab）       |
| **导出完整结果** | **Export Full Results** | Export full batch output / 导出批量完整结果                 |
| **导出种子列表** | **Export Seed List**    | Export seeds that had hits / 导出有结果的种子列表             |

Click **开始搜索 / Start Search** to start, **暂停 / Pause** to pause, **停止 / Stop** to stop.

点击 **开始搜索 / Start Search** 开始，**暂停 / Pause** 暂停，**停止 / Stop** 停止。

Default thread count is the number of CPU cores (capped at runtime). If you enter more threads than CPU cores, a confirmation dialog offers to adjust automatically.

默认线程数为 CPU 核数（运行时会 clamp）。若输入超过 CPU 核数，会弹出确认框询问是否自动调整。

The search area is measured in regions: `(MaxX - MinX) × (MaxZ - MinZ)`. Above **58594×58594 regions** (equal does not count) the tool asks whether to continue, and the search starts once you confirm. A range that reaches past the world border (region ±58594) asks as well; only the part inside the world is searched, since nothing generates beyond it.

搜索区域按 region 计算面积：`(MaxX - MinX) × (MaxZ - MinZ)`。面积**超过 58594×58594 个 region**（恰好等于不算）时会询问是否继续，确认后即开始搜索。范围超出世界边界（region ±58594）时同样会询问；只搜索世界内的部分，边界之外不会生成神殿。

---

### Tab 1: Single seed search / 单种子搜索

| Field / 字段  | 中文                                             | English                                                                                      |
|-------------|------------------------------------------------|----------------------------------------------------------------------------------------------|
| Seed        | **种子**                                         | **Seed**                                                                                     |
| Threads     | **线程数**                                        | **Thread Count**                                                                             |
| Version     | **版本** (1.18~26.3+，仅一个选项)                      | **Version** (1.18~26.3+, single option)                                                      |
| Pair Level  | **相邻神殿组** (2 / 3,4 / 4)                        | **Group size** (2 / 3,4 / 4)                                                                 |
| Min Area    | **最小可用面积（可选）** + 面积类型下拉（单人/双人/单门最小面积）          | **Min usable area (optional)** + area type (single / dual / gate)                            |
| Search mode | **搜索单假人 / 搜索双假人 / 搜索单门**（可多选：决定计算哪些面积，仅 3/4 连） | **Single dummy / Dual dummy / Single gate** (multi-select: which areas to compute, 3/4 only) |
| Region      | **MinX / MaxX / MinZ / MaxZ (×512)**           | same                                                                                         |
| Square side | **正方形区域边长**（默认 256，勾选）                         | **Square side length** (default 256, checked)                                                |
| Language    | **语言** (Chinese / English)                     | **Language** (Chinese / English)                                                             |
| Option      | **找到符合条件的多连时立即暂停**                             | **Pause immediately when a valid pair is found**                                             |
| Option      | **群系检查**                                       | **Biome check**                                                                              |

> Pausing applies to every accepted result: for 2-monument pairs low-efficiency pairs are skipped, for 3/4-monument groups each accepted row triggers the pause. The pause is applied by the native search itself, so the UI switches to **继续 / Resume**.
> 暂停对每条被接受的结果都生效：2 连会跳过低效对，3/4 连则是每条输出的组都会触发；暂停由原生搜索自身完成，界面会切换成 **继续**。

- Coordinate hints show the block coordinate/length (`region × 512`) next to each input.
- 坐标换算：每个 MinX/MaxX/MinZ/MaxZ 和正方形边长输入框右侧会实时显示 ×512 后的方块坐标/长度。
- Square mode fills Min/Max centered at `(0,0)` and disables manual Min/Max editing while checked; uncheck it to type Min/Max by hand.
- 正方形选区：勾选后以 `(0,0)` 为中心自动填入 Min/Max，并禁用 Min/Max 手动输入；取消勾选后可手动输入。
- Single-seed and batch square sides both default to **256** regions, centered at `(0,0)`.
- 单种子和批量页的正方形边长都默认 **256** 个 region，以 `(0,0)` 为中心。
- Only one version option is available: **1.18~26.3+**. Searches use the **26.3** generator.
- 只有一个版本选项：**1.18~26.3+**，搜索使用 **26.3** 生成器。

- Result format / 结果格式：the results panel is a **table** whose column header stays pinned while you scroll; **drag a header to reorder the columns** and use **列… / Columns…** to show/hide them. One row per hit, nine columns by default in this order — `单假人最优坐标 / 单假人最优面积 / 海洋群系类型 / 相邻神殿数 / 假人1坐标 / 假人2坐标 / 双假人最优面积 / 单门可利用面积上限 / 单门地狱门坐标`. Points are plain `x z` numbers (no `/tp`, no `x 50 z`), the level is a bare number (no brackets), and there are no `面积=`-style labels - the header names the columns. Cells that do not apply (single-point mode has no second dummy) show `-`. A search run without the biome check leaves the ocean-type cell **empty** and puts a green **检查 / Check** button in it — see *Biome check on demand* below. The batch tab prefixes a `种子 / Seed` column. The **列… / Columns…** picker sets what the table shows, and the text/CSV exports follow it (including the dragged order); its "Include header row in CSV" option applies to CSV only. Select rows and press **Ctrl+C** to copy them as tab-separated text (the column header is prepended); right-click for Copy all / Select all.  
  结果面板是一个**表格**：列头固定，滚动时始终可见；每命中一条占一行，固定 9 列并按下述顺序排列——`单假人最优坐标 / 单假人最优面积 / 海洋群系类型 / 相邻神殿数 / 假人1坐标 / 假人2坐标 / 双假人最优面积 / 单门可利用面积上限 / 单门地狱门坐标`。坐标只写 `x z`（不带 `/tp`、不带 `x 50 z`），连数是纯数字（不带括号），也没有 `面积=` 之类的前缀——列名由表头给出。不适用的格子（单点模式没有第二假人）显示 `-`；未开群系检查时海洋群系一格**留空**，格内是一个绿色的 **检查** 按钮——见下文「按需群系检查」。批量页在最前面多一列 `种子`。**列…** 按钮选择显示哪些列，TXT/CSV 导出与之一致（连拖动后的顺序也一致）；其中的“CSV 包含表头行”只影响 CSV。选中行按 **Ctrl+C** 复制（会自动带上列头），右键菜单提供“复制全部 / 全选”。
- **CSV export / CSV 导出**：**导出CSV** writes exactly the columns currently shown in the table (drag order included) plus an optional header row; use **列… / Columns…** to change the set, so partial exports are one click away.  
  **导出CSV** 写出当前表格里显示的列（含拖动后的顺序），可选是否带表头行；要增减列用 **列…** 按钮，因此部分列导出就是一勾的事。
- **`单门可利用面积上限` / `area_max`**：the largest spawning area the group can reach when the number of AFK dummies is unbounded **but the same max−min ≤ 256 footprint still applies** — i.e. the most box blocks any 257×257 block window contains (multiset counting, computed exactly with a 2D prefix-sum sliding window). It is a reference ceiling, not something one/two dummies can necessarily reach: `area_single ≤ area_dual ≤ area_max ≤ level×3364` (6728 / 10092 / 13456 for 2/3/4 groups; a group whose boxes already fit one footprint has `area_max = level×3364`). Pairs always fit one footprint, so their `area_max` is 6728.  
  **`单门可利用面积上限`（`area_max`）**：假人数不限、但**仍受 max−min ≤ 256 footprint 约束**时该组能取得的刷怪面积上限——即任意 257×257 方块窗口内 box 方块数的最大值（多重集计数，用二维前缀和滑窗精确求出）。它只是参考天花板，1/2 个假人不一定达到：`面积单门 ≤ 面积双门 ≤ area_max ≤ 连数×3364`（2/3/4 连分别为 6728 / 10092 / 13456；若该组所有 box 本来就装得进一个 footprint，则 `area_max = 连数×3364`）。2 连必然装得下，故其 `area_max` 恒为 6728。
- **`单门地狱门坐标` / gate portal**：the nether-side `x z` for that ceiling footprint — the **centre of the winning 257×257 window**, converted with Minecraft's overworld→nether rule `nether = overworld / 8` (floor). Build/link the portal at these coordinates so its overworld exit lands in the middle of the ceiling farm; the table columns are `(x, z)` only (no `y`, no `/tp`).  
  **`单门地狱门坐标`**：该上限 footprint 对应的**下界**侧 `x z`——取「胜出 257×257 窗口的中心」，按 Minecraft 的主世界→下界规则 `下界 = 主世界 / 8`（向下取整）换算。在这两个坐标建门/连门，主世界出口就落在该上限农场的中心；表格只给 `x z`（不含 `y`，不带 `/tp`）。
- **AFK point hint / 鸡血点提示**：the results panels show a hint that the marked AFK point is only the **geometric optimum**; when actually building the farm you also need to consider the 鸡血点 (jixue point).  
  结果面板底部有提示：标注的挂机点仅为**几何最优**，实际搭建还需考虑鸡血点。
- **Triple & quadruple search / 3/4 连搜索说明**：group members are at most 336 blocks apart and must pass deep-ocean biome sampling before the shared AFK area is computed; the usable area must strictly exceed the "Min Usable Area" threshold or the group is dropped (threshold applies to level 3/4 only, allowed range 6728~13455, invalid input pops a dialog and blocks the search). A group is redundant, and dropped, when removing one of its monuments costs no area on the filter basis: a quadruple is compared with its triples, a triple with its pairs. In the **3,4** mode every maximal linked cluster is reported once (the count column says 3 or 4), triples inside a quad are not listed separately, and a redundant quad is reported as the triple that reaches its area. The **4** mode lists quadruples only.  
  **3,4 模式**：相邻神殿组选 **3,4** 时一次搜索同时报告三连与四连——每个极大互链组只输出一行（count 列如实标 3 或 4）；嵌入四连的三子组不再单独出现，避免同一四连刷出 4 条重复三连。若去掉某一座神殿后筛选口径下的面积不变，该组视为冗余而被剔除：四连与它的三连比，三连与它的二连比；冗余的四连改以那个三连报出，冗余的三连留给二连搜索。选 **4** 则只报告四连。
  成员间中心距 ≤ 336、且通过深海群系采样后才计算共享挂机面积；可用面积须严格大于「最小可用面积」阈值，不达标的组合会被剔除（阈值仅对 3/4 连生效，允许范围 6728~13455，非法输入会弹窗阻止搜索）。
- **Placement table / 摆位表**：Pair and triple optima come from the placement table now; a pair search over 9M regions: 11.6 s → 0.18 s (4 threads).  
  **摆位表**：二连、三连的面积最优挂机点改为查表，900 万 region 的二连搜索：11.6 s → 0.18 s（4 线程）。
- **One-gate ceiling / 单门上限**：`单门可利用面积上限` is the most spawning blocks one 257×257 window can hold — the largest farm a single nether portal can serve; the cap is 4*3364=13456.  
  **单门上限**：`单门可利用面积上限` 是一个 257×257 窗口最多能包含的刷怪方块数，也即单个地狱门对应的刷怪面积最大值，最大 4*3364=13456。
- **Spawn-ring semantics / 刷怪环口径**：every usable-area figure in this tool (single, dual and the per-row areas) counts a spawning block only when it lies in the **24 < distance ≤ 128** ring of the AFK point(s) — blocks within 24 blocks of every nearby dummy do not spawn. This matches All-In-One-Finder's convention. The solvers maximise the ring count exactly (the dual two-field identity holds per block under this convention), so reported areas are achievable as-is; note that ring areas are naturally lower than the old no-ring figures (e.g. a lone box is 2891, not 3364 — the point must sit ~25 blocks away from the box for a clear inner disk).  
  **刷怪环口径**：本工具的所有可用面积（单假人、双假人及各行面积）只统计落在挂机点 **24 < 距离 ≤ 128** 环形带内的刷怪方块——距假人 24 格以内的方块不刷怪。与 All-In-One-Finder 口径一致。求解器按此口径精确最大化（双假人双场恒等式在该口径下逐块成立），报告面积即为可达面积；注意环口径的数值天然低于旧的无环数值（如单盒 2891 而非 3364——挂机点需放在盒外约 25 格处内圈才干净）。
- **Search modes / 搜索模式** (3/4 only, any combination): the switches decide **which areas are computed** — **搜索单假人** the single-point optimum, **搜索双假人** the two-point union (span ≤ 256), **搜索单门** the unlimited-dummy ceiling in one 257×257 footprint. The **area-type dropdown decides which of those areas the threshold applies to**; a group is reported only when *that* area passes (not "any of them"). The other computed areas are still filled into the row, e.g. with all three enabled and the dropdown on *single*, a group whose single area passes is reported with its dual points and ceiling alongside.
  **搜索模式**（仅 3/4 连，可任意多选）：三个开关决定**算哪些面积**——**搜索单假人** 算单点最优面积、**搜索双假人** 算双点并集（跨度 ≤256）、**搜索单门** 算一个 257×257 footprint 内不限人数的上限。**面积类型下拉决定阈值作用在哪种面积上**，只有该面积达标才输出（不是“任一达标”）。其余已算出的面积照样填进行里：例如三个都勾、下拉选“单人最小面积”，单点达标就会输出，同时带出双假人坐标与单门上限。
- **Dual-dummy mode / 双假人模式**：tick **同时搜索双假人挂机最优点与最大单门可利用刷怪面积** (3/4 only) to search the optimal **two** AFK points instead of one: a spawning block counts when within 128 blocks of *either* dummy, and `面积` becomes the union of both. **The counted area must satisfy max−min ≤ 256 per axis** (a single 128-disk spans exactly 256, i.e. 257 block columns, so only dual pairs sprawled wider than one disk are excluded). Only groups where the dual pair beats the single optimum are reported; every result also carries the optimal **single-dummy** area and point (`单假人最优面积` / `单假人最优坐标`; that point is one attaining cell of the optimum and may differ by a few blocks from the single-mode AFK point at the same area) plus the single-gate ceiling `单门可利用面积上限` (`area_max`) and its nether portal `单门地狱门坐标`. The same min-area threshold applies to the two-point union — raise it accordingly (e.g. 8500+ for triples; 10092 = 3 full boxes is a natural target, 13456 the quad ceiling). Solver: alternating exact maximization on `union(a,b) = cov(a) + |disk(b)\disk(a)|` — each half-step is exact, the joint optimum is a seeded heuristic (checked against brute-force restarts: 39/40 random groups matched exactly, worst gap 1 block). Cost ≈7–10× a single-point solve per candidate group (measured over 400 random groups), so the whole search slows down only in proportion to how many groups pass the prefilter.  
  勾选**同时搜索双假人挂机最优点与最大单门可利用刷怪面积**（仅 3/4 连）后，搜索最优的**两个**假人挂机位置：刷怪方块只要落在任一假人 128 格内即计入，`面积` 为两点并集，且**计入面积的每轴 max−min ≤ 256**（单盘投影恰好 256，即 257 列，因此只会排除比单盘更散的双点布局）。仅报告双门严格优于单门的组；每条结果同时给出**单门**最大可用面积与最优点（`单假人最优面积` / `单假人最优坐标`；该点是最优解的一个取到点，与单点模式给出的重心点可能相差数格而面积相同），以及**单门可利用面积上限**（`area_max`）与它的下界门坐标（`单门地狱门坐标`）。阈值作用于双点并集——请相应调高（三连建议 8500 起，10092 = 三盒全覆盖是自然目标，四连上限 13456）。求解采用恒等式 `union(a,b) = cov(a) + |disk(b)\disk(a)|` 的交替精确最大化：每个半步都是精确最优，整体为多起点启发式（与暴力随机重启对照：40 组中 39 组完全一致，最大差 1 格）。单个候选组的双点求解约为单点求解的 7–10 倍（400 组实测），整体搜索耗时的增加取决于通过预筛的组数。
- **Biome check on demand / 按需群系检查**：with the biome check switched off the search never looks at biomes, so the ocean-type cell stays empty and a small green **检查 / Check** appears in it; one click fills that row in (dual groups are sampled at the midpoint of the two dummies, single groups at their point). **一键群系检查 / Check all biomes** fills every still-empty row of that tab, and **列出全部群系 / List all biomes** replaces the cell with every biome found in the group's **58×58 spawn boxes** — the box around each monument, the only place guardians spawn; the recorded point is merely where the player stands (4-block step, 1:4 biome resolution, about 1 ms per row for a pair and 2 ms for a quadruple, so 20–40 s for 20 000 rows) — only the selected rows, or all rows when nothing is selected. It asks first: it replaces the ocean type of those rows, and only a new search brings it back. Both run in the background and keep the window responsive. Biome names follow the UI language and use Minecraft's official translations. Rows that were never checked keep their empty cell, and that is what the exports write.  
  **按需群系检查**：关掉群系检查后搜索完全不看群系，海洋群系一格留空，格内出现一个绿色小 **检查** 按钮，点击后算出此格（二连取两假人中点、单点取该点）。**一键群系检查** 补齐该页所有还空着的行；**列出全部群系** 把该格换成组内每座神殿的 **58×58 刷怪盒**里出现的全部群系（4 格步长、1:4 群系分辨率，二连约 1 ms 一行、四连约 2 ms，2 万行约 20–40 s），只处理选中的行，没有选中就处理全部。会先弹窗确认：‘这些行的海洋群系类型会被覆盖，只有重新搜索才能恢复’。两者都在后台跑，窗口不会卡住。群系名跟随界面语言、使用 Minecraft 官方译名。从未检查过的行保持空单元格，导出写出的也就是空。

---

### Tab 2: Batch seed search / 批量种子搜索

Import a text file (one seed per line), configure region and thread count, then click **开始搜索 / Start Search**. The tool searches each seed in order and prints seeds with at least one valid group.

导入文本文件（每行一个种子），设置区域与线程数后点击 **开始搜索 / Start Search**。程序按顺序搜索每个种子，并输出存在有效多连的种子及其结果。

The batch tab also provides **Pair Level** and **Min Usable Area** settings (same meaning as Tab 1; the threshold applies to level 3/4 only).

批量 Tab 同样提供**相邻神殿数**与**最小可用面积**设置（含义与 Tab 1 相同，阈值同样仅对 3/4 连生效）。

---

## Project layout / 项目结构

| Path                                                                          | Description / 说明                                                                                                                                                                          |
|-------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `src/main/java/project/`                                                      | Swing UI (`DoubleMonumentForFixedSeed`), JNI bridge (`MonumentFinderBridge`), runner (`MonumentSearchRunner`), on-demand biome check (`OceanCheck`) / 界面、JNI 桥接、搜索编排、按需群系检查（`OceanCheck`） |
| `src/test/java/project/`                                                      | JNI smoke test (`MonumentNativeSmokeTest`) / JNI 冒烟测试                                                                                                                                     |
| `tools/validate_afk.c`                                                        | Brute-force property validation for the AFK solvers / 求解器属性验证（暴力对拍）                                                                                                                       |
| `tools/gen_pattern_table.c`, `monument_pattern_table.h`, `monument_pattern.c` | Pair/triple placement table: generator, generated data, lookup / 二连、三连摆位表：生成器、生成的数据、查表                                                                                                    |
| `src/main/resources/messages_*.properties`                                    | UI i18n strings (zh_CN / en_US) / 界面国际化文案                                                                                                                                                 |
| `monument_search.cpp` / `monument_search_core.c`                              | C++ search, cubiomes calls and the spawn-box biome list (`monument_list_biomes`) / C++ 搜索、cubiomes 调用，以及刷怪盒群系列举（`monument_list_biomes`）                                                   |
| `jni/`                                                                        | JNI glue and CMake target `monumentFinderLibJ`                                                                                                                                            |
| `cubiomes/`                                                                   | git submodule ([xpple/cubiomes](https://github.com/xpple/cubiomes))                                                                                                                       |

---

## License / 许可

Released under the [MIT License](LICENSE) (upstream DoubleMonumentForFixedSeed by SunnySlopes is MIT; bundled [cubiomes](https://github.com/xpple/cubiomes) is MIT).

基于 [MIT 许可](LICENSE)发布（上游 SunnySlopes 的 DoubleMonumentForFixedSeed 为 MIT；内嵌的 [cubiomes](https://github.com/xpple/cubiomes) 亦为 MIT）。
