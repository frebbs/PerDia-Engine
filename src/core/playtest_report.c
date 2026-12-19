/* =============================================================================
 * core/playtest_report.c: a playtest's report as text and as JSON
 * (see playtest.h)
 *
 * Both are built with kv_appendf (systems/kvfile.h), one piece at a time
 * into the caller's buffer: if a piece does not fit the whole report is
 * refused (0), never cut short. Times are written as seconds with two
 * decimals and as ticks, positions in metres with two decimals: the same
 * report gives the same bytes on every machine.
 * ============================================================================= */

#include "core/playtest.h"

#include <SDL3/SDL.h>
#include "systems/kvfile.h"   /* kv_appendf */

const char *playtest_state_name(PlaytestGoalState s)
{
    switch (s) {
    case PLAYTEST_MET:    return "met";
    case PLAYTEST_FAILED: return "failed";
    default:              return "going";
    }
}

const char *playtest_end_name(PlaytestEnd e)
{
    switch (e) {
    case PLAYTEST_END_MET:       return "goal met";
    case PLAYTEST_END_FAILED:    return "goal failed";
    case PLAYTEST_END_GAME_OVER: return "game over";
    case PLAYTEST_END_TIME:      return "time up";
    default:                     return "running";
    }
}

/* Seconds from ticks, at the report's tick rate. */
static double secs(const PlaytestReport *r, int ticks)
{
    return (double)ticks / (double)SDL_max(r->tick_rate, 1);
}

/* ---- Text ------------------------------------------------------------------------------ */

static bool text_head(const PlaytestReport *r, char *out, size_t size, size_t *used)
{
    const PlaytestGoalResult *g = r->goal_count > 0 ? &r->goals[0] : NULL;
    for (int i = 0; i < r->goal_count; i++) {
        if (SDL_strcmp(r->goals[i].name, r->goal) == 0) g = &r->goals[i];
    }
    bool ok = kv_appendf(out, size, used, "PLAYTEST  %s %s (engine %s)\n", r->game, r->game_version, r->engine) &&
              kv_appendf(out, size, used, "level     %s\nagent     %s\nseed      %llu\n", r->level, r->agent, (unsigned long long)r->seed);
    if (ok && g != NULL && g->state != PLAYTEST_GOING) {
        ok = kv_appendf(out, size, used, "goal      %s: %s at %.2f s (tick %d)\n", r->goal, playtest_state_name(g->state), secs(r, g->tick), g->tick);
    } else if (ok) {
        ok = kv_appendf(out, size, used, "goal      %s: not met\n", r->goal);
    }
    return ok && kv_appendf(out, size, used, "ended     %s after %.2f s (%d ticks)\ngoals    ", playtest_end_name(r->end), secs(r, r->ticks), r->ticks);
}

static bool text_goals_and_counts(const PlaytestReport *r, char *out, size_t size, size_t *used)
{
    bool ok = true;
    for (int i = 0; ok && i < r->goal_count; i++) {
        const PlaytestGoalResult *g = &r->goals[i];
        if (g->state == PLAYTEST_GOING) ok = kv_appendf(out, size, used, " %s going%s", g->name, i + 1 < r->goal_count ? "," : "");
        else ok = kv_appendf(out, size, used, " %s %s %.2f s%s", g->name, playtest_state_name(g->state), secs(r, g->tick), i + 1 < r->goal_count ? "," : "");
    }
    return ok && kv_appendf(out, size, used, "\ndeaths    %d\ndamage    taken %d, given %d\nshots     %d fired, %d hit\n", r->death_count,
                            r->damage_taken, r->damage_given, r->shots, r->hits) &&
           kv_appendf(out, size, used, "kills     %d\npickups   %d\nsecrets   %d\n", r->kills, r->pickups, r->secrets);
}

static bool text_lists(const PlaytestReport *r, char *out, size_t size, size_t *used)
{
    bool ok = kv_appendf(out, size, used, "route    ");
    const int route = SDL_min(r->route_count, PLAYTEST_ROUTE_MAX);
    for (int i = 0; ok && i < route; i++) {
        ok = kv_appendf(out, size, used, " %.2f s %s%s", secs(r, r->route[i].tick), r->route[i].place, i + 1 < route ? "," : "");
    }
    if (ok && r->route_count > route) ok = kv_appendf(out, size, used, " (and %d more)", r->route_count - route);
    const int deaths = SDL_min(r->death_count, PLAYTEST_DEATHS_MAX);
    for (int i = 0; ok && i < deaths; i++) {
        const PlaytestDeath *d = &r->deaths[i];
        ok = kv_appendf(out, size, used, "\ndied      %.2f s at (%.2f, %.2f, %.2f) in %s: %s", secs(r, d->tick),
                        (double)d->at.x, (double)d->at.y, (double)d->at.z, d->place[0] ? d->place : "-", d->cause);
    }
    if (ok) ok = kv_appendf(out, size, used, "\nstuck     %d time%s, %.2f s in all\n", r->stuck_count, r->stuck_count == 1 ? "" : "s", secs(r, r->stuck_ticks));
    const int stuck = SDL_min(r->stuck_count, PLAYTEST_STUCK_MAX);
    for (int i = 0; ok && i < stuck; i++) {
        const PlaytestStuck *s = &r->stuck[i];
        ok = kv_appendf(out, size, used, "  from %.2f s for %.2f s at (%.2f, %.2f, %.2f) in %s: %s\n", secs(r, s->tick), secs(r, s->ticks),
                        (double)s->at.x, (double)s->at.y, (double)s->at.z, s->place[0] ? s->place : "-", s->why);
    }
    return ok;
}

size_t playtest_report_text(const PlaytestReport *r, char *out, size_t size)
{
    size_t used = 0;
    const bool ok = text_head(r, out, size, &used) && text_goals_and_counts(r, out, size, &used) && text_lists(r, out, size, &used) &&
                    kv_appendf(out, size, &used, "print     %016llX\ntape      %s\n", (unsigned long long)r->print, r->tape[0] ? r->tape : "-");
    if (ok && r->events_dropped > 0) return kv_appendf(out, size, &used, "warning   %d events were dropped (the World's queue was full)\n", r->events_dropped) ? used : 0;
    return ok ? used : 0;
}

/* ---- JSON -------------------------------------------------------------------------------- */

/* A string as JSON: quotes round it, '"' and '\' escaped, control bytes as \u00XX. */
static bool json_string(char *out, size_t size, size_t *used, const char *s)
{
    bool ok = kv_appendf(out, size, used, "\"");
    for (const char *c = s; ok && *c != '\0'; c++) {
        const unsigned char ch = (unsigned char)*c;
        if (ch == '"' || ch == '\\') ok = kv_appendf(out, size, used, "\\%c", ch);
        else if (ch < 0x20) ok = kv_appendf(out, size, used, "\\u%04x", ch);
        else ok = kv_appendf(out, size, used, "%c", ch);
    }
    return ok && kv_appendf(out, size, used, "\"");
}

/* "key": "value", */
static bool json_field(char *out, size_t size, size_t *used, const char *key, const char *value)
{
    return kv_appendf(out, size, used, "  \"%s\": ", key) && json_string(out, size, used, value) && kv_appendf(out, size, used, ",\n");
}

static bool json_place(char *out, size_t size, size_t *used, Vec3 at)
{
    return kv_appendf(out, size, used, "[%.2f, %.2f, %.2f]", (double)at.x, (double)at.y, (double)at.z);
}

static bool json_head(const PlaytestReport *r, char *out, size_t size, size_t *used)
{
    bool ok = kv_appendf(out, size, used, "{\n") && json_field(out, size, used, "game", r->game) &&
              json_field(out, size, used, "game_version", r->game_version) && json_field(out, size, used, "engine", r->engine) &&
              json_field(out, size, used, "level", r->level) && json_field(out, size, used, "goal", r->goal) &&
              json_field(out, size, used, "agent", r->agent) &&
              kv_appendf(out, size, used, "  \"seed\": %llu,\n  \"tick_rate\": %d,\n  \"ticks\": %d,\n  \"seconds\": %.2f,\n",
                         (unsigned long long)r->seed, r->tick_rate, r->ticks, secs(r, r->ticks)) &&
              json_field(out, size, used, "result", playtest_state_name(r->result)) &&
              kv_appendf(out, size, used, "  \"result_tick\": %d,\n", r->result_tick) && json_field(out, size, used, "end", playtest_end_name(r->end)) &&
              kv_appendf(out, size, used, "  \"goals\": [");
    for (int i = 0; ok && i < r->goal_count; i++) {
        const PlaytestGoalResult *g = &r->goals[i];
        ok = kv_appendf(out, size, used, "%s{\"name\": ", i ? ", " : "") && json_string(out, size, used, g->name) &&
             kv_appendf(out, size, used, ", \"state\": \"%s\", \"tick\": %d}", playtest_state_name(g->state), g->tick);
    }
    return ok && kv_appendf(out, size, used, "],\n  \"damage_taken\": %d,\n  \"damage_given\": %d,\n  \"shots\": %d,\n  \"hits\": %d,\n", r->damage_taken,
                            r->damage_given, r->shots, r->hits) &&
           kv_appendf(out, size, used, "  \"kills\": %d,\n  \"pickups\": %d,\n  \"secrets\": %d,\n  \"death_count\": %d,\n  \"deaths\": [", r->kills,
                      r->pickups, r->secrets, r->death_count);
}

static bool json_lists(const PlaytestReport *r, char *out, size_t size, size_t *used)
{
    bool ok = true;
    for (int i = 0; ok && i < SDL_min(r->death_count, PLAYTEST_DEATHS_MAX); i++) {
        const PlaytestDeath *d = &r->deaths[i];
        ok = kv_appendf(out, size, used, "%s{\"tick\": %d, \"at\": ", i ? ", " : "", d->tick) && json_place(out, size, used, d->at) &&
             kv_appendf(out, size, used, ", \"place\": ") && json_string(out, size, used, d->place) && kv_appendf(out, size, used, ", \"cause\": ") &&
             json_string(out, size, used, d->cause) && kv_appendf(out, size, used, "}");
    }
    ok = ok && kv_appendf(out, size, used, "],\n  \"route_count\": %d,\n  \"route\": [", r->route_count);
    for (int i = 0; ok && i < SDL_min(r->route_count, PLAYTEST_ROUTE_MAX); i++) {
        ok = kv_appendf(out, size, used, "%s{\"tick\": %d, \"place\": ", i ? ", " : "", r->route[i].tick) &&
             json_string(out, size, used, r->route[i].place) && kv_appendf(out, size, used, "}");
    }
    ok = ok && kv_appendf(out, size, used, "],\n  \"stuck_count\": %d,\n  \"stuck_ticks\": %d,\n  \"stuck\": [", r->stuck_count, r->stuck_ticks);
    for (int i = 0; ok && i < SDL_min(r->stuck_count, PLAYTEST_STUCK_MAX); i++) {
        const PlaytestStuck *s = &r->stuck[i];
        ok = kv_appendf(out, size, used, "%s{\"tick\": %d, \"ticks\": %d, \"at\": ", i ? ", " : "", s->tick, s->ticks) &&
             json_place(out, size, used, s->at) && kv_appendf(out, size, used, ", \"place\": ") && json_string(out, size, used, s->place) &&
             kv_appendf(out, size, used, ", \"why\": ") && json_string(out, size, used, s->why) && kv_appendf(out, size, used, "}");
    }
    ok = ok && kv_appendf(out, size, used, "],\n  \"track\": [");
    for (int i = 0; ok && i < r->track_count; i++) {
        ok = kv_appendf(out, size, used, "%s", i ? ", " : "") && json_place(out, size, used, r->track[i]);
    }
    return ok;
}

size_t playtest_report_json(const PlaytestReport *r, char *out, size_t size)
{
    size_t used = 0;
    const bool ok = json_head(r, out, size, &used) && json_lists(r, out, size, &used) &&
                    kv_appendf(out, size, &used, "],\n  \"events_dropped\": %d,\n  \"print\": \"%016llX\",\n", r->events_dropped,
                               (unsigned long long)r->print) &&
                    kv_appendf(out, size, &used, "  \"tape\": ") && json_string(out, size, &used, r->tape) && kv_appendf(out, size, &used, "\n}\n");
    return ok ? used : 0;
}
