/* =============================================================================
 * tests/test_labs.c: the labs, as the labs.* tests of ctest
 *
 * One program, three jobs, chosen by its argument:
 *   no argument  (ctest labs.labs)  the FRAMEWORK: the table's words, the
 *       groups (every lab is in one, and the groups together hold every lab),
 *       the World that moves between labs and its list, the demo;
 *   a group's name  (ctest labs.ui, labs.lit, ...: one test for each name
 *       in PERDIA_LAB_GROUPS of game.cmake)  only THAT group's labs, each
 *       started, played by its own bot for ten seconds of ticks, played
 *       again from the same seed (the two states must be the same, byte for
 *       byte: the rules are pure), drawn into a collecting renderer
 *       (render/renderer.h: no window, no GPU) that must not overflow, and
 *       then its own self-check, if its file has one (the 'check' of its
 *       LAB_DEFINE, game/lab.h). So "ctest -R labs.ui" tests the UI labs only.
 * A new lab adds nothing here: its file is the whole unit (code, check,
 * registration). The big things (a LabRun holds a whole LabState, a World
 * more, a Renderer its run list) are 'static': too big for the stack.
 * ============================================================================= */

#include "test_common.h"
#include "labs_test.h"   /* LabRun, run_lab, draw_lab (game/labs_run.h) */

#include <SDL3/SDL.h>
#include "core/tuning.h"
#include "game/demo_bot.h"
#include "states/state.h"     /* howto_*: the HOW TO PLAY pages */
#include "render/vecfont.h"   /* vecfont_drawable */

/* Every word the game puts on screen has a glyph of its own in the vector
 * font: printable ASCII (render/vecfont.h). A control character would draw
 * nothing and a byte past ASCII (an accented letter) a '?'. */
static bool drawable(const char *s)
{
    return vecfont_drawable(s);
}

/* The table: words, names found again, ids that wrap. */
static void test_list_of_labs(void)
{
    CHECK(lab_count() > 0 && lab_find("no such lab") == LAB_NONE && lab_find(NULL) == LAB_NONE);
    CHECK(SDL_strcmp(lab_def(0)->name, "hello") == 0);   /* HELLO first */
    for (int i = 0; i < lab_count(); i++) {
        const LabDef *def = lab_def(i);
        CHECK(drawable(def->title) && drawable(def->line) && def->title[0] != '\0');
        if (!drawable(def->title) || !drawable(def->line)) fprintf(stderr, "  in lab %s\n", def->name);
        CHECK(lab_find(def->name) == i);   /* found again, so no two share a name */
        if (i > 1) CHECK(SDL_strcmp(lab_def(i - 1)->name, def->name) < 0);   /* the rest in alphabetical order */
        CHECK(def->start != NULL && def->update != NULL && def->draw != NULL && def->bot != NULL);
        CHECK(def->state_size > 0 && def->state_size <= sizeof(LabState));
    }
    CHECK(lab_step(0, -1) == lab_count() - 1 && lab_step(lab_count() - 1, 1) == 0);
}

/* The groups: every lab is in one of the groups game.cmake names, and no
 * group is empty, so the labs.<group> tests together play every lab. The
 * list's rows are each group's heading and then its labs. The arena is not
 * much bigger than the biggest lab's state. */
static void test_groups_cover_all_labs(void)
{
    int total = 0;
    CHECK(lab_group_count() > 0 && lab_group_find("no such group") == LAB_NONE);
    for (int g = 0; g < lab_group_count(); g++) {
        CHECK(lab_group_find(lab_group_name(g)) == g);
        CHECK(lab_group_size(g) > 0);
        if (lab_group_size(g) == 0) fprintf(stderr, "  group %s has no lab\n", lab_group_name(g));
        total += lab_group_size(g);
    }
    for (int i = 0; i < lab_count(); i++) {
        CHECK(lab_group_of(i) != LAB_NONE);
        if (lab_group_of(i) == LAB_NONE) fprintf(stderr, "  lab %s names the group \"%s\", which game.cmake does not list\n", lab_def(i)->name, lab_def(i)->group);
    }
    CHECK(total == lab_count());
    CHECK(lab_list_count() == lab_count() + lab_group_count());
    int expect_lab = 0;
    for (int row = 0; row < lab_list_count(); row++) {
        const LabListRow e = lab_list_row(row);
        if (e.lab == LAB_NONE) {
            CHECK(e.group_size == lab_group_size(e.group));
            expect_lab = lab_group_first(e.group);
        } else {
            CHECK(e.lab == expect_lab && lab_list_row_of(e.lab) == row);
            expect_lab = lab_step_in(e.lab, 1, e.group);
        }
    }
    CHECK(lab_list_step(0, 1) == 1 && lab_list_row(lab_list_step(0, -1)).lab != LAB_NONE);
    size_t largest = 0;
    for (int i = 0; i < lab_count(); i++) largest = SDL_max(largest, lab_def(i)->state_size);
    const bool fits = largest <= sizeof(LabState) && sizeof(LabState) - largest < 4096;   /* lower LAB_STATE_BYTES (game/lab.h) when the biggest lab shrank */
    CHECK(fits);
    if (!fits) fprintf(stderr, "  the biggest lab state is %zu bytes, the arena %zu\n", largest, sizeof(LabState));
}

/* Lab 'id': no crash, the same bytes from the same seed, a frame that
 * fits, and a draw that only reads: after drawing 'a', its state is still
 * byte for byte the state of 'b', which was not drawn. Then its own check. */
static void test_lab(LabId id)
{
    static LabRun a, b;
    const char *name = lab_def(id)->name;
    run_lab(&a, id, 1234, LAB_TEST_TICKS);
    run_lab(&b, id, 1234, LAB_TEST_TICKS);
    const bool same = same_bytes(&a.state, &b.state, sizeof a.state) && same_bytes(&a.rng, &b.rng, sizeof a.rng);
    CHECK(same && a.events_seen == b.events_seen);
    CHECK(a.events_dropped == 0);
    const RendererStats stats = draw_lab(id, &a.state);
    CHECK(stats.vertices > 0 && stats.dropped == 0);
    const bool only_read = !same || same_bytes(&a.state, &b.state, sizeof a.state);   /* (if they already differed, that is the failure above) */
    CHECK(only_read);
    if (!same || !only_read || a.events_dropped != 0 || stats.vertices == 0 || stats.dropped != 0) fprintf(stderr, "  in lab %s\n", name);
    const int before = lab_check_failures();
    if (lab_def(id)->check != NULL) lab_def(id)->check();
    if (lab_check_failures() != before) fprintf(stderr, "  in the check of lab %s\n", name);
}

/* Every lab of group 'group'. */
static void test_group(int group)
{
    for (int i = 0; i < lab_count(); i++) {
        if (lab_group_of(i) == group) test_lab(i);
    }
}

/* PERDIA_LAB=group:<g>: NEXT LAB and PREVIOUS LAB stay inside the group and
 * wrap round it; a group of the demo is the same; no group at start. */
static void test_world_group(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    start_game(&w, 11, DIFFICULTY_NORMAL);
    CHECK(w.lab_group == LAB_NONE);
    const int group = lab_group_find("lit");
    world_pin_group(&w, group);
    CHECK(w.lab_group == group && w.lab == lab_group_first(group));
    for (int k = 0; k < 2 * lab_group_size(group) + 1; k++) {
        lab_world_idle(&w, &in, 0.0f);
        lab_world_press(&w, &in, k % 3 == 0 ? ACTION_PREV_LAB : ACTION_NEXT_LAB);
        CHECK(lab_group_of(w.lab) == group);
    }
    world_pin_group(&w, 99);   /* no such group: nothing changes */
    CHECK(w.lab_group == group);
    static World d;
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 3, .demo = true };
    world_start(&d, &setup);
    CHECK(d.lab_group == labs_demo_group() && (d.lab_group == LAB_NONE || lab_group_of(d.lab) == d.lab_group));
}

/* NEXT LAB and PREVIOUS LAB move round the list, each lab starting afresh. */
static void test_world_switching(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    start_game(&w, 5, DIFFICULTY_NORMAL);
    CHECK(w.phase == PHASE_PLAYING && w.lab == (LabId)0 && !w.list_open);
    CHECK(saw_event(&w, EVT_GAME_STARTED, -1) && saw_event(&w, EVT_LAB_CHANGED, 0));
    for (int t = 0; t < 30; t++) lab_world_idle(&w, &in, 0.0f);
    CHECK(w.lab_time > 0.4f);
    lab_world_press(&w, &in, ACTION_NEXT_LAB);
    CHECK(w.lab == lab_step((LabId)0, 1) && w.lab_time == 0.0f && saw_event(&w, EVT_LAB_CHANGED, (int)w.lab));
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_PREV_LAB);
    CHECK(w.lab == (LabId)0);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_PREV_LAB);
    CHECK(w.lab == (LabId)(lab_count() - 1));   /* wraps round to the last */
    world_cheat_skip_wave(&w);
    CHECK(w.lab == (LabId)0);
}

/* The list: it opens on the open lab, a held key steps once, FIRE picks,
 * the pointer points; the lab waits while it is open. */
static void test_world_list(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    start_game(&w, 6, DIFFICULTY_NORMAL);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_LAB_LIST);
    CHECK(w.list_open && w.list_cursor == lab_list_row_of(w.lab));
    const float waited = w.lab_time;
    for (int t = 0; t < 10; t++) lab_world_idle(&w, &in, 1.0f);   /* down, held for ten ticks */
    CHECK(w.list_cursor == lab_list_step(lab_list_row_of(w.lab), 1) && w.lab_time == waited);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_idle(&w, &in, -1.0f);
    CHECK(w.list_cursor == lab_list_row_of(w.lab));
    /* The pointer over the first lab's row (row 1: row 0 is a group's heading) puts the cursor there; over a heading it does nothing. */
    lab_input_begin(&in);
    lab_input_end(&in);
    in.mouse_moved = in.mouse_seen = true;
    in.mouse_y = tune.list_top + tune.list_row_height * 0.5f;
    world_update(&w, &in, 1, GAME_TICK_DT);
    CHECK(w.list_cursor == lab_list_row_of(w.lab));   /* the heading: the cursor stays */
    in.mouse_y = tune.list_top + tune.list_row_height * 1.5f;
    world_update(&w, &in, 1, GAME_TICK_DT);
    CHECK(w.list_cursor == 1 && lab_list_row(1).lab != LAB_NONE);
    in.mouse_moved = false;
    lab_world_idle(&w, &in, 1.0f);
    const int picked = lab_list_row(w.list_cursor).lab;   /* the lab on the cursor's row */
    CHECK(picked != LAB_NONE);
    lab_world_press(&w, &in, ACTION_FIRE);
    CHECK(!w.list_open && w.lab == picked && saw_event(&w, EVT_LAB_CHANGED, picked));
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_LAB_LIST);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_LAB_LIST);   /* L again shuts it */
    CHECK(!w.list_open);
}

/* A tick with the pointer over list row 'row', reported as moved. */
static void point_at_row(World *w, Input *in, int row)
{
    lab_input_begin(in);
    lab_input_end(in);
    in->mouse_moved = in->mouse_seen = true;
    in->mouse_y = tune.list_top + ((float)row + 0.5f) * tune.list_row_height;
    world_update(w, in, 1, GAME_TICK_DT);
}

/* A list longer than it shows, scrolled to its end: the pointer over a
 * middle row picks that row's lab and stays on it, tick after tick, and
 * the list does not scroll under it. The keys and the wheel scroll, just
 * far enough to keep the cursor in view. (The list's rows are the groups'
 * headings and the labs; the last rows are the last group's labs.) */
static void test_world_list_scrolled(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    enum { ROWS = 5, ROW = 2 };
    const int rows = lab_list_count();
    CHECK(rows > ROWS + 4 && lab_list_row(rows - ROWS - 1).lab != LAB_NONE && lab_list_row(rows - ROWS).lab != LAB_NONE);
    tune.list_rows = ROWS;
    start_game(&w, 6, DIFFICULTY_NORMAL);
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_LAB_LIST);
    const int top_lab_row = w.list_cursor;   /* HELLO's row: the first lab of the first group */
    lab_world_idle(&w, &in, 0.0f);
    lab_world_idle(&w, &in, -1.0f);          /* up from the top: round to the last row */
    lab_world_idle(&w, &in, 0.0f);
    const int first = rows - ROWS;
    CHECK(top_lab_row == 1 && w.list_open && w.list_cursor == rows - 1 && world_list_first_row(&w) == first);
    for (int t = 0; t < 8; t++) {
        point_at_row(&w, &in, ROW);
        CHECK(w.list_cursor == first + ROW && world_list_first_row(&w) == first);
    }
    in.mouse_moved = false;
    /* Up with the key, past the top row shown: the list scrolls a row at a time. */
    for (int k = 0; k < ROW + 1; k++) {
        lab_world_idle(&w, &in, -1.0f);
        lab_world_idle(&w, &in, 0.0f);
    }
    CHECK(w.list_cursor == first - 1 && world_list_first_row(&w) == first - 1);
    /* The wheel down: the cursor goes down inside what is shown, no scroll. */
    lab_input_begin(&in);
    lab_input_end(&in);
    in.wheel = -1.0f;
    world_update(&w, &in, 1, GAME_TICK_DT);
    CHECK(w.list_cursor == first && world_list_first_row(&w) == first - 1);
    /* The pointer again, on the last row shown; a click opens exactly that lab. */
    point_at_row(&w, &in, ROWS - 1);
    point_at_row(&w, &in, ROWS - 1);
    const int picked = first - 1 + ROWS - 1;
    CHECK(w.list_cursor == picked && world_list_first_row(&w) == first - 1);
    lab_world_press(&w, &in, ACTION_FIRE);
    CHECK(!w.list_open && w.lab == lab_list_row(picked).lab);
    /* Opened again, the list is where it was left, the open lab's row in view. */
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_LAB_LIST);
    CHECK(w.list_open && w.list_cursor == picked && world_list_first_row(&w) == first - 1);
    tuning_reset(&tune);
}

/* Who gets "back" (the GAME_WANTS_BACK hook, states/play_back.h): BACK
 * shuts the list, which the World answers for while it is open; Esc still
 * pauses; with the list shut on a lab without a screen of its own, both
 * pause. play_takes_back is what states/play.c does with the answer. */
static void test_world_back(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    start_game(&w, 9, DIFFICULTY_NORMAL);
    lab_world_idle(&w, &in, 0.0f);
    CHECK(w.lab == lab_find("hello") && world_wants_back(&w) == GAME_BACK_PAUSES);
    CHECK(play_takes_back(world_wants_back(&w), false, true));   /* Backspace pauses */
    lab_world_press(&w, &in, ACTION_LAB_LIST);
    CHECK(w.list_open && world_wants_back(&w) == GAME_BACK_TO_WORLD);
    CHECK(!play_takes_back(world_wants_back(&w), false, true));  /* Backspace / pad B: to the World */
    CHECK(play_takes_back(world_wants_back(&w), true, true));    /* Esc: still the pause */
    const LabId lab = w.lab;
    lab_world_idle(&w, &in, 0.0f);
    lab_world_press(&w, &in, ACTION_BACK);   /* the World receives BACK: the list shuts, the lab stays */
    CHECK(!w.list_open && w.lab == lab && world_wants_back(&w) == GAME_BACK_PAUSES);
}

/* The demo moves on after tune.demo_lab_seconds; a pinned lab stays. */
static void test_demo(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 2027, .demo = true };
    const int ticks = (int)((tune.demo_lab_seconds + 1.0f) * (float)GAME_TICK_RATE);
    for (int pinned = 0; pinned < 2; pinned++) {
        world_start(&w, &setup);
        w.lab_pinned = pinned != 0;
        int changes = 0;
        for (int t = 0; t < ticks; t++) {
            demo_bot_input(&w, 0, &in, (Uint64)t);
            world_update(&w, &in, 1, GAME_TICK_DT);
            changes += saw_event(&w, EVT_LAB_CHANGED, -1);
            CHECK(w.events.dropped == 0);
        }
        if (pinned) CHECK(changes == 0 && w.lab_time > tune.demo_lab_seconds);
        else CHECK(changes == 1 && w.lab == lab_step((LabId)0, 1) && w.lab_time < 1.5f);
    }
}

/* One demo, as long as the engine lets it run (tune.demo_seconds,
 * states/demo.c), shows every lab: each demo starts at the first lab, so a
 * demo too short for the list would never reach the labs at its end. If
 * this fails after a lab was added: raise demo_seconds in data/tuning.cfg. */
static void test_demo_shows_every_lab(void)
{
    static World w;
    enum { MAX_LABS = 512 };
    static bool shown[MAX_LABS];   /* static: zeroed */
    Input in;
    SDL_memset(&in, 0, sizeof in);
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 2028, .demo = true };
    CHECK(lab_count() <= MAX_LABS && tune.demo_seconds >= (float)lab_count() * tune.demo_lab_seconds);
    world_start(&w, &setup);
    shown[w.lab] = true;
    for (int t = 0; t < (int)(tune.demo_seconds * (float)GAME_TICK_RATE); t++) {
        demo_bot_input(&w, 0, &in, (Uint64)t);
        world_update(&w, &in, 1, GAME_TICK_DT);
        shown[w.lab] = true;
    }
    int count = 0;
    for (int i = 0; i < lab_count() && i < MAX_LABS; i++) count += shown[i] ? 1 : 0;
    CHECK(count == lab_count());
    if (count != lab_count()) fprintf(stderr, "  the demo showed %d labs of %d\n", count, lab_count());
}

/* What one lab's bot did with the pointer is gone when the next tick's
 * controls begin: nothing of it reaches the lab the demo opens next. */
static void test_demo_pointer_is_cleared(void)
{
    static World w;
    Input in;
    SDL_memset(&in, 0, sizeof in);
    const GameSetup setup = { .mode = MODE_CLASSIC, .difficulty = DIFFICULTY_NORMAL, .seed = 2029, .demo = true };
    world_start(&w, &setup);
    w.list_open = true;   /* here the bot only presses LAB LIST: it sets no pointer field itself */
    in.mouse_x = 700.0f;
    in.mouse_y = 300.0f;
    in.mouse_moved = in.mouse_seen = true;
    for (int b = 0; b < INPUT_MOUSE_BUTTONS; b++) in.mouse_down[b] = in.mouse_pressed[b] = true;
    demo_bot_input(&w, 0, &in, 0);
    bool clear = in.mouse_x == 0.0f && in.mouse_y == 0.0f && !in.mouse_moved && !in.mouse_seen;
    for (int b = 0; b < INPUT_MOUSE_BUTTONS; b++) clear = clear && !in.mouse_down[b] && !in.mouse_pressed[b] && in.mouse_was_down[b];
    CHECK(clear);
    /* And from lab to lab: POINTER STICK's bot points every tick; on the next
     * lab's first tick the pointer is only what that lab's own bot set. */
    world_open_lab(&w, lab_find("pointer_stick"));
    for (int t = 0; t < 30; t++) {
        demo_bot_input(&w, 0, &in, (Uint64)t);
        world_update(&w, &in, 1, GAME_TICK_DT);
    }
    CHECK(in.mouse_seen && in.mouse_moved);
    world_open_lab(&w, lab_find("hello"));   /* HELLO's bot never touches the pointer */
    demo_bot_input(&w, 0, &in, 31);
    CHECK(!in.mouse_seen && !in.mouse_moved && in.mouse_x == 0.0f && in.mouse_y == 0.0f);
}

/* A whole frame, with the list open and shut, fits the batch. */
static void test_world_draw(void)
{
    static World w;
    static Renderer r;
    static Vertex buffer[RENDERER_MAX_VERTICES];
    start_game(&w, 8, DIFFICULTY_NORMAL);
    for (int open = 0; open < 2; open++) {
        w.list_open = open != 0;
        renderer_begin_collect(&r, buffer, RENDERER_MAX_VERTICES);
        world_draw(&w, &r, NULL, 0, 0.5f);
        const RendererStats stats = renderer_stats(&r);
        CHECK(stats.vertices > 0 && stats.dropped == 0);
    }
}

/* The words the labs give the engine's screens are in the vector font. */
static void test_words(void)
{
    for (int p = 0; p < howto_page_count(); p++) {
        CHECK(drawable(howto_title(p)));
        for (int l = 0; l < howto_line_count(p); l++) CHECK(drawable(howto_name(p, l)) && drawable(howto_line(p, l)));
    }
    for (int m = 0; m < MODE_COUNT; m++) CHECK(drawable(game_mode_name((GameMode)m)) && drawable(game_mode_about((GameMode)m)));
    for (int s = 0; s < SHIP_COUNT; s++) CHECK(drawable(ship_def((ShipType)s)->name) && drawable(ship_def((ShipType)s)->about));
}

int main(int argc, char **argv)
{
    if (argc > 1) {   /* a group: only its labs */
        const int group = lab_group_find(argv[1]);
        printf("test_labs %s\n", argv[1]);
        CHECK(group != LAB_NONE);
        if (group != LAB_NONE) test_group(group);
        g_failures += lab_check_failures();
        return test_finish();
    }
    printf("test_labs\n");
    test_list_of_labs();
    test_groups_cover_all_labs();
    test_world_switching();
    test_world_list();
    test_world_list_scrolled();
    test_world_group();
    test_world_back();
    test_demo();
    test_demo_shows_every_lab();
    test_demo_pointer_is_cleared();
    test_world_draw();
    test_words();
    return test_finish();
}
