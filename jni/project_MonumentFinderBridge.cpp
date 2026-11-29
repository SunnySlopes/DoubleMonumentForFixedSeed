#include "generated/project_MonumentFinderBridge.h"

#include "../Thread.h"
#include "../monument_search.h"
#include "../monument_search_core.h"

#include <algorithm>
#include <atomic>
#include <vector>

static Progress g_progress{};
static ThreadSafeResults<PairHit> g_results{};

// Row count last handed to Java. While a search runs the queue only grows (it is capped) and every
// poll would otherwise re-copy and re-transfer the whole queue; an unchanged count means the payload
// would be identical, so the copy and the JNI array build are skipped. Reset when a search starts.
static std::atomic<size_t> g_deliveredCount{0};

// Result queue cap: geometry-only searches on huge ranges would otherwise grow unbounded; chunks are centre-sorted, so the kept candidates are the central ones.
static constexpr size_t kMaxQueuedResults = 20000;

// Ints per result; MonumentFinderBridge.PAIR_STRIDE on the Java side.
static constexpr int kHitStride = 23;

static std::vector<jint> pairsToFlatInts(const std::vector<PairHit> &hits)
{
    // stride: x, z, x2, z2, singleX, singleZ, dx, dz, count, area, singleArea, areaMax,
    //         areaMaxX, areaMaxZ, dual, then mx[0], mz[0], .., mx[3], mz[3] (the first `count`
    //         are the group's monuments)
    std::vector<jint> flat;
    flat.reserve(hits.size() * kHitStride);
    for (const PairHit &h : hits) {
        flat.push_back(h.x);
        flat.push_back(h.z);
        flat.push_back(h.x2);
        flat.push_back(h.z2);
        flat.push_back(h.singleX);
        flat.push_back(h.singleZ);
        flat.push_back(h.dx);
        flat.push_back(h.dz);
        flat.push_back(h.count);
        flat.push_back(h.area);
        flat.push_back(h.singleArea);
        flat.push_back(h.areaMax);
        flat.push_back(h.areaMaxX);
        flat.push_back(h.areaMaxZ);
        flat.push_back(h.dual ? 1 : 0);
        for (int i = 0; i < 4; i++) {
            flat.push_back(h.mx[i]);
            flat.push_back(h.mz[i]);
        }
    }
    return flat;
}

static jintArray makeIntArray(JNIEnv *env, const std::vector<jint> &data)
{
    if (data.empty())
        return nullptr;
    jsize len = (jsize) data.size();
    jintArray arr = env->NewIntArray(len);
    if (arr == nullptr)
        return nullptr;
    env->SetIntArrayRegion(arr, 0, len, data.data());
    return arr;
}

JNIEXPORT jintArray JNICALL Java_project_MonumentFinderBridge_monumentSearch
  (JNIEnv *env, jclass, jlong seed, jint minX, jint maxX, jint minZ, jint maxZ, jint mc,
   jint numThreads, jboolean pauseOnPairFound, jint pairLevel, jboolean biomeCheck,
   jint minGroupArea, jint searchModes, jint filterMode) {
    MonumentSearchConfig cfg;
    cfg.seed = (uint64_t) seed;
    cfg.minX = minX;
    cfg.maxX = maxX;
    cfg.minZ = minZ;
    cfg.maxZ = maxZ;
    cfg.mc = mc;
    cfg.pauseOnPairFound = pauseOnPairFound == JNI_TRUE;
    cfg.pairLevel = pairLevel >= 2 && pairLevel <= 4 ? pairLevel : 2;
    cfg.biomeCheck = biomeCheck == JNI_TRUE;
    // 0 = no area filter (the UI checkbox is off)
    cfg.minGroupArea = minGroupArea > 0 ? minGroupArea : 0;
    // search modes only apply to 3/4 groups; pairs always use the plain pair search
    cfg.searchModes = (searchModes & 7) != 0 && cfg.pairLevel >= 3 ? (searchModes & 7) : 1;
    cfg.filterMode = (filterMode >= 0 && filterMode <= 2) ? filterMode : 0;

    g_results.clear();
    g_deliveredCount.store(0);
    g_results.setLimit(kMaxQueuedResults);
    g_progress.current = 0;
    g_progress.total = 0;
    g_progress.status = 0;
    g_progress.try_pause = false;
    g_progress.try_stop = false;

    runMonumentSearch(cfg, &g_progress, g_results, numThreads);

    if (g_progress.try_stop.load())
        return nullptr;

    auto hits = g_results.getAllResults();
    if (hits.empty())
        return nullptr;

    return makeIntArray(env, pairsToFlatInts(hits));
}

JNIEXPORT jlongArray JNICALL Java_project_MonumentFinderBridge_getSearchProgress(JNIEnv *env, jclass)
{
    if (g_progress.total.load() == 0 && g_progress.status.load() == 0)
        return nullptr;

    // stride: [current, total, status]; 64-bit (full-world searches exceed 2^31 regions)
    jlong data[3] = {
        g_progress.current.load(),
        g_progress.total.load(),
        g_progress.status.load(),
    };
    jlongArray arr = env->NewLongArray(3);
    if (arr == nullptr)
        return nullptr;
    env->SetLongArrayRegion(arr, 0, 3, data);
    return arr;
}

JNIEXPORT jintArray JNICALL Java_project_MonumentFinderBridge_getNowResult(JNIEnv *env, jclass)
{
    // Cheap size check first: peekAll() copies the whole priority queue every call.
    const size_t queued = g_results.size();
    if (queued == 0 || queued == g_deliveredCount.load())
        return nullptr;
    auto hits = g_results.peekAll();
    g_deliveredCount.store(hits.size());
    return makeIntArray(env, pairsToFlatInts(hits));
}

JNIEXPORT jboolean JNICALL Java_project_MonumentFinderBridge_pause(JNIEnv *, jclass)
{
    g_progress.try_pause = true;
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_project_MonumentFinderBridge_resume(JNIEnv *, jclass)
{
    g_progress.try_pause = false;
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL Java_project_MonumentFinderBridge_stop(JNIEnv *, jclass)
{
    g_progress.try_stop = true;
    return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_project_MonumentFinderBridge_resetSearchState(JNIEnv *, jclass)
{
    g_progress.try_pause = false;
    g_progress.try_stop = false;
}

JNIEXPORT jint JNICALL Java_project_MonumentFinderBridge_classifyOceanType
  (JNIEnv *, jclass, jlong seed, jint mc, jint centerX, jint centerZ) {
    return monument_classify_ocean_type(mc, (uint64_t) seed, centerX, centerZ);
}

JNIEXPORT jstring JNICALL Java_project_MonumentFinderBridge_listBiomes
  (JNIEnv *env, jclass, jlong seed, jint mc, jintArray xs, jintArray zs) {
    // biomes of the spawning box of every listed monument (a group has 2..4 of them)
    const jsize wanted = xs ? env->GetArrayLength(xs) : 0;
    const jsize n = zs ? std::min(jsize(4), std::min(wanted, env->GetArrayLength(zs))) : 0;
    jint bx[4] = {0, 0, 0, 0};
    jint bz[4] = {0, 0, 0, 0};
    if (n > 0) {
        env->GetIntArrayRegion(xs, 0, n, bx);
        env->GetIntArrayRegion(zs, 0, n, bz);
        if (env->ExceptionCheck())
            return nullptr;
    }
    int mx[4] = {0, 0, 0, 0}; // jint is a long on Windows: a different type from int
    int mz[4] = {0, 0, 0, 0};
    for (jsize i = 0; i < n; i++) {
        mx[i] = (int) bx[i];
        mz[i] = (int) bz[i];
    }
    char buf[2048];
    const int written = monument_list_biomes(mc, (uint64_t) seed, mx, mz, (int) n, 58, 4, buf,
                                             (int) sizeof buf);
    return env->NewStringUTF(written >= 0 ? buf : "");
}
