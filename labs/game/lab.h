/* =============================================================================
 * game/lab.h: the labs as one table: what a lab is, how it registers itself,
 * and one call for each thing a lab does
 *
 * PerDia Labs is one program holding many small "labs", one per engine
 * feature, so each feature can be seen, played and tested on its own.
 *
 * A LAB IS ONE FILE, game/lab_<name>.c. Its last lines are one macro:
 *
 *     LAB_DEFINE(hello, LabHello, "HELLO", "THE LABS THEMSELVES", "basics", lab_hello_check)
 *
 * which makes the lab's LabDef (below) from the lab's own functions,
 * lab_<name>_start / _update / _draw / _bot, named after it. Nothing else
 * lists the lab: game.cmake finds every game/lab_*.c with a glob and writes
 * the table of them (<build>/labs/generated/lab_table.c, see lab_table.h),
 * HELLO first and then in alphabetical order of the names, so a lab added on
 * another branch never touches a shared file.
 *
 * WHY A WRITTEN TABLE, not labs that register themselves when the program
 * starts (a constructor function, or a section the linker gathers): the
 * game's code is a STATIC library, and a linker takes an object file out of
 * a static library only when something names a symbol in it; a lab nobody
 * names would be left out, with its constructor, and these tricks differ
 * between compilers and platforms. A table that names every lab's LabDef
 * is plain C: the build fails to link if a file's macro and name differ.
 *
 * THE STATE. Each lab has its own state struct (its Type), plain fixed-size
 * data with no pointer it owns. The open lab's state lives in ONE arena, a
 * LabState: LAB_STATE_BYTES of bytes, aligned for any type, as big as the
 * biggest lab's state needs. LAB_DEFINE checks AT COMPILE TIME that its
 * Type fits (a _Static_assert: if one does not, raise LAB_STATE_BYTES) and
 * the labs test checks the arena is not much bigger than the biggest. No
 * malloc: the World holds the arena, lab_start zeroes it, and the macro's
 * small wrapper functions turn the arena's address into a Type pointer
 * (LAB_AS does the same for a test). A lab's state may be copied, compared
 * byte for byte, or zeroed; its start and update are pure (the same seed and
 * inputs give the same bytes); its draw only reads.
 *
 * GROUPS. Every lab says which GROUP it belongs to, one of the names in
 * game.cmake's PERDIA_LAB_GROUPS: they are the unit of testing (one ctest
 * each: labs.<group>), of pinning (PERDIA_LAB=group:<g>) and of the list's
 * headings (game/dev.c, docs in labs/README.md).
 *
 * THE SELF-CHECK. A lab may pass a function that checks what only it can
 * (the 'check' argument; NULL for none). It runs in the labs test, after the
 * generic checks every lab gets (game/labs_run.h has the CHECK macro and
 * the helpers to play a lab headless).
 * ============================================================================= */
#pragma once

#include <stdalign.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>
#include "input/input.h"
#include "render/renderer.h"
#include "render/font.h"
#include "render/layer.h"
#include "game/lab_tick.h"

/* The arena's size in bytes: at least the biggest lab's state. */
#define LAB_STATE_BYTES (377 * 1024)

/* The open lab's state: a block of bytes, aligned for anything, in which
 * the open lab's own Type lives. (The compiler's strict aliasing rules would
 * object to reading bytes as a struct if the two were seen together in one
 * function; they never are: only the lab's own file, through the wrapper
 * LAB_DEFINE makes, reads it as its Type.) */
typedef struct LabState {
    alignas(max_align_t) unsigned char bytes[LAB_STATE_BYTES];
} LabState;

/* The lab's state as its own Type (a macro, so the type is a word):
 * LAB_AS(LabHello, &world->lab_state). */
#define LAB_AS(Type, state) ((Type *)(void *)((state)->bytes))

/* The same for a state you may only read (a const World's). */
#define LAB_CONST_AS(Type, state) ((const Type *)(const void *)((state)->bytes))

/* A lab's number: its place in the table (HELLO is 0), or LAB_NONE. */
typedef int LabId;
#define LAB_NONE (-1)

/* What a lab is. Made by LAB_DEFINE; the strings are string literals that
 * live for the whole run (never free them); the functions take the arena's
 * address (a void pointer) because one table holds every lab's. */
typedef struct LabDef {
    const char *name;    /* "hello": the file's name (lab_<name>.c) and what PERDIA_LAB=<name> picks */
    const char *title;   /* "HELLO": the header strip and the list */
    const char *line;    /* one line about it */
    const char *group;   /* "basics": one of the names of PERDIA_LAB_GROUPS */
    size_t state_size;   /* sizeof its Type */
    void (*start)(void *state, Uint64 seed);
    void (*update)(void *state, const LabTick *t);
    void (*draw)(const void *state, Renderer *r, float alpha, float time);
    void (*bot)(const void *state, Input *in, Uint64 tick);
    void (*check)(void);   /* its own checks for the labs test, or NULL */
} LabDef;

/* Registers a lab: put it at the end of game/lab_<name>.c, after the
 * functions it names (static ones are fine):
 *     name   the lab's name, as in the file's name (a word)
 *     Type   its state struct
 *     title  words for the header strip and the list; line: what it shows,
 *            under the title. Only characters of the vector font
 *            (printable ASCII: render/vecfont.h; the labs test checks)
 *     group  "ui", "lit", ... (PERDIA_LAB_GROUPS in game.cmake)
 *     check  void lab_<name>_check(void), or NULL
 * It declares the functions' types by calling them: a lab whose start, update, draw or
 * bot does not have the shape in game/lab_hello.c does not compile. */
#define LAB_DEFINE(name, Type, title_, line_, group_, check_)                                         \
    _Static_assert(sizeof(Type) <= LAB_STATE_BYTES, #name ": its state is bigger than the arena: raise LAB_STATE_BYTES in game/lab.h"); \
    _Static_assert(alignof(Type) <= alignof(LabState), #name ": its state needs more alignment than the arena has");            \
    static void name##_start_(void *s, Uint64 seed) { lab_##name##_start((Type *)s, seed); }                          \
    static void name##_update_(void *s, const LabTick *t) { lab_##name##_update((Type *)s, t); }                      \
    static void name##_draw_(const void *s, Renderer *r, float alpha, float time) { lab_##name##_draw((const Type *)s, r, alpha, time); } \
    static void name##_bot_(const void *s, Input *in, Uint64 tick) { lab_##name##_bot((const Type *)s, in, tick); }  \
    extern const LabDef lab_def_##name;                                                                               \
    const LabDef lab_def_##name = { #name, title_, line_, group_, sizeof(Type),                                       \
                                    name##_start_, name##_update_, name##_draw_, name##_bot_, check_ }

/* ---- The table ------------------------------------------------------------ */

/* How many labs there are. */
int lab_count(void);

/* The lab at 'index' (a LabId; an index out of range gives the first lab's). */
const LabDef *lab_def(int index);

/* The lab called 'name' ("hello"), or LAB_NONE if none is. */
LabId lab_find(const char *name);

/* The lab 'step' places on from 'id' (1: the next, -1: the one before),
 * wrapping round the ends of the table. */
LabId lab_step(LabId id, int step);

/* The same inside one group ('group' from lab_group_find): the next lab of
 * the group in that direction. 'group' LAB_NONE: any lab, as lab_step. 'id'
 * need not be in the group (the first of the group after it comes next). */
LabId lab_step_in(LabId id, int step, int group);

/* ---- Groups ----------------------------------------------------------------- */

/* The groups, in the order of PERDIA_LAB_GROUPS (the list's headings). */
int lab_group_count(void);
const char *lab_group_name(int group);

/* The group called 'name' ("ui"), or LAB_NONE. */
int lab_group_find(const char *name);

/* The group lab 'id' is in (its number), and how many labs a group has. */
int lab_group_of(LabId id);
int lab_group_size(int group);

/* The first lab of 'group' in the table, or LAB_NONE if it has none. */
LabId lab_group_first(int group);

/* ---- The list (the L key): labs under their groups' headings ------------------ */

/* One row of the list: a heading (lab == LAB_NONE: the group's name and how
 * many labs it has) or a lab. The groups come in order, each followed by its
 * labs in the table's order. */
typedef struct LabListRow {
    int lab;          /* the lab, or LAB_NONE on a heading */
    int group;        /* the group the row belongs to */
    int group_size;   /* how many labs that group has */
} LabListRow;

/* How many rows the list has: every lab, and a heading for each group that has any. */
int lab_list_count(void);

/* Row 'row' (a row out of range gives the first). */
LabListRow lab_list_row(int row);

/* The row lab 'id' is on. */
int lab_list_row_of(LabId id);

/* The lab row 'step' places on from lab row 'row' (1: down, -1: up), headings skipped, wrapping. */
int lab_list_step(int row, int step);

/* ---- What a lab does, called through the table ------------------------------------ */

/* Calls the function the lab left behind (lab_on_leave), if any, then
 * zeroes '*s' and starts lab 'id' in it from 'seed'. */
void lab_start(LabId id, LabState *s, Uint64 seed);

/* A lab's function that releases what it made outside its state (threads,
 * a queue: things that are not GPU objects; those go to lab_gpu_on_release). */
typedef void (*LabLeave)(void);

/* Asks for 'leave' to be called when the open lab is left: by the next
 * lab_start (another lab opened, or this one started again) and by the
 * program's end (labs_gpu_shutdown calls lab_leave). One function at a
 * time, the open lab's: a second call replaces the first. */
void lab_on_leave(LabLeave leave);

/* Calls the function given to lab_on_leave, once, and forgets it. */
void lab_leave(void);

/* One fixed tick of lab 'id' (see game/lab_tick.h). */
void lab_update(LabId id, LabState *s, const LabTick *t);

/* Draws lab 'id' in the 1920 x 1080 screen's units (or through a 3D view of
 * its own): 'alpha' (0..1) is how far the frame is between the last tick
 * and the next, 'time' the lab's clock in seconds. Only reads '*s'. */
void lab_draw(LabId id, const LabState *s, Renderer *r, float alpha, float time);

/* The lab's bot: sets this tick's controls in 'in' (down[], axis[], the
 * mouse) as a player of that lab would. Called between lab_input_begin and
 * lab_input_end, which clear the controls and work out the new presses. */
void lab_bot(LabId id, const LabState *s, Input *in, Uint64 tick);

/* The two halves round lab_bot for a scripted player (game/demo_bot.c, the
 * tests): begin remembers what was held and lets go of everything (the
 * pointer too: no place, not seen, not moved, no button, so a bot that
 * points sets the pointer every tick); end works out which actions were newly pressed and fills move_x / move_y
 * from the first two axes, as input_update does for a real player. */
void lab_input_begin(Input *in);
void lab_input_end(Input *in);

/* READOUTS ARE THE INTERFACE. A lab's picture is its scene; the words and
 * readouts it prints over the scene go to the interface layer (render/layer.h),
 * so a saved frame (core/snap.h, PERDIA_SNAP_HUD=none) holds the scene alone
 * and a window shows both. lab_ui_begin puts the following calls in that
 * layer and returns the layer that was in force; lab_ui_end puts it back:
 *     const RenderLayer before = lab_ui_begin(r);
 *     ...renderer_rect, font_draw_text...
 *     lab_ui_end(r, before);
 * The lab_text... functions are the font calls of render/font.h with the
 * same arguments, each one inside its own begin and end. */
static inline RenderLayer lab_ui_begin(Renderer *r) { return renderer_set_layer(r, RENDER_LAYER_UI); }
static inline void lab_ui_end(Renderer *r, RenderLayer before) { renderer_set_layer(r, before); }

static inline void lab_text(Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, Color color)
{
    const RenderLayer before = lab_ui_begin(r);
    font_draw_text(r, text, pos, size, align, color);
    lab_ui_end(r, before);
}

static inline void lab_face_text(Renderer *r, VecFontFace face, const char *text, Vec2 pos, float size, FontAlign align, Color color)
{
    const RenderLayer before = lab_ui_begin(r);
    font_draw_face_text(r, face, text, pos, size, align, color);
    lab_ui_end(r, before);
}

static inline void lab_face_span(Renderer *r, VecFontFace face, const char *text, int length, Vec2 pos, float size, FontAlign align, Color color)
{
    const RenderLayer before = lab_ui_begin(r);
    font_draw_face_span(r, face, text, length, pos, size, align, color);
    lab_ui_end(r, before);
}

static inline void lab_styled(Renderer *r, const char *text, Vec2 pos, float size, FontAlign align, const FontStyle *style)
{
    const RenderLayer before = lab_ui_begin(r);
    font_draw_styled(r, text, pos, size, align, style);
    lab_ui_end(r, before);
}
