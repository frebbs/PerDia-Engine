/* =============================================================================
 * ui/ui_style_file.c: a UiStyle read from text and written as text (see ui.h)
 *
 * The look of an interface is data: lines of "name = value", one for each
 * field of UiStyle. This file is the reader (ui_style_parse), the file
 * form of it (ui_style_load) and the writer (ui_style_write).
 *
 * ONE TABLE says what the fields are: each row holds a field's name, its
 * kind (a face, a number, a colour, yes / no), WHERE it is in the struct
 * and the range its number may have. 'offsetof(UiStyle, accent)' is how
 * many bytes into a UiStyle the field 'accent' starts; adding that to the
 * address of a style gives the address of its accent, whichever field the
 * row names. So the reader and the writer are each one loop over the
 * table, and a new field is one new row.
 *
 * NOTHING IS HALF-APPLIED: the reader works on a copy of the style and
 * only writes it back when every line was taken.
 *
 * Numbers are read with strtof, which rounds a decimal to the nearest
 * float exactly as the compiler does for a literal: "0.55" in a file and
 * 0.55f in C are the same four bytes. They are written with nine
 * significant digits, enough to tell any two floats apart.
 * ============================================================================= */

#include "ui/ui.h"

#include <stddef.h>   /* offsetof, size_t */
#include <stdio.h>    /* snprintf */
#include <stdlib.h>   /* strtof */
#include <SDL3/SDL.h>

/* What a field holds. */
typedef enum FieldKind { FIELD_FACE, FIELD_NUMBER, FIELD_COLOR, FIELD_BOOL } FieldKind;

/* One row of the table. 'offset' is in bytes from the start of a UiStyle. */
typedef struct Field {
    const char *name;
    FieldKind   kind;
    size_t      offset;
    float       min, max;   /* a NUMBER's range (both ends allowed) */
} Field;

/* A colour's red, green and blue may go above 1 (a style drawn in the
 * scene blooms more the brighter it is); its alpha may not. */
static const float COLOR_MAX = 4.0f;

#define NUMBER(field, min, max) { #field, FIELD_NUMBER, offsetof(UiStyle, field), min, max }
#define COLOR(field)            { #field, FIELD_COLOR, offsetof(UiStyle, field), 0.0f, 0.0f }
/* '#field' turns the macro's argument into a string: the name in a file IS
 * the field's name in ui.h. The order is the struct's. */
static const Field FIELDS[] = {
    { "face", FIELD_FACE, offsetof(UiStyle, face), 0.0f, 0.0f },
    NUMBER(text_body, 1.0f, 200.0f),
    NUMBER(text_small, 1.0f, 200.0f),
    NUMBER(text_heading, 1.0f, 200.0f),
    NUMBER(text_title, 1.0f, 200.0f),
    COLOR(text),
    COLOR(dim),
    COLOR(heading),
    COLOR(value),
    COLOR(accent),
    COLOR(warn),
    COLOR(panel),
    COLOR(panel_edge),
    COLOR(focus),
    COLOR(bar_fill),
    COLOR(bar_back),
    NUMBER(panel_opacity, 0.0f, 1.0f),
    NUMBER(padding, 0.0f, 200.0f),
    NUMBER(row_gap, 0.0f, 100.0f),
    NUMBER(edge_width, 0.0f, 20.0f),
    NUMBER(large_scale, 1.0f, 3.0f),
    NUMBER(panel_radius, 0.0f, 100.0f),
    NUMBER(shadow, 0.0f, 1.0f),
    { "in_scene", FIELD_BOOL, offsetof(UiStyle, in_scene), 0.0f, 0.0f },
    { "title_bold", FIELD_BOOL, offsetof(UiStyle, title_bold), 0.0f, 0.0f },
};
#undef NUMBER
#undef COLOR
enum { FIELD_COUNT = sizeof FIELDS / sizeof FIELDS[0] };   /* bytes of the table / bytes of one row */

/* One bit a field says "this name was already given": 25 fields fit a
 * Uint32, and the bit after them is 'base'. The build stops if a field is
 * added past what the mask can hold. */
_Static_assert(FIELD_COUNT < 31, "the 'seen' mask is a Uint32: one bit a field and one for 'base'");
#define SEEN_BASE (1u << 31)

/* The faces' names, in UiFace's order. */
static const char *const FACE_NAMES[] = { "vector_display", "vector_reading", "real", "real_bold", "vector_round" };
enum { FACE_COUNT = sizeof FACE_NAMES / sizeof FACE_NAMES[0] };

/* The longest line taken, bytes with its '\0': a line is copied here so it
 * can be cut into a name and a value (the text itself is const). */
enum { LINE_MAX_BYTES = 200 };

/* ---- Reading: small pieces ---------------------------------------------------- */

/* The address of the field 'f' names inside '*style'. A 'char *' may point
 * at any byte of any object, so the sum is done in chars; the caller casts
 * the result to the field's real type. */
static void *field_at(UiStyle *style, const Field *f)
{
    return (char *)style + f->offset;
}

/* Moves '*text' past spaces and tabs, and cuts the same off its end (a
 * '\r' too: a file saved on Windows). 'text' points into a line buffer the
 * caller owns and may write to. */
static char *trim(char *text)
{
    while (*text == ' ' || *text == '\t') text++;
    size_t length = SDL_strlen(text);
    while (length > 0 && (text[length - 1] == ' ' || text[length - 1] == '\t' || text[length - 1] == '\r')) length--;
    text[length] = '\0';
    return text;
}

/* One number from '*text', which is moved past it and the blanks after it.
 * False if there is none there, or it is not finite. */
static bool read_number(const char **text, float *out)
{
    char *end = NULL;
    const float v = strtof(*text, &end);   /* 'end' is set to the first byte that is not part of the number */
    if (end == *text || v != v || v > 1e30f || v < -1e30f) return false;   /* v != v: only "not a number" differs from itself */
    while (*end == ' ' || *end == '\t') end++;
    *text = end;
    *out = v;
    return true;
}

/* The value of one hexadecimal digit, or -1. */
static int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* "#rrggbb" or "#rrggbbaa": two digits a part, 00..ff as 0..1. */
static bool read_hex_color(const char *text, Color *out)
{
    const size_t digits = SDL_strlen(text + 1);
    if (digits != 6 && digits != 8) return false;
    float part[4] = { 0.0f, 0.0f, 0.0f, 1.0f };   /* alpha is 1 when it is not given */
    for (size_t i = 0; i < digits / 2; i++) {
        const int high = hex_digit(text[1 + i * 2]), low = hex_digit(text[2 + i * 2]);
        if (high < 0 || low < 0) return false;
        part[i] = (float)(high * 16 + low) / 255.0f;
    }
    *out = (Color){ part[0], part[1], part[2], part[3] };
    return true;
}

/* A colour: hexadecimal, or three or four numbers. */
static bool read_color(const char *text, Color *out)
{
    if (text[0] == '#') return read_hex_color(text, out);
    float part[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    int count = 0;
    while (*text != '\0') {
        if (count == 4 || !read_number(&text, &part[count])) return false;
        count++;
    }
    if (count < 3) return false;
    for (int i = 0; i < 3; i++) {
        if (part[i] < 0.0f || part[i] > COLOR_MAX) return false;
    }
    if (part[3] < 0.0f || part[3] > 1.0f) return false;
    *out = (Color){ part[0], part[1], part[2], part[3] };
    return true;
}

/* yes / no, in the three spellings people try. */
static bool read_bool(const char *text, bool *out)
{
    static const char *const YES[] = { "yes", "true", "on" }, *const NO[] = { "no", "false", "off" };
    for (int i = 0; i < 3; i++) {
        if (SDL_strcmp(text, YES[i]) == 0) { *out = true; return true; }
        if (SDL_strcmp(text, NO[i]) == 0) { *out = false; return true; }
    }
    return false;
}

/* Writes "line N: <what> '<word>'" to the caller's error array, if there
 * is one, and returns false, so a refusal is one 'return refuse(...)'. */
static bool refuse(char *error, size_t error_size, int line, const char *what, const char *word)
{
    if (error != NULL && error_size > 0) snprintf(error, error_size, "line %d: %s '%s'", line, what, word);
    return false;
}

/* Puts 'value' into the field 'f' of '*style'. False if it is no value of
 * that kind, or out of range. */
static bool set_field(UiStyle *style, const Field *f, const char *value)
{
    switch (f->kind) {
    case FIELD_FACE:
        for (int i = 0; i < FACE_COUNT; i++) {
            if (SDL_strcmp(value, FACE_NAMES[i]) == 0) {
                *(UiFace *)field_at(style, f) = (UiFace)i;
                return true;
            }
        }
        return false;
    case FIELD_NUMBER: {
        float v = 0.0f;
        if (!read_number(&value, &v) || *value != '\0' || v < f->min || v > f->max) return false;
        *(float *)field_at(style, f) = v;
        return true;
    }
    case FIELD_COLOR:
        return read_color(value, (Color *)field_at(style, f));
    case FIELD_BOOL:
        return read_bool(value, (bool *)field_at(style, f));
    }
    return false;
}

/* Cuts a comment off 'line': from a '#' to the end. On purpose: a '#' that
 * is the first thing after the '=' starts a colour, not a comment. */
static void cut_comment(char *line)
{
    bool value_starts = false;   /* the '=' was passed and nothing but blanks since */
    for (char *c = line; *c != '\0'; c++) {
        if (*c == '#' && !value_starts) {
            *c = '\0';
            return;
        }
        if (*c == '=') value_starts = true;
        else if (*c != ' ' && *c != '\t') value_starts = false;
    }
}

/* One line (already copied, so it may be cut up) applied to '*work'.
 * '*seen' holds a bit for every name taken so far. */
static bool parse_line(UiStyle *work, char *line, Uint32 *seen, int number, char *error, size_t error_size)
{
    cut_comment(line);
    char *name = trim(line);
    if (name[0] == '\0') return true;   /* empty, or only a comment */
    char *equals = SDL_strchr(name, '=');
    if (equals == NULL) return refuse(error, error_size, number, "no '=' in", name);
    *equals = '\0';                     /* the line is now two strings: the name, and the value after it */
    name = trim(name);
    const char *value = trim(equals + 1);
    if (value[0] == '\0') return refuse(error, error_size, number, "no value for", name);

    if (SDL_strcmp(name, "base") == 0) {
        if (*seen != 0u) return refuse(error, error_size, number, "not the first line:", name);
        if (SDL_strcmp(value, "neon") == 0) *work = ui_style_neon();
        else if (SDL_strcmp(value, "clean") == 0) *work = ui_style_clean();
        else if (SDL_strcmp(value, "holo") == 0) *work = ui_style_holo();
        else return refuse(error, error_size, number, "unknown base", value);
        *seen |= SEEN_BASE;
        return true;
    }
    for (int i = 0; i < FIELD_COUNT; i++) {
        if (SDL_strcmp(name, FIELDS[i].name) != 0) continue;
        if ((*seen & (1u << i)) != 0u) return refuse(error, error_size, number, "repeated name", name);
        *seen |= 1u << i;
        if (!set_field(work, &FIELDS[i], value)) return refuse(error, error_size, number, "bad value", value);
        return true;
    }
    return refuse(error, error_size, number, "unknown name", name);
}

/* ---- Reading ------------------------------------------------------------------ */

bool ui_style_parse(UiStyle *style, const char *text, char *error, size_t error_size)
{
    UiStyle work = *style;   /* a copy: '*style' is only written at the very end */
    Uint32 seen = 0u;
    int number = 0;
    for (const char *at = text != NULL ? text : ""; *at != '\0';) {
        number++;
        const char *end = at;
        while (*end != '\0' && *end != '\n') end++;
        const size_t length = (size_t)(end - at);   /* two pointers into one array subtract to a count of chars */
        char line[LINE_MAX_BYTES];
        if (length >= sizeof line) return refuse(error, error_size, number, "a line longer than the reader takes:", "...");
        SDL_memcpy(line, at, length);
        line[length] = '\0';
        if (!parse_line(&work, line, &seen, number, error, error_size)) return false;
        at = *end == '\n' ? end + 1 : end;
    }
    *style = work;
    if (error != NULL && error_size > 0) error[0] = '\0';
    return true;
}

bool ui_style_load(UiStyle *style, const char *path, char *error, size_t error_size)
{
    /* SDL_LoadFile allocates the whole file with a '\0' after it and hands
     * the block over: it is ours until SDL_free. */
    char *text = (char *)SDL_LoadFile(path, NULL);
    if (text == NULL) {
        if (error != NULL && error_size > 0) snprintf(error, error_size, "cannot read '%s': %s", path, SDL_GetError());
        return false;
    }
    const bool ok = ui_style_parse(style, text, error, error_size);
    SDL_free(text);
    return ok;
}

/* ---- Writing ------------------------------------------------------------------ */

/* One field as its line. 'style' is only read: the cast drops the 'const'
 * for field_at, and nothing is written through it. */
static int write_field(const UiStyle *style, const Field *f, char *out, size_t size)
{
    const void *at = field_at((UiStyle *)style, f);
    switch (f->kind) {
    case FIELD_FACE: {
        const int face = (int)*(const UiFace *)at;
        return snprintf(out, size, "%s = %s\n", f->name, FACE_NAMES[SDL_clamp(face, 0, FACE_COUNT - 1)]);
    }
    case FIELD_NUMBER:
        return snprintf(out, size, "%s = %.9g\n", f->name, (double)*(const float *)at);
    case FIELD_COLOR: {
        const Color *c = at;
        return snprintf(out, size, "%s = %.9g %.9g %.9g %.9g\n", f->name, (double)c->r, (double)c->g, (double)c->b, (double)c->a);
    }
    case FIELD_BOOL:
        return snprintf(out, size, "%s = %s\n", f->name, *(const bool *)at ? "yes" : "no");
    }
    return 0;
}

size_t ui_style_write(const UiStyle *style, char *out, size_t size)
{
    size_t total = 0;
    if (out != NULL && size > 0) out[0] = '\0';
    for (int i = 0; i < FIELD_COUNT; i++) {
        /* What is left of the caller's array (none: snprintf then only counts). */
        const size_t left = (out != NULL && total < size) ? size - total : 0;
        const int wrote = write_field(style, &FIELDS[i], left > 0 ? out + total : NULL, left);
        if (wrote > 0) total += (size_t)wrote;
    }
    return total;
}
