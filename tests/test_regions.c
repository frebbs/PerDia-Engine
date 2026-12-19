/* =============================================================================
 * tests/test_regions.c: the region store (systems/regions.h), headless
 *
 * Positions: the region and place of every kind of coordinate, from the
 * smallest int to the largest. Blobs written and read back identical:
 * packed and stored, empty, before and after a commit, after the store is
 * closed and opened again, across more regions than are open at once, at
 * negative and huge positions. A region filled, rewritten with larger and
 * smaller blobs, compacted (the file shrinks, nothing changes) and read back;
 * deletes; the list of what is stored. Damage, each found and named while
 * the other chunks still read: a file cut short, a byte flipped in a blob,
 * in the newest index copy (the older copy is used) and in the head (the
 * region is refused, the others read). Refused by name: another game's
 * region, a newer format, a blob from a newer game version, a buffer too
 * small; a read-only store writes nothing. The crash tests are in
 * tests/test_regions_crash.c.
 * ============================================================================= */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "systems/binfile.h"
#include "systems/regions.h"
#include "regions_test_util.h"

static const char *GAME = "test-game";
static Regions g_r;

/* Writes chunk (cx, cz) at 'version'. */
static bool put(Regions *r, int cx, int cz, int version)
{
    SaveWhy why = { { 0 } };
    const size_t len = want_blob(cx, cz, version);
    const bool ok = regions_write(r, cx, cz, g_want, len, &why);
    if (!ok) fprintf(stderr, "write %d %d: %s\n", cx, cz, why.text);
    return ok;
}

/* True when chunk (cx, cz) reads back as 'version' exactly. */
static bool reads_as(Regions *r, int cx, int cz, int version)
{
    const size_t len = want_blob(cx, cz, version);
    SaveWhy why = { { 0 } };
    const RegionRead got = regions_read(r, cx, cz, g_got, sizeof g_got, &why);
    return got.status == REGION_READ_OK && got.len == len && same_bytes(g_got, g_want, len);
}

static RegionReadStatus status_of(Regions *r, int cx, int cz, SaveWhy *why)
{
    return regions_read(r, cx, cz, g_got, sizeof g_got, why).status;
}

static void test_positions(void)
{
    CHECK(regions_region_of(0) == 0 && regions_place_of(0) == 0);
    CHECK(regions_region_of(31) == 0 && regions_place_of(31) == 31);
    CHECK(regions_region_of(32) == 1 && regions_place_of(32) == 0);
    CHECK(regions_region_of(-1) == -1 && regions_place_of(-1) == 31);
    CHECK(regions_region_of(-32) == -1 && regions_place_of(-32) == 0);
    CHECK(regions_region_of(-33) == -2 && regions_place_of(-33) == 31);
    CHECK(regions_region_of(SDL_MAX_SINT32) == SDL_MAX_SINT32 / 32 && regions_place_of(SDL_MAX_SINT32) == 31);
    CHECK(regions_region_of(SDL_MIN_SINT32) == SDL_MIN_SINT32 / 32 && regions_place_of(SDL_MIN_SINT32) == 0);
    for (int c = -100; c <= 100; c++) {
        const int rx = regions_region_of(c), p = regions_place_of(c);
        CHECK(p >= 0 && p < 32 && rx * 32 + p == c);
    }
}

/* The corners of the int range and places round the zero lines. */
static const RegionsPos FAR[] = {
    { SDL_MAX_SINT32, SDL_MAX_SINT32 }, { SDL_MIN_SINT32, SDL_MIN_SINT32 }, { SDL_MIN_SINT32, SDL_MAX_SINT32 },
    { -1, -1 }, { -1, 0 }, { 0, -1 }, { -33, 32 }, { 1000000, -1000000 },
};
enum { FAR_COUNT = sizeof FAR / sizeof FAR[0] };

static void test_round_trip(void)
{
    const char *folder = fresh_folder("test_regions_files", "trip");
    SaveWhy why = { { 0 } };
    REQUIRE(regions_open(&g_r, folder, GAME, 3, true, &why));
    for (int i = 0; i < FAR_COUNT; i++) CHECK(put(&g_r, FAR[i].cx, FAR[i].cz, i));
    /* More regions than are open at once: the oldest are committed and closed. */
    for (int i = 0; i < REGIONS_OPEN_MAX + 6; i++) CHECK(put(&g_r, i * 32 + 5, -i * 32 - 7, 1));
    for (int i = 0; i < FAR_COUNT; i++) CHECK(reads_as(&g_r, FAR[i].cx, FAR[i].cz, i));   /* before a commit */
    /* An empty blob, and bytes that do not compress (stored). */
    CHECK(regions_write(&g_r, 7, 7, "", 0, &why));
    static Uint8 noise[5000];
    for (size_t i = 0; i < sizeof noise; i++) noise[i] = (Uint8)(SDL_rand_bits() >> 5);
    CHECK(regions_write(&g_r, 8, 7, noise, sizeof noise, &why));
    REQUIRE(regions_commit(&g_r, &why));
    RegionRead got = regions_read(&g_r, 7, 7, g_got, sizeof g_got, &why);
    CHECK(got.status == REGION_READ_OK && got.len == 0);
    got = regions_read(&g_r, 8, 7, g_got, sizeof g_got, &why);
    CHECK(got.status == REGION_READ_OK && got.method == COMPRESS_STORED && same_bytes(g_got, noise, sizeof noise));
    got = regions_read(&g_r, FAR[0].cx, FAR[0].cz, g_got, sizeof g_got, &why);
    CHECK(got.method == COMPRESS_LZ4 && got.version == 3);
    CHECK(status_of(&g_r, 9, 9, &why) == REGION_READ_MISSING);
    CHECK(status_of(&g_r, 5000, 5000, &why) == REGION_READ_MISSING);   /* no file there */
    got = regions_read(&g_r, FAR[0].cx, FAR[0].cz, g_got, 100, &why);
    CHECK(got.status == REGION_READ_TOO_SMALL && got.len == want_blob(FAR[0].cx, FAR[0].cz, 0));
    const RegionsStats s = regions_stats(&g_r);
    CHECK(s.written == FAR_COUNT + REGIONS_OPEN_MAX + 6 + 2 && s.stored_written * 3 < s.raw_written && s.bytes_on_disk > 0);
    regions_close(&g_r);
    /* Opened again: everything there, the bytes on disk counted from the folder. */
    REQUIRE(regions_open(&g_r, folder, GAME, 3, true, &why));
    CHECK(regions_stats(&g_r).bytes_on_disk == s.bytes_on_disk);
    for (int i = 0; i < FAR_COUNT; i++) CHECK(reads_as(&g_r, FAR[i].cx, FAR[i].cz, i));
    for (int i = 0; i < REGIONS_OPEN_MAX + 6; i++) CHECK(reads_as(&g_r, i * 32 + 5, -i * 32 - 7, 1));
    static RegionsPos list[64];
    const int n = regions_list(&g_r, list, 64, &why);
    CHECK(n == FAR_COUNT + REGIONS_OPEN_MAX + 6 + 2);
    int found = 0;
    for (int i = 0; i < n && i < 64; i++) found += list[i].cx == SDL_MIN_SINT32 && list[i].cz == SDL_MAX_SINT32;
    CHECK(found == 1);
    CHECK(regions_list(&g_r, NULL, 0, &why) == n);
    regions_close(&g_r);
}

/* One region filled, then rewritten bigger and smaller, deleted in part,
 * compacted, and read back after each step. */
static void test_fill_and_compact(void)
{
    const char *folder = fresh_folder("test_regions_files", "fill");
    SaveWhy why = { { 0 } };
    REQUIRE(regions_open(&g_r, folder, GAME, 1, true, &why));
    static int version[REGION_CHUNKS];
    for (int i = 0; i < REGION_CHUNKS; i++) {
        version[i] = i % 3;
        CHECK(put(&g_r, i % 32 - 32, i / 32, version[i]));   /* region (-1, 0) */
    }
    REQUIRE(regions_commit(&g_r, &why));
    for (int round = 0; round < 3; round++) {
        for (int i = round; i < REGION_CHUNKS; i += 3) {
            version[i] = (round == 1) ? 0 : 200 + round * 100;   /* larger, smaller, larger */
            CHECK(put(&g_r, i % 32 - 32, i / 32, version[i]));
        }
        REQUIRE(regions_commit(&g_r, &why));
    }
    for (int i = 0; i < REGION_CHUNKS; i += 5) {
        CHECK(regions_delete(&g_r, i % 32 - 32, i / 32, &why));
        version[i] = -1;
    }
    REQUIRE(regions_commit(&g_r, &why));
    int bad = 0;
    for (int i = 0; i < REGION_CHUNKS; i++) {
        bad += version[i] < 0 ? status_of(&g_r, i % 32 - 32, i / 32, &why) != REGION_READ_MISSING
                              : !reads_as(&g_r, i % 32 - 32, i / 32, version[i]);
    }
    CHECK(bad == 0);
    const float waste = regions_waste(&g_r, -1, 0);
    const Uint64 before = regions_stats(&g_r).bytes_on_disk;
    CHECK(waste > 0.1f);
    CHECK(regions_compact_all(&g_r, 0.05f, &why) == 1);
    CHECK(regions_waste(&g_r, -1, 0) < 0.001f && regions_stats(&g_r).bytes_on_disk < before);
    regions_close(&g_r);
    REQUIRE(regions_open(&g_r, folder, GAME, 1, true, &why));
    bad = 0;
    for (int i = 0; i < REGION_CHUNKS; i++) {
        bad += version[i] < 0 ? status_of(&g_r, i % 32 - 32, i / 32, &why) != REGION_READ_MISSING
                              : !reads_as(&g_r, i % 32 - 32, i / 32, version[i]);
    }
    CHECK(bad == 0);
    /* Written after compaction: lands after the packed blobs, reads back. */
    CHECK(put(&g_r, -32, 0, 7) && regions_commit(&g_r, &why) && reads_as(&g_r, -32, 0, 7));
    regions_close(&g_r);
}

/* Writes chunks (0..7, 0) at version 1, commits, and closes. */
static const char *small_world(const char *name)
{
    const char *folder = fresh_folder("test_regions_files", name);
    SaveWhy why = { { 0 } };
    if (!regions_open(&g_r, folder, GAME, 2, true, &why)) return folder;
    for (int i = 0; i < 8; i++) (void)put(&g_r, i, 0, 1);
    (void)put(&g_r, 40, 0, 1);   /* region (1, 0), to see it read when (0, 0) is refused */
    (void)regions_commit(&g_r, &why);
    regions_close(&g_r);
    return folder;
}

static void test_damage(void)
{
    SaveWhy why = { { 0 } };
    /* A flipped byte inside the last blob of the file: that chunk is
     * damaged, by name; the rest read. */
    const char *folder = small_world("flip_blob");
    REQUIRE(flip_byte(region_file(folder, 0, 0), -REGION_SECTOR + 100));
    REQUIRE(regions_open(&g_r, folder, GAME, 2, true, &why));
    CHECK(status_of(&g_r, 7, 0, &why) == REGION_READ_DAMAGED && SDL_strstr(why.text, "7 0") != NULL);
    for (int i = 0; i < 7; i++) CHECK(reads_as(&g_r, i, 0, 1));
    CHECK(regions_stats(&g_r).damaged == 1);
    regions_close(&g_r);
    /* The file cut short in its last blob. */
    folder = small_world("cut");
    SaveFile f;
    Uint64 size = 0;
    REQUIRE(savefs_open(&f, region_file(folder, 0, 0), false, &why) && savefs_size(&f, &size, &why));
    CHECK(savefs_truncate(&f, size - 2000, &why));
    savefs_close(&f);
    REQUIRE(regions_open(&g_r, folder, GAME, 2, true, &why));
    CHECK(status_of(&g_r, 7, 0, &why) == REGION_READ_DAMAGED && SDL_strstr(why.text, "cut short") != NULL);
    for (int i = 0; i < 7; i++) CHECK(reads_as(&g_r, i, 0, 1));
    regions_close(&g_r);
    /* A flipped byte in the head: the region is refused, with the reason;
     * it is never written; the other region reads. */
    folder = small_world("flip_head");
    REQUIRE(flip_byte(region_file(folder, 0, 0), 20));
    REQUIRE(regions_open(&g_r, folder, GAME, 2, true, &why));
    CHECK(status_of(&g_r, 3, 0, &why) == REGION_READ_REFUSED && SDL_strstr(why.text, "head") != NULL);
    CHECK(!put(&g_r, 3, 0, 9));
    CHECK(reads_as(&g_r, 40, 0, 1));
    regions_close(&g_r);
}

/* The newest index copy damaged: the older copy is used. Chunks the last
 * commit did not change read as before; those it changed read as they were
 * at the commit before (their old sectors were not reused since). */
static void test_damaged_index(void)
{
    const char *folder = small_world("flip_index");
    SaveWhy why = { { 0 } };
    REQUIRE(regions_open(&g_r, folder, GAME, 2, true, &why));
    for (int i = 0; i < 3; i++) CHECK(put(&g_r, i, 0, 5));
    REQUIRE(regions_commit(&g_r, &why));   /* generation 2, in index copy 0 */
    regions_close(&g_r);
    REQUIRE(flip_byte(region_file(folder, 0, 0), REGION_SECTOR + 32 + 16 * 2 + 1));   /* copy 0, entry 2 */
    REQUIRE(regions_open(&g_r, folder, GAME, 2, true, &why));
    for (int i = 0; i < 3; i++) CHECK(reads_as(&g_r, i, 0, 1));   /* back to the commit before */
    for (int i = 3; i < 8; i++) CHECK(reads_as(&g_r, i, 0, 1));
    CHECK(regions_stats(&g_r).damaged == 1);   /* the damaged copy is counted (and logged) */
    /* Writing on mends it: the next commit goes over the damaged copy. */
    CHECK(put(&g_r, 1, 0, 6) && regions_commit(&g_r, &why));
    regions_close(&g_r);
    REQUIRE(regions_open(&g_r, folder, GAME, 2, true, &why));
    CHECK(reads_as(&g_r, 1, 0, 6) && reads_as(&g_r, 0, 0, 1) && regions_stats(&g_r).damaged == 0);
    regions_close(&g_r);
}

static void test_refusals(void)
{
    SaveWhy why = { { 0 } };
    const char *folder = small_world("other_game");
    REQUIRE(regions_open(&g_r, folder, "another-game", 2, true, &why));
    CHECK(status_of(&g_r, 1, 0, &why) == REGION_READ_REFUSED && SDL_strstr(why.text, "test-game") != NULL);
    CHECK(!put(&g_r, 1, 0, 3));   /* never written over */
    regions_close(&g_r);
    /* A newer game version made the region: refused whole by its head. */
    REQUIRE(regions_open(&g_r, folder, GAME, 1, true, &why));
    CHECK(status_of(&g_r, 1, 0, &why) == REGION_READ_REFUSED && SDL_strstr(why.text, "newer") != NULL);
    regions_close(&g_r);
    /* A blob written by a newer version into an older region: that blob is
     * refused, the others read. */
    REQUIRE(regions_open(&g_r, folder, GAME, 4, true, &why));
    CHECK(put(&g_r, 2, 0, 8));
    regions_close(&g_r);
    REQUIRE(regions_open(&g_r, folder, GAME, 3, true, &why));
    CHECK(status_of(&g_r, 2, 0, &why) == REGION_READ_TOO_NEW && reads_as(&g_r, 1, 0, 1));
    regions_close(&g_r);
    /* A newer format: the head's format raised (and its CRC made again). */
    folder = small_world("newer_format");
    SaveFile f;
    Uint8 head[REGION_SECTOR];
    REQUIRE(savefs_open(&f, region_file(folder, 0, 0), false, &why) && savefs_read_at(&f, 0, head, sizeof head, &why));
    bin_put_u32(head + 16, REGION_FORMAT + 1);
    const size_t n = BIN_HEAD_FIXED + bin_get_u32(head + 56);
    bin_put_u32(head + n, bin_crc32(0, head, n));
    CHECK(savefs_write_at(&f, 0, head, sizeof head, &why));
    savefs_close(&f);
    REQUIRE(regions_open(&g_r, folder, GAME, 2, true, &why));
    CHECK(status_of(&g_r, 1, 0, &why) == REGION_READ_REFUSED && SDL_strstr(why.text, "format") != NULL);
    regions_close(&g_r);
    /* A read-only store reads and never writes. */
    folder = small_world("read_only");
    REQUIRE(regions_open(&g_r, folder, GAME, 2, false, &why));
    CHECK(reads_as(&g_r, 4, 0, 1) && !put(&g_r, 4, 0, 2) && !regions_delete(&g_r, 4, 0, &why));
    CHECK(regions_compact(&g_r, 0, 0, &why) == false && regions_compact_all(&g_r, 0.0f, &why) == -1);
    regions_close(&g_r);
    CHECK(!regions_write(&g_r, 0, 0, "x", 1, &why));   /* closed */
}

int main(void)
{
    savefs_real_syncs(false);   /* the files are dropped by hand, not by a power cut: no need to wait for the disk */
    test_positions();
    test_round_trip();
    test_fill_and_compact();
    test_damage();
    test_damaged_index();
    test_refusals();
    return test_finish();
}
