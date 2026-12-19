/* =============================================================================
 * systems/dayclock.c: the time of day as whole numbers (systems/dayclock.h)
 *
 * The clock is a day count and a tick within the day. Moving it on by n
 * ticks is division with a remainder; which named hours were passed is
 * found for each hour on its own, from how many ticks ahead of the clock it
 * lies (1 .. a whole day), so a step of any size costs the same: a few
 * divisions per named hour, no loop over the ticks.
 * ============================================================================= */

#include "systems/dayclock.h"

#include <stdio.h>   /* snprintf */
#include <SDL3/SDL.h>
#include "core/config.h"   /* GAME_TICK_RATE */

Uint32 day_clock_ticks_for(double seconds)
{
    const double ticks = SDL_round(seconds * (double)GAME_TICK_RATE);
    if (!(ticks >= 1.0)) return 1;   /* also a 'seconds' that is not a number */
    if (ticks > (double)SDL_MAX_UINT32) return SDL_MAX_UINT32;
    return (Uint32)ticks;
}

void day_clock_init(DayClock *c, Uint32 ticks_per_day)
{
    SDL_memset(c, 0, sizeof *c);   /* sizeof *c: the whole struct, its array too */
    c->ticks_per_day = ticks_per_day > 0 ? ticks_per_day : 1;
    c->rate = 1;
    static const double HOURS[DAY_EVENT_FIRST_GAME] = { 0.0, 6.0, 12.0, 18.0 };
    for (int i = 0; i < DAY_EVENT_FIRST_GAME; i++) c->event_tick[i] = day_clock_tick_of(c, HOURS[i]);
    c->event_count = DAY_EVENT_FIRST_GAME;
}

Uint32 day_clock_tick_of(const DayClock *c, double hour)
{
    const Uint32 per = c->ticks_per_day > 0 ? c->ticks_per_day : 1;
    double h = SDL_fmod(hour, 24.0);   /* -1 -> -1; 25 -> 1 */
    if (!(h >= 0.0)) h = h < 0.0 ? h + 24.0 : 0.0;   /* below 0: round the clock; not a number: midnight */
    const double t = SDL_round(h / 24.0 * (double)per);
    /* Rounding up to a whole day is midnight again. */
    return t >= (double)per ? 0 : (Uint32)t;
}

int day_clock_add_event(DayClock *c, double hour)
{
    if (c->event_count >= DAY_EVENTS_MAX) return -1;
    c->event_tick[c->event_count] = day_clock_tick_of(c, hour);
    return c->event_count++;   /* the number before it was raised */
}

bool day_clock_set_event(DayClock *c, int event, double hour)
{
    if (event < 0 || event >= c->event_count) return false;
    c->event_tick[event] = day_clock_tick_of(c, hour);
    return true;
}

/* Fills '*ev' with the named hours the ticks tick + 1 .. tick + ticks of a
 * day of 'per' reach. Each hour lies 'first' ticks ahead (1 .. per: an hour
 * at 'tick' itself is a whole day ahead) and is passed again every 'per'
 * ticks after that. The list is kept sorted by 'first' as it is filled
 * (an insertion sort: at most DAY_EVENTS_MAX of them). */
static void find_passed(const DayClock *c, Uint64 ticks, Uint64 per, DayEvents *ev)
{
    Uint64 firsts[DAY_EVENTS_MAX];
    for (int e = 0; e < c->event_count; e++) {
        const Uint64 at = c->event_tick[e] % per;
        const Uint64 first = (at + per - c->tick - 1) % per + 1;
        if (first > ticks) continue;   /* not reached in this step */
        const Uint64 passes = 1 + (ticks - first) / per;
        int i = ev->count++;
        /* Move the later ones up a place; equal 'first's keep their numbers' order. */
        while (i > 0 && firsts[i - 1] > first) {
            firsts[i] = firsts[i - 1];
            ev->order[i] = ev->order[i - 1];
            ev->passes[i] = ev->passes[i - 1];
            i--;
        }
        firsts[i] = first;
        ev->order[i] = e;
        ev->passes[i] = passes > SDL_MAX_UINT32 ? SDL_MAX_UINT32 : (Uint32)passes;
    }
}

void day_clock_advance(DayClock *c, Uint64 ticks, DayEvents *ev)
{
    DayEvents scratch;
    DayEvents *out = ev != NULL ? ev : &scratch;
    SDL_memset(out, 0, sizeof *out);
    const Uint64 per = c->ticks_per_day > 0 ? c->ticks_per_day : 1;
    if (c->tick >= per) c->tick = 0;   /* a clock set by hand past its day: from midnight */
    if (ticks == 0) return;
    find_passed(c, ticks, per, out);
    /* tick + ticks may not fit in 64 bits: divide the step first, then add
     * what is left of it (below a day) to the tick (below a day too). */
    const Uint64 rest = c->tick + ticks % per;
    out->days = ticks / per + rest / per;
    c->tick = (Uint32)(rest % per);
    c->day += out->days;
}

void day_clock_step(DayClock *c, DayEvents *ev)
{
    day_clock_advance(c, c->rate, ev);
}

Uint64 day_clock_skip_to(DayClock *c, double hour, bool now_counts, DayEvents *ev)
{
    const Uint64 per = c->ticks_per_day > 0 ? c->ticks_per_day : 1;
    const Uint64 at = day_clock_tick_of(c, hour);
    Uint64 ticks = (at + per - c->tick % per) % per;   /* 0 .. per - 1 */
    if (ticks == 0 && !now_counts) ticks = per;
    day_clock_advance(c, ticks, ev);
    return ticks;
}

void day_clock_set(DayClock *c, Uint64 day, double hour)
{
    c->day = day;
    c->tick = day_clock_tick_of(c, hour);
}

double day_clock_hour(const DayClock *c)
{
    const Uint32 per = c->ticks_per_day > 0 ? c->ticks_per_day : 1;
    /* A double holds every Uint32 exactly, and the one division is rounded
     * the same way on every machine (IEEE 754): the hour is exact to the
     * last bit, however long the clock has run. */
    return (double)(c->tick % per) * 24.0 / (double)per;
}

double day_clock_fraction(const DayClock *c, float alpha, Uint64 *day)
{
    const Uint32 per = c->ticks_per_day > 0 ? c->ticks_per_day : 1;
    const double a = (double)SDL_clamp(alpha, 0.0f, 1.0f);
    double f = ((double)(c->tick % per) + a * (double)c->rate) / (double)per;
    Uint64 d = c->day;
    if (f >= 1.0) {   /* past midnight on the way to the next step (a fast clock may pass several) */
        const double whole = SDL_floor(f);
        d += (Uint64)whole;
        f -= whole;
    }
    if (day != NULL) *day = d;
    return f;
}

char *day_clock_text(const DayClock *c, char *buf, size_t size)
{
    const Uint32 per = c->ticks_per_day > 0 ? c->ticks_per_day : 1;
    /* Minutes of the day, rounded down: whole numbers only, so the readout
     * never shows 06:60. */
    const Uint64 minutes = (Uint64)(c->tick % per) * 1440u / per;
    snprintf(buf, size, "DAY %llu  %02u:%02u", (unsigned long long)c->day, (unsigned)(minutes / 60u),
             (unsigned)(minutes % 60u));
    return buf;
}
