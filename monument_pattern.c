// Placement-table lookups for linked pairs and triples (declared in monument_search_core.h).
// The table (monument_pattern_table.h) lists every placement once, in a canonical frame; a
// lookup rebuilds that frame for its input and maps the stored points back.
#include <string.h>

#include "monument_search_core.h"
#include "monument_pattern_table.h"

/* the generator's emitter must produce exactly these shapes */
_Static_assert(sizeof(pat_pair_keys) == sizeof(int16_t) * 4 * PAT_PAIR_N, "pat_pair_keys");
_Static_assert(sizeof(pat_pair_single) == sizeof(int16_t) * 2 * PAT_PAIR_N, "pat_pair_single");
_Static_assert(sizeof(pat_pair_area) == sizeof(int32_t) * PAT_PAIR_N, "pat_pair_area");
_Static_assert(sizeof(pat_pair_dual_area) == sizeof(int32_t) * PAT_PAIR_N, "pat_pair_dual_area");
_Static_assert(sizeof(pat_triple_keys) == sizeof(int16_t) * 6 * PAT_TRIPLE_N, "pat_triple_keys");
_Static_assert(sizeof(pat_triple_single) == sizeof(int16_t) * 2 * PAT_TRIPLE_N,
               "pat_triple_single");
_Static_assert(sizeof(pat_triple_dual) == sizeof(int16_t) * 4 * PAT_TRIPLE_N,
               "pat_triple_dual");
_Static_assert(sizeof(pat_triple_area) == sizeof(int32_t) * PAT_TRIPLE_N, "pat_triple_area");
_Static_assert(sizeof(pat_triple_dual_area) == sizeof(int32_t) * PAT_TRIPLE_N,
               "pat_triple_dual_area");

/* the 8 symmetries of the square, in the generator's order and with its tie-break */
static const int PAT_T[8][2][2] = {
    {{1, 0}, {0, 1}}, {{-1, 0}, {0, 1}}, {{1, 0}, {0, -1}}, {{-1, 0}, {0, -1}},
    {{0, 1}, {1, 0}}, {{0, -1}, {1, 0}}, {{0, 1}, {-1, 0}}, {{0, -1}, {-1, 0}},
};

#define PAT_KEY_N 6
#define PAT_MAXK 3

/* 0 = not checked yet, 1 = usable, -1 = unusable (every lookup misses) */
static int g_ready;

/* how to leave the canonical frame again for the placement that was looked up */
typedef struct {
    int t;      /* the symmetry whose image is the canonical placement */
    int sx, sz; /* where that image was before its smallest member moved to the origin */
    int ox, oz; /* the looked-up member that smallest member came from */
} PatMap;

static int keyLess(const int16_t *a, const int16_t *b, int n)
{
    for (int i = 0; i < n; i++)
        if (a[i] != b[i])
            return a[i] < b[i];
    return 0;
}

void monument_pattern_tables_init(void)
{
    if (g_ready)
        return;
    g_ready = -1;
    for (int i = 1; i < PAT_PAIR_N; i++)
        if (!keyLess(pat_pair_keys[i - 1], pat_pair_keys[i], 4))
            return;
    for (int i = 1; i < PAT_TRIPLE_N; i++)
        if (!keyLess(pat_triple_keys[i - 1], pat_triple_keys[i], PAT_KEY_N))
            return;
    g_ready = 1;
}

/* Table slot of the placement p[0..k-1], or -1. key receives its canonical form: the
   lexicographically smallest of the 8 symmetric images, each translated so that its smallest
   member is the origin and listed in ascending member order (same rule as the generator). */
static int patCanon(const MonumentBlockPos *p, int k, int16_t *key, PatMap *m)
{
    if (g_ready <= 0)
        return -1;

    int oi = 0; /* reference member: the smallest one */
    for (int i = 1; i < k; i++)
        if (p[i].x < p[oi].x || (p[i].x == p[oi].x && p[i].z < p[oi].z))
            oi = i;
    int d[PAT_MAXK][2];
    for (int i = 0; i < k; i++) {
        d[i][0] = p[i].x - p[oi].x;
        d[i][1] = p[i].z - p[oi].z;
    }

    int bestT = -1;
    int16_t best[PAT_KEY_N];
    for (int t = 0; t < 8; t++) {
        int q[PAT_MAXK][2], mi = 0;
        for (int i = 0; i < k; i++) {
            q[i][0] = PAT_T[t][0][0] * d[i][0] + PAT_T[t][0][1] * d[i][1];
            q[i][1] = PAT_T[t][1][0] * d[i][0] + PAT_T[t][1][1] * d[i][1];
            if (q[i][0] < q[mi][0] || (q[i][0] == q[mi][0] && q[i][1] < q[mi][1]))
                mi = i;
        }
        int16_t cand[PAT_KEY_N] = {0};
        for (int i = 0; i < k; i++) {
            cand[2 * i] = (int16_t) (q[i][0] - q[mi][0]);
            cand[2 * i + 1] = (int16_t) (q[i][1] - q[mi][1]);
        }
        for (int i = 1; i < k; i++) { /* insertion sort of the member pairs */
            const int16_t x = cand[2 * i], z = cand[2 * i + 1];
            int j = i;
            while (j > 0 &&
                   (x < cand[2 * j - 2] || (x == cand[2 * j - 2] && z < cand[2 * j - 1]))) {
                cand[2 * j] = cand[2 * j - 2];
                cand[2 * j + 1] = cand[2 * j - 1];
                j--;
            }
            cand[2 * j] = x;
            cand[2 * j + 1] = z;
        }
        if (bestT < 0 || keyLess(cand, best, PAT_KEY_N)) {
            memcpy(best, cand, sizeof best);
            bestT = t;
            m->sx = q[mi][0];
            m->sz = q[mi][1];
        }
    }
    memcpy(key, best, sizeof best);
    m->t = bestT;
    m->ox = p[oi].x;
    m->oz = p[oi].z;

    int lo = 0, hi = (k == 2 ? PAT_PAIR_N : PAT_TRIPLE_N) - 1;
    const int width = 2 * k;
    while (lo <= hi) {
        const int mid = lo + (hi - lo) / 2;
        const int16_t *cand = k == 2 ? pat_pair_keys[mid] : pat_triple_keys[mid];
        if (keyLess(key, cand, width))
            hi = mid - 1;
        else if (keyLess(cand, key, width))
            lo = mid + 1;
        else
            return mid;
    }
    return -1;
}

/* A point stored for the canonical placement, expressed for the looked-up placement.
   Canonical members are T_t(p - o) - s, and a monument's spawning box reaches 29 blocks
   behind it but only 28 ahead, so mirroring moves every box one block further on each
   mirrored axis: e undoes that before the symmetry is inverted (transpose). */
static void patBack(const PatMap *m, int16_t sx, int16_t sz, int *outX, int *outZ)
{
    const int ex = PAT_T[m->t][0][0] < 0 || PAT_T[m->t][0][1] < 0;
    const int ez = PAT_T[m->t][1][0] < 0 || PAT_T[m->t][1][1] < 0;
    const int qx = sx + m->sx + ex;
    const int qz = sz + m->sz + ez;
    *outX = PAT_T[m->t][0][0] * qx + PAT_T[m->t][1][0] * qz + m->ox;
    *outZ = PAT_T[m->t][0][1] * qx + PAT_T[m->t][1][1] * qz + m->oz;
}

static void patBackTo(const PatMap *m, int16_t sx, int16_t sz, int *outX, int *outZ)
{
    if (outX || outZ) {
        int x, z;
        patBack(m, sx, sz, &x, &z);
        if (outX)
            *outX = x;
        if (outZ)
            *outZ = z;
    }
}

int monument_pattern_single(int k, const MonumentBlockPos *p, int *outX, int *outZ)
{
    if (k < 2 || k > 3 || g_ready <= 0)
        return -1;
    int16_t key[PAT_KEY_N];
    PatMap m;
    const int slot = patCanon(p, k, key, &m);
    if (slot < 0)
        return -1;
    const int16_t *s = k == 2 ? pat_pair_single[slot] : pat_triple_single[slot];
    patBackTo(&m, s[0], s[1], outX, outZ);
    return k == 2 ? pat_pair_area[slot] : pat_triple_area[slot];
}

int monument_pattern_dual(int k, const MonumentBlockPos *p, int *outX1, int *outZ1,
                          int *outX2, int *outZ2, int *outSingleX, int *outSingleZ)
{
    if (k != 3 || g_ready <= 0)
        return -1;
    int16_t key[PAT_KEY_N];
    PatMap m;
    const int slot = patCanon(p, k, key, &m);
    if (slot < 0)
        return -1;
    patBackTo(&m, pat_triple_dual[slot][0], pat_triple_dual[slot][1], outX1, outZ1);
    patBackTo(&m, pat_triple_dual[slot][2], pat_triple_dual[slot][3], outX2, outZ2);
    patBackTo(&m, pat_triple_single[slot][0], pat_triple_single[slot][1], outSingleX,
              outSingleZ);
    return pat_triple_dual_area[slot];
}

int monument_pattern_dual_area(int k, const MonumentBlockPos *p)
{
    if (k < 2 || k > 3 || g_ready <= 0)
        return -1;
    int16_t key[PAT_KEY_N];
    PatMap m;
    const int slot = patCanon(p, k, key, &m);
    if (slot < 0)
        return -1;
    return k == 2 ? pat_pair_dual_area[slot] : pat_triple_dual_area[slot];
}
