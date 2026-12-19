/* =============================================================================
 * core/dump_diff.c: the difference of two text dumps (see dump.h)
 *
 * Each dump is cut into its "path = value" lines (notes, starting with '#',
 * and empty lines are passed by). The paths of 'b' go into an index, a hash
 * table of line numbers with open addressing (a full slot sends the search
 * on to the next); then a's lines are looked up there in a's order, and
 * b's lines no line of a matched are listed last. The index is the only
 * allocation, made and freed within the call.
 * ============================================================================= */

#include "core/dump.h"

#include <SDL3/SDL.h>

/* One line of a dump: its path and its value, as pieces of the dump's text
 * (not 0-terminated: 'path_len' and 'value_len' bytes). */
typedef struct DiffLine {
    const char *path;
    size_t      path_len;
    const char *value;
    size_t      value_len;
    bool        matched;   /* b's: a line of a had its path */
} DiffLine;

/* Counts (lines == NULL) or cuts the dump 'text' into its value lines;
 * returns how many. */
static size_t cut_lines(const char *text, DiffLine *lines)
{
    size_t count = 0;
    for (const char *at = text; *at != '\0';) {
        const char *end = SDL_strchr(at, '\n');
        const size_t len = end != NULL ? (size_t)(end - at) : SDL_strlen(at);
        const char *eq = NULL;
        for (size_t i = 0; i + 2 < len; i++) {
            if (at[i] == ' ' && at[i + 1] == '=' && at[i + 2] == ' ') { eq = at + i; break; }
        }
        if (len > 0 && at[0] != '#' && eq != NULL) {
            if (lines != NULL) {
                lines[count] = (DiffLine){ at, (size_t)(eq - at), eq + 3, len - (size_t)(eq - at) - 3, false };
            }
            count++;
        }
        at += len + (end != NULL ? 1 : 0);
    }
    return count;
}

/* FNV-1a of a path, for the index. */
static Uint64 path_hash(const char *path, size_t len)
{
    Uint64 h = DUMP_HASH_START;
    for (size_t i = 0; i < len; i++) {
        h ^= (unsigned char)path[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

static bool same_text(const char *a, size_t a_len, const char *b, size_t b_len)
{
    return a_len == b_len && SDL_memcmp(a, b, a_len) == 0;
}

/* The line of 'b' with the path of 'line', or NULL. 'slots' holds line
 * numbers plus 1 (0: an empty slot); 'mask' is its size less 1. */
static DiffLine *look_up(DiffLine *b, const size_t *slots, size_t mask, const DiffLine *line)
{
    for (size_t s = path_hash(line->path, line->path_len) & mask;; s = (s + 1) & mask) {
        if (slots[s] == 0) return NULL;
        DiffLine *other = &b[slots[s] - 1];
        if (same_text(other->path, other->path_len, line->path, line->path_len)) return other;
    }
}

int dump_diff(const char *a, const char *b, DumpOut out)
{
    const size_t a_count = cut_lines(a, NULL), b_count = cut_lines(b, NULL);
    size_t slot_count = 16;
    while (slot_count < b_count * 2) slot_count *= 2;   /* at most half full: a search ends soon at an empty slot */
    DiffLine *lines = SDL_malloc((a_count + b_count + 1) * sizeof *lines);
    size_t *slots = SDL_calloc(slot_count, sizeof *slots);   /* calloc: every slot starts empty (0) */
    if (lines == NULL || slots == NULL) {
        SDL_free(lines);
        SDL_free(slots);
        return -1;
    }
    DiffLine *la = lines, *lb = lines + a_count;
    (void)cut_lines(a, la);
    (void)cut_lines(b, lb);
    for (size_t i = 0; i < b_count; i++) {
        size_t s = path_hash(lb[i].path, lb[i].path_len) & (slot_count - 1);
        while (slots[s] != 0) s = (s + 1) & (slot_count - 1);
        slots[s] = i + 1;
    }
    int differences = 0;
    for (size_t i = 0; i < a_count; i++) {
        const DiffLine *x = &la[i];
        DiffLine *y = look_up(lb, slots, slot_count - 1, x);
        if (y == NULL) {
            dump_printf(out, "- %.*s = %.*s\n", (int)x->path_len, x->path, (int)x->value_len, x->value);
            differences++;
            continue;
        }
        y->matched = true;
        if (!same_text(x->value, x->value_len, y->value, y->value_len)) {
            dump_printf(out, "%.*s: %.*s -> %.*s\n", (int)x->path_len, x->path, (int)x->value_len, x->value, (int)y->value_len, y->value);
            differences++;
        }
    }
    for (size_t i = 0; i < b_count; i++) {
        if (lb[i].matched) continue;
        dump_printf(out, "+ %.*s = %.*s\n", (int)lb[i].path_len, lb[i].path, (int)lb[i].value_len, lb[i].value);
        differences++;
    }
    SDL_free(lines);
    SDL_free(slots);
    return differences;
}
