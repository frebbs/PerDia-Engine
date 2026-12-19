/* =============================================================================
 * tests/test_snapshot.c: snapshots (systems/snapshot.h), with no window
 *
 * The pure half is tested on buffers in memory: a round trip of several
 * blocks, the zero-run encoding's cost on an empty pool and its bound on
 * random data, set refusals, and every kind of damage (a flipped byte in each
 * region, every truncation, an extra byte, another key, another version,
 * another layout, an older format, a hostile run length), each of which
 * must leave the blocks exactly as they were; a block saved by its live
 * size (systems/snapshot.h, "LIVE SIZE"). The file half is tested in a folder of its own beside
 * the test program, and once with no path, as an unattended run has.
 * ============================================================================= */

#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "core/paths.h"
#include "systems/snapshot.h"
#include "test_common.h"

enum { GAME_VERSION = 3, BIG = 200000, MAX_BYTES = 4096 };

/* A world of four kinds of data, so that every block shape is covered. */
typedef struct Thing { int id; float x, y; char tag[8]; } Thing;
typedef struct Mini {
    int     count;
    float   speed;
    Thing   boss;
    Thing   pool[16];
    Uint8   flags[40];
} Mini;

static void fill(Mini *m)
{
    SDL_memset(m, 0, sizeof *m);
    m->count = 7;
    m->speed = 3.25f;
    m->boss = (Thing){ 42, 1.5f, -2.5f, "boss" };
    for (int i = 0; i < 16; i += 5) m->pool[i] = (Thing){ i + 1, (float)i, 0.5f, "p" };
    m->flags[3] = 1;
    m->flags[39] = 255;
}

static void build(SnapSet *s, Mini *m, Uint64 key)
{
    snap_set_begin(s, GAME_VERSION, key);
    CHECK(snap_set_add(s, "count", &m->count, sizeof m->count));
    CHECK(snap_set_add(s, "speed", &m->speed, sizeof m->speed));
    CHECK(snap_set_add(s, "boss", &m->boss, sizeof m->boss));
    CHECK(snap_set_add(s, "pool", m->pool, sizeof m->pool));
    CHECK(snap_set_add(s, "flags", m->flags, sizeof m->flags));
}

static Uint8 g_bytes[MAX_BYTES];

static void test_round_trip(void)
{
    Mini a, b;
    fill(&a);
    SnapSet sa, sb;
    build(&sa, &a, snap_key("level1", 6));
    const size_t n = snap_encode(&sa, g_bytes, sizeof g_bytes);
    CHECK(n > 0 && n <= snap_set_bound(&sa));
    CHECK(snap_set_bound(&sa) <= sizeof g_bytes);

    SDL_memset(&b, 0x5A, sizeof b);   /* anything: decoding replaces it all */
    build(&sb, &b, snap_key("level1", 6));
    CHECK(snap_decode(&sb, g_bytes, n) == SNAP_OK);
    CHECK(b.count == 7 && b.speed == 3.25f && b.boss.id == 42 && b.boss.y == -2.5f);
    CHECK(same_bytes(b.pool, a.pool, sizeof a.pool) && same_bytes(b.flags, a.flags, sizeof a.flags));

    /* Encoding is a function of the bytes: twice gives the same. */
    Uint8 again[MAX_BYTES];
    CHECK(snap_encode(&sa, again, sizeof again) == n && memcmp(again, g_bytes, n) == 0);

    /* A buffer one byte short is refused (0), never overrun. */
    CHECK(snap_encode(&sa, again, n - 1) == 0);
    CHECK(snap_encode(&sa, again, 0) == 0);
    SnapSet empty;
    snap_set_begin(&empty, 1, 0);
    CHECK(snap_encode(&empty, again, sizeof again) == 0 && snap_set_bound(&empty) == 0);
}

/* A mostly-zero block costs little; a full-random one stays within the bound. */
static void test_sizes(void)
{
    static Uint8 big[BIG];
    static Uint8 out[BIG * 2];
    big[17] = 9;
    big[BIG - 1] = 1;
    SnapSet s;
    snap_set_begin(&s, 1, 5);
    CHECK(snap_set_add(&s, "pool", big, sizeof big));
    const size_t n = snap_encode(&s, out, sizeof out);
    CHECK(n > 0 && n < 100);
    printf("  a %d byte block, two bytes set: %zu bytes encoded (%d to 1)\n", BIG, n, (int)((size_t)BIG / n));
    static Uint8 back[BIG];
    SnapSet t;
    snap_set_begin(&t, 1, 5);
    CHECK(snap_set_add(&t, "pool", back, sizeof back));
    CHECK(snap_decode(&t, out, n) == SNAP_OK && memcmp(back, big, sizeof big) == 0);

    /* Random bytes, and the worst case for the zeros: 0 between every other byte. */
    for (int pass = 0; pass < 2; pass++) {
        Uint64 x = 88172645463325252ull;
        for (int i = 0; i < BIG; i++) {
            x ^= x << 13; x ^= x >> 7; x ^= x << 17;   /* a small xorshift: any bytes will do */
            big[i] = pass == 0 ? (Uint8)(x >> 24) : (i % 2 == 0 ? 0 : (Uint8)(1 + (x >> 24) % 255));
        }
        const size_t m = snap_encode(&s, out, sizeof out);
        CHECK(m > 0 && m <= snap_set_bound(&s));
        SDL_memset(back, 0, sizeof back);
        CHECK(snap_decode(&t, out, m) == SNAP_OK && memcmp(back, big, sizeof big) == 0);
        CHECK(snap_encode(&s, out, snap_set_bound(&s)) == m);   /* a buffer of the bound's size always suffices */
    }
    /* A lone zero and a zero at the very end (the smallest runs). */
    Uint8 tiny[3] = { 0, 5, 0 }, tiny_back[3] = { 1, 1, 1 };
    SnapSet a, b;
    snap_set_begin(&a, 1, 0);
    snap_set_begin(&b, 1, 0);
    CHECK(snap_set_add(&a, "t", tiny, sizeof tiny) && snap_set_add(&b, "t", tiny_back, sizeof tiny_back));
    const size_t k = snap_encode(&a, out, snap_set_bound(&a));
    CHECK(k > 0 && snap_decode(&b, out, k) == SNAP_OK && memcmp(tiny, tiny_back, 3) == 0);
}

static void test_set_refusals(void)
{
    SnapSet s;
    int v = 0;
    snap_set_begin(&s, 1, 0);
    CHECK(snap_set_add(&s, "a.b-C_9", &v, sizeof v));
    CHECK(!snap_set_add(&s, "a.b-C_9", &v, sizeof v));   /* duplicate */
    CHECK(!snap_set_add(&s, "", &v, sizeof v));
    CHECK(!snap_set_add(&s, NULL, &v, sizeof v));
    CHECK(!snap_set_add(&s, "has space", &v, sizeof v));
    CHECK(!snap_set_add(&s, "slash/", &v, sizeof v));
    CHECK(!snap_set_add(&s, "abcdefghijklmnopqrstuvwx", &v, sizeof v));   /* 24 characters: one too many */
    CHECK(snap_set_add(&s, "abcdefghijklmnopqrstuvw", &v, sizeof v));     /* 23: fits */
    CHECK(!snap_set_add(&s, "nodata", NULL, sizeof v));
    CHECK(!snap_set_add(&s, "nosize", &v, 0));
    CHECK(!snap_set_add(&s, "huge", &v, (size_t)1 << 31));
    CHECK(s.count == 2);   /* the refusals changed nothing */
    for (int i = s.count; i < SNAP_BLOCKS_MAX; i++) {
        char name[16];
        snprintf(name, sizeof name, "b%d", i);
        CHECK(snap_set_add(&s, name, &v, sizeof v));
    }
    CHECK(s.count == SNAP_BLOCKS_MAX && !snap_set_add(&s, "one_more", &v, sizeof v));
    SnapSet t;
    snap_set_begin(&t, -5, 1);
    CHECK(t.version == 0 && t.count == 0 && t.key == 1);
}

/* A copy of the blocks' bytes, to prove a refused decode changed none. */
static void snapshot_of(const Mini *m, Mini *copy) { *copy = *m; }

/* Decodes 'bytes' into a world made of 0x77 bytes and says what came back;
 * on anything but OK the world must still be all 0x77. */
static SnapStatus decode_untouched(const SnapSet *proto, const Uint8 *bytes, size_t len, bool *untouched)
{
    Mini m, keep;
    SDL_memset(&m, 0x77, sizeof m);
    snapshot_of(&m, &keep);
    SnapSet s = *proto;   /* same names and sizes, pointing at 'm' instead */
    s.blocks[0].data = &m.count;
    s.blocks[1].data = &m.speed;
    s.blocks[2].data = &m.boss;
    s.blocks[3].data = m.pool;
    s.blocks[4].data = m.flags;
    const SnapStatus st = snap_decode(&s, bytes, len);
    *untouched = same_bytes(&m, &keep, sizeof m);
    return st;
}

static void test_damage(void)
{
    Mini a;
    fill(&a);
    SnapSet s;
    build(&s, &a, 99);
    const size_t n = snap_encode(&s, g_bytes, sizeof g_bytes);
    REQUIRE(n > 0);
    bool same;
    CHECK(decode_untouched(&s, g_bytes, n, &same) == SNAP_OK && !same);

    /* One flipped byte, anywhere: never OK, and the blocks never touched. (A byte
     * of data that is flipped to another still fails: the block's CRC.) */
    Uint8 bad[MAX_BYTES];
    int not_ok = 0;
    for (size_t i = 0; i < n; i++) {
        memcpy(bad, g_bytes, n);
        bad[i] ^= 0x01;
        const SnapStatus st = decode_untouched(&s, bad, n, &same);
        if (st != SNAP_OK) not_ok++;
        CHECK(same);
    }
    CHECK(not_ok == (int)n);
    /* The same for every one of the 255 other values at some positions: header, a name, a size, data, a CRC. */
    const size_t spots[] = { 0, 5, 9, 14, 21, 25, 29, 33, 34, 40, 45, n / 2, n - 5, n - 1 };
    for (size_t k = 0; k < sizeof spots / sizeof spots[0]; k++) {
        for (int v = 0; v < 256; v++) {
            if (g_bytes[spots[k]] == (Uint8)v) continue;
            memcpy(bad, g_bytes, n);
            bad[spots[k]] = (Uint8)v;
            CHECK(decode_untouched(&s, bad, n, &same) != SNAP_OK && same);
        }
    }

    /* Every truncation, and one byte too many. */
    for (size_t len = 0; len < n; len++) {
        CHECK(decode_untouched(&s, g_bytes, len, &same) == SNAP_DAMAGED && same);
    }
    memcpy(bad, g_bytes, n);
    bad[n] = 0;
    CHECK(decode_untouched(&s, bad, n + 1, &same) == SNAP_DAMAGED && same);
    CHECK(snap_decode(&s, NULL, 10) == SNAP_DAMAGED);
    CHECK(snap_decode(&s, g_bytes, 0) == SNAP_DAMAGED);
}

/* Writes the header's CRC-32 again (the zip one, bit by bit: apart from the
 * engine's, so the test does not trust what it tests). */
static void fix_header_crc(Uint8 *p)
{
    Uint32 c = 0xFFFFFFFFu;
    for (int i = 0; i < 28; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    c = ~c;
    for (int i = 0; i < 4; i++) p[28 + i] = (Uint8)(c >> (8 * i));
}

static void test_key_version_layout(void)
{
    Mini a;
    fill(&a);
    SnapSet s;
    build(&s, &a, 1);
    const size_t n = snap_encode(&s, g_bytes, sizeof g_bytes);
    REQUIRE(n > 0);
    bool same;

    SnapSet other = s;   /* another key: another level */
    other.key = 2;
    CHECK(decode_untouched(&other, g_bytes, n, &same) == SNAP_MISMATCH && same);

    other = s;           /* a newer game reads an older snapshot: fine */
    other.version = GAME_VERSION + 1;
    CHECK(decode_untouched(&other, g_bytes, n, &same) == SNAP_OK && !same);
    other.version = GAME_VERSION - 1;   /* an older game meets a newer snapshot */
    CHECK(decode_untouched(&other, g_bytes, n, &same) == SNAP_TOO_NEW && same);

    other = s;           /* a block of another size, another name, another order */
    other.blocks[0].size = 8;
    CHECK(decode_untouched(&other, g_bytes, n, &same) == SNAP_MISMATCH && same);
    other = s;
    SDL_memcpy(other.blocks[3].name, "poof", 5);
    CHECK(decode_untouched(&other, g_bytes, n, &same) == SNAP_MISMATCH && same);
    other = s;
    const SnapBlock t = other.blocks[1];
    other.blocks[1] = other.blocks[2];
    other.blocks[2] = t;
    CHECK(decode_untouched(&other, g_bytes, n, &same) == SNAP_MISMATCH && same);

    /* More or fewer blocks in the set than in the stream. */
    int extra = 0;
    SnapSet more = s;
    CHECK(snap_set_add(&more, "extra", &extra, sizeof extra));
    CHECK(decode_untouched(&more, g_bytes, n, &same) == SNAP_MISMATCH && same);
    SnapSet fewer = s;
    fewer.count--;
    CHECK(decode_untouched(&fewer, g_bytes, n, &same) == SNAP_MISMATCH && same);
    SnapSet none;
    snap_set_begin(&none, GAME_VERSION, 1);
    CHECK(snap_decode(&none, g_bytes, n) == SNAP_MISMATCH);

    /* A newer FORMAT (with a sound header CRC, as a newer engine would write it). */
    Uint8 newer[MAX_BYTES];
    memcpy(newer, g_bytes, n);
    newer[4] = SNAP_FORMAT + 1;
    fix_header_crc(newer);
    CHECK(decode_untouched(&s, newer, n, &same) == SNAP_TOO_NEW && same);
    /* An OLDER format (1, before a block had a live size): another layout, refused. */
    memcpy(newer, g_bytes, n);
    newer[4] = SNAP_FORMAT - 1;
    fix_header_crc(newer);
    CHECK(decode_untouched(&s, newer, n, &same) == SNAP_MISMATCH && same);
    CHECK(decode_untouched(&s, g_bytes, n, &same) == SNAP_OK);   /* and the hand CRC was right: unflipped bytes pass */
}

/* A pool filled from the front, saved by its live size: only the slots in
 * use are written and counted by the bound, and a decode puts them back and
 * zeros the rest, whatever the pool held, and whatever live size the set
 * that decodes it has. */
static void test_live(void)
{
    enum { SLOTS = 1000 };
    static Thing pool[SLOTS], back[SLOTS];
    int count = 3;
    for (int i = 0; i < SLOTS; i++) pool[i] = (Thing){ i + 1, (float)i, -1.0f, "slot" };   /* every slot non-zero */
    SnapSet s;
    snap_set_begin(&s, 1, 5);
    CHECK(snap_set_add(&s, "count", &count, sizeof count));
    CHECK(snap_set_add_live(&s, "pool", pool, sizeof pool, (size_t)count * sizeof pool[0]));
    const size_t bound = snap_set_bound(&s);
    CHECK(bound < 3 * sizeof pool[0] * 2 + 200);   /* three slots' worth, not a thousand */
    const size_t n = snap_encode(&s, g_bytes, sizeof g_bytes);
    CHECK(n > 0 && n <= bound);

    /* Decoded into a pool full of something else, and a set whose own live
     * size is another (it is the encoder's): three slots back, zeros after. */
    int count_back = 0;
    SDL_memset(back, 0x6B, sizeof back);
    SnapSet t;
    snap_set_begin(&t, 1, 5);
    CHECK(snap_set_add(&t, "count", &count_back, sizeof count_back));
    CHECK(snap_set_add_live(&t, "pool", back, sizeof back, 0));
    CHECK(snap_decode(&t, g_bytes, n) == SNAP_OK && count_back == 3);
    CHECK(same_bytes(back, pool, 3 * sizeof pool[0]));
    bool zeros = true;
    for (size_t i = 3 * sizeof pool[0]; i < sizeof back; i++) zeros = zeros && ((const Uint8 *)back)[i] == 0;
    CHECK(zeros);
    /* The same bytes decode into a set that says the whole pool is live. */
    snap_set_begin(&t, 1, 5);
    CHECK(snap_set_add(&t, "count", &count_back, sizeof count_back));
    CHECK(snap_set_add(&t, "pool", back, sizeof back));
    CHECK(snap_decode(&t, g_bytes, n) == SNAP_OK);
    /* Its layout is still the whole size: a pool of another size is refused. */
    snap_set_begin(&t, 1, 5);
    CHECK(snap_set_add(&t, "count", &count_back, sizeof count_back));
    CHECK(snap_set_add_live(&t, "pool", back, sizeof back - sizeof back[0], 0));
    CHECK(snap_decode(&t, g_bytes, n) == SNAP_MISMATCH);

    /* Nothing live: the block comes back all zeros. */
    snap_set_begin(&s, 1, 5);
    CHECK(snap_set_add_live(&s, "pool", pool, sizeof pool, 0));
    const size_t empty = snap_encode(&s, g_bytes, sizeof g_bytes);
    CHECK(empty > 0 && empty <= snap_set_bound(&s));
    SDL_memset(back, 0x6B, sizeof back);
    snap_set_begin(&t, 1, 5);
    CHECK(snap_set_add(&t, "pool", back, sizeof back));
    CHECK(snap_decode(&t, g_bytes, empty) == SNAP_OK && back[0].id == 0 && back[SLOTS - 1].id == 0);

    /* More live than the block: refused, the set unchanged. */
    snap_set_begin(&s, 1, 5);
    CHECK(!snap_set_add_live(&s, "pool", pool, sizeof pool, sizeof pool + 1) && s.count == 0);
    CHECK(snap_set_add_live(&s, "pool", pool, sizeof pool, sizeof pool) && s.count == 1);   /* all of it: fine */
}

/* A hostile stream: a zero-run count that would write far past its block, a
 * count that is cut short, a run of nothing, bytes after the end. Built by
 * hand with sound CRCs, so only the run itself is wrong. */
static void test_hostile(void)
{
    Uint8 raw[16] = { 1, 2, 3 };
    SnapSet s;
    snap_set_begin(&s, 1, 0);
    CHECK(snap_set_add(&s, "d", raw, sizeof raw));
    Uint8 good[256];
    const size_t n = snap_encode(&s, good, sizeof good);
    REQUIRE(n > 0);
    /* good: header 32, name len 1, 'd', size 4, live 4, enc_len 4, data (1 2 3 0 13), crc 4 */
    const size_t enc_at = 32 + 1 + 1 + 4 + 4 + 4;
    CHECK(good[enc_at] == 1 && good[enc_at + 3] == 0 && good[enc_at + 4] == 13);

    /* Each attack replaces the encoded bytes (and so the encoded length and the
     * stream's total, with the header's CRC made again), keeping the block's
     * own CRC, so only the walk can catch it. */
    static const struct { Uint8 bytes[6]; size_t len; } attacks[] = {
        { { 1, 2, 3, 0, 0xFF, 0x7F }, 6 },   /* 16383 zeros in a 16 byte block */
        { { 1, 2, 3, 0, 0xFF, 0xFF }, 6 },   /* a count cut short: its last byte says "more" */
        { { 1, 2, 3, 0, 0x80, 0x00 }, 6 },   /* a run of nothing, written long */
        { { 1, 2, 3, 0, 0x00, 0x00 }, 5 },   /* a zero with no count at all */
        { { 1, 2, 3, 0, 14, 0 }, 5 },        /* 14 zeros: one too many (3 + 14 = 17) */
    };
    for (size_t k = 0; k < sizeof attacks / sizeof attacks[0]; k++) {
        Uint8 evil[256];
        memcpy(evil, good, n);
        const size_t len = attacks[k].len;
        Uint8 crc[4];
        memcpy(crc, good + enc_at + 5, 4);   /* the good stream's block CRC */
        evil[enc_at - 4] = (Uint8)len;
        memcpy(evil + enc_at, attacks[k].bytes, len);
        memcpy(evil + enc_at + len, crc, 4);
        const size_t total = enc_at + len + 4;
        evil[24] = (Uint8)total;
        fix_header_crc(evil);
        Uint8 keep[16] = { 9, 9, 9, 9 };
        SnapSet t;
        snap_set_begin(&t, 1, 0);
        CHECK(snap_set_add(&t, "d", keep, sizeof keep));
        CHECK(snap_decode(&t, evil, total) == SNAP_DAMAGED);
        CHECK(keep[0] == 9 && keep[1] == 9 && keep[2] == 9 && keep[3] == 9);
    }
    /* The unattacked stream, rebuilt the same way, still decodes: the harness is sound. */
    Uint8 keep[16];
    SnapSet t;
    snap_set_begin(&t, 1, 0);
    CHECK(snap_set_add(&t, "d", keep, sizeof keep));
    CHECK(snap_decode(&t, good, n) == SNAP_OK && memcmp(keep, raw, sizeof raw) == 0);
}

static void test_keys(void)
{
    CHECK(snap_key("", 0) == 0xCBF29CE484222325ull);               /* FNV-1a's offset basis */
    CHECK(snap_key("a", 1) == 0xAF63DC4C8601EC8Cull);              /* its published value for "a" */
    CHECK(snap_key("foobar", 6) == 0x85944171F73967E8ull);
    CHECK(snap_key_add(snap_key("foo", 3), "bar", 3) == snap_key("foobar", 6));
    CHECK(snap_key("ab", 2) != snap_key("ba", 2));
}

static void test_files(void)
{
    char folder[1024];
    REQUIRE(asset_path(folder, sizeof folder, "test_snapshot_folder"));
    REQUIRE(SDL_CreateDirectory(folder));
    char path[1100];
    snprintf(path, sizeof path, "%s/world.snap", folder);
    CHECK(snap_delete_file(path));   /* left from an earlier run, or never there: fine */

    Mini a, b;
    fill(&a);
    SnapSet sa, sb;
    build(&sa, &a, 7);
    const size_t n = snap_encode(&sa, g_bytes, sizeof g_bytes);
    REQUIRE(n > 0);
    Uint8 back[MAX_BYTES];
    CHECK(snap_load_file(path, back, sizeof back) == 0);   /* no file */
    CHECK(snap_save_file(path, g_bytes, n));
    CHECK(snap_load_file(path, back, sizeof back) == n && memcmp(back, g_bytes, n) == 0);
    SDL_memset(&b, 0, sizeof b);
    build(&sb, &b, 7);
    CHECK(snap_decode(&sb, back, n) == SNAP_OK && b.count == 7 && b.boss.id == 42);

    CHECK(snap_load_file(path, back, n - 1) == 0);         /* too small: never half-read */
    CHECK(snap_load_file(path, back, n) == n);             /* exactly big enough */
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    CHECK(!SDL_GetPathInfo(tmp, NULL));                    /* no .tmp left behind */
    CHECK(snap_save_file(path, g_bytes, n / 2));           /* a second save replaces the first */
    CHECK(snap_load_file(path, back, sizeof back) == n / 2);
    CHECK(snap_delete_file(path) && snap_load_file(path, back, sizeof back) == 0);
    CHECK(snap_delete_file(path));                         /* already gone: still fine */

    /* An unattended run: no path, nothing touched, quietly. */
    CHECK(!snap_save_file(NULL, g_bytes, n) && !snap_save_file("", g_bytes, n));
    CHECK(snap_load_file(NULL, back, sizeof back) == 0 && snap_load_file("", back, sizeof back) == 0);
    CHECK(!snap_delete_file(NULL) && !snap_delete_file(""));
    CHECK(SDL_RemovePath(folder));
}

int main(void)
{
    printf("test_snapshot\n");
    test_round_trip();
    test_sizes();
    test_set_refusals();
    test_damage();
    test_key_version_layout();
    test_live();
    test_hostile();
    test_keys();
    test_files();
    return test_finish();
}
