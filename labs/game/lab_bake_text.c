/* =============================================================================
 * game/lab_bake_text.c: the BAKE TEXT lab, a text file baked into the program
 *
 * What it shows: perdia_bake_text (CMakeLists.txt, tools/bake_text.cmake).
 * labs/data/bake_lab.txt is listed in labs/game.cmake's
 * PERDIA_GAME_BAKE_TEXT, so the BUILD turns it into a C array,
 * 'lab_bake_text' with its 'lab_bake_text_size' (the header
 * "baked/lab_bake_text.c" in the build folder). The lab never opens the
 * file: at its start it counts the array's bytes and lines and a checksum
 * of them, and it shows the text, quotes and backslashes as they are.
 * Edit the file and build again: the new words are on screen.
 *
 * Controls: FIRE scrolls on a page (back to the top after the end), ALT
 * scrolls back, the wheel a line at a time. The bot taps FIRE.
 *
 * The state holds no pointer: the text is the program's own static data,
 * and the lines are kept as offsets into it.
 *
 * "baked/lab_bake_text.c" is not in the source tree: the build writes it
 * (and its .c) into <build>/labs/generated/baked/ from
 * labs/data/bake_lab.txt, because labs/game.cmake lists that file in
 * PERDIA_GAME_BAKE_TEXT. 'lab_bake_text' is then an ordinary array of the
 * program's, 'const char lab_bake_text[]', ending in a '\0'.
 *
 * The vector font (render/font.h) draws every printable ASCII character,
 * quotes, backslash and brackets included, so the text reads as it is.
 * ============================================================================= */

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "game/lab_tick.h"
#include "game/lab.h"
#include "game/labs_run.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "baked/lab_bake_text.h"   /* lab_bake_text, lab_bake_text_size: written by the build */
#include "core/config.h"         /* GAME_WIDTH */
#include "render/font.h"
#include "render/neon.h"

enum { LAB_BAKE_MAX_LINES = 128 };   /* lines of the text the lab can show; more are counted, not shown */

typedef struct LabBakeText {
    int    size;                              /* the baked text's bytes (lab_bake_text_size) */
    Uint32 checksum;                          /* FNV-1a of those bytes, counted at the start */
    int    lines;                             /* its lines (the last one may have no '\n') */
    int    shown;                             /* of those, how many have an offset below (at most LAB_BAKE_MAX_LINES) */
    int    line_start[LAB_BAKE_MAX_LINES];    /* where each line starts: an offset into lab_bake_text */
    int    top;                               /* the line the view is scrolling to */
    float  scroll, prev_scroll;               /* the line at the top of the view, smoothly following 'top' */
    int    pages;                             /* how many times FIRE or ALT turned a page (the tests read it) */
} LabBakeText;

/* The checksum the lab shows: 32-bit FNV-1a of 'size' bytes at 'bytes'
 * (the tests count it again over the file on disk). */
static Uint32 lab_bake_text_checksum(const char *bytes, size_t size);

/* Starts the lab: counts the baked text's bytes, lines and checksum. */
static void lab_bake_text_start(LabBakeText *s, Uint64 seed);

/* One tick: FIRE, ALT and the wheel move 'top'; the view glides to it. */
static void lab_bake_text_update(LabBakeText *s, const LabTick *t);

/* The text in a window of lines, its numbers under it and a line of help. */
static void lab_bake_text_draw(const LabBakeText *s, Renderer *r, float alpha, float time);

/* Taps FIRE every two seconds. */
static void lab_bake_text_bot(const LabBakeText *s, Input *in, Uint64 tick);

/* The lab's numbers: screen units, lines and seconds. */
static const float TEXT_X      = 180.0f;   /* the text's left edge */
static const float TEXT_Y      = 170.0f;   /* the first line's top */
static const float TEXT_SIZE   = 24.0f;    /* a letter's height; a character is as wide (the font's advance) */
static const float LINE_STEP   = 40.0f;    /* from one line's top to the next */
static const int   VIEW_LINES  = 16;       /* lines in the window */
static const int   PAGE_LINES  = 8;        /* lines a FIRE or an ALT scrolls */
static const float GLIDE_RATE  = 8.0f;     /* how fast the view follows: the share of the gap closed a second */
static const float FRAME_PAD   = 24.0f;    /* the frame round the window, outside the text */
static const float INFO_Y      = 880.0f;   /* the numbers' line */
static const float HELP_Y      = 940.0f;   /* the help line */
static const float INFO_SIZE   = 24.0f;
static const int   BOT_EVERY   = 120;      /* ticks between the bot's taps of FIRE */

static const Color TEXT  = { 0.55f, 0.95f, 1.0f, 1.0f };
static const Color FRAME = { 0.25f, 0.4f, 0.6f, 1.0f };
static const Color INFO  = { 1.0f, 0.85f, 0.4f, 1.0f };
static const Color HELP  = { 0.55f, 0.7f, 0.85f, 1.0f };

static Uint32 lab_bake_text_checksum(const char *bytes, size_t size)
{
    Uint32 h = 2166136261u;   /* FNV-1a: start from the offset basis, then for each byte xor and multiply */
    for (size_t i = 0; i < size; i++) {
        h ^= (Uint32)(unsigned char)bytes[i];   /* through unsigned char: a 'char' of 0x80 or more may be negative */
        h *= 16777619u;
    }
    return h;
}

static void lab_bake_text_start(LabBakeText *s, Uint64 seed)
{
    (void)seed;   /* nothing random: the text is the program's own */
    s->size = (int)lab_bake_text_size;
    s->checksum = lab_bake_text_checksum(lab_bake_text, lab_bake_text_size);
    /* The lines: one starts at 0 and after every '\n' that is not the last byte. */
    s->lines = 0;
    s->shown = 0;
    for (int i = 0; i < s->size; i++) {
        if (i == 0 || lab_bake_text[i - 1] == '\n') {
            if (s->shown < LAB_BAKE_MAX_LINES) s->line_start[s->shown++] = i;
            s->lines++;
        }
    }
}

/* The last line 'top' may be: the window's last line is the text's. */
static int last_top(const LabBakeText *s)
{
    return SDL_max(0, s->shown - VIEW_LINES);
}

static void lab_bake_text_update(LabBakeText *s, const LabTick *t)
{
    const Input *in = t->in;
    s->prev_scroll = s->scroll;
    if (input_pressed(in, ACTION_FIRE)) {
        s->top = (s->top >= last_top(s)) ? 0 : SDL_min(s->top + PAGE_LINES, last_top(s));   /* after the end: the top */
        s->pages++;
        lab_emit(t, EVT_LAB_PING, s->top, TEXT_X);
    }
    if (input_pressed(in, ACTION_ALT)) {
        s->top = SDL_max(0, s->top - PAGE_LINES);
        s->pages++;
        lab_emit(t, EVT_LAB_PING, s->top, TEXT_X);
    }
    /* The wheel: a notch up (positive) shows the line above. */
    if (in->wheel != 0.0f) s->top = SDL_clamp(s->top - (in->wheel > 0.0f ? 1 : -1), 0, last_top(s));
    /* The view glides to 'top', closing GLIDE_RATE of the gap a second. */
    s->scroll += ((float)s->top - s->scroll) * SDL_min(1.0f, GLIDE_RATE * t->dt);
}

/* Draws line 'n' of the text with its top at 'y', 'fade' 0..1 bright. */
static void draw_line(const LabBakeText *s, Renderer *r, int n, float y, float fade)
{
    char line[128];   /* one line, cut at the window's width; a '\0' added */
    int len = 0;
    for (int i = s->line_start[n]; i < s->size && lab_bake_text[i] != '\n' && len < (int)sizeof line - 1; i++) {
        const char ch = lab_bake_text[i];
        line[len++] = (ch == '\t' || ch == '\r') ? ' ' : ch;
    }
    line[len] = '\0';
    font_draw_text(r, line, vec2(TEXT_X, y), TEXT_SIZE, FONT_ALIGN_LEFT, color_scale(TEXT, fade));
}

static void lab_bake_text_draw(const LabBakeText *s, Renderer *r, float alpha, float time)
{
    (void)time;
    const float scroll = s->prev_scroll + (s->scroll - s->prev_scroll) * alpha;
    const float bottom = TEXT_Y + (float)VIEW_LINES * LINE_STEP;
    /* The window's frame: FRAME_PAD round the text (the last line's letters end TEXT_SIZE below its top). */
    const float frame_top = TEXT_Y - FRAME_PAD;
    const float frame_bottom = bottom - LINE_STEP + TEXT_SIZE + FRAME_PAD;
    neon_panel(r, vec2((float)GAME_WIDTH * 0.5f, (frame_top + frame_bottom) * 0.5f),
               vec2((float)GAME_WIDTH - 2.0f * (TEXT_X - FRAME_PAD), frame_bottom - frame_top), FRAME, 0.15f);
    /* The lines in the window; one half in view at an edge is dimmed. */
    const int first = (int)SDL_floorf(scroll);
    for (int n = SDL_max(0, first); n < s->shown && n <= first + VIEW_LINES; n++) {
        const float y = TEXT_Y + ((float)n - scroll) * LINE_STEP;
        const float fade = SDL_clamp(SDL_min(y - TEXT_Y, bottom - LINE_STEP - y) / LINE_STEP + 1.0f, 0.0f, 1.0f);
        if (fade > 0.0f) draw_line(s, r, n, y, fade);
    }
    char text[128];   /* snprintf never writes past 'sizeof text' bytes */
    snprintf(text, sizeof text, "BAKED: %d BYTES  %d LINES  CHECKSUM %08X  LINE %d", s->size, s->lines,
             (unsigned)s->checksum, s->top + 1);
    font_draw_text(r, text, vec2((float)GAME_WIDTH * 0.5f, INFO_Y), INFO_SIZE, FONT_ALIGN_CENTER, INFO);
    font_draw_text(r, "FIRE: SCROLL ON   ALT: BACK   WHEEL: A LINE", vec2((float)GAME_WIDTH * 0.5f, HELP_Y),
                   INFO_SIZE, FONT_ALIGN_CENTER, HELP);
}

static void lab_bake_text_bot(const LabBakeText *s, Input *in, Uint64 tick)
{
    (void)s;
    in->down[ACTION_FIRE] = (tick % (Uint64)BOT_EVERY) < 3;   /* a short tap every two seconds */
}

/* The BAKE TEXT lab's own checks: the baked array is the file on disk, byte
 * for byte (the build copies data/ beside the test, as beside the program),
 * its numbers are counted right, and FIRE scrolls and comes back to the top. */
static void lab_bake_text_check(void)
{
    static LabRun run;
    run_lab(&run, lab_find("bake_text"), 1, LAB_TEST_TICKS);
    const LabBakeText *s = LAB_AS(LabBakeText, &run.state);
    char path[1024];
    SDL_snprintf(path, sizeof path, "%sdata/bake_lab.txt", SDL_GetBasePath());
    size_t size = 0;
    char *file = SDL_LoadFile(path, &size);   /* owned here: SDL_free below */
    REQUIRE(file != NULL);
    CHECK(size == lab_bake_text_size && (size_t)s->size == size && SDL_memcmp(file, lab_bake_text, size) == 0);
    CHECK(lab_bake_text[size] == '\0');
    CHECK(s->checksum == lab_bake_text_checksum(file, size) && s->checksum != lab_bake_text_checksum("", 0));
    SDL_free(file);
    /* The awkward characters came through, and every line was found. */
    CHECK(SDL_strchr(lab_bake_text, '"') != NULL && SDL_strchr(lab_bake_text, '\\') != NULL);
    int newlines = 0;
    for (size_t i = 0; i < lab_bake_text_size; i++) newlines += lab_bake_text[i] == '\n';
    CHECK(s->lines == newlines && s->shown == s->lines && s->lines > 16);
    /* The bot taps FIRE every 120 ticks from tick 0: five pages, one ping each. */
    CHECK(s->pages == (LAB_TEST_TICKS + 119) / 120 && run.events_seen == s->pages);
    /* Pages of 8 over a window of 16 (taps at ticks 0, 120, 240...): line 8,
     * 16, the last top, the top again, 8. */
    const int last = s->lines - 16;
    CHECK(last > 16 && s->top == 8);
    static LabRun end;
    run_lab(&end, lab_find("bake_text"), 1, 300);   /* three taps: at the end, the view glided there */
    CHECK(LAB_AS(LabBakeText, &end.state)->top == last && SDL_fabsf(LAB_AS(LabBakeText, &end.state)->scroll - (float)last) < 0.1f);
    run_lab(&run, lab_find("bake_text"), 1, 361);   /* the fourth tap: back to the top */
    CHECK(LAB_AS(LabBakeText, &run.state)->top == 0);
    /* Scrolled to the end, the frame still draws and fits. */
    const RendererStats stats = draw_lab(lab_find("bake_text"), &end.state);
    CHECK(stats.vertices > 0 && stats.dropped == 0);
}

/* ---- Registration: this file is the whole lab ---------------------------------- */
LAB_DEFINE(bake_text, LabBakeText, "BAKE TEXT", "A TEXT FILE BAKED INTO THE PROGRAM AT BUILD TIME", "basics", lab_bake_text_check);
