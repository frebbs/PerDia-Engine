/* =============================================================================
 * tests/test_ui_names.c: names in the world (ui/ui_names.h):
 * which are shown, and in what order
 *
 * A camera 10 units from the origin looking down -z, the picture 1920 wide:
 * a name off the picture or behind the eye is left out unless it asks for
 * an arrow; one whose span looks smaller than UI_NAME_MIN_PX is left
 * out; the rest are placed by rank, the highest first (ties in the order
 * given), and a name whose mark falls within UI_NAME_CROWD_PX of a
 * higher one's is left out. A fast thing's name is held toward its calm
 * place without a jump: as its speed changes, and frame by frame round an
 * orbit at every speed, past the point where the shorter way to the calm
 * place changes sides (THE TWO WAYS ROUND).
 * ============================================================================= */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "ui/ui_names.h"

static int g_failed;
#define CHECK(cond, ...) do { if (!(cond)) { g_failed++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static UiView camera(void)
{
    return ui_view_perspective(dvec3(0.0, 0.0, 10.0), vec3(1, 0, 0), vec3(0, 1, 0), vec3(0, 0, -1), ui_view_focal(1.0f, 1920.0f), 0.1f,
                               vec2(960.0f, 540.0f));
}

static int choose(const UiName *l, int n, int *order)
{
    const UiView v = camera();
    UiNameSeen seen[UI_NAMES_MAX];
    for (int i = 0; i < n; i++) ui_name_see(&v, &l[i], &seen[i]);
    return ui_name_choose(l, seen, n, order);
}

int main(void)
{
    const UiView v = camera();
    /* Where a point falls: the middle in the middle; a unit to the right is focal / 10 to the right. */
    UiNameSeen s;
    const UiName mid = { .at = vec3(0, 0, 0), .text = "MIDDLE", .span = 1.0f };
    ui_name_see(&v, &mid, &s);
    const float focal = ui_view_focal(1.0f, 1920.0f);
    CHECK(s.ahead && s.inside && fabsf(s.at.x - 960.0f) < 0.01f && fabsf(s.at.y - 540.0f) < 0.01f, "the middle at (%.2f, %.2f)", s.at.x, s.at.y);
    CHECK(fabsf(s.span_px - focal / 10.0f) < 0.01f, "a span of 1 at 10 looks %.2f, want %.2f", s.span_px, focal / 10.0f);

    /* Ranks: the highest first, ties in the order given. */
    {
        const UiName l[4] = { { .at = vec3(-3, 0, 0), .text = "A", .rank = 1 }, { .at = vec3(-1, 0, 0), .text = "B", .rank = 5 },
                                  { .at = vec3(1, 0, 0), .text = "C", .rank = 3 }, { .at = vec3(3, 0, 0), .text = "D", .rank = 3 } };
        int order[4];
        const int n = choose(l, 4, order);
        CHECK(n == 4 && order[0] == 1 && order[1] == 2 && order[2] == 3 && order[3] == 0, "by rank: %d shown, %d %d %d %d", n, order[0],
              order[1], order[2], order[3]);
    }
    /* Off the picture, behind the eye: left out without an arrow, kept with one. */
    {
        const UiName l[4] = { { .at = vec3(100, 0, 0), .text = "OFF" }, { .at = vec3(100, 0, 0), .text = "OFF ARROW", .arrow = true },
                                  { .at = vec3(0, 0, 20), .text = "BEHIND" }, { .at = vec3(0, 0, 20), .text = "BEHIND ARROW", .arrow = true } };
        int order[4];
        const int n = choose(l, 4, order);
        CHECK(n == 2 && order[0] == 1 && order[1] == 3, "off the picture: %d shown (want the two with arrows)", n);
    }
    /* Too small: a span that looks under UI_NAME_MIN_PX. */
    {
        const float small = 0.5f * UI_NAME_MIN_PX * 10.0f / focal, big = 2.0f * UI_NAME_MIN_PX * 10.0f / focal;
        const UiName l[3] = { { .at = vec3(-2, 0, 0), .text = "SMALL", .span = small }, { .at = vec3(0, 0, 0), .text = "BIG", .span = big },
                                  { .at = vec3(2, 0, 0), .text = "ANY", .span = 0.0f } };
        int order[3];
        const int n = choose(l, 3, order);
        CHECK(n == 2 && order[0] == 1 && order[1] == 2, "by size: %d shown (want BIG and ANY)", n);
    }
    /* Crowding: a mark within UI_NAME_CROWD_PX of a higher one's is left out; farther, both stay. */
    {
        const float near = 0.5f * UI_NAME_CROWD_PX * 10.0f / focal, far = 2.0f * UI_NAME_CROWD_PX * 10.0f / focal;
        const UiName l[3] = { { .at = vec3(0, 0, 0), .text = "LOW", .rank = 1 }, { .at = vec3(near, 0, 0), .text = "HIGH", .rank = 2 },
                                  { .at = vec3(near + far, 0, 0), .text = "APART", .rank = 0 } };
        int order[3];
        const int n = choose(l, 3, order);
        CHECK(n == 2 && order[0] == 1 && order[1] == 2, "crowded: %d shown, first %d (want HIGH, then APART)", n, n > 0 ? order[0] : -1);
    }
    /* A FAST THING'S NAME: on the thing while it moves under UI_NAME_FAST of its widths a frame, on its
     * calm place from twice that, between them by a smooth step that never jumps. */
    {
        const UiName slow = { .at = vec3(1, 0, 0), .text = "SLOW", .width = 1.0f, .travel = 0.9f, .calm = vec3(-2, 1, 0) };
        const Vec3 p = ui_name_point(&v, &slow);
        CHECK(p.x == 1.0f && p.y == 0.0f && ui_name_hold(&v, &slow) == 0.0f, "a slow thing's name left it (%.3f, %.3f)", p.x, p.y);
        UiName fast = slow;
        fast.travel = 2.5f;
        const Vec3 q = ui_name_point(&v, &fast);
        CHECK(q.x == -2.0f && q.y == 1.0f, "a fast thing's name not on its calm place (%.3f, %.3f)", q.x, q.y);
        fast.travel = 1.5f;   /* half way through the step */
        const Vec3 h = ui_name_point(&v, &fast);
        CHECK(fabsf(ui_name_hold(&v, &fast) - 0.5f) < 1e-6f && fabsf(h.x + 0.5f) < 1e-5f && fabsf(h.y - 0.5f) < 1e-5f,
              "half way: hold %.4f at (%.3f, %.3f)", ui_name_hold(&v, &fast), h.x, h.y);
        /* Never a jump: as the speed rises smoothly the name moves by a small step each time. */
        float worst = 0.0f;
        Vec3 before = slow.at;
        for (int k = 0; k <= 400; k++) {
            fast.travel = 3.0f * (float)k / 400.0f;
            const Vec3 now = ui_name_point(&v, &fast);
            worst = fmaxf(worst, vec3_length(vec3_sub(now, before)));
            before = now;
        }
        /* (the smooth step's steepest slope is 1.5: the name moves at most 1.5 x |calm - at| x the change in widths) */
        const float most = 1.5f * vec3_length(vec3_sub(slow.calm, slow.at)) * (3.0f / 400.0f) * 1.001f;
        CHECK(worst <= most, "the name jumped %.4f between two nearby speeds (the most a smooth step moves: %.4f)", worst, most);
        /* Where it is seen and chosen is where it is pinned. */
        fast.travel = 5.0f;
        UiNameSeen seen;
        ui_name_see(&v, &fast, &seen);
        CHECK(fabsf(seen.at.x - (960.0f - 2.0f * focal / 10.0f)) < 0.01f && fabsf(seen.at.y - (540.0f - focal / 10.0f)) < 0.01f,
              "a held name seen at (%.2f, %.2f)", seen.at.x, seen.at.y);
        /* A thing seen smaller than UI_NAME_MOVER_PX counts as that wide: a dot moving a few pixels stays named. */
        const float px = focal / 10.0f;   /* picture units a world unit, at the origin */
        const UiName dot = { .at = vec3(0, 0, 0), .text = "DOT", .width = 1.0f / px, .travel = 0.9f * UI_NAME_MOVER_PX / px,
                                 .calm = vec3(3, 0, 0) };
        CHECK(ui_name_hold(&v, &dot) == 0.0f, "a dot moving %.1f units a frame was held", 0.9f * UI_NAME_MOVER_PX);
        /* Along a way (an orbit's line): half held is half way along it, on it, not on the straight line. */
        const Vec3 way[3] = { vec3(1, 0, 0), vec3(1, 2, 0), vec3(-2, 2, 0) };   /* 2 up, then 3 across: 5 long */
        UiName along = slow;
        along.calm = way[2];
        along.way = way;
        along.way_count = 3;
        along.travel = 1.5f;   /* hold 0.5: 2.5 along the way */
        const Vec3 m = ui_name_point(&v, &along);
        CHECK(fabsf(m.x - 0.5f) < 1e-5f && fabsf(m.y - 2.0f) < 1e-5f, "half way along the way at (%.3f, %.3f), want (0.5, 2)", m.x, m.y);
        along.travel = 4.0f;
        const Vec3 e = ui_name_point(&v, &along);
        CHECK(e.x == -2.0f && e.y == 2.0f, "fully held: (%.3f, %.3f), want the way's end", e.x, e.y);
        /* Not a mover (no width) or not moving: never held. */
        const UiName still = { .at = vec3(0, 0, 0), .text = "STILL", .travel = 50.0f, .calm = vec3(3, 0, 0) };
        CHECK(ui_name_hold(&v, &still) == 0.0f, "a name with no width was held");
    }
    /* THE TWO WAYS ROUND: which way a partly held name follows, by the share of the round each way is. */
    {
        CHECK(ui_name_side(1.0f, 3.0f) == 1.0f && ui_name_side(3.0f, 1.0f) == 0.0f, "a quarter round: %.3f, three quarters: %.3f",
              ui_name_side(1.0f, 3.0f), ui_name_side(3.0f, 1.0f));
        CHECK(ui_name_side(2.0f, 2.0f) == 0.5f, "equal ways: %.3f, want one half", ui_name_side(2.0f, 2.0f));
        float most = 0.0f;
        for (int k = 1; k < 100; k++) {
            const float a = (float)k / 100.0f;
            most = fmaxf(most, fabsf(ui_name_side(a, 1.0f - a) + ui_name_side(1.0f - a, a) - 1.0f));
        }
        CHECK(most < 1e-6f, "the two ways weighed differently from either side: off by %.2g", most);
    }
    /* A NAME ON A FAST THING ROUND AN ORBIT, frame by frame: Mercury's ellipse (e = 0.2056) in the picture's
     * plane, the name held toward the aphelion along the orbit, at speeds from 400 frames a lap to 3 (1/8 to 8
     * times at 60 frames a second, and past it), and one speeding up from the first to the last. At 100 frames
     * a lap the thing goes about 1.4 of its widths a frame on average, so it is partly held all the way round
     * (1.1 to 1.7 widths between aphelion and perihelion). However fast it goes, the name never moves further in a frame than
     * the thing itself does at its fastest (1.5 times, for the hold's own change as the speed rises and falls
     * round the lap), nor in any frame more than 2.5 times as far as the thing moves in that frame (the most
     * seen: 2.1, on the oval orbit speeding up through the band), and so never jumps across the orbit where the
     * shorter way to the aphelion changes sides (at the perihelion). Break it: leave out 'way_other' (the name follows the shorter way alone) and the name
     * jumps half the orbit at the perihelion. */
    {
        const float px = focal / 10.0f;
        for (int e_case = 0; e_case < 2; e_case++) {
            const double a = 3.0, e = e_case == 0 ? 0.2056 : 0.5, two_pi = 6.283185307179586;
            const float width = (float)(a * two_pi / 100.0 / 1.4);
            const double laps[] = { 400, 200, 100, 50, 25, 12, 6, 3, -1 };   /* frames a lap; -1: speeding up */
            for (int c = 0; c < (int)(sizeof laps / sizeof laps[0]); c++) {
                double m = 0.0;
                float worst = 0.0f, fastest = 0.0f, worst_hold = 0.0f, hold_lo = 1.0f, hold_hi = 0.0f, local = 0.0f;
                Vec2 before = { 0 }, body_before = { 0 };
                const int frames = laps[c] > 0 ? (int)(3.0 * laps[c]) + 1 : 1200;
                for (int f = 0; f < frames; f++) {
                    const double per = laps[c] > 0 ? laps[c] : 400.0 * pow(3.0 / 400.0, (double)f / (frames - 1));
                    const double dm = two_pi / per;
                    m += dm;
                    /* Where it is: Kepler's equation by Newton's method, then the true anomaly. */
                    double E = m;
                    for (int i = 0; i < 30; i++) E -= (E - e * sin(E) - m) / (1.0 - e * cos(E));
                    const double nu = 2.0 * atan2(sqrt(1.0 + e) * sin(0.5 * E), sqrt(1.0 - e) * cos(0.5 * E));
                    const double p = a * (1.0 - e * e);
                    /* How far it went since the frame before, along the orbit (in small steps of the anomaly). */
                    float travel = 0.0f;
                    for (int i = 0; i < 16; i++) {
                        const double m0 = m - dm * (16 - i) / 16.0, m1 = m - dm * (15 - i) / 16.0;
                        double e0 = m0, e1 = m1;
                        for (int j = 0; j < 30; j++) {
                            e0 -= (e0 - e * sin(e0) - m0) / (1.0 - e * cos(e0));
                            e1 -= (e1 - e * sin(e1) - m1) / (1.0 - e * cos(e1));
                        }
                        travel += (float)(a * sqrt(pow(cos(e1) - cos(e0), 2) + (1.0 - e * e) * pow(sin(e1) - sin(e0), 2)));
                    }
                    /* The two ways along the orbit to the aphelion (true anomaly pi), as a caller gives them. */
                    enum { N = 33 };
                    Vec3 way[N], other[N];
                    const double turn = fmod(3.14159265358979 - nu + 3.0 * 3.14159265358979, two_pi) - 3.14159265358979;
                    const double rest = turn - (turn >= 0.0 ? two_pi : -two_pi);
                    for (int i = 0; i < N; i++) {
                        const double u1 = nu + turn * i / (N - 1), u2 = nu + rest * i / (N - 1);
                        way[i] = vec3((float)(p / (1.0 + e * cos(u1)) * cos(u1)), (float)(p / (1.0 + e * cos(u1)) * sin(u1)), 0.0f);
                        other[i] = vec3((float)(p / (1.0 + e * cos(u2)) * cos(u2)), (float)(p / (1.0 + e * cos(u2)) * sin(u2)), 0.0f);
                    }
                    const UiName l = { .at = way[0], .text = "MOVER", .width = width, .travel = travel,
                                           .calm = way[N - 1], .way = way, .way_other = other, .way_count = N };
                    UiNameSeen seen, body;
                    ui_name_see(&v, &l, &seen);
                    const UiName still = { .at = l.at, .text = "BODY" };
                    ui_name_see(&v, &still, &body);
                    const float hold = ui_name_hold(&v, &l);
                    hold_lo = fminf(hold_lo, hold);
                    hold_hi = fmaxf(hold_hi, hold);
                    if (f > 0) {
                        const float step = vec2_length(vec2_sub(seen.at, before));
                        if (step > worst) worst = step, worst_hold = hold;
                        const float moved = vec2_length(vec2_sub(body.at, body_before));
                        fastest = fmaxf(fastest, moved);
                        local = fmaxf(local, step / fmaxf(moved, 1.0f));
                    }
                    before = seen.at;
                    body_before = body.at;
                }
                CHECK(worst <= 1.5f * fastest + 0.01f,
                      "e %.2f, %g frames a lap: the name moved %.1f in a frame (hold %.2f, %.2f .. %.2f round the lap), its thing at most "
                      "%.1f (%.0f wide)",
                      e, laps[c], worst, worst_hold, hold_lo, hold_hi, fastest, width * px);
                CHECK(local <= 2.5f, "e %.2f, %g frames a lap: in one frame the name moved %.2f times as far as its thing", e, laps[c], local);
                if (c == 2 && e_case == 0)
                    CHECK(hold_lo > 0.0f && hold_hi < 1.0f, "100 frames a lap is not partly held all the way round (hold %.2f .. %.2f)", hold_lo, hold_hi);
                if (getenv("UI_NAME_SHOW") != NULL)
                    printf("e %.4f, %4g frames a lap: name's largest step %6.1f, thing's %6.1f, most name/thing in a frame %.2f, hold %.2f .. %.2f\n",
                           e, laps[c], worst, fastest, local, hold_lo, hold_hi);
            }
        }
    }
    /* An empty name is never shown. */
    {
        const UiName l[2] = { { .at = vec3(0, 0, 0), .text = "" }, { .at = vec3(1, 0, 0), .text = NULL } };
        int order[2];
        CHECK(choose(l, 2, order) == 0, "an empty name was shown");
    }
    if (g_failed == 0) printf("ui_names: all passed\n");
    return g_failed == 0 ? 0 : 1;
}
