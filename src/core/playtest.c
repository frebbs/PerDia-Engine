/* =============================================================================
 * core/playtest.c: a playtest's run and its watch (see playtest.h)
 *
 * The run is the replay harness's loop (core/players.h, players_play) with
 * three things more: the World is started from the game's named level, the
 * goals are checked after every tick, and the watch turns each tick's
 * readout and events into the report. The engine's own agents (random,
 * idle) are here too; "bot" is players_bot.
 * ============================================================================= */

#include "core/playtest.h"

#include <SDL3/SDL.h>
#include "core/config.h"     /* GAME_TICK_RATE, GAME_TICK_DT */
#include "core/game_mode.h"  /* game_mode_offered */
#include "core/players.h"
#include "core/rng.h"
#include "core/why.h"         /* the decisions, for a dump where a run ended */
#include "core/world_open.h"  /* world_open_write */
#include "game/game_info.h"  /* GAME_WINDOW_NAME */
#include "game/world.h"
#include "perdia_version.h"  /* PERDIA_GAME_VERSION, PERDIA_ENGINE_VERSION (written by CMake) */

/* ---- The watch ------------------------------------------------------------------------ */

static void copy_word(char *to, size_t size, const char *from)
{
    SDL_strlcpy(to, from != NULL ? from : "", size);
}

void playtest_watch_start(PlaytestWatch *watch, const PlaytestGame *game, int goal, const char *level, const char *agent, Uint64 seed)
{
    SDL_zerop(watch);   /* the report too: every byte, padding and all */
    PlaytestReport *r = &watch->report;
    copy_word(r->game, sizeof r->game, GAME_WINDOW_NAME);
    copy_word(r->game_version, sizeof r->game_version, PERDIA_GAME_VERSION);
    copy_word(r->engine, sizeof r->engine, PERDIA_ENGINE_VERSION);
    copy_word(r->level, sizeof r->level, level);
    copy_word(r->agent, sizeof r->agent, agent);
    r->seed = seed;
    r->tick_rate = GAME_TICK_RATE;
    r->result_tick = -1;
    r->goal_count = SDL_min(game->goal_count, PLAYTEST_GOALS_MAX);
    for (int g = 0; g < r->goal_count; g++) {
        copy_word(r->goals[g].name, sizeof r->goals[g].name, game->goals[g].name);
        r->goals[g].state = PLAYTEST_GOING;
        r->goals[g].tick = -1;
    }
    watch->goal = SDL_clamp(goal, 0, SDL_max(r->goal_count - 1, 0));
    if (r->goal_count > 0) copy_word(r->goal, sizeof r->goal, game->goals[watch->goal].name);
}

/* The goals' states after this tick: the first change of each is kept. */
static void watch_goals(PlaytestWatch *watch, const PlaytestGoalState *goals)
{
    PlaytestReport *r = &watch->report;
    for (int g = 0; g < r->goal_count; g++) {
        if (r->goals[g].state != PLAYTEST_GOING || goals[g] == PLAYTEST_GOING) continue;
        r->goals[g].state = goals[g];
        r->goals[g].tick = r->ticks;
    }
    r->result = r->goals[watch->goal].state;
    r->result_tick = r->goals[watch->goal].tick;
}

/* Damage, from the fall in the readout's health numbers since the last tick. */
static void watch_damage(PlaytestWatch *watch, const PlaytestState *st, bool shot)
{
    PlaytestReport *r = &watch->report;
    if (!watch->had_state) return;
    const PlaytestState *was = &watch->last;
    if (was->alive && st->health < was->health) {
        r->damage_taken += was->health - st->health;
        const bool recent = watch->harm != NULL && (float)(r->ticks - watch->harm_tick) <= PLAYTEST_HARM_SECONDS * (float)GAME_TICK_RATE;
        watch->hurt_by = recent ? watch->harm : "unknown";
    }
    if (st->foes_health < was->foes_health) {
        r->damage_given += was->foes_health - st->foes_health;
        if (shot) r->hits++;   /* a tick with a shot in which a foe's health fell: a hit */
    }
}

static void watch_death(PlaytestWatch *watch, const PlaytestState *st)
{
    PlaytestReport *r = &watch->report;
    if (r->death_count < PLAYTEST_DEATHS_MAX) {
        PlaytestDeath *d = &r->deaths[r->death_count];
        d->tick = r->ticks;
        d->at = st->at;
        copy_word(d->place, sizeof d->place, st->place);
        copy_word(d->cause, sizeof d->cause, watch->hurt_by != NULL ? watch->hurt_by : "unknown");
    }
    r->death_count++;
}

/* The tick's events: harms first (a blast hurts in the tick it goes off),
 * then the damage, then the rest. */
static void watch_events(PlaytestWatch *watch, const PlaytestGame *game, const PlaytestState *st, const GameEvent *events, int count)
{
    PlaytestReport *r = &watch->report;
    bool shot = false;
    for (int i = 0; i < count; i++) {
        const char *label = NULL;
        if (events[i].type == EVT_SHOT_FIRED) shot = true;
        if (game->event != NULL && game->event(&events[i], &label) == PLAYTEST_COUNT_HARM) {
            watch->harm = label != NULL ? label : "a harm";
            watch->harm_tick = r->ticks;
        }
    }
    watch_damage(watch, st, shot);
    for (int i = 0; i < count; i++) {
        const char *label = NULL;
        if (events[i].type == EVT_SHOT_FIRED) r->shots++;
        if (events[i].type == EVT_PLAYER_HIT) watch_death(watch, st);   /* the engine's event: a life lost */
        switch (game->event != NULL ? game->event(&events[i], &label) : PLAYTEST_COUNT_NONE) {
        case PLAYTEST_COUNT_KILL:   r->kills++; break;
        case PLAYTEST_COUNT_PICKUP: r->pickups++; break;
        case PLAYTEST_COUNT_SECRET: r->secrets++; break;
        default: break;
        }
    }
}

/* The route (each place entered) and the track (a position a second). */
static void watch_route(PlaytestWatch *watch, const PlaytestState *st)
{
    PlaytestReport *r = &watch->report;
    const char *was = watch->had_state ? watch->last.place : NULL;
    if (st->place != NULL && (was == NULL || SDL_strcmp(was, st->place) != 0)) {
        if (r->route_count < PLAYTEST_ROUTE_MAX) {
            r->route[r->route_count].tick = r->ticks;
            copy_word(r->route[r->route_count].place, sizeof r->route[0].place, st->place);
        }
        r->route_count++;
    }
    if ((r->ticks - 1) % GAME_TICK_RATE == 0 && r->track_count < PLAYTEST_TRACK_MAX) r->track[r->track_count++] = st->at;
}

/* Stuck: see playtest.h. True when an episode began this tick. */
static bool watch_stuck(PlaytestWatch *watch, const PlaytestState *st)
{
    PlaytestReport *r = &watch->report;
    const bool judged = st->alive && st->playing && r->goals[watch->goal].state == PLAYTEST_GOING && st->remaining >= 0.0f;
    bool began = false;
    if (!judged) {
        watch->have_best = false;
        watch->stuck_open = false;
    } else {
        const bool new_leg = !watch->have_best || (st->remaining > watch->best + PLAYTEST_NEW_LEG && st->remaining < PLAYTEST_FAR);
        if (new_leg || st->remaining < watch->best - PLAYTEST_STUCK_GAIN) {
            watch->have_best = true;
            watch->best = st->remaining;
            watch->best_tick = r->ticks;
            watch->stuck_open = false;
        }
        const bool no_way = st->remaining >= PLAYTEST_FAR;
        const bool slow = (float)(r->ticks - watch->best_tick) >= PLAYTEST_STUCK_SECONDS * (float)GAME_TICK_RATE;
        if (!watch->stuck_open && slow) {
            watch->stuck_open = true;
            began = true;
            if (r->stuck_count < PLAYTEST_STUCK_MAX) {
                PlaytestStuck *s = &r->stuck[r->stuck_count];
                s->tick = watch->best_tick;
                s->ticks = r->ticks - watch->best_tick;
                s->at = st->at;
                copy_word(s->place, sizeof s->place, st->place);
                copy_word(s->why, sizeof s->why, no_way ? "no way leads to the goal" : "no progress towards the goal");
            }
            r->stuck_count++;
            r->stuck_ticks += r->ticks - watch->best_tick;
        } else if (watch->stuck_open) {
            r->stuck_ticks++;
            if (r->stuck_count <= PLAYTEST_STUCK_MAX) r->stuck[r->stuck_count - 1].ticks++;
        }
    }
    return began;
}

bool playtest_watch_tick(PlaytestWatch *watch, const PlaytestGame *game, const PlaytestState *st, const GameEvent *events, int count,
                         const PlaytestGoalState *goals)
{
    watch->report.ticks++;
    watch_goals(watch, goals);
    watch_events(watch, game, st, events, count);
    watch_route(watch, st);
    const bool began = watch_stuck(watch, st);
    watch->had_state = true;
    SDL_zero(watch->last);   /* field by field over zeroes: no caller's padding comes into the watch */
    watch->last.playing = st->playing;
    watch->last.alive = st->alive;
    watch->last.at = st->at;
    watch->last.health = st->health;
    watch->last.foes_health = st->foes_health;
    watch->last.place = st->place;
    watch->last.remaining = st->remaining;
    return began;
}

void playtest_watch_why(PlaytestWatch *watch, const char *text)
{
    PlaytestReport *r = &watch->report;
    if (r->stuck_count < 1 || r->stuck_count > PLAYTEST_STUCK_MAX || text == NULL || text[0] == '\0') return;
    copy_word(r->stuck[r->stuck_count - 1].why, sizeof r->stuck[0].why, text);
}

void playtest_watch_end(PlaytestWatch *watch, PlaytestEnd end, Uint64 print)
{
    watch->report.end = end;
    watch->report.print = print;
}

/* ---- The engine's own agents --------------------------------------------------------------- */

/* Chance: every quarter second a new random push of the move axes, a turn,
 * and each game action held one time in eight. Its state is one generator,
 * seeded with the run's seed. */
typedef struct RandomAgent {
    Rng   rng;
    float move_x, move_y, turn;
    bool  held[ACTION_GAME_COUNT > 0 ? ACTION_GAME_COUNT : 1];
} RandomAgent;

static RandomAgent g_random;   /* one run at a time (playtest.h) */

static void random_act(void *self, const AgentView *view, Input *out)
{
    RandomAgent *a = self;
    if ((view->tick - 1) % (GAME_TICK_RATE / 4) == 0) {
        a->move_x = (float)rng_range(&a->rng, -1, 2);
        a->move_y = (float)rng_range(&a->rng, -1, 2);
        a->turn = rng_float_range(&a->rng, -8.0f, 8.0f);   /* mouse units a tick: the game's own (a few degrees) */
        for (int k = 0; k < ACTION_GAME_COUNT; k++) a->held[k] = rng_range(&a->rng, 0, 8) == 0;
    }
    for (int k = 0; k < ACTION_COUNT; k++) {
        out->was_down[k] = out->down[k];
        out->down[k] = k < ACTION_GAME_COUNT && a->held[k];
        out->pressed[k] = out->down[k] && !out->was_down[k];
    }
    out->move_x = a->move_x;   /* the first two axes are the move's (input/input.h) */
    out->move_y = a->move_y;
    if (AXIS_COUNT > 0) out->axis[0] = a->move_x;
    if (AXIS_COUNT > 1) out->axis[1] = a->move_y;
    out->mouse_dx = a->turn;
}

int playtest_find_level(const PlaytestGame *game, const char *name)
{
    for (int i = 0; name != NULL && i < game->level_count; i++) {
        if (SDL_strcmp(game->levels[i].name, name) == 0) return i;
    }
    return -1;
}

int playtest_find_goal(const PlaytestGame *game, const char *name)
{
    for (int i = 0; name != NULL && i < game->goal_count; i++) {
        if (SDL_strcmp(game->goals[i].name, name) == 0) return i;
    }
    return -1;
}

static const char *const ENGINE_AGENTS[] = { "bot", "random", "idle" };

bool playtest_agent_known(const PlaytestGame *game, const char *name)
{
    for (int i = 0; name != NULL && i < game->agent_count; i++) {
        if (SDL_strcmp(game->agents[i].name, name) == 0) return true;
    }
    for (int i = 0; name != NULL && i < (int)SDL_arraysize(ENGINE_AGENTS); i++) {
        if (SDL_strcmp(ENGINE_AGENTS[i], name) == 0) return true;
    }
    return false;
}

/* The agent named in 'spec', made for its goal and seed. */
static Agent make_agent(const PlaytestGame *game, const PlaytestSpec *spec)
{
    for (int i = 0; i < game->agent_count; i++) {
        if (SDL_strcmp(game->agents[i].name, spec->agent) == 0) return game->agents[i].make(spec->goal, spec->seed);
    }
    if (SDL_strcmp(spec->agent, "bot") == 0) return players_bot();
    if (SDL_strcmp(spec->agent, "random") == 0) {
        SDL_zero(g_random);
        rng_seed(&g_random.rng, spec->seed, 11u);
        return (Agent){ .name = "random", .sees = AGENT_SEES_NOTHING, .act = random_act, .self = &g_random };
    }
    return (Agent){ .name = "idle" };   /* nothing held, every tick */
}

PlaytestSpec playtest_spec(const PlaytestGame *game, const char *level, const char *goal, const char *agent, Uint64 seed)
{
    PlaytestSpec s;
    SDL_zero(s);
    s.level = playtest_find_level(game, level);
    s.goal = playtest_find_goal(game, goal);
    copy_word(s.agent, sizeof s.agent, agent);
    s.seed = seed;
    return s;
}

void playtest_setup(GameSetup *out, Uint64 seed)
{
    SDL_zerop(out);
    int mode = 0;
    while (mode < MODE_COUNT - 1 && !game_mode_offered((GameMode)mode)) mode++;
    out->mode = (GameMode)mode;
    out->difficulty = DIFFICULTY_NORMAL;
    out->seed = seed;
    out->speed_percent = 100;
}

int playtest_ticks(const PlaytestGame *game, const PlaytestSpec *spec)
{
    if (spec->replay != NULL) return spec->replay->count;
    if (spec->max_ticks > 0) return spec->max_ticks;
    if (spec->goal < 0 || spec->goal >= game->goal_count) return 0;
    return (int)(game->goals[spec->goal].seconds * (float)GAME_TICK_RATE);
}

/* After a tick: the readout, the goals, the watch; how the run stands. */
static PlaytestEnd observe(const PlaytestGame *game, PlaytestWatch *watch, const World *w, int goal)
{
    PlaytestState st;
    SDL_zero(st);
    st.remaining = -1.0f;
    game->read(w, goal, &st);
    PlaytestGoalState states[PLAYTEST_GOALS_MAX];
    const float seconds = (float)(watch->report.ticks + 1) / (float)GAME_TICK_RATE;
    for (int g = 0; g < watch->report.goal_count; g++) states[g] = game->goals[g].check(w, seconds);
    const int count = SDL_min(w->events.count, EVENT_QUEUE_MAX);
    if (playtest_watch_tick(watch, game, &st, w->events.items, count, states) && game->why != NULL) {
        char why[PLAYTEST_WHY];
        why[0] = '\0';
        game->why(w, goal, why, sizeof why);
        playtest_watch_why(watch, why);
    }
    watch->report.events_dropped += w->events.dropped;
    if (states[goal] == PLAYTEST_MET) return PLAYTEST_END_MET;
    if (states[goal] == PLAYTEST_FAILED) return PLAYTEST_END_FAILED;
    if (!st.playing) return PLAYTEST_END_GAME_OVER;
    return PLAYTEST_END_RUNNING;
}

Uint64 playtest_run(const PlaytestGame *game, const PlaytestSpec *spec, PlaytestWatch *watch, InputTape *record)
{
    static World w;     /* large: static, one run at a time */
    static Players p;
    if (spec->level < 0 || spec->level >= game->level_count || spec->goal < 0 || spec->goal >= game->goal_count) return 0;
    if (spec->replay == NULL && !playtest_agent_known(game, spec->agent)) return 0;
    GameSetup setup;
    playtest_setup(&setup, spec->seed);
    game->levels[spec->level].start(&w, &setup);
    if (game->begin != NULL) game->begin(&w);
    players_start(&p, 1);
    players_seat(&p, 0, spec->replay != NULL ? players_tape(&p, 0, spec->replay) : make_agent(game, spec));
    p.record = record;
    playtest_watch_start(watch, game, spec->goal, game->levels[spec->level].name, spec->agent, spec->seed);
    static WhyLog log;   /* the decisions, for a dump at the end (observed only: the print is the same without) */
    why_reset(&log);
    if (spec->dump != NULL) why_attach(&log);
    Uint64 print = players_print(PLAYERS_PRINT_START, NULL, &w);
    const int limit = playtest_ticks(game, spec);
    PlaytestEnd end = PLAYTEST_END_RUNNING;
    for (int t = 0; t < limit; t++) {
        const Input *in = players_tick(&p, NULL, &w);
        world_update(&w, in, p.count, GAME_TICK_DT);
        print = players_print(print, &p, &w);
        const PlaytestEnd now = observe(game, watch, &w, spec->goal);
        if (now != PLAYTEST_END_RUNNING && end == PLAYTEST_END_RUNNING) end = now;
        if (end != PLAYTEST_END_RUNNING && spec->replay == NULL) break;   /* a replay plays its whole tape: the run may have gone on */
    }
    if (end == PLAYTEST_END_RUNNING) end = PLAYTEST_END_TIME;
    if (spec->dump != NULL) {
        why_attach(NULL);
        (void)world_open_write(spec->dump, &w, p.tick, NULL, &log);   /* the World where the run ended: met, failed, over or out of time */
    }
    playtest_watch_end(watch, end, print);
    return print;
}
