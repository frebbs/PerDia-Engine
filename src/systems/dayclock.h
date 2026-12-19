/* =============================================================================
 * systems/dayclock.h: the time of day as World state, and its named hours
 *
 * A DayClock is a few whole numbers in a game's World: the DAY (how many
 * have passed) and the TICK within it (0 .. ticks_per_day - 1). The game's
 * fixed tick moves it on by 'rate' clock ticks (day_clock_step): 1 is the
 * day's length as set, 0 pauses it, 60 runs it sixty times as fast. Sleeping
 * through a night is one call (day_clock_skip_to). The HOUR is never kept:
 * it is worked out from the two whole numbers each time it is asked for
 * (day_clock_hour), so a clock run for a hundred days, or a million ticks,
 * says exactly the hour a clock set straight to that tick says. Nothing is
 * added up in a float that could drift.
 *
 * UNITS. A clock tick is one of the game's fixed ticks at rate 1
 * (GAME_TICK_DT, a sixtieth of a second), so a day of twenty minutes is
 * 20 x 60 x 60 = 72,000 ticks (day_clock_ticks_for). Hours are 0 .. 24,
 * 24-hour time, as doubles where they are worked out.
 *
 * NAMED HOURS (events). A clock keeps up to DAY_EVENTS_MAX hours of the day
 * by number: day_clock_init puts MIDNIGHT (00:00), DAWN (06:00), NOON
 * (12:00) and DUSK (18:00) at 0 .. 3, and a game adds its own
 * (day_clock_add_event) or moves one (day_clock_set_event: a dawn at the
 * sun's real rising, systems/daylight.h's day_sunrise_hour). An hour PASSES
 * when the clock reaches its tick. Every call that moves the clock on fills
 * a DayEvents: each hour passed during that call, ONCE, in the order the
 * clock first reached it, with how many times it was passed ('passes': a
 * step of three days passes dawn three times, and says so once). However
 * large the step, none is missed and none is raised twice. Setting the
 * clock (day_clock_set: a jump, a load, a scrub back) passes nothing.
 *
 * THE RULE AT THE EDGE: the clock moves from tick t to tick t + n by the
 * ticks t + 1 .. t + n, so an hour at tick t itself (where the clock
 * already is) is passed only when the clock comes round to it again. A
 * clock made at midnight does not raise MIDNIGHT until the next one.
 *
 * Ownership: a DayClock and a DayEvents are plain values the caller owns:
 * no pointers, so a copy of the World is a save (core/snapshot.h), and its
 * description (desc_day_clock, systems/describe3d.h) dumps and fingerprints
 * it field by field. Nothing here allocates; every function is pure but for
 * the clock it is handed.
 *
 * Example (from labs/game/lab_day.c):
 *     day_clock_init(&s->clock, day_clock_ticks_for(DAY_SECONDS));
 *     ...
 *     day_clock_step(&s->clock, &ev);          // once a fixed tick
 *     take_events(s, &ev);
 *     // take_events, for each ev->order[i]:
 *     if (e == DAY_EVENT_DUSK) switch_lamps(s, true);
 *     if (e == DAY_EVENT_DAWN) switch_lamps(s, false);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>            /* size_t */
#include <SDL3/SDL_stdinc.h>

/* The clock's fixed size. */
enum {
    DAY_EVENTS_MAX = 16,   /* named hours a clock keeps */
};

/* The named hours every clock starts with (their numbers in the clock). */
typedef enum DayEventName {
    DAY_EVENT_MIDNIGHT,    /* 00:00 */
    DAY_EVENT_DAWN,        /* 06:00 (the sun rises then at the default arc) */
    DAY_EVENT_NOON,        /* 12:00 */
    DAY_EVENT_DUSK,        /* 18:00 (the sun sets then at the default arc) */
    DAY_EVENT_FIRST_GAME,  /* the first number day_clock_add_event hands out */
} DayEventName;

/* THE CLOCK (a game's World holds one). Plain data; zeroed it is not a
 * clock (ticks_per_day 0): day_clock_init makes one. */
typedef struct DayClock {
    Uint64 day;                          /* whole days passed since day 0 */
    Uint32 tick;                         /* clock ticks into today: 0 .. ticks_per_day - 1 */
    Uint32 ticks_per_day;                /* the length of a day in clock ticks (at least 1) */
    Uint32 rate;                         /* clock ticks one day_clock_step moves: 0 paused, 1 as set, more: faster */
    int    event_count;                  /* named hours in use: event_tick[0 .. event_count - 1] */
    Uint32 event_tick[DAY_EVENTS_MAX];   /* the tick of the day each named hour falls on */
} DayClock;

/* What one call that moved the clock passed (filled by every such call). */
typedef struct DayEvents {
    int    count;                        /* named hours passed: order[0 .. count - 1] */
    int    order[DAY_EVENTS_MAX];        /* each one's number, once, in the order the clock first reached it */
    Uint32 passes[DAY_EVENTS_MAX];       /* how many times the one at order[i] was passed (1 unless a day or more went by) */
    Uint64 days;                         /* midnights passed: how much 'day' went up */
} DayEvents;

/* The clock ticks of a day 'seconds' of the game's time long (at
 * GAME_TICK_RATE ticks a second, rounded; at least 1). */
Uint32 day_clock_ticks_for(double seconds);

/* Makes '*c' a clock (every field written) at 00:00 of day 0, running at
 * rate 1, a day of 'ticks_per_day' clock ticks (0 counts as 1), with the
 * four named hours of DayEventName. */
void day_clock_init(DayClock *c, Uint32 ticks_per_day);

/* The tick of the day that 'hour' falls on: hour / 24 of the day, rounded
 * to the nearest tick, any hour taken round the clock (25 is 01:00, -1 is
 * 23:00). Pure. */
Uint32 day_clock_tick_of(const DayClock *c, double hour);

/* Adds a named hour of the game's at 'hour'; returns its number (from
 * DAY_EVENT_FIRST_GAME), or -1 when the clock holds DAY_EVENTS_MAX. */
int day_clock_add_event(DayClock *c, double hour);

/* Moves named hour 'event' to 'hour'; false (nothing changed) for a number
 * not in use. */
bool day_clock_set_event(DayClock *c, int event, double hour);

/* Moves the clock on by 'ticks' clock ticks (any number: a step of many
 * days is exact) and fills '*ev' (may be NULL) with the named hours passed. */
void day_clock_advance(DayClock *c, Uint64 ticks, DayEvents *ev);

/* One of the game's fixed ticks: day_clock_advance by 'rate' (nothing when
 * paused, with '*ev' emptied). */
void day_clock_step(DayClock *c, DayEvents *ev);

/* Moves the clock on to the next time it reads 'hour' (sleeping through
 * the night: to 06:00), passing what lies between; already there: a whole
 * day, as an hour is passed only when reached again ("the rule at the
 * edge" above) unless 'now_counts' (then nothing moves). Returns the clock
 * ticks moved. */
Uint64 day_clock_skip_to(DayClock *c, double hour, bool now_counts, DayEvents *ev);

/* Sets the clock to 'hour' of day 'day' (a jump: nothing is passed). */
void day_clock_set(DayClock *c, Uint64 day, double hour);

/* The hour now, 0 .. just under 24, worked out from the whole numbers. */
double day_clock_hour(const DayClock *c);

/* How far through the day the clock is, 0 .. just under 1, at 'alpha'
 * (0..1) of the way to its next step (a frame drawn between two ticks:
 * the clock as it will be after 'rate' more ticks times alpha). The day may
 * roll over: '*day' (may be NULL) is the day that fraction belongs to. */
double day_clock_fraction(const DayClock *c, float alpha, Uint64 *day);

/* The clock as text for a readout: "DAY 3  06:45" ('size' bytes, cut short
 * to fit). Returns 'buf'. */
char *day_clock_text(const DayClock *c, char *buf, size_t size);
