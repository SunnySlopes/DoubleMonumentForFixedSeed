// Property validation for the AFK solvers in monument_search_core.c.
//
// Independent of the solver: every reported number is re-derived by brute force (per-block disk
// tests, per-window sums), so a regression in the field/trapezoid machinery shows up as a
// mismatch here. Build & run (cubiomes built as build/cubiomes/libcubiomes_static.a):
//
//   C="gcc -O2 -I. -Icubiomes"; L="-Lbuild/cubiomes -lcubiomes_static -lm"
//   $C tools/validate_afk.c monument_search_core.c monument_pattern.c -o validate_afk $L
//   ./validate_afk            # exhaustive two-box sweep + 400 random groups + fixed shapes
//   ./validate_afk 400 full   # also compares EVERY table placement with the solver (~15 min)
//
// Exit code 0 = all properties hold, 1 = at least one failure (details are printed).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../monument_search_core.h"
#include "../monument_pattern_table.h"

#define BOX 58
#define DISK_R 128
#define SPAN_LIMIT 256
#define WIN (SPAN_LIMIT + 1)
#define BOX_LO (-((BOX + 1) / 2))
#define BOX_HI (BOX_LO + BOX - 1)

static long g_checks;
static long g_failures;

static void check(int ok, const char *name, const char *detail) {
    g_checks++;
    if (!ok) {
        g_failures++;
        printf("FAIL  %-46s %s\n", name, detail ? detail : "");
    }
}

// ---------------------------------------------------------------- brute force coverage

// Multiset coverage of the given AFK points: a box block counts once per box when it is within
// DISK_R of at least one point. Also reports the bounding box of the counted blocks.
static int brute_cover(const MonumentBlockPos *p, int n, const int *px, const int *pz, int npts,
                       int *outMinX, int *outMinZ, int *outMaxX, int *outMaxZ) {
    int total = 0;
    int mnx = 0, mnz = 0, mxx = 0, mxz = 0;
    int have = 0;
    for (int i = 0; i < n; i++) {
        const int x0 = p[i].x + BOX_LO, x1 = p[i].x + BOX_HI;
        const int z0 = p[i].z + BOX_LO, z1 = p[i].z + BOX_HI;
        for (int z = z0; z <= z1; z++) {
            for (int x = x0; x <= x1; x++) {
                // the engine's multi-point convention (see dual_cover_union_info): within
                // 128 of SOME point and more than 24 from EVERY point
                int inDisk = 0, nearAny = 0;
                for (int k = 0; k < npts; k++) {
                    const long dx = (long) x - px[k];
                    const long dz = (long) z - pz[k];
                    const long d2 = dx * dx + dz * dz;
                    if (d2 <= (long) DISK_R * DISK_R)
                        inDisk = 1;
                    if (d2 <= (long) 24 * 24)
                        nearAny = 1;
                }
                int covered = inDisk && !nearAny;
                if (!covered)
                    continue;
                total++;
                if (!have) {
                    mnx = mxx = x;
                    mnz = mxz = z;
                    have = 1;
                } else {
                    if (x < mnx) mnx = x;
                    if (x > mxx) mxx = x;
                    if (z < mnz) mnz = z;
                    if (z > mxz) mxz = z;
                }
            }
        }
    }
    if (outMinX) *outMinX = mnx;
    if (outMinZ) *outMinZ = mnz;
    if (outMaxX) *outMaxX = mxx;
    if (outMaxZ) *outMaxZ = mxz;
    return total;
}

// Naive ceiling: largest box-block count any 257x257 window can hold (per-window sum over boxes).
static int brute_ceiling(const MonumentBlockPos *p, int n, int *outX, int *outZ) {
    int minX = p[0].x + BOX_LO, maxX = p[0].x + BOX_HI;
    int minZ = p[0].z + BOX_LO, maxZ = p[0].z + BOX_HI;
    for (int i = 1; i < n; i++) {
        if (p[i].x + BOX_LO < minX) minX = p[i].x + BOX_LO;
        if (p[i].x + BOX_HI > maxX) maxX = p[i].x + BOX_HI;
        if (p[i].z + BOX_LO < minZ) minZ = p[i].z + BOX_LO;
        if (p[i].z + BOX_HI > maxZ) maxZ = p[i].z + BOX_HI;
    }
    const int w = maxX - minX + 1;
    const int h = maxZ - minZ + 1;
    const int ww = w < WIN ? w : WIN;
    const int hh = h < WIN ? h : WIN;
    int best = 0, bx = 0, bz = 0;
    for (int z0 = 0; z0 + hh <= h; z0++) {
        for (int x0 = 0; x0 + ww <= w; x0++) {
            int s = 0;
            for (int i = 0; i < n; i++) {
                const int bx0 = p[i].x + BOX_LO - minX, bx1 = p[i].x + BOX_HI - minX;
                const int bz0 = p[i].z + BOX_LO - minZ, bz1 = p[i].z + BOX_HI - minZ;
                const int ix0 = bx0 > x0 ? bx0 : x0;
                const int ix1 = bx1 < x0 + ww - 1 ? bx1 : x0 + ww - 1;
                const int iz0 = bz0 > z0 ? bz0 : z0;
                const int iz1 = bz1 < z0 + hh - 1 ? bz1 : z0 + hh - 1;
                if (ix0 <= ix1 && iz0 <= iz1)
                    s += (ix1 - ix0 + 1) * (iz1 - iz0 + 1);
            }
            if (s > best) {
                best = s;
                bx = x0;
                bz = z0;
            }
        }
    }
    if (outX) *outX = minX + bx + ww / 2;
    if (outZ) *outZ = minZ + bz + hh / 2;
    return best;
}

// ---------------------------------------------------------------- random groups

static unsigned long long g_rng = 0x9E3779B97F4A7C15ULL;
static int rnd(int lo, int hi) {
    g_rng = g_rng * 6364136223846793005ULL + 1442695040888963407ULL;
    return lo + (int) ((g_rng >> 33) % (unsigned long long) (hi - lo + 1));
}

static void make_group(MonumentBlockPos *p, int *n) {
    *n = rnd(1, 4);
    const int bx = rnd(-200000, 200000);
    const int bz = rnd(-200000, 200000);
    p[0].x = bx;
    p[0].z = bz;
    const int spread = rnd(0, 1) ? 120 : 420; // tight clusters and span-violating ones
    for (int i = 1; i < *n; i++) {
        // structure positions are 16-block aligned in game; keep that property
        p[i].x = bx + 16 * (rnd(-spread, spread) / 16);
        p[i].z = bz + 16 * (rnd(-spread, spread) / 16);
        if (rnd(0, 5) == 0) { // occasionally a coincident box
            p[i] = p[0];
        }
    }
}

static void validate_group(const MonumentBlockPos *p, int n) {
    char detail[256];
    const int total = n * BOX * BOX;

    // ---- single dummy
    int sx = 0, sz = 0;
    const int single = monument_afk_coverage(p, n, BOX, BOX, &sx, &sz);
    snprintf(detail, sizeof detail, "n=%d single=%d", n, single);
    check(single >= 0, "single >= 0", detail);
    check(single <= total, "single <= n*ax*az", detail);
    {
        int csx[1] = {sx}, csz[1] = {sz};
        const int bf = brute_cover(p, n, csx, csz, 1, NULL, NULL, NULL, NULL);
        snprintf(detail, sizeof detail, "n=%d reported=%d brute=%d", n, single, bf);
        check(bf == single, "single point re-evaluates exactly", detail);
    }
    check(single >= BOX * BOX, "single >= one box", detail);

    // ---- dual dummies (the API is defined for 2..4 monuments; a lone box is trivial)
    int x1 = 0, z1 = 0, x2 = 0, z2 = 0, sd = 0, sdx = 0, sdz = 0;
    int dual = single;
    if (n < 2) {
        snprintf(detail, sizeof detail, "n=%d area=%d", n, single);
        check(single == BOX * BOX, "lone box covers exactly one box", detail);
    } else {
        dual = monument_afk_coverage_dual(p, n, BOX, BOX, &x1, &z1, &x2, &z2, &sd, &sdx, &sdz);
    }
    snprintf(detail, sizeof detail, "n=%d dual=%d single=%d", n, dual, single);
    check(dual >= single, "dual >= single", detail);
    check(dual <= total, "dual <= n*ax*az", detail);
    check(n < 2 || sd == single, "dual reports the single optimum", detail);
    if (n >= 2) {
        int px[2] = {x1, x2}, pz[2] = {z1, z2};
        int mnx, mnz, mxx, mxz;
        const int bf = brute_cover(p, n, px, pz, 2, &mnx, &mnz, &mxx, &mxz);
        snprintf(detail, sizeof detail,
                 "n=%d reported=%d brute=%d bbox=(%d,%d)-(%d,%d) pts=(%d,%d)(%d,%d)(%d,%d)(%d,%d)",
                 n, dual, bf, mnx, mnz, mxx, mxz,
                 p[0].x, p[0].z, p[1].x, p[1].z, p[2].x, p[2].z,
                 n > 3 ? p[3].x : 0, n > 3 ? p[3].z : 0);
        check(bf == dual, "dual points re-evaluate exactly", detail);
        check(mxx - mnx <= SPAN_LIMIT && mxz - mnz <= SPAN_LIMIT,
              "dual counted area fits the 256 span", detail);
        // repeated calls must agree (the refine is deterministic)
        int r1 = 0, r2 = 0, r3 = 0, r4 = 0;
        const int dual2 = monument_afk_coverage_dual(p, n, BOX, BOX, &r1, &r2, &r3, &r4,
                                                     NULL, NULL, NULL);
        snprintf(detail, sizeof detail, "n=%d first=%d second=%d", n, dual, dual2);
        check(dual2 == dual, "dual solve is deterministic", detail);
        // the value must not depend on the order the monuments are passed in: every
        // bipartition start refines both roles of the pair
        MonumentBlockPos reordered[4];
        for (int i = 0; i < n; i++)
            reordered[i] = p[n - 1 - i];
        const int dualRev = monument_afk_coverage_dual(reordered, n, BOX, BOX, NULL, NULL, NULL,
                                                        NULL, NULL, NULL, NULL);
        for (int i = 0; i < n; i++)
            reordered[i] = p[(i + 1) % n];
        const int dualRot = monument_afk_coverage_dual(reordered, n, BOX, BOX, NULL, NULL, NULL,
                                                        NULL, NULL, NULL, NULL);
        snprintf(detail, sizeof detail, "n=%d dual=%d reversed=%d rotated=%d", n, dual, dualRev,
                 dualRot);
        check(dualRev == dual && dualRot == dual, "dual value independent of member order", detail);
    }
    if (n >= 2) {
        // reaches() must agree with the exact optimum around the boundary
        const int at = monument_afk_coverage_dual_reaches(p, n, BOX, BOX, dual);
        const int above = monument_afk_coverage_dual_reaches(p, n, BOX, BOX, dual + 1);
        snprintf(detail, sizeof detail, "n=%d dual=%d at=%d above=%d", n, dual, at, above);
        check(at == 1 && above == 0, "reaches() matches the exact optimum", detail);
    }
    {
        // hill climbing from random points must never beat the reported optimum
        int best = single;
        for (int start = 0; start < 6; start++) {
            int px = p[0].x + rnd(-180, 180);
            int pz = p[0].z + rnd(-180, 180);
            int cur = brute_cover(p, n, &px, &pz, 1, NULL, NULL, NULL, NULL);
            for (int step = 16; step >= 1; step /= 2) {
                int improved = 1;
                while (improved) {
                    improved = 0;
                    const int dirs[4][2] = {{step, 0}, {-step, 0}, {0, step}, {0, -step}};
                    for (int d = 0; d < 4; d++) {
                        int nx = px + dirs[d][0], nz = pz + dirs[d][1];
                        int v = brute_cover(p, n, &nx, &nz, 1, NULL, NULL, NULL, NULL);
                        if (v > cur) {
                            cur = v;
                            px = nx;
                            pz = nz;
                            improved = 1;
                        }
                    }
                }
            }
            if (cur > best)
                best = cur;
        }
        snprintf(detail, sizeof detail, "n=%d solver=%d hillclimb=%d", n, single, best);
        check(best <= single, "single hill climb never beats the solver", detail);
    }

    // ---- ceiling
    int cx = 0, cz = 0;
    const int ceiling = monument_group_max_area(p, n, BOX, BOX, &cx, &cz);
    int bcx = 0, bcz = 0;
    const int brute = brute_ceiling(p, n, &bcx, &bcz);
    snprintf(detail, sizeof detail, "n=%d ceiling=%d brute=%d", n, ceiling, brute);
    check(ceiling == brute, "ceiling equals the brute-force window max", detail);
    snprintf(detail, sizeof detail, "n=%d ceiling=%d dual=%d single=%d", n, ceiling, dual, single);
    check(ceiling >= dual, "ceiling >= dual", detail);
    check(ceiling >= single, "ceiling >= single", detail);
    check(ceiling <= total, "ceiling <= n*ax*az", detail);
    {
        // the cheap prefilter bound must dominate the true ceiling and never exceed the cap
        const int ub = monument_group_upper_bound(p, n, BOX, BOX);
        snprintf(detail, sizeof detail, "n=%d ceiling=%d bound=%d total=%d", n, ceiling, ub, total);
        check(ub >= ceiling, "gate upper bound >= brute ceiling", detail);
        check(ub <= total, "gate upper bound <= n*ax*az", detail);
    }
    {
        // the winning window centre may overhang the content by at most half a window
        // (flush-candidate windows need not be clamped to the block extent)
        int mnx = p[0].x + BOX_LO, mxx = p[0].x + BOX_HI;
        int mnz = p[0].z + BOX_LO, mxz = p[0].z + BOX_HI;
        for (int i = 1; i < n; i++) {
            if (p[i].x + BOX_LO < mnx) mnx = p[i].x + BOX_LO;
            if (p[i].x + BOX_HI > mxx) mxx = p[i].x + BOX_HI;
            if (p[i].z + BOX_LO < mnz) mnz = p[i].z + BOX_LO;
            if (p[i].z + BOX_HI > mxz) mxz = p[i].z + BOX_HI;
        }
        snprintf(detail, sizeof detail, "n=%d gate=(%d,%d) extent=(%d,%d)-(%d,%d)",
                 n, cx, cz, mnx, mnz, mxx, mxz);
        check(cx >= mnx - 128 && cx <= mxx + 128 && cz >= mnz - 128 && cz <= mxz + 128,
              "gate centre within extent +- half window", detail);
    }
}

// ---------------------------------------------------------------- exhaustive two-box sweep

// For n = 2 the prefilter bound equals the exact ceiling, so every 16-aligned pair distance can
// be checked exhaustively (this is the theorem behind monument_group_upper_bound; a regression
// here means the closed form drifted from the sliding-window truth). Also samples non-aligned
// distances: the formula takes raw |dx|/|dz|, not just the 16-aligned game positions.
static void exhaustive_two_box(void) {
    char detail[256];
    for (int dx = 0; dx <= 432; dx += 16) {
        for (int dz = 0; dz <= 432; dz += 16) {
            MonumentBlockPos pair[2] = {{100000, -200000}, {100000 + dx, -200000 + dz}};
            int gx = 0, gz = 0;
            const int ceiling = monument_group_max_area(pair, 2, BOX, BOX, &gx, &gz);
            int bx = 0, bz = 0;
            const int brute = brute_ceiling(pair, 2, &bx, &bz);
            const int ub = monument_group_upper_bound(pair, 2, BOX, BOX);
            snprintf(detail, sizeof detail, "d=(%d,%d) core=%d brute=%d bound=%d",
                     dx, dz, ceiling, brute, ub);
            check(ceiling == brute, "2-box: core ceiling matches brute", detail);
            check(ub >= ceiling, "2-box: bound >= ceiling", detail);
            check(ub == ceiling, "2-box: bound is exact", detail);
        }
    }
    for (int t = 0; t < 200; t++) {
        const int dx = rnd(0, 500), dz = rnd(0, 500);
        MonumentBlockPos pair[2] = {{-50000, 80000}, {-50000 + dx, 80000 + dz}};
        int gx = 0, gz = 0;
        const int ceiling = monument_group_max_area(pair, 2, BOX, BOX, &gx, &gz);
        int bx = 0, bz = 0;
        const int brute = brute_ceiling(pair, 2, &bx, &bz);
        const int ub = monument_group_upper_bound(pair, 2, BOX, BOX);
        snprintf(detail, sizeof detail, "d=(%d,%d) core=%d brute=%d bound=%d",
                 dx, dz, ceiling, brute, ub);
        check(ceiling == brute, "2-box raw: core ceiling matches brute", detail);
        check(ub >= ceiling, "2-box raw: bound >= ceiling", detail);
    }
}

// ---------------------------------------------------------------- fixed shapes

static void fixed_shapes(void) {
    char detail[256];

    // one box: the disk always covers it completely
    MonumentBlockPos one[1] = {{0, 0}};
    int x = 0, z = 0;
    const int a = monument_afk_coverage(one, 1, BOX, BOX, &x, &z);
    snprintf(detail, sizeof detail, "area=%d", a);
    check(a == BOX * BOX, "single box = 58*58", detail);

    // two coincident boxes behave like one
    MonumentBlockPos same[2] = {{0, 0}, {0, 0}};
    int x1, z1, x2, z2, sd, sx, sz;
    const int d = monument_afk_coverage_dual(same, 2, BOX, BOX, &x1, &z1, &x2, &z2, &sd, &sx, &sz);
    snprintf(detail, sizeof detail, "dual=%d single=%d", d, sd);
    // multiset semantics: two coincident boxes each contribute, like every other area here
    check(d == sd && d == 2 * BOX * BOX, "coincident boxes count per box", detail);

    // two boxes exactly 257 apart: no single 257 window holds both, so the ceiling is one box
    MonumentBlockPos far[2] = {{0, 0}, {320, 0}}; // 320 blocks apart, boxes 58 wide
    const int c = monument_group_max_area(far, 2, BOX, BOX, &x1, &z1);
    snprintf(detail, sizeof detail, "ceiling=%d", c);
    check(c == BOX * BOX, "far-apart boxes: ceiling = one box", detail);
}

// ---------------------------------------------------------------- context ceilings
// The search computes the one-gate ceiling over the group PLUS its 3x3 region neighbourhood
// (up to 9 boxes, several outside the linked group). Exercise the ceiling, the window box
// count and their bound relationship on such context lists.
static void validate_context(const MonumentBlockPos *p, int n) {
    char detail[256];
    const int total = n * BOX * BOX;

    int cx = 0, cz = 0;
    const int ceiling = monument_group_max_area(p, n, BOX, BOX, &cx, &cz);
    int bcx = 0, bcz = 0;
    const int brute = brute_ceiling(p, n, &bcx, &bcz);
    snprintf(detail, sizeof detail,
             "n=%d ceiling=%d brute=%d at(%d,%d) pts=(%d,%d)(%d,%d)(%d,%d)(%d,%d)(%d,%d)(%d,%d)(%d,%d)(%d,%d)(%d,%d)",
             n, ceiling, brute, bcx, bcz,
             p[0].x, p[0].z, p[1].x, p[1].z, p[2].x, p[2].z,
             n > 3 ? p[3].x : 0, n > 3 ? p[3].z : 0,
             n > 4 ? p[4].x : 0, n > 4 ? p[4].z : 0,
             n > 5 ? p[5].x : 0, n > 5 ? p[5].z : 0,
             n > 6 ? p[6].x : 0, n > 6 ? p[6].z : 0,
             n > 7 ? p[7].x : 0, n > 7 ? p[7].z : 0,
             n > 8 ? p[8].x : 0, n > 8 ? p[8].z : 0);
    check(ceiling == brute, "context ceiling equals brute window max", detail);
    check(ceiling <= total, "context ceiling <= n*ax*az", detail);

    const int cnt = monument_window_box_count(p, n, BOX, BOX);
    snprintf(detail, sizeof detail, "n=%d boxes=%d ceiling=%d", n, cnt, ceiling);
    check((long long) cnt * BOX * BOX >= ceiling, "window box count bounds the ceiling", detail);
    check(cnt >= 1 && cnt <= n, "window box count in range", detail);
    {
        // exactness: sweep every window position and recount touched boxes
        int mnx = p[0].x + BOX_LO, mxx = p[0].x + BOX_HI;
        int mnz = p[0].z + BOX_LO, mxz = p[0].z + BOX_HI;
        for (int i = 1; i < n; i++) {
            if (p[i].x + BOX_LO < mnx) mnx = p[i].x + BOX_LO;
            if (p[i].x + BOX_HI > mxx) mxx = p[i].x + BOX_HI;
            if (p[i].z + BOX_LO < mnz) mnz = p[i].z + BOX_LO;
            if (p[i].z + BOX_HI > mxz) mxz = p[i].z + BOX_HI;
        }
        int bc = 0;
        for (int t = mnx - WIN; t <= mxx + 1; t++)
            for (int u = mnz - WIN; u <= mxz + 1; u++) {
                int c = 0;
                for (int i = 0; i < n; i++) {
                    const int ox = (p[i].x + BOX_HI + 1 < t + WIN ? p[i].x + BOX_HI + 1 : t + WIN) -
                                   (p[i].x + BOX_LO > t ? p[i].x + BOX_LO : t);
                    if (ox <= 0) continue;
                    const int oz = (p[i].z + BOX_HI + 1 < u + WIN ? p[i].z + BOX_HI + 1 : u + WIN) -
                                   (p[i].z + BOX_LO > u ? p[i].z + BOX_LO : u);
                    if (oz > 0) c++;
                }
                if (c > bc) bc = c;
            }
        snprintf(detail, sizeof detail, "n=%d boxes=%d brute=%d", n, cnt, bc);
        check(cnt == bc, "window box count equals brute max", detail);
    }
}

// ---------------------------------------------------------------- placement table
// The search answers linked pairs and triples from a precomputed table (monument_pattern.c)
// instead of running the solver. Two checks:
//  - table_structure: the WHOLE table without the solver. Every placement, under all 8
//    symmetries, both member orders and far from the origin, must hit, return its stored
//    areas, and hand back points that brute force re-evaluates to exactly those areas.
//  - table_vs_solver: against the solver itself, on sampled presentations (every triple
//    with argv[2] == "full"). The single area must be identical (an exact search). The
//    dual solve is only a local search, so the table keeps the best of the 8 orientations
//    and must never fall below what the solver finds on any single presentation; a census
//    reports how often, and by how much, the solver alone falls short of the table.

static const int PAT_T[8][2][2] = {
    {{1, 0}, {0, 1}}, {{-1, 0}, {0, 1}}, {{1, 0}, {0, -1}}, {{-1, 0}, {0, -1}},
    {{0, 1}, {1, 0}}, {{0, -1}, {1, 0}}, {{0, 1}, {-1, 0}}, {{0, -1}, {-1, 0}},
};

/* Table placement `key` turned by PAT_T[t], members reversed when `swapped`, moved far from
   the origin. */
static void tablePlacement(MonumentBlockPos *p, int k, const int16_t *key, int t, int swapped) {
    for (int j = 0; j < k; j++) {
        const int16_t *m = key + 2 * (swapped ? k - 1 - j : j);
        p[j].x = PAT_T[t][0][0] * m[0] + PAT_T[t][0][1] * m[1] + 1234567;
        p[j].z = PAT_T[t][1][0] * m[0] + PAT_T[t][1][1] * m[1] - 7654321;
    }
}

static void table_structure(void) {
    char detail[256];
    for (int i = 0; i < PAT_PAIR_N; i++)
        for (int t = 0; t < 8; t++)
            for (int swapped = 0; swapped < 2; swapped++) {
                MonumentBlockPos p[2];
                tablePlacement(p, 2, pat_pair_keys[i], t, swapped);
                int x = 0, z = 0;
                const int a = monument_pattern_single(2, p, &x, &z);
                snprintf(detail, sizeof detail, "pair %d t=%d swapped=%d: hit %d, table %d",
                         i, t, swapped, a, (int) pat_pair_area[i]);
                check(a == pat_pair_area[i], "table: pair hits with its single area", detail);
                const int da = monument_pattern_dual_area(2, p);
                snprintf(detail, sizeof detail, "pair %d t=%d swapped=%d: hit %d, table %d",
                         i, t, swapped, da, (int) pat_pair_dual_area[i]);
                check(da == pat_pair_dual_area[i], "table: pair hits with its dual area", detail);
                if (a < 0)
                    continue;
                int px[1] = {x}, pz[1] = {z};
                const int bf = brute_cover(p, 2, px, pz, 1, NULL, NULL, NULL, NULL);
                snprintf(detail, sizeof detail, "pair %d t=%d swapped=%d: point covers %d, area %d",
                         i, t, swapped, bf, a);
                check(bf == a, "table: pair point re-evaluates to the area", detail);
            }
    for (int i = 0; i < PAT_TRIPLE_N; i++)
        for (int t = 0; t < 8; t++)
            for (int swapped = 0; swapped < 2; swapped++) {
                MonumentBlockPos p[3];
                tablePlacement(p, 3, pat_triple_keys[i], t, swapped);
                int x = 0, z = 0;
                const int a = monument_pattern_single(3, p, &x, &z);
                snprintf(detail, sizeof detail, "triple %d t=%d swapped=%d: hit %d, table %d",
                         i, t, swapped, a, (int) pat_triple_area[i]);
                check(a == pat_triple_area[i], "table: triple hits with its single area", detail);
                int x1 = 0, z1 = 0, x2 = 0, z2 = 0, sx = 0, sz = 0;
                const int d = monument_pattern_dual(3, p, &x1, &z1, &x2, &z2, &sx, &sz);
                snprintf(detail, sizeof detail, "triple %d t=%d swapped=%d: hit %d, table %d",
                         i, t, swapped, d, (int) pat_triple_dual_area[i]);
                check(d == pat_triple_dual_area[i], "table: triple hits with its dual area", detail);
                check(monument_pattern_dual_area(3, p) == pat_triple_dual_area[i],
                      "table: triple dual area lookup agrees", detail);
                if (a < 0 || d < 0)
                    continue;
                int px[3] = {x, sx, x1}, pz[3] = {z, sz, z1};
                const int bf1 = brute_cover(p, 3, px, pz, 1, NULL, NULL, NULL, NULL);
                const int bf1b = brute_cover(p, 3, px + 1, pz + 1, 1, NULL, NULL, NULL, NULL);
                snprintf(detail, sizeof detail, "triple %d t=%d swapped=%d: points cover %d/%d, area %d",
                         i, t, swapped, bf1, bf1b, a);
                check(bf1 == a && bf1b == a, "table: triple single points re-evaluate", detail);
                int px2[2] = {x1, x2}, pz2[2] = {z1, z2};
                int mnx = 0, mnz = 0, mxx = 0, mxz = 0;
                const int bf2 = brute_cover(p, 3, px2, pz2, 2, &mnx, &mnz, &mxx, &mxz);
                snprintf(detail, sizeof detail,
                         "triple %d t=%d swapped=%d: dual points cover %d, area %d, span %dx%d",
                         i, t, swapped, bf2, d, mxx - mnx, mxz - mnz);
                check(bf2 == d, "table: triple dual points re-evaluate to the area", detail);
                check(mxx - mnx <= SPAN_LIMIT && mxz - mnz <= SPAN_LIMIT,
                      "table: triple dual points fit the 256 span", detail);
            }
    /* what is not a linked pair/triple on the region grid must miss, never guess */
    {
        MonumentBlockPos apart[2] = {{0, 0}, {352, 0}};       /* linked cells only reach 336 */
        MonumentBlockPos offGrid[2] = {{0, 0}, {96, 8}};      /* not on a 16-block spot */
        MonumentBlockPos lone[1] = {{0, 0}};
        const int misses = monument_pattern_single(2, apart, NULL, NULL) +
                           monument_pattern_dual_area(2, offGrid) +
                           monument_pattern_single(1, lone, NULL, NULL) +
                           monument_pattern_dual(2, offGrid, NULL, NULL, NULL, NULL, NULL, NULL);
        snprintf(detail, sizeof detail, "sum of four miss results: %d", misses);
        check(misses == -4, "table: non-placements miss", detail);
    }
}

static void table_vs_solver(int triples) {
    char detail[512];
    long shortCount = 0, shortBy = 0, shortMax = 0, presentations = 0;
    /* every pair, in its canonical orientation */
    for (int i = 0; i < PAT_PAIR_N; i++) {
        MonumentBlockPos p[2];
        tablePlacement(p, 2, pat_pair_keys[i], 0, 0);
        const int ts = monument_pattern_single(2, p, NULL, NULL);
        const int ss = monument_afk_coverage(p, 2, BOX, BOX, NULL, NULL);
        snprintf(detail, sizeof detail, "pair %d: table %d, solver %d", i, ts, ss);
        check(ts == ss, "table: pair single area equals the solver's", detail);
        const int td = monument_pattern_dual_area(2, p);
        const int sdu = monument_afk_coverage_dual(p, 2, BOX, BOX, NULL, NULL, NULL, NULL,
                                                   NULL, NULL, NULL);
        snprintf(detail, sizeof detail, "pair %d: table %d, solver %d", i, td, sdu);
        check(td >= sdu, "table: pair dual area not below the solver's", detail);
        presentations++;
        if (td > sdu) {
            shortCount++;
            shortBy += td - sdu;
            if (td - sdu > shortMax)
                shortMax = td - sdu;
        }
    }
    /* triples: evenly spread over the table when fewer than all are checked, each in a
       random symmetry and member order */
    const int stride = triples >= PAT_TRIPLE_N ? 1 : PAT_TRIPLE_N / triples;
    for (int i = 0, done = 0; i < PAT_TRIPLE_N && done < triples; i += stride, done++) {
        MonumentBlockPos p[3];
        const int t = rnd(0, 7), swapped = rnd(0, 1);
        tablePlacement(p, 3, pat_triple_keys[i], t, swapped);
        const int ts = monument_pattern_single(3, p, NULL, NULL);
        const int ss = monument_afk_coverage(p, 3, BOX, BOX, NULL, NULL);
        snprintf(detail, sizeof detail, "triple %d t=%d swapped=%d: table %d, solver %d",
                 i, t, swapped, ts, ss);
        check(ts == ss, "table: triple single area equals the solver's", detail);
        const int td = monument_pattern_dual_area(3, p);
        const int sdu = monument_afk_coverage_dual(p, 3, BOX, BOX, NULL, NULL, NULL, NULL,
                                                   NULL, NULL, NULL);
        snprintf(detail, sizeof detail, "triple %d t=%d swapped=%d: table %d, solver %d",
                 i, t, swapped, td, sdu);
        check(td >= sdu, "table: triple dual area not below the solver's", detail);
        presentations++;
        if (td > sdu) {
            shortCount++;
            shortBy += td - sdu;
            if (td - sdu > shortMax)
                shortMax = td - sdu;
        }
    }
    printf("solver census: on %ld of %ld presentations the solver alone falls short of the "
           "table, by %ld blocks on average and %ld at most\n",
           shortCount, presentations, shortCount ? shortBy / shortCount : 0, shortMax);
}

int main(int argc, char **argv) {
    const int groups = argc > 1 ? atoi(argv[1]) : 400;
    const int full = argc > 2 && strcmp(argv[2], "full") == 0;

    monument_pattern_tables_init();
    fixed_shapes();
    exhaustive_two_box();
    for (int i = 0; i < groups; i++) {
        MonumentBlockPos p[4];
        int n = 0;
        make_group(p, &n);
        validate_group(p, n);
    }
    for (int i = 0; i < groups; i++) {
        // context lists: up to 9 boxes packed into a ~700-block cluster. Dense multi-monument
        // layouts exercise the same flush-candidate/centring paths as real 3x3-region context
        // lists, while keeping the exhaustive brute sweep cheap.
        MonumentBlockPos p[9];
        const int bx = rnd(-200000, 200000);
        const int bz = rnd(-200000, 200000);
        int n = rnd(1, 9);
        for (int j = 0; j < n; j++) {
            p[j].x = bx + 16 * (rnd(0, 44) / 1);
            p[j].z = bz + 16 * (rnd(0, 44) / 1);
            if (rnd(0, 5) == 0)
                p[j] = p[0]; // occasionally coincident
        }
        validate_context(p, n);
    }
    table_structure();
    table_vs_solver(full ? PAT_TRIPLE_N : 2 * groups);

    printf("\n%ld checks, %ld failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
