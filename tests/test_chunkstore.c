/* =============================================================================
 * tests/test_chunkstore.c: the chunk store on its disk thread
 * (systems/chunkstore.h), headless
 *
 * Thousands of made-up block columns put while the queue runs, flushed and
 * read back through asks and answers, identical. With the disk thread held
 * (chunkstore_hold), deterministically: a newer put replaces one still
 * waiting (the older is skipped); an ask is answered at once from a put or a
 * remove still waiting; the queue fills and says BUSY, changing nothing; the
 * answers waiting are bounded. A whole file is written with a backup of the
 * one before; the list counts what is stored; a compaction queued changes
 * nothing that is read; an error on the disk thread is reported by the next
 * flush; a read-only store refuses changes; closed and opened again, every
 * chunk is there. The same file builds under ThreadSanitizer (the notes of
 * the branch say how).
 * ============================================================================= */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/chunkstore.h"
#include "regions_test_util.h"

static const char *GAME = "store-game";
static ChunkStore g_s;

enum { BUFFERS = 64, BUFFER_BYTES = 160 * 1024, MANY = 2000 };
static Uint8 g_buf[BUFFERS][BUFFER_BYTES];

/* Chunk i of the many: a spread over several regions, negative ones too. */
static int many_x(int i) { return i % 50 - 25; }
static int many_z(int i) { return i / 50 - 20; }

/* Puts, retrying while the queue is busy (it empties as the thread works). */
static bool put_waiting(int cx, int cz, int version)
{
    const size_t len = want_blob(cx, cz, version);
    for (int tries = 0; tries < 100000; tries++) {
        const ChunkStoreResult r = chunkstore_put(&g_s, cx, cz, g_want, len);
        if (r == CHUNKSTORE_QUEUED) return true;
        if (r != CHUNKSTORE_BUSY) return false;
        SDL_Delay(1);
    }
    return false;
}

/* True when an answer holds chunk (cx, cz) at 'version'. */
static bool answer_is(const ChunkAnswer *a, int version)
{
    const size_t len = want_blob(a->cx, a->cz, version);
    return a->status == REGION_READ_OK && a->len == len && same_bytes(a->dst, g_want, len);
}

/* The next answer, waiting for it (a few seconds at most). */
static bool next_answer(ChunkAnswer *a)
{
    for (int tries = 0; tries < 5000; tries++) {
        if (chunkstore_answer(&g_s, a)) return true;
        SDL_Delay(1);
    }
    return false;
}

static void test_many(void)
{
    const char *folder = fresh_folder("test_chunkstore_files", "many");
    SaveWhy why = { { 0 } };
    REQUIRE(chunkstore_open(&g_s, folder, GAME, 1, true, &why));
    int refused = 0;
    for (int i = 0; i < MANY; i++) refused += !put_waiting(many_x(i), many_z(i), i % 4);
    CHECK(refused == 0);
    CHECK(chunkstore_flush(&g_s, &why));
    const ChunkStoreStats st = chunkstore_stats(&g_s);
    CHECK(st.regions.written + st.superseded == MANY && st.ops_waiting == 0 && st.bytes_waiting == 0);
    CHECK(st.regions.commits >= MANY / CHUNKSTORE_COMMIT_EVERY && st.errors == 0);
    int wrong = 0;
    /* Each chunk was put at version i % 4: read them back in groups of one version. */
    for (int v = 0; v < 4; v++) {
        for (int first = v; first < MANY; first += 4 * BUFFERS) {
            int asked = 0;
            for (int i = first; i < MANY && asked < BUFFERS; i += 4, asked++) {
                const ChunkStoreResult r = chunkstore_ask(&g_s, many_x(i), many_z(i), g_buf[asked], BUFFER_BYTES, (Uint64)i);
                wrong += r != CHUNKSTORE_QUEUED;
            }
            for (int k = 0; k < asked; k++) {
                ChunkAnswer a;
                wrong += !next_answer(&a) || !answer_is(&a, (int)(a.tag % 4));
            }
        }
    }
    CHECK(wrong == 0);
    static RegionsPos list[MANY + 10];
    CHECK(chunkstore_list(&g_s, list, MANY + 10, &why) == MANY);
    /* A compaction (nothing much to give back) changes nothing read. */
    CHECK(chunkstore_compact(&g_s, 0.0f) == CHUNKSTORE_QUEUED && chunkstore_flush(&g_s, &why));
    chunkstore_close(&g_s);
    REQUIRE(chunkstore_open(&g_s, folder, GAME, 1, true, &why));
    wrong = 0;
    for (int i = 0; i < MANY; i += 37) {
        CHECK(chunkstore_ask(&g_s, many_x(i), many_z(i), g_buf[0], BUFFER_BYTES, (Uint64)i) == CHUNKSTORE_QUEUED);
        ChunkAnswer a;
        wrong += !next_answer(&a) || !answer_is(&a, i % 4);
    }
    CHECK(wrong == 0);
    chunkstore_close(&g_s);
    CHECK(!g_s.made);
    chunkstore_close(&g_s);   /* safe twice */
}

/* With the thread held: newer replaces older; asks see what waits. */
static void test_held(void)
{
    const char *folder = fresh_folder("test_chunkstore_files", "held");
    SaveWhy why = { { 0 } };
    REQUIRE(chunkstore_open(&g_s, folder, GAME, 1, true, &why));
    CHECK(put_waiting(5, 5, 1) && put_waiting(6, 6, 1) && chunkstore_flush(&g_s, &why));
    chunkstore_hold(&g_s, true);
    CHECK(put_waiting(5, 5, 2) && put_waiting(5, 5, 3) && put_waiting(5, 5, 4));
    CHECK(chunkstore_stats(&g_s).superseded == 2);
    CHECK(chunkstore_remove(&g_s, 6, 6) == CHUNKSTORE_QUEUED);
    ChunkAnswer a;
    CHECK(chunkstore_ask(&g_s, 5, 5, g_buf[0], BUFFER_BYTES, 1) == CHUNKSTORE_ANSWERED);
    CHECK(chunkstore_answer(&g_s, &a) && a.tag == 1 && answer_is(&a, 4));
    CHECK(chunkstore_ask(&g_s, 6, 6, g_buf[1], BUFFER_BYTES, 2) == CHUNKSTORE_ANSWERED);
    CHECK(chunkstore_answer(&g_s, &a) && a.status == REGION_READ_MISSING);
    CHECK(chunkstore_ask(&g_s, 5, 5, g_got, 10, 3) == CHUNKSTORE_ANSWERED);   /* a buffer too small */
    CHECK(chunkstore_answer(&g_s, &a) && a.status == REGION_READ_TOO_SMALL && a.len == want_blob(5, 5, 4));
    CHECK(chunkstore_stats(&g_s).answered_from_queue == 3);
    /* An ask with nothing waiting for that chunk is queued: no answer while held. */
    CHECK(chunkstore_ask(&g_s, 7, 7, g_buf[2], BUFFER_BYTES, 4) == CHUNKSTORE_QUEUED);
    SDL_Delay(20);
    CHECK(!chunkstore_answer(&g_s, &a));
    chunkstore_hold(&g_s, false);
    CHECK(next_answer(&a) && a.tag == 4 && a.status == REGION_READ_MISSING);
    CHECK(chunkstore_flush(&g_s, &why));
    const ChunkStoreStats st = chunkstore_stats(&g_s);
    CHECK(st.regions.written == 3 && st.regions.deleted == 1);   /* 1 + 1 at first, then only version 4 */
    CHECK(chunkstore_ask(&g_s, 5, 5, g_buf[0], BUFFER_BYTES, 5) == CHUNKSTORE_QUEUED);
    CHECK(next_answer(&a) && answer_is(&a, 4));

    /* The queue fills: BUSY, and nothing is changed by the refused call. */
    chunkstore_hold(&g_s, true);
    const size_t len = want_blob(1, 1, 0);
    int queued = 0;
    ChunkStoreResult r = CHUNKSTORE_QUEUED;
    for (; queued < CHUNKSTORE_OPS + 10; queued++) {
        r = chunkstore_put(&g_s, 1000 + queued, 0, g_want, len);
        if (r != CHUNKSTORE_QUEUED) break;
    }
    CHECK(r == CHUNKSTORE_BUSY && queued > 100 && queued <= CHUNKSTORE_OPS);
    ChunkStoreStats busy = chunkstore_stats(&g_s);
    CHECK(busy.ops_waiting == queued && busy.busy == 1 && busy.bytes_waiting >= (size_t)queued * len);
    CHECK(chunkstore_flush(&g_s, &why));   /* lets the thread go */
    CHECK(chunkstore_list(&g_s, NULL, 0, &why) == queued + 1);
    /* The answers waiting are bounded. */
    chunkstore_hold(&g_s, true);
    int asked = 0;
    while (chunkstore_ask(&g_s, -9, -9, g_buf[0], BUFFER_BYTES, 0) == CHUNKSTORE_QUEUED) asked++;
    CHECK(asked == CHUNKSTORE_ANSWERS);
    chunkstore_hold(&g_s, false);
    int got = 0;
    while (got < asked && next_answer(&a)) got += a.status == REGION_READ_MISSING;
    CHECK(got == asked);
    chunkstore_close(&g_s);
}

static void test_files_and_errors(void)
{
    const char *folder = fresh_folder("test_chunkstore_files", "files");
    SaveWhy why = { { 0 } };
    REQUIRE(chunkstore_open(&g_s, folder, GAME, 1, true, &why));
    CHECK(chunkstore_put_file(&g_s, "world.rec", "first", 5) == CHUNKSTORE_QUEUED);
    CHECK(chunkstore_put_file(&g_s, "world.rec", "second", 6) == CHUNKSTORE_QUEUED);
    CHECK(chunkstore_put_file(&g_s, "../escape", "x", 1) == CHUNKSTORE_REFUSED);
    CHECK(chunkstore_flush(&g_s, &why));
    char path[SAVE_PATH_MAX];
    SDL_snprintf(path, sizeof path, "%s/world.rec", folder);
    size_t len = 0;
    char *text = SDL_LoadFile(path, &len);
    CHECK(text != NULL && len == 6 && SDL_memcmp(text, "second", 6) == 0);
    SDL_free(text);
    SDL_snprintf(path, sizeof path, "%s/world.rec.bak", folder);
    text = SDL_LoadFile(path, &len);
    CHECK(text != NULL && len == 5 && SDL_memcmp(text, "first", 5) == 0);
    SDL_free(text);
    chunkstore_close(&g_s);
    /* Another game's region in the folder: a put into it fails on the disk
     * thread, and the next flush says so. */
    Regions other;
    REQUIRE(regions_open(&other, folder, "another-game", 1, true, &why));
    CHECK(regions_write(&other, 3, 3, "x", 1, &why));
    regions_close(&other);
    REQUIRE(chunkstore_open(&g_s, folder, GAME, 1, true, &why));
    CHECK(put_waiting(4, 4, 1));
    CHECK(!chunkstore_flush(&g_s, &why) && SDL_strstr(why.text, "another-game") != NULL);
    CHECK(chunkstore_stats(&g_s).errors == 1 && chunkstore_flush(&g_s, &why));   /* reported once */
    chunkstore_close(&g_s);
    /* Read-only: changes are refused, reads answered. */
    REQUIRE(chunkstore_open(&g_s, folder, GAME, 1, false, &why));
    CHECK(chunkstore_put(&g_s, 1, 1, "x", 1) == CHUNKSTORE_REFUSED && chunkstore_remove(&g_s, 1, 1) == CHUNKSTORE_REFUSED);
    CHECK(chunkstore_put_file(&g_s, "w", "x", 1) == CHUNKSTORE_REFUSED && chunkstore_compact(&g_s, 0.5f) == CHUNKSTORE_REFUSED);
    ChunkAnswer a;
    CHECK(chunkstore_ask(&g_s, 3, 3, g_buf[0], BUFFER_BYTES, 0) == CHUNKSTORE_QUEUED);
    CHECK(next_answer(&a) && a.status == REGION_READ_REFUSED);
    chunkstore_close(&g_s);
    CHECK(chunkstore_put(&g_s, 1, 1, "x", 1) == CHUNKSTORE_REFUSED);   /* closed */
}

int main(void)
{
    savefs_real_syncs(false);   /* the files are dropped by hand, not by a power cut: no need to wait for the disk */
    test_many();
    test_held();
    test_files_and_errors();
    return test_finish();
}
