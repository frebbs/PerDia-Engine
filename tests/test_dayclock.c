/* =============================================================================
 * tests/test_dayclock.c: the day clock (systems/dayclock.h), the light of an
 * hour (systems/daylight.h) and its writing into a scene
 * (systems/daylight3d.h), no window
 *
 *   - the hour after a million ticks, and after a hundred days stepped in
 *     odd sizes, is exactly the hour of a clock set straight there;
 *   - every named hour is raised once per step whatever the step's size (one
 *     tick, a day less one, several days), in the order the clock reached
 *     them, with its passes counted; setting the clock raises nothing;
 *   - the light is continuous over two whole days, across midnight and every
 *     key, to a stated tolerance a tick;
 *   - daylight is 0 at midnight and 1 at noon; the sun rises in the east at
 *     06:00 and stands in the south at noon; the moon is full opposite it;
 *   - day3_apply changes the fields it owns and not one other byte.
 * Names carry a dc_ prefix (this test is built with a game).
 * ============================================================================= */

#include "test_common.h"

#include <stddef.h>   /* offsetof */
#include <SDL3/SDL.h>
#include "systems/dayclock.h"
#include "systems/daylight.h"
#include "systems/daylight3d.h"
#include "systems/describe3d.h"

/* A twenty-minute day. */
enum { DC_DAY = 72000 };

static void test_exact_hour(void)
{
    DayClock stepped, jumped, set;
    day_clock_init(&stepped, DC_DAY);
    day_clock_init(&jumped, DC_DAY);
    day_clock_init(&set, DC_DAY);
    for (int i = 0; i < 1000000; i++) day_clock_step(&stepped, NULL);
    day_clock_advance(&jumped, 1000000, NULL);
    CHECK(stepped.day == 1000000 / DC_DAY && stepped.tick == 1000000 % DC_DAY);
    CHECK(same_bytes(&stepped, &jumped, sizeof stepped));
    /* The hour is exact: the same double as a clock put straight on that tick. */
    set.tick = 1000000 % DC_DAY;
    CHECK(day_clock_hour(&stepped) == day_clock_hour(&set));
    CHECK(day_clock_hour(&stepped) == (double)(1000000 % DC_DAY) * 24.0 / (double)DC_DAY);
    /* A hundred days and a bit, in steps of 7 ticks and then 1: exact too. */
    DayClock odd;
    day_clock_init(&odd, DC_DAY);
    const Uint64 total = 100ull * DC_DAY + 12345ull;
    Uint64 done = 0;
    while (done + 7 <= total) { day_clock_advance(&odd, 7, NULL); done += 7; }
    while (done < total) { day_clock_advance(&odd, 1, NULL); done++; }
    CHECK(odd.day == 100 && odd.tick == 12345);
    char text[32];
    CHECK(SDL_strcmp(day_clock_text(&odd, text, sizeof text), "DAY 100  04:06") == 0);   /* 12345 ticks: 4 h 6.9 min */
    /* A huge step does not overflow. */
    DayClock big;
    day_clock_init(&big, DC_DAY);
    big.tick = DC_DAY - 1;
    day_clock_advance(&big, SDL_MAX_UINT64, NULL);
    /* day x T + tick is the whole count, T - 1 + 2^64 - 1, which is T - 2 in
     * the 64-bit arithmetic that wraps round (both sides wrap alike). */
    CHECK(big.day * DC_DAY + big.tick == (Uint64)DC_DAY - 2u && big.tick < DC_DAY);
}

/* Runs a clock 'days' days in steps of 'step' (the last one shorter) and
 * checks each step's list: no number twice, sorted by first arrival, and the
 * passes of every hour adding up to exactly one a day. */
static void run_steps(Uint64 step, int days)
{
    DayClock c;
    day_clock_init(&c, DC_DAY);
    const int extra = day_clock_add_event(&c, 21.5);
    CHECK(extra == DAY_EVENT_FIRST_GAME);
    Uint64 passes[DAY_EVENTS_MAX] = { 0 };
    const Uint64 total = (Uint64)days * DC_DAY;
    for (Uint64 done = 0; done < total;) {
        const Uint64 n = SDL_min(step, total - done);
        const Uint32 from = c.tick;
        DayEvents ev;
        day_clock_advance(&c, n, &ev);
        done += n;
        bool seen[DAY_EVENTS_MAX] = { false };
        Uint64 last_first = 0;
        for (int i = 0; i < ev.count; i++) {
            const int e = ev.order[i];
            CHECK(e >= 0 && e < c.event_count && !seen[e]);
            seen[e] = true;
            const Uint64 first = ((Uint64)c.event_tick[e] + DC_DAY - from - 1) % DC_DAY + 1;
            CHECK(first <= n && first >= last_first);   /* reached in this step, in order */
            last_first = first;
            passes[e] += ev.passes[i];
        }
    }
    for (int e = 0; e < c.event_count; e++) CHECK(passes[e] == (Uint64)days);
}

static void test_events(void)
{
    const Uint64 steps[] = { 1, 7, 1000, DC_DAY - 1, DC_DAY, DC_DAY + 1, 3ull * DC_DAY + 5 };
    for (size_t i = 0; i < SDL_arraysize(steps); i++) run_steps(steps[i], 9);

    /* One step from 05:00 to 19:00 passes dawn, noon and dusk, in that order. */
    DayClock c;
    day_clock_init(&c, DC_DAY);
    day_clock_set(&c, 0, 5.0);
    DayEvents ev;
    day_clock_advance(&c, (Uint64)DC_DAY * 14 / 24, &ev);
    CHECK(ev.count == 3 && ev.order[0] == DAY_EVENT_DAWN && ev.order[1] == DAY_EVENT_NOON && ev.order[2] == DAY_EVENT_DUSK);
    CHECK(ev.passes[0] == 1 && ev.days == 0);
    /* Three days from 19:00: every hour three times, midnight first, the day count up by three. */
    day_clock_advance(&c, 3ull * DC_DAY, &ev);
    CHECK(ev.count == 4 && ev.order[0] == DAY_EVENT_MIDNIGHT && ev.order[3] == DAY_EVENT_DUSK);
    CHECK(ev.passes[0] == 3 && ev.passes[3] == 3 && ev.days == 3 && c.day == 3);
    /* The edge: a clock AT dawn does not raise it on the next tick... */
    day_clock_set(&c, 4, 6.0);
    day_clock_advance(&c, 1, &ev);
    CHECK(ev.count == 0);
    /* ... sleeping to 06:00 from 06:00 is a whole day, unless the moment now counts. */
    day_clock_set(&c, 4, 6.0);
    CHECK(day_clock_skip_to(&c, 6.0, true, &ev) == 0 && ev.count == 0);
    CHECK(day_clock_skip_to(&c, 6.0, false, &ev) == DC_DAY && ev.count == 4 && ev.order[3] == DAY_EVENT_DAWN && c.day == 5);
    /* Sleeping from 22:00 to 06:00 passes midnight then dawn. */
    day_clock_set(&c, 5, 22.0);
    CHECK(day_clock_skip_to(&c, 6.0, false, &ev) == (Uint64)DC_DAY / 3);
    CHECK(ev.count == 2 && ev.order[0] == DAY_EVENT_MIDNIGHT && ev.order[1] == DAY_EVENT_DAWN && c.day == 6);
    /* Setting raises nothing; setting back and stepping on raises it again. */
    day_clock_set(&c, 6, 7.0);
    day_clock_set(&c, 6, 5.5);
    day_clock_skip_to(&c, 6.5, false, &ev);
    CHECK(ev.count == 1 && ev.order[0] == DAY_EVENT_DAWN);
    /* Paused: nothing moves, nothing is raised. */
    c.rate = 0;
    const DayClock before = c;
    day_clock_step(&c, &ev);
    CHECK(ev.count == 0 && same_bytes(&before, &c, sizeof c));
    /* A clock full of hours refuses one more; a number not in use is not moved. */
    for (int i = c.event_count; i < DAY_EVENTS_MAX; i++) CHECK(day_clock_add_event(&c, 1.0) == i);
    CHECK(day_clock_add_event(&c, 1.0) == -1 && !day_clock_set_event(&c, DAY_EVENTS_MAX, 2.0));
    CHECK(day_clock_tick_of(&c, 25.0) == day_clock_tick_of(&c, 1.0) && day_clock_tick_of(&c, -1.0) == day_clock_tick_of(&c, 23.0));
    CHECK(day_clock_tick_of(&c, 24.0) == 0 && day_clock_ticks_for(1200.0) == DC_DAY);
}

/* The largest change of any colour channel between two lights. */
static float colour_step(const DayLight *a, const DayLight *b)
{
    const Color pa[] = { a->sun, a->zenith, a->horizon, a->ambient, a->sky_up };
    const Color pb[] = { b->sun, b->zenith, b->horizon, b->ambient, b->sky_up };
    float worst = SDL_fabsf(a->ev - b->ev) * 0.1f;   /* a tenth of a stop counts as 0.01 */
    worst = SDL_max(worst, SDL_fabsf(a->stars - b->stars));
    for (size_t i = 0; i < SDL_arraysize(pa); i++) {
        worst = SDL_max(worst, SDL_fabsf(pa[i].r - pb[i].r));
        worst = SDL_max(worst, SDL_fabsf(pa[i].g - pb[i].g));
        worst = SDL_max(worst, SDL_fabsf(pa[i].b - pb[i].b));
    }
    return worst;
}

/* THE TOLERANCE: between two ticks of a twenty-minute day no colour of the
 * light moves by more than 0.005 (the steepest place is the sun's fade at
 * the horizon: its light of about 1 over a height of 0.08, steepened by the
 * smooth step to 1.5 times, while the height moves 0.00009 a tick), the
 * exposure by more than 0.05 stops, and the sun's direction by more than
 * 0.0001 of a radian a tick (it turns 2 pi a day). Two days, so midnight is
 * crossed by the day number rolling over. */
static void test_light_continuous(void)
{
    DayKeys keys;
    day_keys_default(&keys);
    const DayArc arc = day_arc_default();
    DayLight prev, now;
    day_light_at(&keys, &arc, 0, 0.0, &prev);
    float worst = 0.0f, worst_dir = 0.0f;
    for (Uint64 t = 1; t <= 2ull * DC_DAY; t++) {
        day_light_at(&keys, &arc, t / DC_DAY, (double)(t % DC_DAY) / DC_DAY, &now);
        worst = SDL_max(worst, colour_step(&prev, &now));
        worst_dir = SDL_max(worst_dir, vec3_length(vec3_sub(now.sun_dir, prev.sun_dir)));
        CHECK(SDL_fabsf(now.ev - prev.ev) <= 0.05f);
        prev = now;
    }
    CHECK(worst <= 0.005f);
    CHECK(worst_dir <= 0.0001f);
    /* Just before midnight and just after: as near as two ticks. */
    DayLight before, after;
    day_light_at(&keys, &arc, 3, 1.0 - 1.0 / DC_DAY, &before);
    day_light_at(&keys, &arc, 4, 0.0, &after);
    CHECK(colour_step(&before, &after) <= 0.005f);
    printf("  light: worst colour step a tick %.5f, sun's turn a tick %.6f\n", (double)worst, (double)worst_dir);
}

static void test_sun_and_daylight(void)
{
    const DayArc arc = day_arc_default();
    const Vec3 noon = day_sun_dir(&arc, 0.5), six = day_sun_dir(&arc, 0.25), eighteen = day_sun_dir(&arc, 0.75);
    CHECK(SDL_fabsf(noon.y - SDL_sinf(SDL_PI_F / 4.0f)) < 1e-5f && noon.z < -0.7f && SDL_fabsf(noon.x) < 1e-5f);   /* south */
    CHECK(SDL_fabsf(six.y) < 1e-5f && six.x > 0.999f && SDL_fabsf(eighteen.y) < 1e-5f && eighteen.x < -0.999f);
    CHECK(SDL_fabs(day_sunrise_hour(&arc) - 6.0) < 1e-9);
    CHECK(day_daylight(&arc, 0.0) == 0.0f && day_daylight(&arc, 0.5) == 1.0f);
    float last = -1.0f;
    for (int i = 0; i <= 600; i++) {   /* 00:00 to 12:00: never darker */
        const float d = day_daylight(&arc, 0.5 * i / 600.0);
        CHECK(d >= last - 1e-6f && d >= 0.0f && d <= 1.0f);
        last = d;
    }
    /* Summer at 60 degrees north: an earlier sunrise, and the sun on the horizon then. */
    DayArc summer = arc;
    summer.latitude = 60.0f * SDL_PI_F / 180.0f;
    summer.declination = day_declination(0.409f, 0.25f);
    const double rise = day_sunrise_hour(&summer);
    CHECK(rise > 2.0 && rise < 4.0 && SDL_fabsf(day_sun_dir(&summer, rise / 24.0).y) < 1e-4f);
    summer.latitude = 80.0f * SDL_PI_F / 180.0f;   /* the midnight sun */
    CHECK(day_sunrise_hour(&summer) == 0.0 && day_sun_dir(&summer, 0.0).y > 0.0f);
    /* The light: no sun at midnight, all of the keys' at noon; the moon full and opposite on day 0. */
    DayLight l;
    day_light_at(NULL, NULL, 0, 0.0, &l);
    CHECK(l.sun.r == 0.0f && l.sun.g == 0.0f && l.daylight == 0.0f && l.stars == 1.0f && l.ev > 2.0f);
    CHECK(l.moon_lit > 0.99f && vec3_length(vec3_add(l.moon_dir, l.sun_dir)) < 1e-3f && l.moonlight.b > 0.0f);
    day_light_at(NULL, NULL, 0, 0.5, &l);
    CHECK(l.daylight == 1.0f && l.sun.r > 1.0f && l.stars == 0.0f && l.moonlight.r == 0.0f);
    day_light_at(NULL, NULL, 4, 0.0, &l);   /* half of 8 days on: new */
    CHECK(l.moon_lit < 0.01f);
    DayArc no_moon = arc;
    no_moon.moon_days = 0.0f;
    day_light_at(NULL, &no_moon, 0, 0.0, &l);
    CHECK(l.moon_size == 0.0f && l.moonlight.b == 0.0f);
}

/* Fills 'scene' with a pattern, applies 'what', and checks every byte
 * outside the fields listed in 'owned' (offset, size pairs) kept it. */
static void check_owned(unsigned what, const size_t (*owned)[2], int count, int exposure)
{
    static Depth3Scene scene, before;
    SDL_memset(&scene, 0xA5, sizeof scene);
    scene.lens.exposure = exposure;
    SDL_memcpy(&before, &scene, sizeof scene);
    DayLight l;
    day_light_at(NULL, NULL, 0, 0.3, &l);
    day3_apply(&l, &scene, what);
    const unsigned char *a = (const unsigned char *)&scene, *b = (const unsigned char *)&before;
    int changed_outside = 0, changed_inside = 0;
    for (size_t i = 0; i < sizeof scene; i++) {
        bool mine = false;
        for (int k = 0; k < count; k++) mine |= i >= owned[k][0] && i < owned[k][0] + owned[k][1];
        if (a[i] != b[i]) {
            if (mine) changed_inside++;
            else changed_outside++;
        }
    }
    CHECK(changed_outside == 0);
    CHECK(count == 0 || changed_inside > 0);
}

#define OWN(f) { offsetof(Depth3Scene, f), sizeof(((Depth3Scene *)0)->f) }

static void test_apply_owns_only(void)
{
    static const size_t LIGHT[][2] = { OWN(sun_dir), OWN(sun), OWN(ambient), OWN(sky_up) };
    static const size_t SKY[][2] = { OWN(sky_zenith), OWN(fog) };
    static const size_t MOON[][2] = { OWN(planet_dir), OWN(planet_radius), OWN(planet_color) };
    static const size_t LENS[][2] = { OWN(lens.ev) };
    check_owned(DAY3_LIGHT, LIGHT, 4, DEPTH3_EXPOSURE_MANUAL);
    check_owned(DAY3_SKY, SKY, 2, DEPTH3_EXPOSURE_MANUAL);
    check_owned(DAY3_MOON, MOON, 3, DEPTH3_EXPOSURE_MANUAL);
    check_owned(DAY3_EXPOSURE, LENS, 1, DEPTH3_EXPOSURE_MANUAL);
    check_owned(DAY3_EXPOSURE, LENS, 0, DEPTH3_EXPOSURE_AUTO);   /* a metering lens: nothing at all */
    check_owned(0, LIGHT, 0, DEPTH3_EXPOSURE_MANUAL);
    /* All of it: the fields of every part, the fog's density and the clouds untouched. */
    static Depth3Scene scene;
    depth3_scene_default(&scene);
    const float density = scene.fog_density, cover = scene.cloud_cover;
    DayLight l;
    day_light_at(NULL, NULL, 0, 0.5, &l);
    day3_apply(&l, &scene, DAY3_ALL);
    CHECK(scene.fog_density == density && scene.cloud_cover == cover && scene.sun.r == l.sun.r);
    CHECK(scene.fog.g == l.horizon.g && scene.planet_radius == l.moon_size && scene.lens.ev == l.ev);
}

static void test_description(void)
{
    char why[200] = "";
    CHECK(desc_check(&desc_day_clock, why, sizeof why));
    if (why[0] != '\0') fprintf(stderr, "  %s\n", why);
}

int main(void)
{
    printf("test_dayclock\n");
    test_exact_hour();
    test_events();
    test_light_continuous();
    test_sun_and_daylight();
    test_apply_owns_only();
    test_description();
    return test_finish();
}
