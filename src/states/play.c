/* =============================================================================
 * states/play.c: playing the game

 * Runs the World one tick at a time, then dispatches the events it emitted
 * (sounds and achievements react to them, see app_dispatch_events).
 * Esc / Start and Backspace / pad B pause; on the game-over screen they
 * return to the title. A game that draws a screen of its own inside play
 * may keep them for the World while it is open (the GAME_WANTS_BACK hook,
 * states/play_back.h): then the World sees them pressed in its Input. A
 * World that is done with a run and wants the title, or the list of save
 * slots, says so through the GAME_PLAY_LEAVES hook (ui/front_menu.h).
 * ============================================================================= */

#include "states/state.h"
#include "core/words.h"   /* the game's words for a wave and a craft */

#include "core/app.h"
#include "core/config.h"
#include "core/tuning.h"   /* F7: reload the tuning file (Debug) */
#include "render/font.h"
#include "render/neon.h"

#ifdef PERDIA_DEV_CHEATS
/* Developer cheats (Debug builds only, see CMakeLists.txt), to test and move
 * through the game fast. Every one marks the run cheated (a "DEV" run never
 * enters the tables). F1 shows the list on screen. The App keeps the
 * switches (immortal, speed) so they survive starting a new game; the World
 * is told about immortality every tick. */
static const int DEV_SPEEDS[] = { 2, 4, 8, 1 };   /* half-ticks per tick: 1x, 2x, 4x, 1/2x */
enum { DEV_SPEED_COUNT = sizeof DEV_SPEEDS / sizeof DEV_SPEEDS[0] };

static void update_dev_keys(App *app)
{
    World *w = &app->world;
    const Input *in = &app->input;
    if (input_pressed(in, ACTION_DEV_HELP)) app->dev_help = !app->dev_help;
#ifndef GAME_DEV_NO_IMMORTAL
    if (input_pressed(in, ACTION_DEV_IMMORTAL)) {
        app->dev_immortal = !app->dev_immortal;
        SDL_Log("Dev cheat: immortal %s", app->dev_immortal ? "ON" : "OFF");
    }
    if (w->cheat_immortal != app->dev_immortal) world_cheat_set_immortal(w, app->dev_immortal);
#endif
    if (input_pressed(in, ACTION_DEV_SPEED)) {
        app->dev_speed = (app->dev_speed + 1) % DEV_SPEED_COUNT;
        w->cheated = true;
    }
#ifdef PERDIA_TUNING_FILE
    /* Try new numbers without rebuilding. The values apply at once; a
     * rebuild bakes the file into every build anyway. */
    if (input_pressed(in, ACTION_DEV_TUNING)) {
        tuning_load_file(&tune, PERDIA_ENGINE_TUNING_FILE);   /* the engine's defaults first... */
        tuning_load_file(&tune, PERDIA_TUNING_FILE);       /* ...then the game's file on top, as the build does */
        audio_take_tuning(&app->audio);                  /* the mixer keeps its own copy (it runs on the audio thread) */
    }
#endif
#ifndef GAME_DEV_NO_WAVES
    if (input_pressed(in, ACTION_DEV_SKIP)) world_cheat_skip_wave(w);
    if (input_pressed(in, ACTION_DEV_CLEAR)) world_cheat_clear_wave(w);
#endif
#ifdef GAME_DEV_KEYS
    GAME_DEV_KEYS(w, in);   /* the game's own cheat keys (optional: named in game/game_info.h) */
#endif
}

/* How many World ticks to run this App tick at the cheat speed: 2x / 4x
 * run two / four; 1/2x runs one every other tick. */
static int dev_ticks(App *app)
{
    int half_ticks = DEV_SPEEDS[app->dev_speed % DEV_SPEED_COUNT];
    app->dev_tick_carry += half_ticks;
    int ticks = app->dev_tick_carry / 2;
    app->dev_tick_carry %= 2;
    return ticks;
}

/* The cheat list (F1), and a reminder of what's on. */
static void draw_dev(const App *app, Renderer *r)
{
    /* Only the keys this game reads: no F6 and F10 with GAME_DEV_NO_WAVES, no F8 with
     * GAME_FRONT_NO_LAUNCH (no launch screen), no F9 with GAME_DEV_NO_IMMORTAL. */
    static const char *const LINES[] = {
        "F1  THIS LIST", "F4  GAME SPEED",
#ifndef GAME_DEV_NO_WAVES
        "F6  CLEAR THE " GAME_WORD_WAVE,
#endif
        "F7  RELOAD THE TUNING FILE",
#ifndef GAME_FRONT_NO_LAUNCH
        "F8  ON THE LAUNCH SCREEN: EVERY " GAME_WORD_CRAFT,
#endif
#ifndef GAME_DEV_NO_IMMORTAL
        "F9  IMMORTAL",
#endif
#ifndef GAME_DEV_NO_WAVES
        "F10 SKIP A " GAME_WORD_WAVE,
#endif
#ifdef GAME_DEV_HELP
        GAME_DEV_HELP,      /* the game's own lines: a list of strings with commas between */
#endif
    };
    static const char *const SPEED_NAMES[] = { "", "SPEED 2X", "SPEED 4X", "SPEED 1/2X" };
    const Color dev = { 1.0f, 0.55f, 0.1f, 1.0f };
    char status[64];
#ifdef GAME_DEV_NO_IMMORTAL
    const bool immortal = false;   /* the game has no such switch */
#else
    const bool immortal = app->dev_immortal;
#endif
    SDL_snprintf(status, sizeof status, "%s %s", immortal ? "IMMORTAL" : "",
                 SPEED_NAMES[app->dev_speed % DEV_SPEED_COUNT]);
    /* Beside the HUD's "DEV" mark, the same size. */
    const float size = tune.hud_text_size * 0.7f;
    font_draw_text(r, status, vec2(tune.hud_margin + font_text_width("DEV  ", size), tune.hud_text_y + tune.hud_text_size * 1.6f),
                   size, FONT_ALIGN_LEFT, dev);
    if (!app->dev_help) return;
    const int n = (int)(sizeof LINES / sizeof LINES[0]);
    const float line = tune.hud_hint_size * 1.6f, top = (float)GAME_HEIGHT * 0.5f - line * (float)n * 0.5f;
    /* The panel fits its longest line. */
    float widest = 0.0f;
    for (int i = 0; i < n; i++) widest = SDL_max(widest, font_text_width(LINES[i], tune.hud_hint_size));
    neon_panel(r, vec2((float)GAME_WIDTH * 0.5f, (float)GAME_HEIGHT * 0.5f), vec2(widest + 100.0f, line * (float)n + 60.0f), dev, 0.85f);
    for (int i = 0; i < n; i++) {
        font_draw_text(r, LINES[i], vec2((float)GAME_WIDTH * 0.5f - widest * 0.5f, top + line * (float)i), tune.hud_hint_size, FONT_ALIGN_LEFT, dev);
    }
}
#endif

/* The music for what's happening. app_play_music does nothing if that
 * track is already playing, so calling this every tick is cheap. */
static void play_music_for_world(App *app)
{
    app_play_music(app, app_music_for_world(&app->world));
}

static void play_enter(App *app)
{
    play_music_for_world(app);
}

/* The World's ticks of this App tick (one; the speed cheat makes 0, 1, 2 or 4), each followed by its events,
 * then the game's GAME_BETWEEN_TICKS hook: after the ticks, whether or not a frame is drawn. Before each
 * World tick the players' agents are asked for theirs (core/players.h): the person at the devices (seated
 * by app_start_setup) copies the devices' tick, so at a cheat speed of two or four the same controls are
 * handed to each of the App tick's World ticks, as they always were. */
static void play_tick_world(App *app, float dt)
{
    int ticks = 1;
#ifdef PERDIA_DEV_CHEATS
    ticks = dev_ticks(app);   /* the speed cheat: 0, 1, 2 or 4 World ticks this App tick */
#endif
    for (int t = 0; t < ticks; t++) {
        const Input *in = players_tick(&app->players, &app->input, &app->world);
        world_update(&app->world, in, app->players.count, dt);
        app_tape_ticked(app);   /* the run's fingerprint and its tape (core/app_tape.h) */
        app_dispatch_events(app);
    }
    app_between_ticks(app);
}

/* Did the World ask to leave play (the game's GAME_PLAY_LEAVES hook)? Then
 * play is left for the title (FRONT_ROUTE_TITLE names just that), and for FRONT_ROUTE_SLOTS the list of save
 * slots is opened over it, as if the title's row 'action' had been chosen
 * (its BACK then lands on the title); true: the stack has changed. */
static bool play_leaves(App *app)
{
#ifdef GAME_PLAY_LEAVES
    int action = 0;   /* the game's own action for FRONT_ROUTE_SLOTS: written by the hook */
    const FrontRoute route = GAME_PLAY_LEAVES(&app->world, &action);
    if (route == FRONT_ROUTE_NONE) return false;
    state_reset(app, STATE_TITLE);
    if (route == FRONT_ROUTE_SLOTS) {
        SlotsScreen *s = &app->screens.slots;
        s->action = action;
        if (app_slots_open(action, &s->list)) state_push(app, STATE_SLOTS);
    }
    return true;
#else
    (void)app;   /* a game that never asks leaves play by the menu key only */
    return false;
#endif
}

static void play_update(App *app, float dt)
{
    /* 'menu': the play screen takes this press (pause, or the title at
     * game over). Unless the game's hook keeps it for the World (asked
     * about the World as the last tick left it, states/play_back.h). */
    const bool menu = play_takes_back(app_wants_back(&app->world), input_pressed(&app->input, ACTION_MENU),
                                      input_pressed(&app->input, ACTION_BACK));

    if (app->world.phase != PHASE_GAME_OVER) {
        app->screens.play.score_checked = false;   /* a new game (also FIRE's "play again" inside the World) */
    } else if (!app->screens.play.score_checked && app_front_flags().no_scores) {
        app->screens.play.score_checked = true;   /* a game that keeps no score (no GAME_SCORE_RUN hook): no name entry */
    } else if (!app->screens.play.score_checked && (app->world.phase_time >= tune.game_over_score_delay || menu)) {
        /* M14 review: Esc/Back in that first second used to skip this check
         * and go straight to the title, losing a top-10 score. Now the
         * check comes first; a press that leads to name entry is used up. */
        /* (After GAME_OVER_SCORE_DELAY: "GAME OVER" shows first, and a FIRE still held from
         * the last fight can't type a letter. The World ignores FIRE on this
         * screen for 1.2 s, so a replay can't slip in before this.) */
        /* M13: the game has just ended. A score that makes its top-10
         * table asks for initials first (an overlay on the game-over
         * screen); the name entry then shows the table. */
        app->screens.play.score_checked = true;
        ScoreEntry run;   /* the run's entry, from the game's GAME_SCORE_RUN hook */
        int rank = app_score_rank(app, &run);
        if (rank >= 0) {
            NameEntryScreen *n = &app->screens.name_entry;
            n->run = run;   /* a copy: the name entry files it */
            SDL_memcpy(n->initials, app->scores.last_initials, sizeof n->initials);   /* last time's initials, ready to confirm */
            n->rank = rank;
            state_push(app, STATE_NAME_ENTRY);
            return;
        }
    }
    if (app->world.phase == PHASE_GAME_OVER) {
        app_record_progress(app);   /* cheap: only saves when something changed */
        if (menu) {
            app_ui_sound(app, SFX_MENU_BACK);   /* the game-over screen left with the menu key */
            app_play_left(app, GAME_PLAY_LEFT_TITLE);   /* the game's files, once more before the World goes */
            state_reset(app, STATE_TITLE);
            return;
        }
    } else if (menu) {
        state_push(app, STATE_PAUSE);
        return;
    }

#ifdef PERDIA_DEV_CHEATS
    update_dev_keys(app);
#endif

    /* Accessibility (M10 stage 5). The speed setting can change in the pause
     * menu's settings, so the World hears it every tick (to mark the run). */
    world_set_speed(&app->world, save_speed_percent(app->save.settings.game_speed));
    /* Auto-fire is the person's agent's (core/players.h): it works on the
     * player's own Input, never on the devices' (used by the menus), so the
     * menus never see the fake presses, and a recorded run holds them. */
    app->players.person.autofire = app->save.settings.autofire;
    play_tick_world(app, dt);
    if (play_leaves(app)) return;   /* the stack has changed */
    play_music_for_world(app);
    /* Adaptive music: calm when things are quiet, full when the pressure
     * is on (world_music_intensity; the real mix is built in M12). */
    audio_set_music_intensity(&app->audio, world_music_intensity(&app->world));
    /* Lifetime stats (M10): time actually spent playing (cheated runs don't count). */
    if (app->world.phase == PHASE_PLAYING && !app->world.cheated) {
        stats_add_play_time(&app->stats, dt);
    }
}

static void play_draw(App *app, float alpha)
{
#ifdef GAME_FRAME_INPUT
    /* What came in since the last tick (the mouse's motion not yet used by
     * a tick: Input.mouse_dx_pending / mouse_dy_pending), for the drawing
     * only: a first-person view turns with it between ticks. */
    GAME_FRAME_INPUT(&app->world, &app->input);
#endif
    world_draw(&app->world, &app->renderer, &app->art, app->ui_ticks, alpha);
#ifdef PERDIA_DEV_CHEATS
    draw_dev(app, &app->renderer);
#endif
}

const StateDef STATE_DEF_PLAY = {
    .name    = "play",
    .overlay = false,
    .enter   = play_enter,
    .update  = play_update,
    .draw    = play_draw,
};
