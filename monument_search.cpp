#include "monument_search_core.h"

#include "Thread.h"
#include "monument_search.h"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <thread>
#include <vector>

namespace {

struct MonumentPos {
    int x = 0;
    int z = 0;
};

struct PairCheckResult {
    bool canFormPair = false;
    bool isLowEfficiency = false;
};

// No global monument list: grouping is decided inside the chunk window only; global hash tables caused OOM/stalls on huge searches.
struct SearchContext {
    MonumentSearchConfig cfg;
    Progress *progress = nullptr;
    ThreadSafeResults<PairHit> *out = nullptr;

    int centerRegX = 0;
    int centerRegZ = 0;
};

int defaultHwThreads()
{
    unsigned hw = std::thread::hardware_concurrency();
    return hw > 0 ? (int) hw : 1;
}

bool checkProgress(Progress *progress)
{
    if (!progress)
        return true;
    while (progress->try_pause.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (progress->try_stop.load())
            return false;
    }
    return !progress->try_stop.load();
}

PairCheckResult checkCanFormPair(const MonumentPos &pos1, const MonumentPos &pos2)
{
    int dx = std::abs(pos2.x - pos1.x);
    int dz = std::abs(pos2.z - pos1.z);

    // A monument cannot be paired with itself.
    if (dx == 0 && dz == 0)
        return {false, false};

    if (dx % 16 != 0 || dz % 16 != 0)
        return {false, false};

    if (dx <= 112 && dz <= 112)
        return {true, false};

    int maxDiff = std::max(dx, dz);
    int minDiff = std::min(dx, dz);

    if (maxDiff < 128)
        return {false, false};

    if ((maxDiff == 192 && minDiff == 0) || (maxDiff == 176 && minDiff == 48) ||
        (maxDiff == 160 && minDiff == 80)) {
        return {true, true};
    }

    if (maxDiff == 128)
        return {minDiff <= 112, false};
    if (maxDiff == 144)
        return {minDiff <= 96, false};
    if (maxDiff == 160)
        return {minDiff <= 64, false};
    if (maxDiff == 176)
        return {minDiff <= 32, false};

    return {false, false};
}

// Box-sharing centre distance bound: 2*128 + 58*sqrt(2) ~338; largest valid 16-aligned pair ~334 (dx=272,dz=192), so 336 is safe and tight.
constexpr int GROUP_LINK_DIST_SQ = 336 * 336;
constexpr int MONUMENT_BOX = 58;

// ==================== geometry-first chunk scan ====================

// Chunk size in regions. RNG generates chunk+halo positions cheaply; expensive sampling runs only on pre-screened candidates. Dedup: group members are pairwise <= 336 < 512, so the group lies in the window of the chunk holding its lexicographically smallest in-range member; emit once there, border groups covered by halo.
constexpr int CHUNK = 64;

// The world border sits at +-29999984 blocks, i.e. inside region +-58594: nothing generates
// beyond it.
constexpr int WORLD_REGION_EDGE = 58594;

inline bool lexLessPos(int ax, int az, int bx, int bz)
{
    return ax != bx ? ax < bx : az < bz;
}

// Group adjacency: centre distance <= 336 (RNG positions are always 16-aligned)
inline bool groupLinked(const MonumentBlockPos &a, const MonumentBlockPos &b)
{
    long long adx = a.x > b.x ? (long long) a.x - b.x : (long long) b.x - a.x;
    long long adz = a.z > b.z ? (long long) a.z - b.z : (long long) b.z - a.z;
    return adx * adx + adz * adz <= GROUP_LINK_DIST_SQ;
}

// Coverage of a pair/triple subset of a group: the placement table when it hits, the exact
// solver otherwise (the table misses for placements outside the region structure).
static int subCoverage(const MonumentBlockPos *sub, int m)
{
    const int v = monument_pattern_single(m, sub, nullptr, nullptr);
    return v >= 0 ? v : monument_afk_coverage(sub, m, MONUMENT_BOX, MONUMENT_BOX, nullptr, nullptr);
}

// 1 when some pair/triple subset placement reaches `area` with two dummies.
static int subDualReaches(const MonumentBlockPos *sub, int m, int area)
{
    const int da = monument_pattern_dual_area(m, sub);
    return da >= 0 ? da >= area
                   : monument_afk_coverage_dual_reaches(sub, m, MONUMENT_BOX, MONUMENT_BOX, area);
}

bool emitGroup(SearchContext &ctx, const MonumentBlockPos *pts, int nn,
               const MonumentBlockPos *ctxAll, int nCtxAll)
{
    // nn = the linked group (<= 4); ctxAll = every monument in the anchor cell's 3x3 region
    // neighbourhood (the group is a subset). The gate ceiling and its prefilter run over the
    // CONTEXT: the winning 257x257 footprint may also touch neighbouring monuments outside
    // the linked group (the pseudo-quintuple signal).
    // Skip expensive work once the result queue is full (geometry-only searches produce astronomically many candidates)
    if (ctx.out->full())
        return false;

    // A monument cannot be paired with itself. Groups are built from distinct region cells,
    // but a degenerate duplicate would still emit a bogus dx=0, dz=0 hit; reject it here as
    // the counterpart of the self-pair guard in checkCanFormPair().
    for (int i = 0; i < nn; i++) {
        for (int j = i + 1; j < nn; j++) {
            if (pts[i].x == pts[j].x && pts[i].z == pts[j].z)
                return false;
        }
    }

    const int modes = ctx.cfg.searchModes;   // which areas to compute
    const int filterMode = ctx.cfg.filterMode; // which area the threshold applies to
    const long long areaMin = ctx.cfg.minGroupArea; // 0 = area filter disabled

    // the filter basis is always computed, even if its switch is off
    const bool wantDual = (modes & 2) != 0 || filterMode == 1;

    // Early reject: group coverage <= sum_i min_{j!=i} U2(dist_ij). Only the filter basis may
    // reject; the gate ceiling has no cheap bound, so it disables the prefilter.
    long long bound = 0;
    for (int i = 0; i < nn; i++) {
        int m = INT_MAX;
        for (int j = 0; j < nn; j++) {
            if (j == i)
                continue;
            int dx = std::abs(pts[i].x - pts[j].x);
            int dz = std::abs(pts[i].z - pts[j].z);
            int ub = monument_pair_upper_bound(dx, dz);
            if (ub < m)
                m = ub;
        }
        bound += m;
    }
    if (areaMin > 0) {
        if (filterMode == 0 && bound <= areaMin)
            return false;
        if (filterMode == 1 && 2 * bound <= areaMin)
            return false;
        // gate ceiling bound: no 257x257 footprint can touch more boxes than this, so the
        // context ceiling cannot exceed count * ax * az
        if (filterMode == 2 &&
            (long long) monument_window_box_count(ctxAll, nCtxAll, MONUMENT_BOX, MONUMENT_BOX) *
                    ((long long) MONUMENT_BOX * MONUMENT_BOX) <=
                areaMin)
            return false;
    }

    int minX = pts[0].x, maxX = pts[0].x, minZ = pts[0].z, maxZ = pts[0].z;
    for (int i = 1; i < nn; i++) {
        minX = std::min(minX, pts[i].x);
        maxX = std::max(maxX, pts[i].x);
        minZ = std::min(minZ, pts[i].z);
        maxZ = std::max(maxZ, pts[i].z);
    }

    // Single-dummy optimum: always computed (columns + dual baseline).
    int afkX = 0, afkZ = 0;
    int singleArea = nn <= 3 ? monument_pattern_single(nn, pts, &afkX, &afkZ) : -1;
    if (singleArea < 0)
        singleArea = monument_afk_coverage(pts, nn, MONUMENT_BOX, MONUMENT_BOX, &afkX, &afkZ);

    // Single-mode pseudo filter (cheap subset solves) runs before the expensive dual/gate
    // computations so that groups failing the single threshold are rejected immediately.
    bool singleKeep = true;
    // A quadruple dropped because one of its triples reaches the same area is reported as
    // that triple instead: the search suppresses the triples of a quad (a reported quad
    // would else be listed four times), so dropping both would hide the place entirely.
    MonumentBlockPos reachingTriple[3];
    bool quadRedundant = false;
    if (filterMode == 0 && nn >= 3) {
        for (int skip = 0; skip < nn && singleKeep; skip++) {
            MonumentBlockPos sub[4];
            int m = 0;
            long long subBound = 0;
            for (int i = 0; i < nn; i++) {
                if (i == skip)
                    continue;
                sub[m++] = pts[i];
            }
            for (int i = 0; i < m; i++) {
                int bm = INT_MAX;
                for (int j = 0; j < m; j++) {
                    if (j == i)
                        continue;
                    int dx = std::abs(sub[i].x - sub[j].x);
                    int dz = std::abs(sub[i].z - sub[j].z);
                    int ub = monument_pair_upper_bound(dx, dz);
                    if (ub < bm)
                        bm = ub;
                }
                subBound += bm;
            }
            if (subBound < singleArea)
                continue;
            if (subCoverage(sub, m) >= singleArea) {
                singleKeep = false;
                if (nn == 4) {
                    for (int i = 0; i < 3; i++)
                        reachingTriple[i] = sub[i];
                    quadRedundant = true;
                }
            }
        }
    }

    // Early threshold rejection on single area (filterMode 0 only): groups failing the
    // single-area threshold are rejected before the expensive dual/gate computations.
    if (areaMin > 0 && filterMode == 0 && singleArea <= areaMin)
        return false;

    // Gate ceiling upper bound prefilter for filterMode 1: dualArea <= ceiling, so groups
    // where even the unconstrained ceiling can't reach the threshold skip the dual solve.
    if (areaMin > 0 && filterMode == 1 &&
        monument_group_upper_bound(pts, nn, MONUMENT_BOX, MONUMENT_BOX) <= areaMin)
        return false;

    // Gate ceiling: needed BEFORE the threshold for filterMode 2 (gate is the basis), or
    // AFTER acceptance for filterMode 0/1 (only for row columns). Compute now if needed
    // for threshold; defer to post-acceptance otherwise.
    int areaMax = 0, areaMaxX = 0, areaMaxZ = 0;
    if (filterMode == 2) {
        areaMax = monument_group_max_area(ctxAll, nCtxAll, MONUMENT_BOX, MONUMENT_BOX,
                                          &areaMaxX, &areaMaxZ);
        if (areaMin > 0 && areaMax <= areaMin)
            return false;
    }

    // Dual-dummy area (expensive) when requested; a pseudo-group falls back to the single row.
    bool dualBetter = false;
    int dualArea = 0;
    int dualX1 = 0, dualZ1 = 0, dualX2 = 0, dualZ2 = 0;
    int dualSingleArea = 0, dualSingleX = 0, dualSingleZ = 0;
    if (wantDual) {
        if (nn == 3) {
            const int da = monument_pattern_dual(3, pts, &dualX1, &dualZ1, &dualX2, &dualZ2,
                                                 &dualSingleX, &dualSingleZ);
            if (da >= 0) {
                dualArea = da;
                dualSingleArea = singleArea; // build-time invariant: sd == single
            } else {
                dualArea = monument_afk_coverage_dual(pts, nn, MONUMENT_BOX, MONUMENT_BOX,
                                                      &dualX1, &dualZ1, &dualX2, &dualZ2,
                                                      &dualSingleArea, &dualSingleX, &dualSingleZ);
            }
        } else {
            dualArea = monument_afk_coverage_dual(pts, nn, MONUMENT_BOX, MONUMENT_BOX,
                                                  &dualX1, &dualZ1, &dualX2, &dualZ2,
                                                  &dualSingleArea, &dualSingleX, &dualSingleZ);
        }
        dualBetter = dualArea > singleArea;
        if (dualBetter && nn >= 3) {
            for (int skip = 0; skip < nn && dualBetter; skip++) {
                MonumentBlockPos sub[4];
                int m = 0;
                long long subBound = 0;
                for (int i = 0; i < nn; i++) {
                    if (i == skip)
                        continue;
                    sub[m++] = pts[i];
                }
                for (int i = 0; i < m; i++) {
                    int bm = INT_MAX;
                    for (int j = 0; j < m; j++) {
                        if (j == i)
                            continue;
                        int dx = std::abs(sub[i].x - sub[j].x);
                        int dz = std::abs(sub[i].z - sub[j].z);
                        int ub = monument_pair_upper_bound(dx, dz);
                        if (ub < bm)
                            bm = ub;
                    }
                    subBound += bm;
                }
                if (2 * subBound < dualArea)
                    continue;
                if (subDualReaches(sub, m, dualArea)) {
                    dualBetter = false; // removed member adds nothing: pseudo-group
                    if (nn == 4 && filterMode == 1) { // the dual area decides acceptance
                        for (int i = 0; i < 3; i++)
                            reachingTriple[i] = sub[i];
                        quadRedundant = true;
                    }
                }
            }
        }
    }

    // Gate ceiling for surviving groups (deferred from above for filterMode 0/1)
    if (filterMode != 2 && areaMax == 0) {
        areaMax = monument_group_max_area(ctxAll, nCtxAll, MONUMENT_BOX, MONUMENT_BOX,
                                          &areaMaxX, &areaMaxZ);
    }

    // Acceptance: only the selected area type is compared against the threshold.
    bool pass;
    if (areaMin <= 0)
        pass = filterMode != 0 || singleKeep; // filter off still drops single-mode pseudo-groups
    else if (filterMode == 0)
        pass = singleKeep; // threshold already checked above
    else if (filterMode == 1)
        pass = dualBetter && dualArea > areaMin;
    else
        pass = areaMax > areaMin;
    if (!pass) {
        // (not in the quads-only search: the user asked for quadruples there)
        if (quadRedundant && ctx.cfg.pairLevel == 3)
            return emitGroup(ctx, reachingTriple, 3, ctxAll, nCtxAll);
        return false;
    }

    PairHit hit;
    if (dualBetter) {
        hit.x = dualX1;
        hit.z = dualZ1;
        hit.x2 = dualX2;
        hit.z2 = dualZ2;
        hit.singleX = dualSingleX;
        hit.singleZ = dualSingleZ;
        hit.area = dualArea;
        hit.singleArea = dualSingleArea;
        hit.dual = true;
    } else {
        hit.x = afkX;
        hit.z = afkZ;
        hit.x2 = afkX;
        hit.z2 = afkZ;
        hit.singleX = afkX;
        hit.singleZ = afkZ;
        hit.area = singleArea;
        hit.singleArea = singleArea;
        hit.dual = false;
    }
    hit.dx = maxX - minX;
    hit.dz = maxZ - minZ;
    hit.count = nn;
    for (int i = 0; i < nn; i++) {
        hit.mx[i] = pts[i].x;
        hit.mz[i] = pts[i].z;
    }
    hit.areaMax = areaMax;
    hit.areaMaxX = areaMaxX;
    hit.areaMaxZ = areaMaxZ;
    ctx.out->addResult(hit);

    if (ctx.cfg.pauseOnPairFound && ctx.progress)
        ctx.progress->try_pause = true;
    return true;
}

void processChunk(
    SearchContext &ctx,
    MonumentGenerator *g,
    int bx,
    int bz,
    int bw,
    int bh,
    long long *cellsOut)
{
    const int W = CHUNK + 2;
    struct RegionPos {
        bool ok = false;
        int x = 0;
        int z = 0;
    };
    std::vector<RegionPos> win((size_t) W * W);
    // Viability memo: 0=unsampled 1=viable 2=not (always viable without biome check)
    std::vector<uint8_t> viable((size_t) W * W, 0);

    auto viableAt = [&](int lx, int lz) -> bool {
        uint8_t &v = viable[(size_t) lx * W + lz];
        if (v == 0) {
            const RegionPos &p = win[(size_t) lx * W + lz];
            if (!p.ok) {
                v = 2;
            } else if (!ctx.cfg.biomeCheck) {
                v = 1;
            } else {
                int mx = 0;
                int mz = 0;
                v = monument_try_region_g(g, ctx.cfg.mc, ctx.cfg.seed, bx - 1 + lx,
                                          bz - 1 + lz, &mx, &mz)
                        ? 1
                        : 2;
            }
        }
        return v == 1;
    };

    auto inRange = [&](int lx, int lz) -> bool {
        int regX = bx - 1 + lx;
        int regZ = bz - 1 + lz;
        return regX >= ctx.cfg.minX && regX < ctx.cfg.maxX && regZ >= ctx.cfg.minZ &&
               regZ < ctx.cfg.maxZ;
    };

    // Structure positions for chunk + halo (RNG only); halo may cross the search border so border-straddling groups are seen whole
    for (int lx = 0; lx < W; lx++) {
        for (int lz = 0; lz < W; lz++) {
            RegionPos &dst = win[(size_t) lx * W + lz];
            int px = 0;
            int pz = 0;
            if (monument_region_pos(ctx.cfg.seed, ctx.cfg.mc, bx - 1 + lx, bz - 1 + lz,
                                    &px, &pz)) {
                dst.ok = true;
                dst.x = px;
                dst.z = pz;
            }
        }
    }

    const int level = ctx.cfg.pairLevel;

    for (int lx = 1; lx <= bw; lx++) {
        for (int lz = 1; lz <= bh; lz++) {
            (*cellsOut)++;
            const RegionPos &p = win[(size_t) lx * W + lz];
            if (!p.ok)
                continue;

            if (level == 2) {
                // pair: pair only with out-of-range or lexicographically greater in-range neighbours, so each pair is emitted exactly once
                for (int dx = -1; dx <= 1; dx++) {
                    for (int dz = -1; dz <= 1; dz++) {
                        if (dx == 0 && dz == 0)
                            continue;
                        int nx = lx + dx;
                        int nz = lz + dz;
                        const RegionPos &q = win[(size_t) nx * W + nz];
                        if (!q.ok)
                            continue;
                        if (inRange(nx, nz) && !lexLessPos(p.x, p.z, q.x, q.z))
                            continue;
                        PairCheckResult check =
                            checkCanFormPair(MonumentPos{p.x, p.z}, MonumentPos{q.x, q.z});
                        if (!check.canFormPair)
                            continue;
                        if (!viableAt(lx, lz) || !viableAt(nx, nz))
                            continue;
                        if (ctx.out->full())
                            return;

                        MonumentBlockPos pair[2] = {{p.x, p.z}, {q.x, q.z}};
                        MonumentBlockPos ctxAll[9];
                        int nCtx = 0;
                        for (int cdx = -1; cdx <= 1; cdx++) {
                            for (int cdz = -1; cdz <= 1; cdz++) {
                                const RegionPos &r = win[(size_t) (lx + cdx) * W + (lz + cdz)];
                                if (r.ok)
                                    ctxAll[nCtx++] = MonumentBlockPos{r.x, r.z};
                            }
                        }
                        PairHit hit;
                        hit.x = (p.x + q.x) / 2;
                        hit.z = (p.z + q.z) / 2;
                        hit.x2 = hit.x;
                        hit.z2 = hit.z;
                        hit.singleX = hit.x;
                        hit.singleZ = hit.z;
                        hit.dx = std::abs(q.x - p.x);
                        hit.dz = std::abs(q.z - p.z);
                        hit.count = 2;
                        hit.mx[0] = p.x;
                        hit.mz[0] = p.z;
                        hit.mx[1] = q.x;
                        hit.mz[1] = q.z;
                        {
                            const int pa = monument_pattern_single(2, pair, nullptr, nullptr);
                            hit.area = pa >= 0 ? pa
                                           : monument_afk_coverage(pair, 2, MONUMENT_BOX,
                                                                   MONUMENT_BOX, nullptr, nullptr);
                        }
                        hit.singleArea = hit.area;
                        // one-gate ceiling over the pair AND its neighbourhood context
                        hit.areaMax = monument_group_max_area(ctxAll, nCtx, MONUMENT_BOX,
                                                              MONUMENT_BOX,
                                                              &hit.areaMaxX, &hit.areaMaxZ);
                        hit.dual = false;
                        ctx.out->addResult(hit);

                        if (ctx.cfg.pauseOnPairFound && !check.isLowEfficiency &&
                            ctx.progress) {
                            ctx.progress->try_pause = true;
                        }
                    }
                }
                continue;
            }

            // context: every monument in the 3x3 region neighbourhood (the gate footprint
            // may reach neighbours outside the linked group)
            MonumentBlockPos ctxAll[9];
            int nCtx = 0;
            for (int cdx = -1; cdx <= 1; cdx++) {
                for (int cdz = -1; cdz <= 1; cdz++) {
                    const RegionPos &q = win[(size_t) (lx + cdx) * W + (lz + cdz)];
                    if (q.ok)
                        ctxAll[nCtx++] = MonumentBlockPos{q.x, q.z};
                }
            }

            // 3/4: c must be the lexicographically smallest in-range member
            struct Member {
                MonumentBlockPos pos;
                int lx;
                int lz;
            };
            Member nbrs[8];
            int nn = 0;
            // Every linked neighbour, including lexicographically smaller in-range ones.
            // Triple emission only uses the canonical subset above, but exact-level
            // filtering must see a fourth member on either side of the current cell.
            Member allNbrs[8];
            int allNn = 0;
            for (int dx = -1; dx <= 1; dx++) {
                for (int dz = -1; dz <= 1; dz++) {
                    if (dx == 0 && dz == 0)
                        continue;
                    int nx = lx + dx;
                    int nz = lz + dz;
                    const RegionPos &q = win[(size_t) nx * W + nz];
                    if (!q.ok)
                        continue;
                    if (!groupLinked(MonumentBlockPos{p.x, p.z}, MonumentBlockPos{q.x, q.z}))
                        continue;
                    allNbrs[allNn].pos = MonumentBlockPos{q.x, q.z};
                    allNbrs[allNn].lx = nx;
                    allNbrs[allNn].lz = nz;
                    allNn++;
                    if (inRange(nx, nz) && !lexLessPos(p.x, p.z, q.x, q.z))
                        continue;
                    nbrs[nn].pos = MonumentBlockPos{q.x, q.z};
                    nbrs[nn].lx = nx;
                    nbrs[nn].lz = nz;
                    nn++;
                }
            }
            if (nn < level - 1)
                continue;

            MonumentBlockPos pts[4];
            pts[0] = MonumentBlockPos{p.x, p.z};

            auto emitQuad = [&](int i, int j, int k) {
                if (!groupLinked(nbrs[i].pos, nbrs[j].pos) ||
                    !groupLinked(nbrs[i].pos, nbrs[k].pos) ||
                    !groupLinked(nbrs[j].pos, nbrs[k].pos))
                    return;
                if (!viableAt(lx, lz) || !viableAt(nbrs[i].lx, nbrs[i].lz) ||
                    !viableAt(nbrs[j].lx, nbrs[j].lz) ||
                    !viableAt(nbrs[k].lx, nbrs[k].lz))
                    return;
                pts[1] = nbrs[i].pos;
                pts[2] = nbrs[j].pos;
                pts[3] = nbrs[k].pos;
                emitGroup(ctx, pts, 4, ctxAll, nCtx);
            };

            if (level == 3) {
                // 三联搜索按“至少三联”处理：先输出真正的四联组，再输出不属于任何
                // 四联组的三联组，避免同一组既出四联又出四个三联子集。
                for (int i = 0; i < nn; i++) {
                    for (int j = i + 1; j < nn; j++) {
                        for (int k = j + 1; k < nn; k++) {
                            emitQuad(i, j, k);
                        }
                    }
                }
                for (int i = 0; i < nn; i++) {
                    for (int j = i + 1; j < nn; j++) {
                        if (!groupLinked(nbrs[i].pos, nbrs[j].pos))
                            continue;
                        // Skip a triple that is only a subset of a real quadruple group;
                        // the quadruple itself is emitted by the loop above.
                        bool partOfQuad = false;
                        for (int k = 0; k < allNn; k++) {
                            const Member &cand = allNbrs[k];
                            if (cand.lx == nbrs[i].lx && cand.lz == nbrs[i].lz)
                                continue;
                            if (cand.lx == nbrs[j].lx && cand.lz == nbrs[j].lz)
                                continue;
                            if (groupLinked(nbrs[i].pos, cand.pos) &&
                                groupLinked(nbrs[j].pos, cand.pos) &&
                                viableAt(cand.lx, cand.lz)) {
                                partOfQuad = true;
                                break;
                            }
                        }
                        if (partOfQuad)
                            continue;
                        if (!viableAt(lx, lz) || !viableAt(nbrs[i].lx, nbrs[i].lz) ||
                            !viableAt(nbrs[j].lx, nbrs[j].lz))
                            continue;
                        pts[1] = nbrs[i].pos;
                        pts[2] = nbrs[j].pos;
                        emitGroup(ctx, pts, 3, ctxAll, nCtx);
                    }
                }
            } else if (level == 4) {
                for (int i = 0; i < nn; i++) {
                    for (int j = i + 1; j < nn; j++) {
                        for (int k = j + 1; k < nn; k++) {
                            emitQuad(i, j, k);
                        }
                    }
                }
            } else { // level == 4
                for (int i = 0; i < nn; i++) {
                    for (int j = i + 1; j < nn; j++) {
                        for (int k = j + 1; k < nn; k++) {
                            emitQuad(i, j, k);
                        }
                    }
                }
            }
        }
    }
}

} // namespace

void runMonumentSearch(
    const MonumentSearchConfig &requested,
    Progress *progress,
    ThreadSafeResults<PairHit> &out,
    int numThreads) {
    // Nothing generates beyond the world border (region +-58594), so a range reaching past it
    // is cut to the world. The UI lets the user confirm such a range, and uncut it could
    // overflow the centre below or the chunk table further down.
    MonumentSearchConfig cfg = requested;
    cfg.minX = std::max(cfg.minX, -WORLD_REGION_EDGE);
    cfg.maxX = std::min(cfg.maxX, WORLD_REGION_EDGE);
    cfg.minZ = std::max(cfg.minZ, -WORLD_REGION_EDGE);
    cfg.maxZ = std::min(cfg.maxZ, WORLD_REGION_EDGE);
    if (cfg.minX > cfg.maxX)
        cfg.minX = cfg.maxX; // entirely outside the world: an empty range
    if (cfg.minZ > cfg.maxZ)
        cfg.minZ = cfg.maxZ;

    SearchContext ctx;
    ctx.cfg = cfg;
    ctx.progress = progress;
    ctx.out = &out;

    ctx.centerRegX = (cfg.minX + cfg.maxX) / 2;
    ctx.centerRegZ = (cfg.minZ + cfg.maxZ) / 2;

    // Pairwise joint-coverage upper bound table (built once per process, ~100ms)
    if (cfg.pairLevel >= 3)
        monument_ensure_pair_upper_bounds();
    monument_pattern_tables_init();

    // Regions are never materialized: process 64x64 chunks sorted by distance to the search centre
    // long long: full-world width*height (~1.4e10 regions) overflows 32-bit long on Windows (LLP64)
    const long long width = std::max(0, cfg.maxX - cfg.minX);
    const long long height = std::max(0, cfg.maxZ - cfg.minZ);
    const long long totalTasks = width * height;

    const int chunksW = (int) ((width + CHUNK - 1) / CHUNK);
    const int chunksH = (int) ((height + CHUNK - 1) / CHUNK);
    std::vector<std::pair<int, int>> chunks;
    chunks.reserve((size_t) chunksW * chunksH);
    for (int cx = 0; cx < chunksW; cx++) {
        for (int cz = 0; cz < chunksH; cz++) {
            chunks.emplace_back(cfg.minX + cx * CHUNK, cfg.minZ + cz * CHUNK);
        }
    }
    std::sort(chunks.begin(), chunks.end(), [&](const auto &a, const auto &b) {
        int dxa = a.first + CHUNK / 2 - ctx.centerRegX;
        int dza = a.second + CHUNK / 2 - ctx.centerRegZ;
        int dxb = b.first + CHUNK / 2 - ctx.centerRegX;
        int dzb = b.second + CHUNK / 2 - ctx.centerRegZ;
        return (dxa * dxa + dza * dza) < (dxb * dxb + dzb * dzb);
    });

    if (totalTasks <= 0) {
        if (progress) {
            progress->current = 0;
            progress->total = 0;
            progress->status = 2;
        }
        return;
    }

    int threads = numThreads > 0 ? numThreads : defaultHwThreads();
    if (progress) {
        progress->current = 0;
        progress->total = totalTasks;
        progress->status = 1;
        progress->try_pause = false;
        progress->try_stop = false;
    }

    std::atomic<long long> nextIndex{0};
    std::atomic<long long> completed{0};

    {
        ThreadPool pool((size_t) threads);
        for (int t = 0; t < threads; t++) {
            pool.enqueue([&]() {
                MonumentGenerator *g = monument_generator_alloc();
                if (!g)
                    return;
                monument_init_generator(g, ctx.cfg.mc, ctx.cfg.seed);

                while (true) {
                    if (!checkProgress(progress))
                        break;

                    long long idx = nextIndex.fetch_add(1);
                    if (idx >= (long long) chunks.size())
                        break;

                    const auto &base = chunks[(size_t) idx];
                    int bw = (int) std::min((long) CHUNK, (long) cfg.maxX - base.first);
                    int bh = (int) std::min((long) CHUNK, (long) cfg.maxZ - base.second);
                    long long cells = 0;
                    processChunk(ctx, g, base.first, base.second, bw, bh, &cells);

                    if (progress) {
                        progress->current = completed.fetch_add(cells) + cells;
                    }
                }
                monument_generator_free(g);
            });
        }
    }

    if (progress) {
        progress->current = totalTasks;
        progress->status = 2;
    }
}
