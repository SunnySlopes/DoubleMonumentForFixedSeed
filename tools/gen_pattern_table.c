// Generates monument_pattern_table.h: the exact solver result for every relative placement
// of a linked pair or triple of monuments.
//
// Why the space is small: a monument sits at chunk*16 inside its 512-block region with
// chunk = (r1%27 + r2%27)>>1 in [0,26] (cubiomes getLargeStructureChunkInRegion), i.e. on
// one of 27x27 spots per region. Monuments in regions two apart are at least 608 blocks
// apart, beyond the 336 link distance, so a linked group occupies a single 2x2 block of
// regions: a pair takes two of its cells, a triple three (an L). A quad takes all four and
// is not tabulated.
//
// Build and run (about 25 minutes with 8 threads: each triple gets one exact dual solve per
// square symmetry, stopping early once the one-gate ceiling is reached):
//   C="gcc -O2 -pthread -I. -Icubiomes"; L="-Lbuild/cubiomes -lcubiomes_static -lm"
//   $C tools/gen_pattern_table.c monument_search_core.c -o gen $L
//   ./gen monument_pattern_table.h     # write the table; nothing is written when a check fails
//   ./gen --keys-only                  # only enumerate and count the placements
//   ./gen --smoke scratch.h            # the same output from 16 placements of each kind
// PAT_THREADS in the environment overrides the number of solver threads (default 4; a
// toolchain without pthreads or C11 atomics solves on the calling thread).
//
// The table key of a placement is the lexicographically smallest of its 8 square-symmetric
// images, each translated so that its smallest member is the origin and listed in ascending
// member order. monument_pattern.c rebuilds the same key on lookup.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#if !defined(__STDC_NO_ATOMICS__) && defined(__has_include)
#if __has_include(<pthread.h>)
#include <stdatomic.h>
#include <pthread.h>
#define PAT_HAVE_THREADS 1
#endif
#endif

#include "../monument_search_core.h"

#define BOX 58
#define LINK2 (336 * 336)
#define NJ 27
#define NSPOT (NJ * NJ)
#define MAXK 3
#define KEY_N 6 /* x0,z0,x1,z1,x2,z2; unused members stay 0 */

typedef int16_t Key[KEY_N];

static const int T8[8][2][2] = {
    {{1, 0}, {0, 1}}, {{-1, 0}, {0, 1}}, {{1, 0}, {0, -1}}, {{-1, 0}, {0, -1}},
    {{0, 1}, {1, 0}}, {{0, -1}, {1, 0}}, {{0, 1}, {-1, 0}}, {{0, -1}, {-1, 0}},
};

/* cell displacements with both coordinates in {-1,0,1}, excluding (0,0) */
static const int CD[8][2] = {
    {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1},
};

static int spot[NSPOT][2];       /* the 27x27 in-region spots, in blocks */
static int *linkList[8][NSPOT];  /* per cell displacement and spot: the linked spots */
static int linkCnt[8][NSPOT];
static unsigned char *linkBm[8]; /* the same links as a bitmap */

static int keyLess(const Key a, const Key b)
{
    for (int i = 0; i < KEY_N; i++)
        if (a[i] != b[i])
            return a[i] < b[i];
    return 0;
}

// ---------------------------------------------------------------- key set

typedef struct {
    Key *keys; /* in insertion order */
    int n, cap;
    int *slots; /* hash table: index into keys + 1, 0 = empty */
    int nSlots;
} KeySet;

static uint64_t keyHash(const Key k)
{
    uint64_t h = 1469598103934665603ULL;
    for (int i = 0; i < KEY_N; i++) {
        h ^= (uint16_t) k[i];
        h *= 1099511628211ULL;
    }
    return h;
}

static void outOfMemory(void)
{
    fprintf(stderr, "gen: out of memory\n");
    exit(1);
}

static void setInit(KeySet *s, int expected)
{
    s->n = 0;
    s->cap = expected + 64;
    s->keys = malloc((size_t) s->cap * sizeof(Key));
    s->nSlots = 256;
    while (s->nSlots < 4 * expected)
        s->nSlots <<= 1;
    s->slots = calloc((size_t) s->nSlots, sizeof(int));
    if (!s->keys || !s->slots)
        outOfMemory();
}

static void setAdd(KeySet *s, const Key k)
{
    if (s->n == s->cap) {
        s->cap *= 2;
        s->keys = realloc(s->keys, (size_t) s->cap * sizeof(Key));
        if (!s->keys)
            outOfMemory();
    }
    size_t i = (size_t) keyHash(k) & (size_t) (s->nSlots - 1);
    while (s->slots[i]) {
        if (!memcmp(s->keys[s->slots[i] - 1], k, sizeof(Key)))
            return;
        i = (i + 1) & (size_t) (s->nSlots - 1);
    }
    memcpy(s->keys[s->n], k, sizeof(Key));
    s->slots[i] = s->n + 1;
    s->n++;
}

static int setSortCmp(const void *a, const void *b)
{
    const Key *ka = a, *kb = b;
    return keyLess(*ka, *kb) ? -1 : keyLess(*kb, *ka) ? 1 : 0;
}

// ---------------------------------------------------------------- canonical form

/* Canonical key of the placement v[0..k-1]. Also reports the symmetry whose image is
   canonical and the member s[2] of that image which sits at the origin. */
static void canon(const int v[MAXK][2], int k, Key key, int *tOut, int sOut[2])
{
    int bestT = -1, bestS[2] = {0, 0};
    Key best;
    for (int t = 0; t < 8; t++) {
        int q[MAXK][2], mi = 0;
        for (int i = 0; i < k; i++) {
            q[i][0] = T8[t][0][0] * v[i][0] + T8[t][0][1] * v[i][1];
            q[i][1] = T8[t][1][0] * v[i][0] + T8[t][1][1] * v[i][1];
            if (q[i][0] < q[mi][0] || (q[i][0] == q[mi][0] && q[i][1] < q[mi][1]))
                mi = i;
        }
        Key cand;
        memset(cand, 0, sizeof cand);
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
        if (bestT < 0 || keyLess(cand, best)) {
            memcpy(best, cand, sizeof best);
            bestT = t;
            bestS[0] = q[mi][0];
            bestS[1] = q[mi][1];
        }
    }
    memcpy(key, best, sizeof best);
    *tOut = bestT;
    sOut[0] = bestS[0];
    sOut[1] = bestS[1];
}

// ---------------------------------------------------------------- enumeration

static int cellIndex(int dx, int dz)
{
    for (int di = 0; di < 8; di++)
        if (CD[di][0] == dx && CD[di][1] == dz)
            return di;
    return -1;
}

/* spot s2 in the cell at displacement CD[di] from the cell of spot s1: linked to it? */
static int spotLinked(int di, int s1, int s2)
{
    const int dx = CD[di][0] * 512 + spot[s2][0] - spot[s1][0];
    const int dz = CD[di][1] * 512 + spot[s2][1] - spot[s1][1];
    return dx * dx + dz * dz <= LINK2;
}

static int bit(const unsigned char *bm, int s1, int s2)
{
    const int idx = s1 * NSPOT + s2;
    return (bm[idx >> 3] >> (idx & 7)) & 1;
}

static void buildLinks(void)
{
    for (int s = 0; s < NSPOT; s++) {
        spot[s][0] = 16 * (s / NJ);
        spot[s][1] = 16 * (s % NJ);
    }
    for (int di = 0; di < 8; di++) {
        linkBm[di] = calloc((size_t) NSPOT * NSPOT / 8 + 1, 1);
        if (!linkBm[di])
            outOfMemory();
        for (int s1 = 0; s1 < NSPOT; s1++) {
            int n = 0;
            for (int s2 = 0; s2 < NSPOT; s2++)
                n += spotLinked(di, s1, s2);
            linkCnt[di][s1] = n;
            linkList[di][s1] = malloc(sizeof(int) * (size_t) (n ? n : 1));
            if (!linkList[di][s1])
                outOfMemory();
            int m = 0;
            for (int s2 = 0; s2 < NSPOT; s2++) {
                if (!spotLinked(di, s1, s2))
                    continue;
                linkList[di][s1][m++] = s2;
                const int idx = s1 * NSPOT + s2;
                linkBm[di][idx >> 3] |= (unsigned char) (1u << (idx & 7));
            }
        }
    }
}

static void enumeratePairs(KeySet *set)
{
    for (int di = 0; di < 8; di++)
        for (int s1 = 0; s1 < NSPOT; s1++)
            for (int m = 0; m < linkCnt[di][s1]; m++) {
                const int s2 = linkList[di][s1][m];
                int v[MAXK][2] = {{0, 0},
                                  {CD[di][0] * 512 + spot[s2][0] - spot[s1][0],
                                   CD[di][1] * 512 + spot[s2][1] - spot[s1][1]},
                                  {0, 0}};
                Key key;
                int t, s[2];
                canon(v, 2, key, &t, s);
                setAdd(set, key);
            }
}

/* the four L-shaped cell triples of a 2x2 block of regions */
static void enumerateTriples(KeySet *set)
{
    static const int cell[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    for (int skip = 0; skip < 4; skip++) {
        int c[3][2], n = 0;
        for (int i = 0; i < 4; i++)
            if (i != skip) {
                c[n][0] = cell[i][0];
                c[n][1] = cell[i][1];
                n++;
            }
        const int diAB = cellIndex(c[1][0] - c[0][0], c[1][1] - c[0][1]);
        const int diAC = cellIndex(c[2][0] - c[0][0], c[2][1] - c[0][1]);
        const int diBC = cellIndex(c[2][0] - c[1][0], c[2][1] - c[1][1]);
        for (int sA = 0; sA < NSPOT; sA++)
            for (int ib = 0; ib < linkCnt[diAB][sA]; ib++) {
                const int sB = linkList[diAB][sA][ib];
                for (int ic = 0; ic < linkCnt[diAC][sA]; ic++) {
                    const int sC = linkList[diAC][sA][ic];
                    if (!bit(linkBm[diBC], sB, sC))
                        continue;
                    int v[MAXK][2] = {{0, 0},
                                      {512 * (c[1][0] - c[0][0]) + spot[sB][0] - spot[sA][0],
                                       512 * (c[1][1] - c[0][1]) + spot[sB][1] - spot[sA][1]},
                                      {512 * (c[2][0] - c[0][0]) + spot[sC][0] - spot[sA][0],
                                       512 * (c[2][1] - c[0][1]) + spot[sC][1] - spot[sA][1]}};
                    Key key;
                    int t, s[2];
                    canon(v, 3, key, &t, s);
                    setAdd(set, key);
                }
            }
    }
}

/* strictly ascending keys; distinct, pairwise linked members; unused slots zero */
static int placementsSane(const Key *keys, int n, int k)
{
    for (int i = 0; i < n; i++) {
        if (i > 0 && !keyLess(keys[i - 1], keys[i])) {
            fprintf(stderr, "gen: key %d is not strictly ascending\n", i);
            return 0;
        }
        for (int a = 0; a < k; a++)
            for (int b = a + 1; b < k; b++) {
                const int dx = keys[i][2 * a] - keys[i][2 * b];
                const int dz = keys[i][2 * a + 1] - keys[i][2 * b + 1];
                if ((dx == 0 && dz == 0) || dx * dx + dz * dz > LINK2) {
                    fprintf(stderr, "gen: key %d has members %d blocks apart\n", i, dx * dx + dz * dz);
                    return 0;
                }
            }
        for (int j = 2 * k; j < KEY_N; j++)
            if (keys[i][j] != 0) {
                fprintf(stderr, "gen: key %d uses an unused slot\n", i);
                return 0;
            }
    }
    return 1;
}

// ---------------------------------------------------------------- solving

typedef struct {
    int16_t single[2]; /* optimal single-dummy point, table frame */
    int16_t dual[4];   /* optimal dual-dummy points (triples), table frame */
    int32_t area;
    int32_t dualArea;
} Result;

/* The single solve is an exact maximization, so one run on the canonical placement is the
   exact single answer for the placement. 0 when the solver's own invariants break. */
static int solveSingle(const Key key, int k, Result *r)
{
    MonumentBlockPos p[MAXK];
    for (int i = 0; i < k; i++) {
        p[i].x = key[2 * i];
        p[i].z = key[2 * i + 1];
    }
    int sx = 0, sz = 0;
    const int area = monument_afk_coverage(p, k, BOX, BOX, &sx, &sz);
    const int fits = area > 0 && sx >= -32768 && sx <= 32767 && sz >= -32768 && sz <= 32767;
    if (!fits) {
        fprintf(stderr, "gen: single solve broke for placement");
        for (int i = 0; i < k; i++)
            fprintf(stderr, " (%d,%d)", p[i].x, p[i].z);
        fprintf(stderr, ": single=%d\n", area);
        return 0;
    }
    r->single[0] = (int16_t) sx;
    r->single[1] = (int16_t) sz;
    r->area = area;
    return 1;
}

/* The dual solve is a local search: how good an answer it finds depends on the orientation
   it is handed (tools/validate_afk.c, table_vs_solver). Turning the placement by each of
   the 8 square symmetries gives 8 attempts at the same problem, and the best one is stored.
   For the attempts to be the same problem, the turned positions need e added on every
   output axis that negates an input axis: the spawning box spans -29..+28 around a
   monument, so with e the turned boxes are exactly the symmetry image of the original
   boxes. Points map back by the inverse symmetry alone (the transpose); monument_pattern.c
   performs the matching mapping on lookup. Every answer is honest at its own points, so
   the best one is attainable in every orientation. */
static int solveDual(const Key key, int k, Result *r)
{
    int best = -1;
    int16_t bestPts[4] = {0, 0, 0, 0};
    /* no two-dummy answer can exceed the one-gate ceiling of the placement (its counted
       blocks fit one 257x257 window), so once an orientation reaches it the rest cannot
       improve on it */
    MonumentBlockPos canonical[MAXK];
    for (int i = 0; i < k; i++) {
        canonical[i].x = key[2 * i];
        canonical[i].z = key[2 * i + 1];
    }
    const int ceiling = monument_group_max_area(canonical, k, BOX, BOX, NULL, NULL);
    for (int t = 0; t < 8 && best < ceiling; t++) {
        const int ex = T8[t][0][0] < 0 || T8[t][0][1] < 0;
        const int ez = T8[t][1][0] < 0 || T8[t][1][1] < 0;
        MonumentBlockPos p[MAXK];
        for (int j = 0; j < k; j++) {
            p[j].x = T8[t][0][0] * key[2 * j] + T8[t][0][1] * key[2 * j + 1] + ex;
            p[j].z = T8[t][1][0] * key[2 * j] + T8[t][1][1] * key[2 * j + 1] + ez;
        }
        int x1 = 0, z1 = 0, x2 = 0, z2 = 0, dualSingle = 0;
        const int dual = monument_afk_coverage_dual(p, k, BOX, BOX, &x1, &z1, &x2, &z2,
                                                    &dualSingle, NULL, NULL);
        const int fits = dualSingle == r->area && dual >= r->area &&
                         x1 >= -32768 && x1 <= 32767 && z1 >= -32768 && z1 <= 32767 &&
                         x2 >= -32768 && x2 <= 32767 && z2 >= -32768 && z2 <= 32767;
        if (!fits) {
            fprintf(stderr, "gen: dual solve broke for placement");
            for (int i = 0; i < k; i++)
                fprintf(stderr, " (%d,%d)", key[2 * i], key[2 * i + 1]);
            fprintf(stderr, " turned by %d: dual=%d dual-reported-single=%d single=%d\n",
                    t, dual, dualSingle, r->area);
            return 0;
        }
        if (dual <= best)
            continue;
        best = dual;
        bestPts[0] = (int16_t) (T8[t][0][0] * x1 + T8[t][1][0] * z1);
        bestPts[1] = (int16_t) (T8[t][0][1] * x1 + T8[t][1][1] * z1);
        bestPts[2] = (int16_t) (T8[t][0][0] * x2 + T8[t][1][0] * z2);
        bestPts[3] = (int16_t) (T8[t][0][1] * x2 + T8[t][1][1] * z2);
    }
    if (k == 3) {
        r->dual[0] = bestPts[0];
        r->dual[1] = bestPts[1];
        r->dual[2] = bestPts[2];
        r->dual[3] = bestPts[3];
    }
    r->dualArea = best;
    return 1;
}

static const Key *g_keys;
static Result *g_results;
static int g_count, g_k;
#if PAT_HAVE_THREADS
static atomic_int g_next, g_failed;

static void *solveWorker(void *unused)
{
    (void) unused;
    for (int i = atomic_fetch_add(&g_next, 1); i < g_count; i = atomic_fetch_add(&g_next, 1)) {
        Result *r = &g_results[i];
        if (!solveSingle(g_keys[i], g_k, r) || !solveDual(g_keys[i], g_k, r)) {
            atomic_fetch_add(&g_failed, 1);
            return NULL;
        }
    }
    return NULL;
}
#else
static int solveWorker(void)
{
    for (int i = 0; i < g_count; i++) {
        Result *r = &g_results[i];
        if (!solveSingle(g_keys[i], g_k, r) || !solveDual(g_keys[i], g_k, r))
            return 0;
    }
    return 1;
}
#endif

static int solveAll(const Key *keys, int n, int k, Result *results, int nThreads)
{
    g_keys = keys;
    g_results = results;
    g_count = n;
    g_k = k;
#if PAT_HAVE_THREADS
    atomic_store(&g_next, 0);
    atomic_store(&g_failed, 0);
    if (nThreads <= 1) {
        solveWorker(NULL);
        return atomic_load(&g_failed) == 0;
    }
    pthread_t th[32];
    if (nThreads > 32)
        nThreads = 32;
    for (int i = 0; i < nThreads; i++)
        pthread_create(&th[i], NULL, solveWorker, NULL);
    for (int i = 0; i < nThreads; i++)
        pthread_join(th[i], NULL);
    return atomic_load(&g_failed) == 0;
#else
    return solveWorker();
#endif
}

// ---------------------------------------------------------------- output

static void emitI16(FILE *out, const char *name, int n, int width, const int16_t *data)
{
    fprintf(out, "static const int16_t %s[%d][%d] = {\n", name, n, width);
    for (int i = 0; i < n; i++) {
        if (i % 8 == 0)
            fprintf(out, "    ");
        fputc('{', out);
        for (int c = 0; c < width; c++)
            fprintf(out, c ? ",%d" : "%d", data[(size_t) i * width + c]);
        fprintf(out, "}%s", i == n - 1 ? "\n" : i % 8 == 7 ? ",\n" : ", ");
    }
    fprintf(out, "};\n\n");
}

static void emitI32(FILE *out, const char *name, int n, const int32_t *data)
{
    fprintf(out, "static const int32_t %s[%d] = {", name, n);
    for (int i = 0; i < n; i++)
        fprintf(out, "%s%d%s", i % 12 ? "," : (i ? ",\n    " : "\n    "), data[i],
                i == n - 1 ? "\n" : "");
    fprintf(out, "};\n\n");
}

/* name_single[n][2], name_area[n], name_dual_area[n] */
static void emitResults(FILE *out, const char *name, int n, const Result *r)
{
    int16_t *pts = malloc(sizeof(int16_t) * (size_t) n * 2);
    int32_t *areas = malloc(sizeof(int32_t) * (size_t) n * 2);
    char buf[64];
    if (!pts || !areas)
        outOfMemory();
    for (int i = 0; i < n; i++) {
        pts[2 * i] = r[i].single[0];
        pts[2 * i + 1] = r[i].single[1];
        areas[i] = r[i].area;
        areas[n + i] = r[i].dualArea;
    }
    snprintf(buf, sizeof buf, "%s_single", name);
    emitI16(out, buf, n, 2, pts);
    snprintf(buf, sizeof buf, "%s_area", name);
    emitI32(out, buf, n, areas);
    snprintf(buf, sizeof buf, "%s_dual_area", name);
    emitI32(out, buf, n, areas + n);
    free(pts);
    free(areas);
}

int main(int argc, char **argv)
{
    /* --smoke FILE: the same output path with only the first 16 placements of each kind,
       so changes to the emitter can be checked in seconds */
    const char *path = NULL, *smokeTo = NULL;
    const int keysOnly = argc == 2 && !strcmp(argv[1], "--keys-only");
    if (argc == 2 && !keysOnly)
        path = argv[1];
    else if (argc == 3 && !strcmp(argv[1], "--smoke"))
        smokeTo = path = argv[2];
    else if (!keysOnly) {
        fprintf(stderr, "usage: gen monument_pattern_table.h | --keys-only | --smoke FILE\n");
        return 1;
    }
    int nThreads = 4;
    if (getenv("PAT_THREADS"))
        nThreads = atoi(getenv("PAT_THREADS"));

    buildLinks();

    KeySet pairs, triples;
    setInit(&pairs, 256);
    setInit(&triples, 16384);
    enumeratePairs(&pairs);
    enumerateTriples(&triples);
    qsort(pairs.keys, pairs.n, sizeof(Key), setSortCmp);
    qsort(triples.keys, triples.n, sizeof(Key), setSortCmp);
    fprintf(stderr, "placements: %d pairs, %d triples\n", pairs.n, triples.n);
    if (!placementsSane(pairs.keys, pairs.n, 2) || !placementsSane(triples.keys, triples.n, 3))
        return 1;
    if (keysOnly)
        return 0;
    if (smokeTo) {
        if (pairs.n > 16)
            pairs.n = 16;
        if (triples.n > 16)
            triples.n = 16;
    }

    Result *pairRes = calloc((size_t) pairs.n, sizeof(Result));
    Result *tripleRes = calloc((size_t) triples.n, sizeof(Result));
    if (!pairRes || !tripleRes)
        outOfMemory();
    const clock_t t0 = clock();
    if (!solveAll(pairs.keys, pairs.n, 2, pairRes, nThreads) ||
        !solveAll(triples.keys, triples.n, 3, tripleRes, nThreads))
        return 1;
    fprintf(stderr, "solved %d placements in %.0f s\n", pairs.n + triples.n,
            (double) (clock() - t0) / CLOCKS_PER_SEC);

    FILE *out = fopen(path, "w");
    if (!out) {
        perror("gen");
        return 1;
    }
    fprintf(out,
            "// GENERATED by tools/gen_pattern_table.c - do not edit.\n"
            "// Exact solver results for every relative placement of a linked pair / triple of\n"
            "// monuments (%d / %d placements up to translation and the 8 square symmetries): the\n"
            "// exact single-dummy optimum, and the best dual-dummy answer over the 8 orientations\n"
            "// of the placement. Read by monument_pattern.c; see the generator for how the\n"
            "// placements are counted and how a key is formed. Regenerate whenever the area\n"
            "// convention or the solvers in monument_search_core.c change (tools/validate_afk.c\n"
            "// checks the table against the solver).\n"
            "#ifndef MONUMENT_PATTERN_TABLE_H\n"
            "#define MONUMENT_PATTERN_TABLE_H\n\n"
            "#include <stdint.h>\n\n"
            "#define PAT_PAIR_N %d\n"
            "#define PAT_TRIPLE_N %d\n\n",
            pairs.n, triples.n, pairs.n, triples.n);
    int16_t *pairKeys = malloc(sizeof(int16_t) * (size_t) pairs.n * 4);
    if (!pairKeys)
        outOfMemory();
    for (int i = 0; i < pairs.n; i++)
        memcpy(pairKeys + 4 * i, pairs.keys[i], 4 * sizeof(int16_t));
    emitI16(out, "pat_pair_keys", pairs.n, 4, pairKeys);
    free(pairKeys);
    emitResults(out, "pat_pair", pairs.n, pairRes);
    emitI16(out, "pat_triple_keys", triples.n, 6, (const int16_t *) triples.keys);
    emitResults(out, "pat_triple", triples.n, tripleRes);
    int16_t *dualPts = malloc(sizeof(int16_t) * (size_t) triples.n * 4);
    if (!dualPts)
        outOfMemory();
    for (int i = 0; i < triples.n; i++)
        memcpy(dualPts + 4 * i, tripleRes[i].dual, 4 * sizeof(int16_t));
    emitI16(out, "pat_triple_dual", triples.n, 4, dualPts);
    fprintf(out, "#endif\n");
    free(dualPts);
    if (fclose(out) != 0) {
        perror("gen");
        return 1;
    }
    fprintf(stderr, "wrote %s\n", path);
    return 0;
}
