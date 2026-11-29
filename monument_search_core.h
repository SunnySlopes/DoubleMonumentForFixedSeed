#ifndef MONUMENT_SEARCH_CORE_H
#define MONUMENT_SEARCH_CORE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** cubiomes Pos redeclared to avoid pulling cubiomes headers into every consumer. */
typedef struct MonumentBlockPos {
    int x;
    int z;
} MonumentBlockPos;

/** Opaque cubiomes Generator wrapper (defined only in .c). */
typedef struct MonumentGenerator MonumentGenerator;

MonumentGenerator *monument_generator_alloc(void);
void monument_generator_free(MonumentGenerator *g);

void monument_init_generator(MonumentGenerator *g, int mc, uint64_t seed);

/** Deep-ocean viable monument at region; @return 1 and outputs block position. */
int monument_try_region(
    uint64_t seed,
    int mc,
    int regX,
    int regZ,
    int *outBlockX,
    int *outBlockZ);

/** Same as monument_try_region but with an already-initialized generator. */
int monument_try_region_g(
    MonumentGenerator *g,
    int mc,
    uint64_t seed,
    int regX,
    int regZ,
    int *outBlockX,
    int *outBlockZ);

/** Structure-region RNG only (no biome sampling) - cheap geometric prefilter. */
int monument_region_pos(
    uint64_t seed,
    int mc,
    int regX,
    int regZ,
    int *outBlockX,
    int *outBlockZ);

/** Monument near block (targetX,targetZ) within tolerance; @return 1 and outputs position. */
int monument_exists_at_block(
    uint64_t seed,
    int mc,
    int targetX,
    int targetZ,
    int *outBlockX,
    int *outBlockZ);

int monument_exists_at_block_g(
    MonumentGenerator *g,
    int mc,
    uint64_t seed,
    int targetX,
    int targetZ,
    int *outBlockX,
    int *outBlockZ);

/* Ocean temperature bits returned by monument_classify_ocean_types_g(). */
#define OCEAN_MASK_FROZEN 0x01
#define OCEAN_MASK_COLD 0x02
#define OCEAN_MASK_NORMAL 0x04
#define OCEAN_MASK_LUKEWARM 0x08
#define OCEAN_MASK_WARM 0x10

/** Distinct surface biome names inside the spawning boxes of n monuments (the size x size
 *  block box around each (xs[i], zs[i])), sampled every `step` blocks at 1:4 resolution; comma
 *  separated, ascending biome id. Returns the number of bytes written, or -1 on bad arguments. */
int monument_list_biomes(int mc, uint64_t seed, const int *xs, const int *zs, int n, int size,
                         int step, char *out, int cap);

/** Legacy primary ocean type at pair center: 0=others, 1=cold, 2=frozen */
int monument_classify_ocean_type(
    int mc,
    uint64_t seed,
    int centerX,
    int centerZ);

int monument_classify_ocean_type_g(
    MonumentGenerator *g,
    int mc,
    int centerX,
    int centerZ);

/** All ocean temperature types among the four check points (+-64 around the centre) as a
 *  bitmask of OCEAN_MASK_*; 0 when none of them is ocean. */
int monument_classify_ocean_types_g(
    MonumentGenerator *g,
    int mc,
    int centerX,
    int centerZ);

/** Best AFK coverage for n (1..4) monuments: 128-block spawning circle, 58x58 box anchored at [pos-29, pos+28] per monument (in-game verified; same coverage model as cubiomes getOptimalAfk, ties averaged like quadbase.c); outputs the optimal AFK point if requested. @return covered spawning blocks. */
int monument_afk_coverage(
    const MonumentBlockPos *p,
    int n,
    int ax,
    int az,
    int *outX,
    int *outZ);

/** Optimal TWO AFK points (dual dummies) for n (2..4) monuments: a spawning block counts when
 *  within 128 blocks of either point (multiset area semantics as above), subject to the
 *  farm-footprint constraint that the counted area fits max-min <= 256 per axis (a single
 *  128-disk spans exactly 256, so only dual pairs sprawled wider than one disk are excluded).
 *  Alternating exact maximization: each half-step picks the globally best span-valid partner
 *  via the union identity union(a,b) = cov(a) + |disk(b)\disk(a)| (field argmax over the
 *  provably span-safe rectangle plus exactly validated cells outside it), started from the
 *  single-point optimum and from every non-trivial bipartition (duplicate starts skipped).
 *  Also outputs the optimal SINGLE-dummy area and point (a single disk is always span-valid).
 *  Heuristic: each half-step is exact, the joint optimum is not proven globally.
 *  @return area of the returned pair; never below the single-dummy optimum (when no better pair
 *          exists the single optimum is returned with both points coincident). */
int monument_afk_coverage_dual(
    const MonumentBlockPos *p,
    int n,
    int ax,
    int az,
    int *outX1,
    int *outZ1,
    int *outX2,
    int *outZ2,
    int *outSingleArea,
    int *outSingleX,
    int *outSingleZ);

/** Same optimum as monument_afk_coverage_dual but stops as soon as an area >= target is reached
 *  (used by the group contribution filter, which only needs the comparison).
 *  @return 1 when the optimum is >= target (possibly an early-exit lower bound, never below the
 *          single-dummy optimum), 0 otherwise. */
int monument_afk_coverage_dual_reaches(
    const MonumentBlockPos *p,
    int n,
    int ax,
    int az,
    int target);

/** Area ceiling for the group when the number of AFK dummies is unbounded but the same farm
 *  footprint constraint applies (counted blocks must fit max-min <= 256 per axis, i.e. inside a
 *  257x257 block window). Returns the largest number of box blocks any such window contains with
 *  multiset semantics, so area_single <= area_dual <= monument_group_max_area <= n*ax*az.
 *  Also outputs the centre of the winning 257x257 window (the overworld point a single
 *  gate/portal for that footprint would link to). Reference value only, not
 *  reachable with one/two dummies. Returns 0 on invalid input or allocation failure. */
int monument_group_max_area(
    const MonumentBlockPos *p,
    int n,
    int ax,
    int az,
    int *outX,
    int *outZ);

/** Largest number of monument boxes any one 257x257 footprint window can touch; the sound
 *  cheap gate-ceiling bound is this count times ax*az. Accepts up to 16 boxes (the search
 *  passes the group plus its 3x3 region neighbourhood as context). */
int monument_window_box_count(const MonumentBlockPos *p, int n, int ax, int az);

/** Cheap upper bound for {@link monument_group_max_area}: min over anchor boxes of the sum of
 *  exact two-box ceilings G2 = ax*az + ox(|dx|)*oz(|dz|), where ox(d) = ax when d <= 256-ax and
 *  otherwise max(0, 257-d) (the largest x-overlap a 257-wide window containing the anchor box can
 *  have with the other box; x- and z-windows are chosen independently). Exact for n = 2, a valid
 *  upper bound for larger n (plus the trivial n*ax*az cap). O(n^2), no sliding window. */
int monument_group_upper_bound(
    const MonumentBlockPos *p,
    int n,
    int ax,
    int az);

/** Build the pairwise joint-coverage upper-bound table once (call before 3/4 searches). */
void monument_ensure_pair_upper_bounds(void);

/** Exact max joint coverage of two spawning boxes at (dx,dz) block distance; dx,dz must be multiples of 16, <= 336. Safe upper bound 2*58*58 until the table is built. */
int monument_pair_upper_bound(int dxBlocks, int dzBlocks);

// ---- precomputed placement tables (linked pairs and triples) ----
// A monument sits at chunk*16 inside its 512-block region with chunk in [0,26], and linked
// monuments (centre distance <= 336) necessarily occupy one 2x2 block of regions, so a
// linked pair / triple has only 169 / 11794 distinct relative placements once translation
// and the 8 square symmetries are factored out. monument_pattern_table.h (generated by
// tools/gen_pattern_table.c) holds the exact solver result for each placement; a lookup
// costs one canonicalization plus a binary search instead of a solver run and returns what
// the solver returns for that placement (symmetric placements have equal areas; points are
// mapped back in monument_pattern.c). Call monument_pattern_tables_init() once before the
// first lookup. Anything that is not a linked pair/triple misses: -1, caller falls back.
void monument_pattern_tables_init(void);

/** Optimal single-dummy area of the linked pair (k = 2) or triple (k = 3) at p; when
 *  outX/outZ are given they receive a point attaining exactly that area. -1 on miss. */
int monument_pattern_single(int k, const MonumentBlockPos *p, int *outX, int *outZ);

/** Optimal dual-dummy area of the linked triple at p (k = 3) with the two dummy points and
 *  the single-dummy optimum point; every reported point re-evaluates to its area. -1 on miss. */
int monument_pattern_dual(int k, const MonumentBlockPos *p, int *outX1, int *outZ1,
                          int *outX2, int *outZ2, int *outSingleX, int *outSingleZ);

/** Optimal dual-dummy area only, pair or triple (the reaches() check of the search). -1 on miss. */
int monument_pattern_dual_area(int k, const MonumentBlockPos *p);

#ifdef __cplusplus
}
#endif

#endif
