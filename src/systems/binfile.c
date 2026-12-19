/* =============================================================================
 * systems/binfile.c: heads, records and the checksum of systems/binfile.h
 * ============================================================================= */
#include "systems/binfile.h"

#include <SDL3/SDL.h>

static const Uint8 MAGIC[8] = { 'P', 'E', 'R', 'D', 'I', 'A', 0x1A, 0x0A };
static const char END_TAG[4] = { 'E', 'N', 'D', ' ' };

/* ---- CRC-32, eight bytes a step ("slicing by eight") ------------------------------
 * The plain CRC takes one byte a step through one table of 256. Eight tables
 * let it take eight bytes a step: table k holds what a byte does to the CRC
 * after k more zero bytes have passed, so the eight lookups can be made at
 * once and folded with XOR. About eight times the speed for 8 KB of tables,
 * made once (the first call; SDL_InitState makes that safe from any thread). */
static Uint32 g_crc[8][256];
static SDL_InitState g_crc_init;

static void crc_tables(void)
{
    if (!SDL_ShouldInit(&g_crc_init)) return;
    for (Uint32 i = 0; i < 256; i++) {
        Uint32 c = i;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;   /* the reflected polynomial */
        g_crc[0][i] = c;
    }
    for (Uint32 i = 0; i < 256; i++) {
        for (int t = 1; t < 8; t++) g_crc[t][i] = (g_crc[t - 1][i] >> 8) ^ g_crc[0][g_crc[t - 1][i] & 0xFFu];
    }
    SDL_SetInitialized(&g_crc_init, true);
}

Uint32 bin_crc32(Uint32 crc, const void *bytes, size_t len)
{
    crc_tables();
    const Uint8 *p = bytes;
    crc = ~crc;
    while (len >= 8) {
        /* The first four bytes folded into the CRC, the next four as they are
         * (built byte by byte: the same on any machine's byte order). */
        const Uint32 a = crc ^ bin_get_u32(p), b = bin_get_u32(p + 4);
        crc = g_crc[7][a & 0xFFu] ^ g_crc[6][(a >> 8) & 0xFFu] ^ g_crc[5][(a >> 16) & 0xFFu] ^ g_crc[4][a >> 24] ^
              g_crc[3][b & 0xFFu] ^ g_crc[2][(b >> 8) & 0xFFu] ^ g_crc[1][(b >> 16) & 0xFFu] ^ g_crc[0][b >> 24];
        p += 8;
        len -= 8;
    }
    while (len-- > 0) crc = (crc >> 8) ^ g_crc[0][(crc ^ *p++) & 0xFFu];
    return ~crc;
}

const char *bin_status_name(BinStatus s)
{
    switch (s) {
    case BIN_OK:           return "ok";
    case BIN_MISSING:      return "missing";
    case BIN_NOT_OURS:     return "not a save of this engine";
    case BIN_WRONG_KIND:   return "the wrong kind of save";
    case BIN_TOO_NEW:      return "a newer format";
    case BIN_OTHER_GAME:   return "another game's";
    case BIN_GAME_TOO_NEW: return "a newer version of the game";
    case BIN_DAMAGED:      return "damaged";
    case BIN_CUT_SHORT:    return "cut short";
    case BIN_IO:           return "unreadable";
    case BIN_MISMATCH:     return "does not fit";
    }
    return "unknown";
}

/* ---- The head ---------------------------------------------------------------------- */

void bin_head_init(BinHead *h, const char *kind, Uint32 format, const char *game, Uint32 game_version)
{
    SDL_zerop(h);
    SDL_strlcpy(h->kind, kind, sizeof h->kind);
    SDL_strlcpy(h->game, game, sizeof h->game);
    h->format = format;
    h->game_version = game_version;
}

size_t bin_head_write(const BinHead *h, Uint8 *out)
{
    const Uint32 extra = SDL_min(h->extra_len, (Uint32)BIN_EXTRA_MAX);
    SDL_memset(out, 0, BIN_HEAD_FIXED);
    SDL_memcpy(out, MAGIC, sizeof MAGIC);
    SDL_memcpy(out + 8, h->kind, SDL_strlen(h->kind));       /* at most 8: the rest stays 0 */
    bin_put_u32(out + 16, h->format);
    bin_put_u32(out + 20, h->game_version);
    SDL_memcpy(out + 24, h->game, SDL_strlen(h->game));      /* at most 32 */
    bin_put_u32(out + 56, extra);
    SDL_memcpy(out + BIN_HEAD_FIXED, h->extra, extra);
    const size_t n = BIN_HEAD_FIXED + extra;
    bin_put_u32(out + n, bin_crc32(0, out, n));
    return n + 4;
}

/* Copies a 0-padded field of 'n' bytes into a 0-terminated string. */
static void padded_text(char *dst, const Uint8 *src, size_t n)
{
    SDL_memcpy(dst, src, n);
    dst[n] = '\0';
}

BinStatus bin_head_read(const Uint8 *p, size_t len, const BinExpect *want, BinHead *h, size_t *head_len, SaveWhy *why)
{
    SDL_zerop(h);
    if (len < 8 || SDL_memcmp(p, MAGIC, sizeof MAGIC) != 0) {
        savefs_why(why, "not a binary save (no magic)");
        return len < 8 ? BIN_CUT_SHORT : BIN_NOT_OURS;
    }
    if (len < BIN_HEAD_FIXED + 4) {
        savefs_why(why, "the head is cut short");
        return BIN_CUT_SHORT;
    }
    const Uint32 extra = bin_get_u32(p + 56);
    if (extra > BIN_EXTRA_MAX) {
        savefs_why(why, "the head is damaged (its length)");
        return BIN_DAMAGED;
    }
    const size_t n = BIN_HEAD_FIXED + extra;
    if (len < n + 4) {
        savefs_why(why, "the head is cut short");
        return BIN_CUT_SHORT;
    }
    if (bin_crc32(0, p, n) != bin_get_u32(p + n)) {
        savefs_why(why, "the head is damaged (its checksum)");
        return BIN_DAMAGED;
    }
    padded_text(h->kind, p + 8, BIN_KIND_BYTES);
    h->format = bin_get_u32(p + 16);
    h->game_version = bin_get_u32(p + 20);
    padded_text(h->game, p + 24, BIN_GAME_BYTES);
    h->extra_len = extra;
    SDL_memcpy(h->extra, p + BIN_HEAD_FIXED, extra);
    *head_len = n + 4;
    /* What it is, then whose, then how new: the first reason that applies. */
    if (SDL_strcmp(h->kind, want->kind) != 0) {
        savefs_why(why, "a %s, not a %s", h->kind, want->kind);
        return BIN_WRONG_KIND;
    }
    if (h->format > want->format) {
        savefs_why(why, "%s format %u, newer than the %u this build reads", h->kind, (unsigned)h->format, (unsigned)want->format);
        return BIN_TOO_NEW;
    }
    if (SDL_strcmp(h->game, want->game) != 0) {
        savefs_why(why, "written by the game \"%s\", not \"%s\"", h->game, want->game);
        return BIN_OTHER_GAME;
    }
    if (h->game_version > want->game_version) {
        savefs_why(why, "written by version %u of the game, newer than this one (%u)", (unsigned)h->game_version,
                   (unsigned)want->game_version);
        return BIN_GAME_TOO_NEW;
    }
    return BIN_OK;
}

/* ---- Records ------------------------------------------------------------------------- */

size_t bin_file_bound(int records, size_t raw)
{
    /* Each record at worst: its head and its bytes stored, or LZ4's bound
     * (which is above stored); and the END record. */
    return BIN_HEAD_MAX + (size_t)(records + 1) * (BIN_RECORD_HEAD + 16) + compress_bound(raw) + raw / 255;
}

void bin_begin(BinWriter *w, Uint8 *out, size_t cap, const BinHead *h)
{
    w->out = out;
    w->cap = cap;
    w->ok = cap >= BIN_HEAD_MAX;
    w->len = w->ok ? bin_head_write(h, out) : 0;
}

/* A record's 24 bytes at 'p' (see the header). */
static void record_head(Uint8 *p, const char *tag, int method, size_t stored, size_t raw, Uint32 crc)
{
    SDL_memcpy(p, tag, 4);
    p[4] = (Uint8)method;
    p[5] = p[6] = p[7] = 0;
    bin_put_u32(p + 8, (Uint32)stored);
    bin_put_u32(p + 12, (Uint32)raw);
    bin_put_u32(p + 16, crc);
    bin_put_u32(p + 20, bin_crc32(0, p, 20));
}

void bin_record(BinWriter *w, const char *tag, const void *bytes, size_t len, CompressMethod method, CompressState *state)
{
    if (!w->ok || w->cap - w->len < BIN_RECORD_HEAD || len > (size_t)COMPRESS_INPUT_MAX) {
        w->ok = false;
        return;
    }
    Uint8 *at = w->out + w->len;
    CompressMethod used = COMPRESS_STORED;
    const size_t room = w->cap - w->len - BIN_RECORD_HEAD;
    const size_t stored = compress_pack(method, state, bytes, len, at + BIN_RECORD_HEAD, room, &used);
    if (stored == 0 && len > 0) {
        w->ok = false;
        return;
    }
    record_head(at, tag, used, stored, len, bin_crc32(0, at + BIN_RECORD_HEAD, stored));
    w->len += BIN_RECORD_HEAD + stored;
}

size_t bin_end(BinWriter *w)
{
    if (!w->ok || w->cap - w->len < BIN_RECORD_HEAD) return 0;
    record_head(w->out + w->len, END_TAG, COMPRESS_STORED, 0, 0, bin_crc32(0, NULL, 0));
    w->len += BIN_RECORD_HEAD;
    return w->len;
}

/* Reads the record head at r->at into 'rec', checking it; no move. */
static BinStatus read_record(const BinReader *r, BinRecord *rec, int index, SaveWhy *why)
{
    const Uint8 *p = r->bytes + r->at;
    if (r->len - r->at < BIN_RECORD_HEAD) {
        savefs_why(why, "cut short before record %d", index);
        return BIN_CUT_SHORT;
    }
    padded_text(rec->tag, p, 4);
    if (bin_crc32(0, p, 20) != bin_get_u32(p + 20)) {
        savefs_why(why, "record %d is damaged (its head's checksum)", index);
        return BIN_DAMAGED;
    }
    rec->method = p[4];
    rec->stored_len = bin_get_u32(p + 8);
    rec->raw_len = bin_get_u32(p + 12);
    rec->stored = p + BIN_RECORD_HEAD;
    if (rec->stored_len > r->len - r->at - BIN_RECORD_HEAD) {
        savefs_why(why, "record %d (%s) is cut short", index, rec->tag);
        return BIN_CUT_SHORT;
    }
    if (bin_crc32(0, rec->stored, rec->stored_len) != bin_get_u32(p + 16)) {
        savefs_why(why, "record %d (%s) is damaged (its checksum)", index, rec->tag);
        return BIN_DAMAGED;
    }
    if (rec->method >= COMPRESS_METHODS || rec->raw_len > (size_t)COMPRESS_INPUT_MAX) {
        savefs_why(why, "record %d (%s) is damaged (method %d, %zu bytes)", index, rec->tag, rec->method, rec->raw_len);
        return BIN_DAMAGED;
    }
    return BIN_OK;
}

BinStatus bin_verify(BinReader *r, const Uint8 *bytes, size_t len, const BinExpect *want, SaveWhy *why)
{
    SDL_zerop(r);
    size_t head_len = 0;
    BinHead h;
    const BinStatus s = bin_head_read(bytes, len, want, &h, &head_len, why);
    if (s != BIN_OK) return s;
    BinReader probe = { bytes, len, head_len, h };
    for (int i = 0;; i++) {
        BinRecord rec;
        const BinStatus rs = read_record(&probe, &rec, i, why);
        if (rs != BIN_OK) return rs;
        probe.at += BIN_RECORD_HEAD + rec.stored_len;
        if (SDL_memcmp(rec.tag, END_TAG, 4) == 0) {
            if (probe.at != len) {
                savefs_why(why, "%zu bytes after the end", len - probe.at);
                return BIN_DAMAGED;
            }
            break;
        }
    }
    *r = (BinReader){ bytes, len, head_len, h };
    return BIN_OK;
}

bool bin_next(BinReader *r, BinRecord *rec)
{
    if (read_record(r, rec, 0, NULL) != BIN_OK || SDL_memcmp(rec->tag, END_TAG, 4) == 0) return false;
    r->at += BIN_RECORD_HEAD + rec->stored_len;
    return true;
}

bool bin_find(BinReader *r, const char *tag, BinRecord *rec)
{
    BinReader from = *r;
    from.at = BIN_HEAD_FIXED + r->head.extra_len + 4;
    while (bin_next(&from, rec)) {
        if (SDL_memcmp(rec->tag, tag, 4) == 0) return true;
    }
    return false;
}

bool bin_unpack(const BinRecord *rec, void *dst)
{
    return compress_unpack(rec->method, rec->stored, rec->stored_len, dst, rec->raw_len);
}

/* Loads and verifies one file; BIN_MISSING when it is not there. */
static BinStatus load_one(const char *path, size_t max, const BinExpect *want, BinReader *r, Uint8 **bytes, SaveWhy *why)
{
    *bytes = NULL;
    if (!savefs_exists(path)) {
        savefs_why(why, "%s: missing", path);
        return BIN_MISSING;
    }
    size_t len = 0;
    if (!savefs_load(path, max, bytes, &len, why)) return BIN_IO;
    SaveWhy inner = { { 0 } };
    const BinStatus s = bin_verify(r, *bytes, len, want, &inner);
    if (s != BIN_OK) {
        savefs_why(why, "%s: %s", path, inner.text);
        SDL_free(*bytes);
        *bytes = NULL;
    }
    return s;
}

BinStatus bin_load(const char *path, size_t max, const BinExpect *want, BinReader *r, Uint8 **bytes,
                   bool *from_backup, SaveWhy *why)
{
    *from_backup = false;
    const BinStatus s = load_one(path, max, want, r, bytes, why);
    /* Only a file that is missing, damaged or cut short falls back: one that
     * is another game's or too new is refused as it is (its backup would be
     * the same game's, an older version of the same refusal). */
    if (s != BIN_MISSING && s != BIN_DAMAGED && s != BIN_CUT_SHORT && s != BIN_IO) return s;
    char bak[SAVE_PATH_MAX];
    if (SDL_snprintf(bak, sizeof bak, "%s.bak", path) >= (int)sizeof bak) return s;
    SaveWhy second = { { 0 } };
    const BinStatus b = load_one(bak, max, want, r, bytes, &second);
    if (b != BIN_OK) return s;   /* the first reason stands */
    *from_backup = true;
    return BIN_OK;
}
