/* =============================================================================
 * tests/test_dialogue.c: the dialogue box (ui/dialogue.h), no window
 *
 * The box's rules are pure (no clock, no drawing), so a test plays scenes
 * by handing dialogue_update a made-up DialogueInput each tick, with a
 * fixed dt, and reads what it did from the Dialogue and from the events it
 * pushed. The drawing is checked with a collecting renderer (no GPU): what
 * it drew, and where.
 *
 * The scripts are made here (script_parse). The game's events the box
 * pushes are the engine's own here (any EventType will do): a line starts
 * as EVT_WAVE_STARTED, a typing blip as EVT_SHOT_FIRED, the choice moved
 * as EVT_COMBO_CHANGED and made as EVT_EXTRA_LIFE, and the script's
 * "sound game_over" as EVT_GAME_OVER (by its name).
 *
 * Memory: the Dialogue, the event queue, the Script and the renderer are
 * 'static' (the program's static memory, alive for the whole run): a
 * Script is about 150 KB, too big to be comfortable on the stack.
 * ============================================================================= */

#include <SDL3/SDL.h>
#include "ui/dialogue.h"
#include "test_common.h"

#define DT (1.0f / 60.0f)

static Dialogue       g_dlg;
static EventQueue     g_events;
static Script         g_script;
static DialogueConfig g_cfg;

/* The test's verbs: a sound (its event by name) and a walk the scene may wait on. */
enum { V_SOUND, V_WALK, VERB_COUNT };
static const ScriptVerb VERBS[VERB_COUNT] = {
    [V_SOUND] = { "sound", "event", false },
    [V_WALK] = { "walk", "actor mark", false },
};

/* Two speakers of the "game": one by its whole name, the rest by a prefix. */
static const DialogueSpeaker SPEAKERS[] = {
    { "keeper", "The Keeper", { 1.0f, 0.8f, 0.3f, 1.0f } },
    { "son_*", NULL, { 1.0f, 0.6f, 0.2f, 1.0f } },
};

/* A scene of every kind of step the box shows: lines, a long one, a choice
 * that sets a flag, a branch on it, a sound, a walk waited on. */
static const char STORY[] =
    "scene 1 opening\n"
    "say keeper \"Welcome aboard.\"\n"
    "say pilot \"This line is long enough to need several lines of the box, even a wide box, "
    "because it goes on and on and on about nothing at all for quite a while longer still, and then some more "
    "words, so that it takes more than one page of three lines in the box at its usual size.\"\n"
    "choose pilot\n"
    "  opt \"Go on, then.\"   set agreed\n"
    "  opt \"Not now.\"\n"
    "if agreed\n"
    "  say keeper \"Good.\"\n"
    "else\n"
    "  say keeper \"Later, then.\"\n"
    "endif\n"
    "sound game_over\n"
    "walk keeper door wait\n"
    "say son_2 \"Bye.\"\n"
    "end\n"
    "scene 2 second\n"
    "say keeper \"The second scene.\"\n"
    "end\n";

/* Parses STORY and sets the config: the engine's box, with the test's
 * speakers, events and sound verb. Returns the parse's result. */
static bool setup(void)
{
    ScriptError err;
    const bool ok = script_parse(&g_script, STORY, VERBS, VERB_COUNT, &err);
    if (!ok) fprintf(stderr, "  %s\n", err.message);
    g_cfg = dialogue_config_default();
    g_cfg.speakers = SPEAKERS;
    g_cfg.speaker_count = (int)SDL_arraysize(SPEAKERS);
    g_cfg.on_line = EVT_WAVE_STARTED;
    g_cfg.on_blip = EVT_SHOT_FIRED;
    g_cfg.on_choice_moved = EVT_COMBO_CHANGED;
    g_cfg.on_choice_made = EVT_EXTRA_LIFE;
    g_cfg.sound_verb = V_SOUND;
    return ok;
}

/* One tick: "go on" pressed or not, 'move', and 'done'. The queue is
 * cleared first, so it holds this tick's events only. */
static bool tick_with(bool go_on, int move, bool done)
{
    const DialogueInput in = { .go_on = go_on, .move = move, .point = -1, .done = done };
    events_clear(&g_events);
    return dialogue_update(&g_dlg, &g_script, &g_cfg, &in, DT, &g_events);
}

static bool tick(bool go_on)
{
    return tick_with(go_on, 0, true);
}

/* How many of this tick's events are of 'type' (with 'value', or any for -1). */
static int count_events(EventType type, int value)
{
    int n = 0;
    for (int i = 0; i < g_events.count; i++) {
        if (g_events.items[i].type == type && (value < 0 || g_events.items[i].value == value)) n++;
    }
    return n;
}

/* Starts one scene by its id, from a reset Dialogue. */
static void play_one(const char *id)
{
    dialogue_reset(&g_dlg);
    const char *ids[] = { id };
    dialogue_play(&g_dlg, &g_script, ids, 1);
}

/* Ticks with nothing pressed until the runner is in 'state' (true), or
 * 'limit' ticks pass or the dialogue stops (false). */
static bool tick_until(ScriptState state, int limit)
{
    for (int i = 0; i < limit && g_dlg.active; i++) {
        if (g_dlg.run.state == state) return true;
        tick(false);
    }
    return g_dlg.run.state == state;
}

/* A flag of the script, by name (-1 if the script has no such flag). */
static int flag(const char *name)
{
    const int f = script_find_name(&g_script, SCRIPT_TABLE_FLAG, name);
    return f < 0 ? -1 : g_dlg.flags[f];
}

/* ---- Playing ------------------------------------------------------------- */

/* Both scenes in a row, "go on" every fourth tick: they end, the sound is
 * pushed once, many lines start. */
static void test_plays_through(void)
{
    dialogue_reset(&g_dlg);
    const char *ids[] = { "1", "second" };
    dialogue_play(&g_dlg, &g_script, ids, 2);
    CHECK(g_dlg.active && g_dlg.sequence_count == 2);
    int sounds = 0, lines = 0, walks = 0, ticks = 0;
    while (g_dlg.active && ticks < 100000) {
        tick(ticks % 4 == 0);
        sounds += count_events(EVT_GAME_OVER, -1);
        lines += count_events(EVT_WAVE_STARTED, -1);
        for (int i = 0; i < g_dlg.run.cmd_count; i++) walks += g_dlg.run.cmds[i].verb == V_WALK ? 1 : 0;
        ticks++;
    }
    CHECK(!g_dlg.active && ticks < 100000);
    CHECK(sounds == 1);
    CHECK(walks == 1);      /* left in run.cmds for the game */
    CHECK(lines >= 6);      /* five lines and more pages, and scene 2's line */
    CHECK(!tick(true));     /* over: nothing happens any more */
}

/* With nothing pressed a line types out and stays: it never pages on. */
static void test_no_keys_never_advance(void)
{
    play_one("1");
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 100));
    const int pc = g_dlg.run.pc;
    for (int i = 0; i < 2000; i++) {
        events_clear(&g_events);
        CHECK(dialogue_update(&g_dlg, &g_script, &g_cfg, NULL, DT, &g_events));
    }
    CHECK(g_dlg.run.state == SCRIPT_STATE_SAYING && g_dlg.run.pc == pc);
    CHECK(g_dlg.reveal == (float)dialogue_page_chars(&g_dlg, &g_script, &g_cfg));   /* all typed */
    CHECK(dialogue_update(&g_dlg, &g_script, &g_cfg, NULL, DT, NULL));   /* a NULL queue is allowed */
}

/* "Go on" while a page types shows the whole page; only the next one moves on. */
static void test_go_on_mid_typing(void)
{
    play_one("1");
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 100));
    for (int i = 0; i < 5; i++) tick(false);
    const int pc = g_dlg.run.pc;
    const int chars = dialogue_page_chars(&g_dlg, &g_script, &g_cfg);
    CHECK(chars == (int)SDL_strlen("Welcome aboard."));
    CHECK(g_dlg.reveal > 0.0f && g_dlg.reveal < (float)chars);   /* typing has begun */

    tick(true);
    CHECK(g_dlg.run.pc == pc && g_dlg.reveal == (float)chars);
    CHECK(count_events(EVT_WAVE_STARTED, -1) == 0);
    CHECK(count_events(EVT_SHOT_FIRED, -1) == 0);   /* no burst of blips for the skipped part */

    tick(true);
    CHECK(g_dlg.run.state == SCRIPT_STATE_SAYING && g_dlg.run.pc != pc && g_dlg.page == 0);
    CHECK(count_events(EVT_WAVE_STARTED, g_dlg.run.speaker) == 1);   /* the next line's start, by its speaker */
}

/* Typing blips every blip_every characters, the speaker as the value. */
static void test_blips(void)
{
    play_one("1");
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 100));
    const int speaker = g_dlg.run.speaker;
    int blips = g_dlg.blips;   /* those of the first tick, already sent */
    for (int i = 0; i < 600; i++) {
        tick(false);
        CHECK(count_events(EVT_SHOT_FIRED, -1) == count_events(EVT_SHOT_FIRED, speaker));
        blips += count_events(EVT_SHOT_FIRED, -1);
    }
    CHECK(blips > 0 && blips == dialogue_page_chars(&g_dlg, &g_script, &g_cfg) / g_cfg.blip_every);
    CHECK(g_dlg.blips == blips);
}

/* The long line pages: "go on" turns the page (a new line event) while the
 * runner stays on the same step; after the last page it moves on. */
static void test_paging(void)
{
    play_one("1");
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 100));
    tick(true);
    tick(true);   /* past "Welcome aboard." */
    REQUIRE(g_dlg.run.state == SCRIPT_STATE_SAYING);
    VecFontSpan spans[DIALOGUE_MAX_SPANS];
    const int lines = dialogue_line_spans(&g_dlg, &g_script, &g_cfg, spans, DIALOGUE_MAX_SPANS);
    const int pages = dialogue_page_count(&g_dlg, &g_script, &g_cfg);
    CHECK(lines > 3 && lines <= DIALOGUE_MAX_SPANS);
    CHECK(pages == (lines + 2) / 3 && pages >= 2);
    const int pc = g_dlg.run.pc;
    for (int p = 0; p < pages; p++) {
        CHECK(g_dlg.page == p);
        const int first = p * 3, last = SDL_min(first + 3, lines) - 1;
        CHECK(dialogue_page_chars(&g_dlg, &g_script, &g_cfg) == spans[last].start + spans[last].length - spans[first].start);
        tick(true);   /* show it all */
        tick(true);   /* turn the page (or, on the last, the line) */
        if (p + 1 < pages) CHECK(g_dlg.run.pc == pc && count_events(EVT_WAVE_STARTED, g_dlg.run.speaker) == 1);
    }
    CHECK(g_dlg.run.state == SCRIPT_STATE_CHOOSING && g_dlg.page == 0);   /* the line is over: the choice */

    /* One line a page: as many pages as lines, each a line's characters. */
    g_cfg.lines = 1;
    play_one("1");
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 100));
    tick(true);
    tick(true);
    CHECK(dialogue_page_count(&g_dlg, &g_script, &g_cfg) == lines);
    CHECK(dialogue_page_chars(&g_dlg, &g_script, &g_cfg) == spans[0].length);
    g_cfg.lines = 3;
}

/* A scene that loops back to its one long line: "go on" on its last page
 * makes the runner leave the line, follow the goto and say the SAME step
 * again, all in one update. The line must start afresh (page 0, typing
 * from the start, the line's event), not show its last page already typed. */
static void test_same_line_again(void)
{
    static Script loop;   /* static: a Script is too big for the stack */
    static const char TEXT[] =
        "scene 1 loop\n"
        "label again\n"
        "say keeper \"Round and round this goes, a line long enough to need several lines of the box, even a wide "
        "box, because it goes on and on and on about nothing at all for quite a while longer still, and then some "
        "more words, so that it takes more than one page of three lines in the box at its usual size.\"\n"
        "goto again\n"
        "end\n";
    ScriptError err;
    REQUIRE(script_parse(&loop, TEXT, VERBS, VERB_COUNT, &err));
    dialogue_reset(&g_dlg);
    const char *ids[] = { "1" };
    dialogue_play(&g_dlg, &loop, ids, 1);
    const DialogueInput idle = { .go_on = false, .point = -1, .done = true }, press = { .go_on = true, .point = -1, .done = true };
    for (int i = 0; i < 100 && g_dlg.run.state != SCRIPT_STATE_SAYING; i++) dialogue_update(&g_dlg, &loop, &g_cfg, &idle, DT, &g_events);
    REQUIRE(g_dlg.run.state == SCRIPT_STATE_SAYING);
    const int pc = g_dlg.run.pc, pages = dialogue_page_count(&g_dlg, &loop, &g_cfg);
    REQUIRE(pages >= 2);
    for (int round = 0; round < 3; round++) {
        /* Type and turn every page but the last, then type the last. */
        for (int p = 0; p < pages; p++) {
            CHECK(g_dlg.page == p);
            dialogue_update(&g_dlg, &loop, &g_cfg, &press, DT, &g_events);   /* show it all */
            if (p + 1 < pages) dialogue_update(&g_dlg, &loop, &g_cfg, &press, DT, &g_events);   /* turn the page */
        }
        CHECK(g_dlg.page == pages - 1 && g_dlg.reveal == (float)dialogue_page_chars(&g_dlg, &loop, &g_cfg));
        /* "Go on" on the last page, typed: round the loop to the same step. */
        events_clear(&g_events);
        CHECK(dialogue_update(&g_dlg, &loop, &g_cfg, &press, DT, &g_events));
        CHECK(g_dlg.run.state == SCRIPT_STATE_SAYING && g_dlg.run.pc == pc);
        CHECK(g_dlg.page == 0 && g_dlg.reveal > 0.0f && g_dlg.reveal < 2.0f);   /* one tick of typing, from the start */
        CHECK(count_events(EVT_WAVE_STARTED, g_dlg.run.speaker) == 1);          /* the line starts: its event */
    }
    dialogue_reset(&g_dlg);
}

/* Plays scene 1 with "go on" every other tick; at the choice, presses
 * 'move' (0: nothing) and then "go on". Returns the option picked, as the
 * choice-made event gave it, or -1. */
static int play_choice(int move)
{
    play_one("1");
    int picked = -1, ticks = 0;
    while (g_dlg.active && ticks < 100000) {
        if (g_dlg.run.state == SCRIPT_STATE_CHOOSING) {
            CHECK(g_dlg.cursor == 0);   /* a new choice starts on the first option */
            if (move != 0) {
                tick_with(false, move, true);
                CHECK(count_events(EVT_COMBO_CHANGED, g_dlg.cursor) == 1);
            }
            tick(true);
            for (int i = 0; i < g_events.count; i++) {
                if (g_events.items[i].type == EVT_EXTRA_LIFE) picked = g_events.items[i].value;
            }
            CHECK(g_dlg.run.state != SCRIPT_STATE_CHOOSING);
        } else {
            tick(ticks % 2 == 0);
        }
        ticks++;
    }
    CHECK(!g_dlg.active);
    return picked;
}

/* The choice: the first option sets 'agreed'; down to the second leaves it
 * 0; up from the first goes round to the last, the second too. */
static void test_choice(void)
{
    CHECK(play_choice(0) == 0 && flag("agreed") == 1);
    CHECK(play_choice(1) == 1 && flag("agreed") == 0);
    CHECK(play_choice(-1) == 1 && flag("agreed") == 0);
}

/* The pointer over an option puts the marker there; dialogue_option_at
 * finds the rows the drawing uses. */
static void test_pointer(void)
{
    play_one("1");
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 100));
    CHECK(dialogue_option_at(&g_dlg, &g_cfg, vec2(960.0f, 900.0f)) == -1);   /* not choosing */
    while (g_dlg.active && g_dlg.run.state != SCRIPT_STATE_CHOOSING) tick(true);
    REQUIRE(g_dlg.run.state == SCRIPT_STATE_CHOOSING);
    const DialogueLayout b = dialogue_layout(&g_dlg, &g_cfg);
    const float x = b.text.x + b.indent + 10.0f;
    const float row1 = b.text.y + b.name_h + b.line_h + g_cfg.text_size * 0.5f;   /* the second option's middle */
    CHECK(dialogue_option_at(&g_dlg, &g_cfg, vec2(x, row1)) == 1);
    CHECK(dialogue_option_at(&g_dlg, &g_cfg, vec2(x, row1 - b.line_h)) == 0);
    CHECK(dialogue_option_at(&g_dlg, &g_cfg, vec2(x, b.text.y)) == -1);         /* the name row */
    CHECK(dialogue_option_at(&g_dlg, &g_cfg, vec2(10.0f, row1)) == -1);         /* left of the box */
    const DialogueInput in = { .go_on = false, .move = 0, .point = 1, .done = false };
    events_clear(&g_events);
    dialogue_update(&g_dlg, &g_script, &g_cfg, &in, DT, &g_events);
    CHECK(g_dlg.cursor == 1 && count_events(EVT_COMBO_CHANGED, 1) == 1);
}

/* An action ending in 'wait' holds the scene until the game says done. */
static void test_wait_for_done(void)
{
    play_one("1");
    int ticks = 0;
    while (g_dlg.active && g_dlg.run.state != SCRIPT_STATE_ACTION && ticks++ < 10000) tick_with(ticks % 2 == 0, 0, false);
    REQUIRE(g_dlg.run.state == SCRIPT_STATE_ACTION);
    for (int i = 0; i < 100; i++) tick_with(true, 0, false);
    CHECK(g_dlg.run.state == SCRIPT_STATE_ACTION);
    tick_with(false, 0, true);
    CHECK(g_dlg.run.state == SCRIPT_STATE_SAYING);
    CHECK(SDL_strcmp(dialogue_speaker_name(&g_script, &g_cfg, g_dlg.run.speaker), "son_2") == 0);
}

/* A scene the script lacks is left out; with none left the dialogue does
 * not start. A NULL script does nothing. */
static void test_unknown_scene_skipped(void)
{
    dialogue_reset(&g_dlg);
    const char *ids[] = { "9.9", "second", "no_such_scene" };
    dialogue_play(&g_dlg, &g_script, ids, 3);
    CHECK(g_dlg.active && g_dlg.sequence_count == 1);
    CHECK(tick_until(SCRIPT_STATE_SAYING, 10));
    CHECK(g_dlg.run.scene == script_find_scene(&g_script, "2"));

    dialogue_reset(&g_dlg);
    dialogue_play(&g_dlg, &g_script, ids, 1);
    CHECK(!g_dlg.active && !tick(true));
    dialogue_play(&g_dlg, NULL, ids + 1, 1);
    CHECK(!g_dlg.active);
    CHECK(!dialogue_update(&g_dlg, NULL, &g_cfg, NULL, DT, &g_events));
    CHECK(dialogue_line_spans(&g_dlg, NULL, &g_cfg, NULL, 0) == 0);
    CHECK(dialogue_page_count(&g_dlg, &g_script, &g_cfg) == 0);   /* not SAYING */
}

/* ---- Auto-advance ---------------------------------------------------------- */

/* The Dialogue's own auto_advance (the config's off): each page turns once
 * typed and read for dialogue_read_seconds; a choice still waits. */
static void test_auto_advance(void)
{
    dialogue_reset(&g_dlg);
    g_dlg.auto_advance = true;
    dialogue_reset(&g_dlg);
    CHECK(g_dlg.auto_advance);   /* a setting: reset keeps it */
    const char *ids[] = { "1" };
    dialogue_play(&g_dlg, &g_script, ids, 1);
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 10));

    const int pc = g_dlg.run.pc;
    int ticks = 0, typed_at = -1;
    while (g_dlg.run.pc == pc && ticks < 10000) {
        if (typed_at < 0 && g_dlg.reveal >= (float)dialogue_page_chars(&g_dlg, &g_script, &g_cfg)) typed_at = ticks;
        tick(false);
        ticks++;
    }
    CHECK(g_dlg.run.pc != pc && typed_at >= 0);
    const float read = dialogue_read_seconds(&g_cfg, (int)SDL_strlen("Welcome aboard."));
    const float shown = (float)(ticks - typed_at) * DT;
    CHECK(read >= g_cfg.read_min && shown >= read - DT && shown <= read + 3.0f * DT);
    CHECK(dialogue_read_seconds(&g_cfg, 400) > dialogue_read_seconds(&g_cfg, 4));
    CHECK(dialogue_read_seconds(&g_cfg, 0) == g_cfg.read_min);

    REQUIRE(tick_until(SCRIPT_STATE_CHOOSING, 100000));
    for (int i = 0; i < 3000; i++) tick(false);
    CHECK(g_dlg.run.state == SCRIPT_STATE_CHOOSING);
    tick(true);
    CHECK(flag("agreed") == 1);
    for (ticks = 0; g_dlg.active && ticks < 100000; ticks++) tick(false);   /* done = true: the walk ends */
    CHECK(!g_dlg.active);
    g_dlg.auto_advance = false;
}

/* The config's setting turns pages too; with both off nothing moves. */
static void test_auto_advance_setting(void)
{
    for (int setting = 0; setting <= 1; setting++) {
        g_cfg.auto_advance = setting == 1;
        play_one("second");
        CHECK(dialogue_auto_on(&g_dlg, &g_cfg) == (setting == 1));
        for (int i = 0; i < 2000 && g_dlg.active; i++) tick(false);
        CHECK(g_dlg.active == (setting == 0));
    }
    g_cfg.auto_advance = false;
}

/* ---- Speakers and drawing ------------------------------------------------ */

static bool same_color(Color a, Color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

/* The table's names and colours, by whole name or prefix; the script's own
 * name and the config's colour otherwise. */
static void test_speakers(void)
{
    const int keeper = script_find_name(&g_script, SCRIPT_TABLE_ACTOR, "keeper");
    const int pilot = script_find_name(&g_script, SCRIPT_TABLE_ACTOR, "pilot");
    const int son = script_find_name(&g_script, SCRIPT_TABLE_ACTOR, "son_2");
    CHECK(SDL_strcmp(dialogue_speaker_name(&g_script, &g_cfg, keeper), "The Keeper") == 0);
    CHECK(SDL_strcmp(dialogue_speaker_name(&g_script, &g_cfg, pilot), "pilot") == 0);
    CHECK(SDL_strcmp(dialogue_speaker_name(&g_script, &g_cfg, son), "son_2") == 0);   /* shown NULL: its own */
    CHECK(SDL_strcmp(dialogue_speaker_name(&g_script, &g_cfg, -1), "") == 0);
    CHECK(same_color(dialogue_speaker_color(&g_script, &g_cfg, keeper), SPEAKERS[0].color));
    CHECK(same_color(dialogue_speaker_color(&g_script, &g_cfg, son), SPEAKERS[1].color));
    CHECK(same_color(dialogue_speaker_color(&g_script, &g_cfg, pilot), g_cfg.name));
    const DialogueConfig plain = dialogue_config_default();   /* no table at all */
    CHECK(SDL_strcmp(dialogue_speaker_name(&g_script, &plain, keeper), "keeper") == 0);
}

/* Draws the box into a collecting renderer; returns how many vertices, and
 * whether all of them lie inside the box (a little slack for the glow). */
static Uint32 draw_box(bool *inside)
{
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
    dialogue_draw(&g_dlg, &g_script, &g_cfg, &r, 0.1f);
    Uint32 count = 0;
    const Vertex *v = renderer_collected(&r, &count);
    const DialogueLayout b = dialogue_layout(&g_dlg, &g_cfg);
    const float slack = 40.0f;
    *inside = true;
    for (Uint32 i = 0; i < count; i++) {
        if (SDL_fabsf(v[i].x - b.center.x) > b.size.x * 0.5f + slack) *inside = false;
        if (SDL_fabsf(v[i].y - b.center.y) > b.size.y * 0.5f + slack) *inside = false;
    }
    CHECK(renderer_stats(&r).dropped == 0);
    return count;
}

/* Nothing when nothing shows; the box, the name and the typed part of the
 * page when saying (more as it types); the options when choosing. */
static void test_draw(void)
{
    bool inside = false;
    dialogue_reset(&g_dlg);
    CHECK(draw_box(&inside) == 0);
    play_one("1");
    REQUIRE(tick_until(SCRIPT_STATE_SAYING, 100));
    const Uint32 early = draw_box(&inside);
    CHECK(early > 0 && inside);
    tick(true);   /* all typed */
    const Uint32 typed = draw_box(&inside);
    CHECK(typed > early && inside);
    const DialogueLayout b = dialogue_layout(&g_dlg, &g_cfg);
    CHECK(SDL_fabsf(b.center.x - 960.0f) < 0.01f && SDL_fabsf(b.bottom - (1080.0f - g_cfg.box_bottom)) < 0.01f);
    while (g_dlg.active && g_dlg.run.state != SCRIPT_STATE_CHOOSING) tick(true);
    REQUIRE(g_dlg.run.state == SCRIPT_STATE_CHOOSING);
    CHECK(draw_box(&inside) > 0 && inside);
}

int main(void)
{
    printf("test_dialogue\n");
    if (!setup()) {   /* REQUIRE returns nothing: main returns the count */
        CHECK(false);
        return test_finish();
    }
    test_plays_through();
    test_no_keys_never_advance();
    test_go_on_mid_typing();
    test_blips();
    test_paging();
    test_same_line_again();
    test_choice();
    test_pointer();
    test_wait_for_done();
    test_unknown_scene_skipped();
    test_auto_advance();
    test_auto_advance_setting();
    test_speakers();
    test_draw();
    return test_finish();
}
