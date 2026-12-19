/* =============================================================================
 * tests/test_binfile.c: the binary save files' pieces, headless
 * (core/compress.h, systems/savefs.h, systems/binfile.h)
 *
 * The checksum gives the standard's numbers and png_crc32's. Made-up block
 * columns (systems/chunk_sample.h) pack and unpack to the same bytes, LZ4 and
 * stored; bytes that do not compress are stored; damaged or cut packed bytes
 * are refused, never read past. A head and a file of records read back; a
 * file with ANY one byte changed, and one cut at any length, is refused,
 * with the reason; another kind, another game, a newer format and a newer
 * game version are each refused by name. A whole file written safely keeps
 * a backup that is loaded when the file is damaged, and a write stopped
 * after every one of its operations (whole or torn) always leaves the file,
 * old or new, never missing and never half-written.
 *
 * Files are written beside the test program (SDL_GetBasePath), in a folder
 * of its own: never into the source tree.
 * ============================================================================= */
#include "test_common.h"

#include <SDL3/SDL.h>
#include "core/compress.h"
#include "core/png_write.h"
#include "systems/binfile.h"
#include "systems/chunk_sample.h"
#include "systems/savefs.h"

static const Uint64 SEED = 1234;
static Uint8 g_blob[CHUNK_SAMPLE_MAX];
static Uint8 g_packed[CHUNK_SAMPLE_MAX + CHUNK_SAMPLE_MAX / 200 + 64];
static Uint8 g_back[CHUNK_SAMPLE_MAX];
static CompressState g_state;

/* A path in this test's folder beside the program. */
static const char *here(const char *name)
{
    static char path[SAVE_PATH_MAX];
    const char *base = SDL_GetBasePath();   /* SDL's: not freed */
    SDL_snprintf(path, sizeof path, "%stest_binfile_files/%s", base != NULL ? base : "", name);
    return path;
}

static void test_crc(void)
{
    CHECK(bin_crc32(0, "123456789", 9) == 0xCBF43926u);
    CHECK(bin_crc32(0, NULL, 0) == 0);
    /* The same as the PNG writer's one-nibble-a-step CRC, at every length up
     * to 40 and from pieces. */
    Uint8 bytes[40];
    for (int i = 0; i < 40; i++) bytes[i] = (Uint8)(i * 37 + 11);
    for (size_t n = 0; n <= sizeof bytes; n++) CHECK(bin_crc32(0, bytes, n) == png_crc32(0, bytes, n));
    CHECK(bin_crc32(bin_crc32(0, bytes, 13), bytes + 13, 27) == bin_crc32(0, bytes, 40));
}

static void test_compress(void)
{
    CHECK(compress_bound(1000) >= 1000 + 1000 / 255 + 16);
    for (int i = 0; i < 12; i++) {
        const size_t len = chunk_sample_blob(SEED, i * 7 - 40, i * 3 - 9, i * 10, g_blob, sizeof g_blob);
        REQUIRE(len > 0 && compress_bound(len) <= sizeof g_packed);
        CompressMethod used = COMPRESS_METHODS;
        const size_t n = compress_pack(COMPRESS_LZ4, &g_state, g_blob, len, g_packed, sizeof g_packed, &used);
        CHECK(n > 0 && n < len / 2 && used == COMPRESS_LZ4);   /* block columns pack well */
        SDL_memset(g_back, 0xAB, len);
        CHECK(compress_unpack(used, g_packed, n, g_back, len) && same_bytes(g_back, g_blob, len));
        CHECK(!compress_unpack(used, g_packed, n, g_back, len - 1));    /* another length is refused */
        CHECK(!compress_unpack(used, g_packed, n - 3, g_back, len));    /* so is a cut */
        CHECK(!compress_unpack(7, g_packed, n, g_back, len));           /* and an unknown method */
        const size_t s = compress_pack(COMPRESS_STORED, NULL, g_blob, len, g_packed, sizeof g_packed, &used);
        CHECK(s == len && used == COMPRESS_STORED && compress_unpack(COMPRESS_STORED, g_packed, s, g_back, len));
    }
    /* Bytes with no pattern do not get smaller: they are stored. */
    for (size_t i = 0; i < 4096; i++) g_blob[i] = (Uint8)(SDL_rand_bits() >> 3);
    CompressMethod used = COMPRESS_LZ4;
    CHECK(compress_pack(COMPRESS_LZ4, &g_state, g_blob, 4096, g_packed, sizeof g_packed, &used) == 4096 && used == COMPRESS_STORED);
    CHECK(compress_pack(COMPRESS_LZ4, &g_state, g_blob, 4096, g_packed, 100, &used) == 0);   /* no room */
    /* Damaged LZ4 bytes are refused or unpack to something, never past the end. */
    const size_t len = chunk_sample_blob(SEED, 3, 3, 0, g_blob, sizeof g_blob);
    const size_t n = compress_pack(COMPRESS_LZ4, &g_state, g_blob, len, g_packed, sizeof g_packed, &used);
    for (size_t at = 0; at < n; at += 97) {
        g_packed[at] ^= 0x5Au;
        (void)compress_unpack(COMPRESS_LZ4, g_packed, n, g_back, len);   /* ASan watches the bounds */
        g_packed[at] ^= 0x5Au;
    }
    CHECK(SDL_strcmp(compress_method_name(COMPRESS_LZ4), "lz4") == 0 && SDL_strcmp(compress_method_name(9), "unknown") == 0);
}

static const BinExpect WANT = { "TESTREC", 2, "test-game", 5 };

/* A file of three records in 'out'; returns its length. */
static size_t make_file(Uint8 *out, size_t cap, Uint32 format, const char *game, Uint32 version, const char *kind)
{
    BinHead h;
    bin_head_init(&h, kind, format, game, version);
    h.extra_len = 3;
    h.extra[0] = 7;
    h.extra[1] = 8;
    h.extra[2] = 9;
    const size_t len = chunk_sample_blob(SEED, -5, 2, 0, g_blob, sizeof g_blob);
    BinWriter w;
    bin_begin(&w, out, cap, &h);
    bin_record(&w, "ONE ", "hello", 5, COMPRESS_STORED, NULL);
    bin_record(&w, "COLS", g_blob, len, COMPRESS_LZ4, &g_state);
    bin_record(&w, "NONE", NULL, 0, COMPRESS_LZ4, &g_state);
    return bin_end(&w);
}

static void test_records(void)
{
    static Uint8 file[CHUNK_SAMPLE_MAX];
    const size_t len = make_file(file, sizeof file, 2, "test-game", 5, "TESTREC");
    REQUIRE(len > 0 && len < 60000);
    BinReader r;
    SaveWhy why = { { 0 } };
    REQUIRE(bin_verify(&r, file, len, &WANT, &why) == BIN_OK);
    CHECK(r.head.extra_len == 3 && r.head.extra[2] == 9 && r.head.game_version == 5);
    BinRecord rec;
    REQUIRE(bin_next(&r, &rec));
    CHECK(SDL_strcmp(rec.tag, "ONE ") == 0 && rec.raw_len == 5 && rec.method == COMPRESS_STORED);
    REQUIRE(bin_next(&r, &rec));
    CHECK(SDL_strcmp(rec.tag, "COLS") == 0 && rec.method == COMPRESS_LZ4 && rec.stored_len < rec.raw_len);
    REQUIRE(rec.raw_len <= sizeof g_back);
    CHECK(bin_unpack(&rec, g_back) && same_bytes(g_back, g_blob, rec.raw_len));
    REQUIRE(bin_next(&r, &rec));
    CHECK(rec.raw_len == 0 && !bin_next(&r, &rec));
    CHECK(bin_find(&r, "COLS", &rec) && !bin_find(&r, "XXXX", &rec));

    /* Any one byte changed: refused (a CRC-32 finds every change of one byte). */
    int refused = 0;
    for (size_t at = 0; at < len; at++) {
        file[at] ^= 0x01u;
        refused += bin_verify(&r, file, len, &WANT, NULL) != BIN_OK;
        file[at] ^= 0x01u;
    }
    CHECK(refused == (int)len);
    /* Cut at any length: refused. */
    int cut = 0;
    for (size_t n = 0; n < len; n++) cut += bin_verify(&r, file, n, &WANT, NULL) != BIN_OK;
    CHECK(cut == (int)len);
    file[len - 30] ^= 0xFFu;
    CHECK(bin_verify(&r, file, len, &WANT, &why) == BIN_DAMAGED);
    CHECK(SDL_strstr(why.text, "record") != NULL);   /* the record is named */
    file[len - 30] ^= 0xFFu;
}

static void test_refusals(void)
{
    static Uint8 file[CHUNK_SAMPLE_MAX];
    BinReader r;
    SaveWhy why = { { 0 } };
    size_t len = make_file(file, sizeof file, 3, "test-game", 5, "TESTREC");
    CHECK(bin_verify(&r, file, len, &WANT, &why) == BIN_TOO_NEW && SDL_strstr(why.text, "newer") != NULL);
    len = make_file(file, sizeof file, 2, "other-game", 5, "TESTREC");
    CHECK(bin_verify(&r, file, len, &WANT, &why) == BIN_OTHER_GAME && SDL_strstr(why.text, "other-game") != NULL);
    len = make_file(file, sizeof file, 2, "test-game", 6, "TESTREC");
    CHECK(bin_verify(&r, file, len, &WANT, &why) == BIN_GAME_TOO_NEW);
    len = make_file(file, sizeof file, 2, "test-game", 4, "TESTREC");   /* older: read */
    CHECK(bin_verify(&r, file, len, &WANT, &why) == BIN_OK && r.head.game_version == 4);
    len = make_file(file, sizeof file, 1, "test-game", 5, "REGION");
    CHECK(bin_verify(&r, file, len, &WANT, &why) == BIN_WRONG_KIND && SDL_strstr(why.text, "REGION") != NULL);
    CHECK(bin_verify(&r, (const Uint8 *)"key = value\n", 12, &WANT, &why) == BIN_NOT_OURS);
    CHECK(SDL_strcmp(bin_status_name(BIN_OTHER_GAME), "another game's") == 0);
    Uint8 head[BIN_HEAD_MAX];
    BinHead h, back;
    bin_head_init(&h, "A-VERY-LONG-KIND", 1, "g", 1);   /* cut to 8 letters */
    size_t head_len = 0;
    const size_t n = bin_head_write(&h, head);
    const BinExpect want = { "A-VERY-L", 1, "g", 1 };
    CHECK(n == BIN_HEAD_FIXED + 4 && bin_head_read(head, n, &want, &back, &head_len, NULL) == BIN_OK && head_len == n);
}

/* A whole file: bin_load reads it; a damaged one gives way to its backup. */
static void test_whole_files(void)
{
    static Uint8 one[CHUNK_SAMPLE_MAX], two[CHUNK_SAMPLE_MAX];
    SaveWhy why = { { 0 } };
    char dir[SAVE_PATH_MAX];
    REQUIRE(savefs_dir_of(here("x"), dir, sizeof dir));
    REQUIRE(savefs_make_dir(dir, &why));
    const char *path = here("whole.rec");
    char keep[SAVE_PATH_MAX];
    SDL_strlcpy(keep, path, sizeof keep);
    (void)savefs_remove(keep, NULL);
    const size_t len1 = make_file(one, sizeof one, 2, "test-game", 4, "TESTREC");
    const size_t len2 = make_file(two, sizeof two, 2, "test-game", 5, "TESTREC");
    REQUIRE(savefs_write_whole(keep, one, len1, true, &why));
    REQUIRE(savefs_write_whole(keep, two, len2, true, &why));
    BinReader r;
    Uint8 *bytes = NULL;
    bool from_backup = true;
    CHECK(bin_load(keep, 1u << 20, &WANT, &r, &bytes, &from_backup, &why) == BIN_OK && !from_backup && r.head.game_version == 5);
    SDL_free(bytes);
    /* Damage the newest: the one before it is loaded, and the reason kept. */
    SaveFile f;
    REQUIRE(savefs_open(&f, keep, false, &why));
    const Uint8 junk[4] = { 1, 2, 3, 4 };
    CHECK(savefs_write_at(&f, 300, junk, sizeof junk, &why));
    savefs_close(&f);
    CHECK(bin_load(keep, 1u << 20, &WANT, &r, &bytes, &from_backup, &why) == BIN_OK && from_backup && r.head.game_version == 4);
    CHECK(SDL_strstr(why.text, "damaged") != NULL);
    SDL_free(bytes);
    /* Too big for the limit given: refused, nothing allocated. */
    CHECK(bin_load(keep, 100, &WANT, &r, &bytes, &from_backup, &why) != BIN_OK && bytes == NULL);
    CHECK(bin_load(here("none.rec"), 1u << 20, &WANT, &r, &bytes, &from_backup, &why) == BIN_MISSING);

    /* A write stopped after each of its operations, whole or torn: the file
     * is always there and always verifies, as the old one or the new. */
    int stops = 0;
    for (int torn = 0; torn < 2; torn++) {
        for (int n = 0; n < 12; n++) {
            REQUIRE(savefs_write_whole(keep, one, len1, true, &why));
            savefs_fault_after(n, torn != 0);
            const bool done = savefs_write_whole(keep, two, len2, true, &why);
            const bool hit = savefs_fault_hit();
            savefs_fault_after(-1, false);
            stops += hit;
            CHECK(done != hit);   /* a refused operation is reported as a failure */
            CHECK(bin_load(keep, 1u << 20, &WANT, &r, &bytes, &from_backup, &why) == BIN_OK && !from_backup);
            CHECK(r.head.game_version == (done ? 5u : 4u) || (hit && r.head.game_version == 5u));
            SDL_free(bytes);
        }
    }
    CHECK(stops >= 12);   /* the stops landed inside the write */
}

static void test_paths(void)
{
    char out[64];
    CHECK(savefs_dir_of("a/b/c.region", out, sizeof out) && SDL_strcmp(out, "a/b") == 0);
    CHECK(savefs_dir_of("c.region", out, sizeof out) && SDL_strcmp(out, ".") == 0);
    CHECK(savefs_dir_of("/c", out, sizeof out) && SDL_strcmp(out, "/") == 0);
    CHECK(!savefs_dir_of("abcdef/g", out, 4));
    SaveFile f;
    SaveWhy why = { { 0 } };
    CHECK(!savefs_open(&f, here("no/such/folder/x"), false, &why) && f.fd == -1 && why.text[0] != '\0');
}

int main(void)
{
    test_crc();
    test_compress();
    test_records();
    test_refusals();
    test_whole_files();
    test_paths();
    return test_finish();
}
