/* =============================================================================
 * tests/test_regions_crash.c: the region store stopped after every one of
 * its file operations, as a crash would stop it (systems/regions.h, "HOW A
 * CRASH CAN NEVER COST THE INDEX OR ANOTHER CHUNK"; systems/savefs.h's
 * savefs_fault_after)
 *
 * Each case starts from the same committed world, runs a sequence of calls
 * once to count its file operations, then again and again from that world,
 * stopped after 0, 1, 2 ... operations, each stop once with the last write
 * whole and once torn in half. After every stop the store is dropped
 * without another write (regions_abandon), opened again, and checked:
 *   - every chunk reads whole (never damaged, stale or refused);
 *   - each region is exactly as one of its commits left it: all its chunks
 *     as before the sequence, or all as after a commit of the sequence, never
 *     a mix (a region commits as one);
 *   - the store goes on working (a write, a commit, a read).
 * The sequences: rewrites (larger and smaller), a delete and new chunks in
 * two regions with one commit; the same with two commits; a region's first
 * write (its file made); and a compaction (which must change nothing).
 * ============================================================================= */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/regions.h"
#include "regions_test_util.h"

static const char *GAME = "crash-game";
static Regions g_r;

/* A chunk the cases look at, and its version at each stage (0: not stored). */
typedef struct Watch {
    int cx, cz;
    int stage[3];   /* before the sequence, after its first commit, after its second */
} Watch;

static bool put(int cx, int cz, int version)
{
    const size_t len = want_blob(cx, cz, version);
    return regions_write(&g_r, cx, cz, g_want, len, NULL);
}

/* What chunk (cx, cz) reads as: its version (0: missing), or -1 for a read
 * that is neither whole nor missing, or bytes that are no version in 'w'. */
static int version_now(const Watch *w)
{
    const RegionRead got = regions_read(&g_r, w->cx, w->cz, g_got, sizeof g_got, NULL);
    if (got.status == REGION_READ_MISSING) return 0;
    if (got.status != REGION_READ_OK) return -1;
    for (int s = 0; s < 3; s++) {
        const int v = w->stage[s];
        if (v <= 0) continue;
        const size_t len = want_blob(w->cx, w->cz, v);
        if (got.len == len && same_bytes(g_got, g_want, len)) return v;
    }
    return -1;
}

/* The base world: the watched chunks at their first stage, committed. */
static void make_base(const char *folder, const Watch *w, int n)
{
    (void)fresh_folder("test_regions_crash_files", SDL_strrchr(folder, '/') + 1);
    if (!regions_open(&g_r, folder, GAME, 1, true, NULL)) return;
    for (int i = 0; i < n; i++) {
        if (w[i].stage[0] > 0) (void)put(w[i].cx, w[i].cz, w[i].stage[0]);
    }
    (void)regions_commit(&g_r, NULL);
    (void)put(w[0].cx, w[0].cz, w[0].stage[0]);   /* rewritten once: the region's first free sectors are a gap */
    (void)regions_commit(&g_r, NULL);
    regions_close(&g_r);
}

/* True when every watched chunk of region (rx, rz) reads at one same stage
 * (stages up to 'last'). */
static bool region_whole(const Watch *w, int n, int rx, int rz, int last)
{
    for (int s = 0; s <= last; s++) {
        bool all = true;
        for (int i = 0; i < n && all; i++) {
            if (regions_region_of(w[i].cx) != rx || regions_region_of(w[i].cz) != rz) continue;
            all = version_now(&w[i]) == SDL_max(w[i].stage[s], 0);
        }
        if (all) return true;
    }
    return false;
}

typedef void (*Sequence)(const Watch *w, int n);

/* Runs one case: 'seq' from the base world, stopped after every operation. */
static void crash_case(const char *name, const Watch *w, int n, Sequence seq, int last_stage)
{
    char folder[SAVE_PATH_MAX];
    SDL_strlcpy(folder, fresh_folder("test_regions_crash_files", name), sizeof folder);
    make_base(folder, w, n);
    REQUIRE(regions_open(&g_r, folder, GAME, 1, true, NULL));
    const int before = savefs_ops_made();
    seq(w, n);
    const int ops = savefs_ops_made() - before;
    regions_close(&g_r);
    CHECK(ops >= 4);
    int broken = 0, mixed = 0, cases = 0;
    for (int torn = 0; torn < 2; torn++) {
        for (int stop = 0; stop <= ops; stop++) {
            make_base(folder, w, n);
            REQUIRE(regions_open(&g_r, folder, GAME, 1, true, NULL));
            savefs_fault_after(stop, torn != 0);
            seq(w, n);
            savefs_fault_after(-1, false);
            regions_abandon(&g_r);   /* the "crash": nothing more reaches the disk */
            REQUIRE(regions_open(&g_r, folder, GAME, 1, true, NULL));
            for (int i = 0; i < n; i++) broken += version_now(&w[i]) < 0;
            for (int i = 0; i < n; i++) {
                mixed += !region_whole(w, n, regions_region_of(w[i].cx), regions_region_of(w[i].cz), last_stage);
            }
            /* It goes on working. */
            broken += !(put(w[0].cx, w[0].cz, 77) && regions_commit(&g_r, NULL));
            const Watch again = { w[0].cx, w[0].cz, { 77, 0, 0 } };
            broken += version_now(&again) != 77;
            regions_close(&g_r);
            cases++;
        }
    }
    if (broken != 0 || mixed != 0) fprintf(stderr, "%s: %d broken, %d mixed of %d stops\n", name, broken, mixed, cases);
    CHECK(broken == 0);
    CHECK(mixed == 0);
}

/* Two regions: (0, 0) and (1, 0). */
static const Watch ONE_COMMIT[] = {
    { 0, 0, { 1, 2, 2 } },      /* rewritten, about the same size */
    { 1, 0, { 1, 300, 300 } },  /* rewritten larger */
    { 2, 0, { 300, 1, 1 } },    /* rewritten smaller */
    { 3, 0, { 1, 0, 0 } },      /* deleted */
    { 4, 0, { 0, 2, 2 } },      /* new */
    { 5, 0, { 1, 1, 1 } },      /* untouched */
    { 33, 1, { 1, 2, 2 } },     /* the other region */
    { 34, 1, { 1, 1, 1 } },
};

static void one_commit(const Watch *w, int n)
{
    for (int i = 0; i < n; i++) {
        if (w[i].stage[1] == w[i].stage[0]) continue;
        if (w[i].stage[1] == 0) (void)regions_delete(&g_r, w[i].cx, w[i].cz, NULL);
        else (void)put(w[i].cx, w[i].cz, w[i].stage[1]);
    }
    (void)regions_commit(&g_r, NULL);
}

static const Watch TWO_COMMITS[] = {
    { 0, 0, { 1, 2, 3 } },
    { 1, 0, { 1, 2, 2 } },
    { 2, 0, { 1, 1, 0 } },
    { 3, 0, { 0, 0, 5 } },
    { 6, 0, { 1, 1, 1 } },
};

static void two_commits(const Watch *w, int n)
{
    for (int s = 1; s <= 2; s++) {
        for (int i = 0; i < n; i++) {
            if (w[i].stage[s] == w[i].stage[s - 1]) continue;
            if (w[i].stage[s] == 0) (void)regions_delete(&g_r, w[i].cx, w[i].cz, NULL);
            else (void)put(w[i].cx, w[i].cz, w[i].stage[s]);
        }
        (void)regions_commit(&g_r, NULL);
    }
}

/* A region with no file yet gets its first chunk. */
static const Watch NEW_REGION[] = {
    { 0, 0, { 1, 1, 1 } },
    { -70, 90, { 0, 4, 4 } },
};

/* The base world's region (0, 0) compacted: nothing may change. */
static const Watch COMPACT[] = {
    { 0, 0, { 1, 1, 1 } },
    { 1, 0, { 2, 2, 2 } },
    { 2, 0, { 300, 300, 300 } },
    { 7, 3, { 4, 4, 4 } },
};

static void compact(const Watch *w, int n)
{
    (void)w;
    (void)n;
    (void)regions_compact(&g_r, 0, 0, NULL);
}

int main(void)
{
    savefs_real_syncs(false);   /* the files are dropped by hand, not by a power cut: no need to wait for the disk */
    SDL_SetLogPriorities(SDL_LOG_PRIORITY_CRITICAL);   /* the stops log a line each; only the checks matter here */
    crash_case("one_commit", ONE_COMMIT, (int)SDL_arraysize(ONE_COMMIT), one_commit, 1);
    crash_case("two_commits", TWO_COMMITS, (int)SDL_arraysize(TWO_COMMITS), two_commits, 2);
    crash_case("new_region", NEW_REGION, (int)SDL_arraysize(NEW_REGION), one_commit, 1);
    crash_case("compact", COMPACT, (int)SDL_arraysize(COMPACT), compact, 0);
    return test_finish();
}
