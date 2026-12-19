/* =============================================================================
 * ui/dialogue.c: the dialogue box's RULES (ui/dialogue.h)
 *
 * Each tick, dialogue_update does four things, in this order:
 *
 *   1. reads the game's DialogueInput, judged against what shows NOW
 *      (before the runner moves): "go on" while a page types shows it all;
 *      on a typed page it turns to the next page, or, on the last one,
 *      tells the runner to advance. With auto-advance on, a typed page that
 *      has been read long enough counts as "go on" pressed;
 *   2. lets the runner (systems/script.h) move the scene on;
 *   3. pushes the game's sound verb as the game's event (the other
 *      commands stay in d->run.cmds[] for the game);
 *   4. notices a new line (the runner's step changed, or the runner was
 *      told to advance and is saying again: the same step reached by a
 *      goto counts) and types the page a few characters at a time, with a
 *      blip every few characters.
 *
 * When a scene ends, the next of the sequence starts; after the last one
 * the dialogue is no longer active.
 *
 * Pure: no clock (time comes in as dt), no file, no drawing, no malloc. The
 * only memory used is the Dialogue the caller owns and small arrays on the
 * stack for the length of one call (the wrapped spans of a line).
 * ============================================================================= */
#include "ui/dialogue.h"

#include <SDL3/SDL.h>   /* SDL_memset, SDL_memcpy, SDL_strlen, SDL_strncmp, SDL_strcmp */
#include "core/config.h"

/* ---- The engine's box ------------------------------------------------------ */

DialogueConfig dialogue_config_default(void)
{
    /* A struct returned BY VALUE: the caller gets its own copy, which it
     * then changes as it likes. Fields not named here are 0 (or NULL). */
    DialogueConfig c = {
        .box_width = 1300.0f, .box_padding = 36.0f, .box_bottom = 60.0f,
        .text_size = 30.0f, .name_size = 26.0f, .lines = 3,
        .chars_per_second = 45.0f, .blip_every = 3, .auto_advance = false,
        .read_chars_per_second = 18.0f, .read_min = 1.5f, .marker_blink = 2.0f,
        .line_width = 2.1f, .fill_alpha = 0.97f,
        .box = { 0.3f, 0.7f, 1.0f, 1.0f },
        .name = { 0.85f, 0.85f, 1.0f, 1.0f },
        .text = { 0.8f, 0.85f, 0.95f, 1.0f },
        .option = { 0.45f, 0.55f, 0.7f, 1.0f },
        .option_picked = { 1.0f, 1.0f, 1.0f, 1.0f },
        .marker = { 0.3f, 0.9f, 1.0f, 1.0f },
        .speakers = NULL, .speaker_count = 0,
        .on_line = EVT_COUNT, .on_blip = EVT_COUNT, .on_choice_moved = EVT_COUNT, .on_choice_made = EVT_COUNT,
        .sound_verb = -1,
    };
    return c;
}

/* ---- Small helpers ------------------------------------------------------ */

/* Pushes one of the game's events (EVT_COUNT: the game wants none). Only
 * type and value are filled (no place: heard centred); a '{ ... }' initialiser zeroes the rest.
 * 'events' may be NULL (a caller that wants none). */
static void emit(EventQueue *events, EventType type, int value)
{
    if (events == NULL || type == EVT_COUNT) return;
    GameEvent e = { .type = type, .value = value };   /* EVENT_PLACE_NONE: centred */
    events_push(events, &e);
}

/* Lines on one page and characters a blip, never under 1 (a 0 in a game's
 * tuning would divide by 0). */
static int lines_per_page(const DialogueConfig *cfg)
{
    return cfg->lines > 0 ? cfg->lines : 1;
}

static int blip_every(const DialogueConfig *cfg)
{
    return cfg->blip_every > 0 ? cfg->blip_every : 1;
}

/* The line's spans, all of them up to DIALOGUE_MAX_SPANS (a longer line is
 * cut there). Returns how many were written to 'out' (an array of
 * DIALOGUE_MAX_SPANS the caller owns, here always on the caller's stack). */
static int line_spans_kept(const Dialogue *d, const Script *s, const DialogueConfig *cfg, VecFontSpan *out)
{
    const int n = dialogue_line_spans(d, s, cfg, out, DIALOGUE_MAX_SPANS);
    return n > DIALOGUE_MAX_SPANS ? DIALOGUE_MAX_SPANS : n;
}

/* Starts scene number 'scene': nothing shows yet (the runner runs its first
 * steps on the next update). */
static void start_scene(Dialogue *d, const Script *s, int scene)
{
    script_run_start(&d->run, s, scene);
    d->shown_pc = -1;
    d->page = 0;
    d->reveal = 0.0f;
    d->blips = 0;
    d->cursor = 0;
    d->read_time = 0.0f;
}

/* ---- Setting up ----------------------------------------------------------- */

void dialogue_reset(Dialogue *d)
{
    /* memset sets every byte to 0: false, 0 and 0.0f are all bytes of 0, so
     * one call clears the whole struct, the flags array and the padding
     * between fields included (sizeof *d is the size of the struct d points
     * at, not of the pointer). */
    const bool auto_advance = d->auto_advance;   /* a setting, kept (see dialogue.h) */
    SDL_memset(d, 0, sizeof *d);
    d->auto_advance = auto_advance;
    d->run.state = SCRIPT_STATE_IDLE;
    d->run.scene = -1;
    d->run.speaker = -1;
    d->run.text = -1;
    d->run.chosen = -1;
    d->run.waiting.verb = -1;
    d->shown_pc = -1;
}

void dialogue_play(Dialogue *d, const Script *s, const char *const *ids, int count)
{
    if (s == NULL) return;
    d->sequence_count = 0;
    d->sequence_next = 0;
    for (int i = 0; i < count && ids != NULL; i++) {
        const int scene = ids[i] != NULL ? script_find_scene(s, ids[i]) : -1;
        if (scene < 0) continue;   /* a name the script lacks: skipped */
        if (d->sequence_count >= DIALOGUE_MAX_SEQUENCE) break;
        d->sequence[d->sequence_count++] = scene;
    }
    d->active = d->sequence_count > 0;
    if (d->active) start_scene(d, s, d->sequence[d->sequence_next++]);
}

/* ---- Auto-advance ---------------------------------------------------------- */

bool dialogue_auto_on(const Dialogue *d, const DialogueConfig *cfg)
{
    return d->auto_advance || cfg->auto_advance;
}

float dialogue_read_seconds(const DialogueConfig *cfg, int chars)
{
    /* A speed of 0 or less would divide by 0: read as 1 character a second. */
    const float cps = cfg->read_chars_per_second > 0.0f ? cfg->read_chars_per_second : 1.0f;
    const float t = (float)chars / cps;
    return t > cfg->read_min ? t : cfg->read_min;
}

/* With auto-advance on: true once the page has been fully typed AND shown
 * for its reading time (then the clock starts again for the next page).
 * The clock only runs on a typed page, so the reading time counts from the
 * moment the last character appears. */
static bool page_read(Dialogue *d, const Script *s, const DialogueConfig *cfg, float dt)
{
    if (!dialogue_auto_on(d, cfg)) return false;
    const int chars = dialogue_page_chars(d, s, cfg);
    if (d->reveal < (float)chars) return false;   /* still typing */
    d->read_time += dt;
    if (d->read_time < dialogue_read_seconds(cfg, chars)) return false;
    d->read_time = 0.0f;
    return true;
}

/* ---- One tick ------------------------------------------------------------- */

/* Step 1 while SAYING: "go on" (or a page read through) types the rest,
 * turns the page, or asks the runner to advance. Paging inside a line
 * happens here and never reaches the runner. */
static bool read_saying(Dialogue *d, const Script *s, const DialogueConfig *cfg, bool go_on, float dt,
                        EventQueue *events)
{
    const bool read = page_read(d, s, cfg, dt);
    if (!go_on && !read) return false;
    d->read_time = 0.0f;
    const int chars = dialogue_page_chars(d, s, cfg);
    if (d->reveal < (float)chars) {
        d->reveal = (float)chars;                /* show the whole page at once... */
        d->blips = chars / blip_every(cfg);      /* ...without a burst of blips for the skipped part */
        return false;
    }
    if (d->page + 1 < dialogue_page_count(d, s, cfg)) {
        d->page++;
        d->reveal = 0.0f;
        d->blips = 0;
        emit(events, cfg->on_line, d->run.speaker);
        return false;
    }
    return true;   /* the last page, read: the runner moves on */
}

/* Step 1 while CHOOSING: the pointer, then up / down (round the ends),
 * then "go on" picks. Returns the option picked, or -1. */
static int read_choosing(Dialogue *d, const DialogueInput *in, const DialogueConfig *cfg, EventQueue *events)
{
    const int n = d->run.option_count;
    if (n <= 0 || in == NULL) return -1;
    int cursor = d->cursor;
    if (in->point >= 0 && in->point < n) cursor = in->point;
    /* '+ n' before the last '% n' keeps the result positive: in C, -1 % 3 is -1. */
    if (in->move != 0) cursor = ((cursor + in->move) % n + n) % n;
    if (cursor != d->cursor) {
        d->cursor = cursor;
        emit(events, cfg->on_choice_moved, d->cursor);
    }
    if (!in->go_on) return -1;
    emit(events, cfg->on_choice_made, d->cursor);
    return d->cursor;
}

/* Step 1: the input, read against what shows now, made into the runner's. */
static ScriptInput read_input(Dialogue *d, const Script *s, const DialogueConfig *cfg, const DialogueInput *in,
                              float dt, EventQueue *events)
{
    ScriptInput si = { .advance = false, .choice = -1, .done = false };
    const bool go_on = in != NULL && in->go_on;
    switch (d->run.state) {
    case SCRIPT_STATE_SAYING:
        si.advance = read_saying(d, s, cfg, go_on, dt, events);
        break;
    case SCRIPT_STATE_CHOOSING:
        si.choice = read_choosing(d, in, cfg, events);
        break;
    case SCRIPT_STATE_ACTION:
    case SCRIPT_STATE_GOAL:
        /* The game decides when the goal, or the action waited on, is done. */
        si.done = in != NULL && in->done;
        break;
    default:
        break;
    }
    return si;
}

/* Step 3: the game's sound verb becomes the game's event of that name. */
static void push_sounds(const Dialogue *d, const Script *s, const DialogueConfig *cfg, EventQueue *events)
{
    if (cfg->sound_verb < 0) return;
    for (int i = 0; i < d->run.cmd_count; i++) {
        const ScriptCmd *c = &d->run.cmds[i];
        if (c->verb != cfg->sound_verb) continue;
        const EventType t = event_type_from_name(script_arg_name(s, c, 0));
        if (t != EVT_COUNT) emit(events, t, 0);
    }
}

/* Step 4: a new line restarts the typing; then the page types on. */
static void type_line(Dialogue *d, const Script *s, const DialogueConfig *cfg, float dt, EventQueue *events)
{
    if (d->run.state != SCRIPT_STATE_SAYING) {
        /* No line shows: the paging starts afresh with the next one (even
         * the same step again, reached by a goto). */
        d->shown_pc = -1;
        d->page = 0;
        d->reveal = 0.0f;
        d->blips = 0;
        d->read_time = 0.0f;
        return;
    }
    if (d->run.pc != d->shown_pc) {
        d->shown_pc = d->run.pc;
        d->page = 0;
        d->reveal = 0.0f;
        d->blips = 0;
        d->read_time = 0.0f;
        emit(events, cfg->on_line, d->run.speaker);
    }
    const int chars = dialogue_page_chars(d, s, cfg);
    if (d->reveal >= (float)chars) return;   /* typed already: no more blips */
    d->reveal += cfg->chars_per_second * dt;
    if (d->reveal > (float)chars) d->reveal = (float)chars;
    const int every = blip_every(cfg);
    while (d->blips < (int)d->reveal / every) {
        d->blips++;
        emit(events, cfg->on_blip, d->run.speaker);
    }
}

bool dialogue_update(Dialogue *d, const Script *s, const DialogueConfig *cfg, const DialogueInput *in,
                     float dt, EventQueue *events)
{
    if (!d->active || s == NULL || cfg == NULL) return false;

    const ScriptState was = d->run.state;
    const ScriptInput si = read_input(d, s, cfg, in, dt, events);
    script_run_update(&d->run, s, d->flags, SCRIPT_MAX_NAMES, &si, dt);
    /* "Advance" always takes the runner off the line that was showing. If
     * it is SAYING again now, that is a line newly reached, even when a
     * goto brought it back to the very same step in this one update (a
     * loop of one line): forgetting the step shown makes type_line start
     * its typing and paging afresh, where comparing steps would see none. */
    if (si.advance) d->shown_pc = -1;
    push_sounds(d, s, cfg, events);
    if (d->run.state == SCRIPT_STATE_CHOOSING && was != SCRIPT_STATE_CHOOSING) d->cursor = 0;
    type_line(d, s, cfg, dt, events);

    /* The scene is over (or never started: a bad scene leaves it IDLE). */
    if (d->run.state == SCRIPT_STATE_FINISHED || d->run.state == SCRIPT_STATE_IDLE) {
        if (d->sequence_next < d->sequence_count) {
            /* The finished scene's last commands (a walk just before its
             * 'end') are still for the game to carry out after this call:
             * keep them across the next scene's start, which clears the run.
             * An array inside a struct copies with SDL_memcpy, byte for byte. */
            const int cmd_count = d->run.cmd_count;
            ScriptCmd cmds[SCRIPT_MAX_CMDS];
            SDL_memcpy(cmds, d->run.cmds, sizeof cmds);
            start_scene(d, s, d->sequence[d->sequence_next++]);
            SDL_memcpy(d->run.cmds, cmds, sizeof cmds);
            d->run.cmd_count = cmd_count;
        } else {
            d->active = false;
        }
    }
    return d->active;
}

bool dialogue_showing(const Dialogue *d)
{
    return d->active && (d->run.state == SCRIPT_STATE_SAYING || d->run.state == SCRIPT_STATE_CHOOSING);
}

/* ---- What the box shows ------------------------------------------------- */

int dialogue_line_spans(const Dialogue *d, const Script *s, const DialogueConfig *cfg, VecFontSpan *out, int max)
{
    if (s == NULL || cfg == NULL || d->run.state != SCRIPT_STATE_SAYING) return 0;
    return vecfont_wrap(VECFONT_READING, script_run_text(&d->run, s), cfg->text_size, cfg->box_width, out, max);
}

int dialogue_page_count(const Dialogue *d, const Script *s, const DialogueConfig *cfg)
{
    if (s == NULL || cfg == NULL || d->run.state != SCRIPT_STATE_SAYING) return 0;
    VecFontSpan spans[DIALOGUE_MAX_SPANS];
    const int n = line_spans_kept(d, s, cfg, spans);
    const int per = lines_per_page(cfg);
    const int pages = (n + per - 1) / per;   /* whole pages, rounded up */
    return pages < 1 ? 1 : pages;            /* an empty line is still one (empty) page */
}

int dialogue_page_chars(const Dialogue *d, const Script *s, const DialogueConfig *cfg)
{
    if (s == NULL || cfg == NULL || d->run.state != SCRIPT_STATE_SAYING) return 0;
    VecFontSpan spans[DIALOGUE_MAX_SPANS];
    const int n = line_spans_kept(d, s, cfg, spans);
    const int per = lines_per_page(cfg);
    const int first = d->page * per;
    if (first < 0 || first >= n) return 0;
    int last = first + per - 1;
    if (last >= n) last = n - 1;
    /* From the page's first character to the end of its last line: the
     * spaces where the line broke count too (typing reveals by offset). */
    return spans[last].start + spans[last].length - spans[first].start;
}

/* The table's entry for an actor's script name, or NULL. A '*' at the end
 * of an entry's actor matches by the start of the name. */
static const DialogueSpeaker *find_speaker(const DialogueConfig *cfg, const char *name)
{
    if (cfg == NULL || cfg->speakers == NULL) return NULL;
    for (int i = 0; i < cfg->speaker_count; i++) {
        const DialogueSpeaker *sp = &cfg->speakers[i];
        if (sp->actor == NULL) continue;
        const size_t len = SDL_strlen(sp->actor);
        const bool prefix = len > 0 && sp->actor[len - 1] == '*';
        if (prefix ? SDL_strncmp(name, sp->actor, len - 1) == 0 : SDL_strcmp(name, sp->actor) == 0) return sp;
    }
    return NULL;
}

const char *dialogue_speaker_name(const Script *s, const DialogueConfig *cfg, int actor)
{
    if (s == NULL || actor < 0) return "";
    const char *name = script_name(s, SCRIPT_TABLE_ACTOR, actor);
    const DialogueSpeaker *sp = find_speaker(cfg, name);
    return sp != NULL && sp->shown != NULL ? sp->shown : name;   /* both outlive the call */
}

Color dialogue_speaker_color(const Script *s, const DialogueConfig *cfg, int actor)
{
    const Color fallback = cfg != NULL ? cfg->name : (Color){ 1.0f, 1.0f, 1.0f, 1.0f };
    if (s == NULL || actor < 0) return fallback;
    const DialogueSpeaker *sp = find_speaker(cfg, script_name(s, SCRIPT_TABLE_ACTOR, actor));
    return sp != NULL ? sp->color : fallback;
}

/* ---- Where the box sits ----------------------------------------------------- */

/* Shares of the text's cap height (pure geometry): the indent the option
 * marker takes left of an option. */
static const float OPTION_INDENT = 1.2f;

DialogueLayout dialogue_layout(const Dialogue *d, const DialogueConfig *cfg)
{
    DialogueLayout b;
    SDL_memset(&b, 0, sizeof b);
    const int per = lines_per_page(cfg);
    const bool choosing = d->run.state == SCRIPT_STATE_CHOOSING;
    const int rows = choosing && d->run.option_count > per ? d->run.option_count : per;
    const float pad = cfg->box_padding;
    b.text_w = cfg->box_width;
    b.name_h = vecfont_line_height(VECFONT_DISPLAY, cfg->name_size);
    b.line_h = vecfont_line_height(VECFONT_READING, cfg->text_size);
    b.size = vec2(b.text_w + 2.0f * pad, 2.0f * pad + b.name_h + (float)rows * b.line_h);
    b.bottom = (float)GAME_HEIGHT - cfg->box_bottom;
    const float top = b.bottom - b.size.y;
    const float left = ((float)GAME_WIDTH - b.size.x) * 0.5f;
    b.center = vec2(left + b.size.x * 0.5f, top + b.size.y * 0.5f);
    b.text = vec2(left + pad, top + pad);
    b.indent = cfg->text_size * OPTION_INDENT;
    return b;
}

int dialogue_option_at(const Dialogue *d, const DialogueConfig *cfg, Vec2 p)
{
    if (!d->active || d->run.state != SCRIPT_STATE_CHOOSING) return -1;
    const DialogueLayout b = dialogue_layout(d, cfg);
    if (p.x < b.text.x || p.x > b.text.x + b.text_w) return -1;
    /* Row i's top is a quarter line above its letters, so the rows touch. */
    const float first = b.text.y + b.name_h - b.line_h * 0.25f;
    for (int i = 0; i < d->run.option_count; i++) {
        const float top = first + (float)i * b.line_h;
        if (p.y >= top && p.y < top + b.line_h) return i;
    }
    return -1;
}
