/* =============================================================================
 * systems/people2d.c: people who live in a top-down world (see people2d.h)
 *
 * Pure: no drawing, no sound, no clock of its own, no randomness. Every
 * function reads only its arguments, so the same pool, map, times and ticks
 * always give the same bytes.
 *
 * Planning a walk (plan_path), lifted from a 2D story game's people:
 *   1. If the body (a square of half-size cfg.half, the square tilemap_move
 *      stops) can go straight to the target without touching a wall, the
 *      path is the target alone.
 *   2. Otherwise a breadth-first search (BFS) runs over the map's cells,
 *      from the cell he stands in to the target's, through the cells whose
 *      middle has room for his body. BFS visits cells in rings of equal step
 *      count, so the first time it reaches the target's cell it has a
 *      shortest way there. Neighbours are always tried east, south, west,
 *      north, so ties break the same way every time.
 *   3. The way, cell middle to cell middle, zig-zags along the grid. It is
 *      straightened: from where he is, the path jumps to the farthest later
 *      point his body reaches in a straight line, and so on to the target.
 *      Only those corners are kept in Person2d.path.
 *
 * Waiting (wait_for): a stop's time is on a clock that goes round. A person
 * who arrives at a stop must tell "early for this stop" from "late for the
 * next". Times are counted from a reference R (the arrive-by time of this
 * stop, or of the last stop before it that has one): the span from R to the
 * time to leave is the stop's window; the rest of the day is a gap, and the
 * first half of the gap is "late" (leave at once), the second half "early"
 * (wait round to the window). Checked every tick against 'now', so a clock
 * that jumps (to the evening, say) is followed at once.
 * ============================================================================= */

#include "systems/people2d.h"

#include <SDL3/SDL.h>
#include "physics/flow.h"

/* The most cells a map can have: the search's arrays have one entry per cell. */
enum { CELLS_MAX = TILEMAP_COLS_MAX * TILEMAP_ROWS_MAX };

/* The search's scratch: 'static' so 36 KB never sit on the stack. They hold
 * nothing between calls (each search fills what it reads), which is why
 * the functions stay pure; one thread at a time (see people2d.h). A short
 * holds up to 32767, and the biggest map has 9216 cells. */
static short s_parent[CELLS_MAX];
static short s_chain[CELLS_MAX];

/* people2d_steer_to's flow field (18 KB), rebuilt on every call. */
static FlowField s_field;

/* ---- Small helpers --------------------------------------------------------- */

/* 'a' minus 'b' as an angle, brought into -pi..pi: the short way round. */
static float angle_diff(float a, float b)
{
    float d = SDL_fmodf(a - b, 2.0f * SDL_PI_F);
    if (d > SDL_PI_F) d -= 2.0f * SDL_PI_F;
    if (d < -SDL_PI_F) d += 2.0f * SDL_PI_F;
    return d;
}

/* 't' brought into 0..day (a time of day). */
static float wrap_day(float t, float day)
{
    float d = SDL_fmodf(t, day);
    if (d < 0.0f) d += day;
    return d;
}

/* Slot 'who', or NULL for a bad index or an empty slot. Two forms: one that
 * only reads ('const'), one that changes. */
static const Person2d *person_at(const People2d *p, int who)
{
    if (p == NULL || who < 0 || who >= PEOPLE2D_MAX || !p->items[who].active) return NULL;
    return &p->items[who];
}

static Person2d *person_mut(People2d *p, int who)
{
    if (p == NULL || who < 0 || who >= PEOPLE2D_MAX || !p->items[who].active) return NULL;
    return &p->items[who];
}

/* Adds an event to the list, field by field (so no padding bytes are copied
 * in); one that does not fit is counted in 'dropped' (which is never reset:
 * a game or a test checks that it stays 0). */
static void emit(People2d *p, People2dEventKind kind, int who, int stop, int bark)
{
    if (p->event_count >= PEOPLE2D_EVENTS) {
        p->dropped++;
        return;
    }
    People2dEvent *e = &p->events[p->event_count++];
    e->kind = kind;
    e->person = who;
    e->stop = stop;
    e->bark = bark;
    e->pos = p->items[who].pos;
}

/* ---- Planning a walk --------------------------------------------------------- */

/* True if a body of half-size 'half' fits at the middle of cell (col, row). */
static bool cell_fits(const Tilemap *m, int col, int row, float half)
{
    return tilemap_get(m, col, row) != '#' && !tilemap_box_blocked(m, tilemap_cell_center(m, col, row), half);
}

/* The breadth-first search from cell 'start' to cell 'goal' (numbers
 * row * cols + col). Fills s_parent (the cell each was first reached from,
 * -1 not reached, the start its own) using s_chain as its queue. */
static bool bfs(const Tilemap *m, int start, int goal, float half)
{
    const int count = m->cols * m->rows;
    for (int i = 0; i < count; i++) s_parent[i] = -1;
    int head = 0, tail = 0;
    s_parent[start] = (short)start;
    s_chain[tail++] = (short)start;
    static const int DC[4] = { 1, 0, -1, 0 };   /* east, south, west, north */
    static const int DR[4] = { 0, 1, 0, -1 };
    while (head < tail) {
        const int cur = s_chain[head++];
        if (cur == goal) return true;
        const int col = cur % m->cols, row = cur / m->cols;
        for (int k = 0; k < 4; k++) {
            const int nc = col + DC[k], nr = row + DR[k];
            if (nc < 0 || nr < 0 || nc >= m->cols || nr >= m->rows) continue;
            const int next = nr * m->cols + nc;
            if (s_parent[next] != -1 || !cell_fits(m, nc, nr, half)) continue;
            s_parent[next] = (short)cur;
            s_chain[tail++] = (short)next;   /* each cell is queued once: tail never passes count */
        }
    }
    return false;
}

/* Point 'i' of the raw way: the middles of chain[1..n-1] (chain[0] is the
 * cell he stands in), then the exact target as the last point. */
static Vec2 raw_point(const Tilemap *m, int n, int i, Vec2 target)
{
    if (i >= n - 1) return target;
    const int cell = s_chain[i + 1];
    return tilemap_cell_center(m, cell % m->cols, cell / m->cols);
}

/* Straightens the raw way into a->path; false if it needs more than
 * PEOPLE2D_PATH_MAX corners. */
static bool pull_string(Person2d *a, const Tilemap *m, int n, Vec2 target)
{
    Vec2 anchor = a->pos;
    int i = 0;
    a->path_len = 0;
    while (i < n) {
        /* The farthest point from i on that the body reaches in a straight
         * line; point i itself is taken even if not (the walk slides). */
        int j = i;
        while (j + 1 < n && !tilemap_box_path_blocked(m, anchor, raw_point(m, n, j + 1, target), a->cfg.half)) j++;
        if (a->path_len >= PEOPLE2D_PATH_MAX) return false;
        anchor = raw_point(m, n, j, target);
        a->path[a->path_len++] = anchor;
        i = j + 1;
    }
    return true;
}

/* Plans a walk from a->pos to 'target' into a->path. False: no way (the
 * target is in a wall, off the map, cut off, or too winding). */
static bool plan_path(Person2d *a, const Tilemap *m, Vec2 target)
{
    a->path_len = a->path_next = 0;
    const float half = a->cfg.half;
    int sc = 0, sr = 0, tc = 0, tr = 0;
    if (!tilemap_cell_at(m, a->pos, &sc, &sr) || !tilemap_cell_at(m, target, &tc, &tr)) return false;
    if (tilemap_box_blocked(m, target, half)) return false;   /* no room for him there */
    if (!tilemap_box_path_blocked(m, a->pos, target, half)) {
        a->path[0] = target;
        a->path_len = 1;
        return true;
    }
    const int start = sr * m->cols + sc, goal = tr * m->cols + tc;
    if (!bfs(m, start, goal, half)) return false;
    /* Walk the parents back from the goal into s_chain, then turn it round. */
    int n = 0;
    for (int c = goal;; c = s_parent[c]) {
        s_chain[n++] = (short)c;
        if (c == start) break;
    }
    for (int i = 0; i < n / 2; i++) {
        const short t = s_chain[i];
        s_chain[i] = s_chain[n - 1 - i];
        s_chain[n - 1 - i] = t;
    }
    if (!pull_string(a, m, n, target)) {
        a->path_len = 0;
        return false;
    }
    return true;
}

/* The length of the planned path from a->pos, units. */
static float path_length(const Person2d *a)
{
    float len = 0.0f;
    Vec2 at = a->pos;
    for (int i = a->path_next; i < a->path_len; i++) {
        len += vec2_length(vec2_sub(a->path[i], at));
        at = a->path[i];
    }
    return len;
}

/* ---- Waiting ------------------------------------------------------------------ */

/* Seconds still to wait before leaving at time 'leave', counted from the
 * reference time 'ref' (see the file's comment); 0: go now. */
static float wait_for(float day, float ref, float leave, float now)
{
    const float span = wrap_day(leave - ref, day);
    const float o = wrap_day(now - ref, day);
    if (o <= span) return span - o;
    if (o - span < (day - span) * 0.5f) return 0.0f;   /* late: go at once */
    return span + day - o;                              /* early: before the window */
}

/* The arrive-by time of stop 's' or, if it has none, of the nearest stop
 * before it that has one; PEOPLE2D_ANY_TIME if no stop has a time. */
static float reference_time(const Person2d *a, int s)
{
    for (int k = 0; k < a->stop_count; k++) {
        const int i = ((s - k) % a->stop_count + a->stop_count) % a->stop_count;
        if (a->stops[i].arrive_by >= 0.0f) return a->stops[i].arrive_by;
    }
    return PEOPLE2D_ANY_TIME;
}

/* Sets up the wait at stop a->stop, just arrived (or given up): by the
 * clock if the next stop has an arrive-by time (less the walk's length,
 * planned from here), else for this stop's stay. The clock wait is checked
 * against each tick's 'now' (tick_waiting). */
static void begin_wait(People2d *p, Person2d *a, const Tilemap *m)
{
    a->state = PEOPLE2D_WAITING;
    a->leave_by_clock = false;
    a->wait_left = 0.0f;
    if (a->stop < 0 || a->stop_count < 2) return;   /* nowhere else to go: he stays */
    const People2dStop *next = &a->stops[(a->stop + 1) % a->stop_count];
    if (next->arrive_by < 0.0f) {
        a->wait_left = a->stops[a->stop].stay;
        return;
    }
    const float travel = plan_path(a, m, next->place) ? path_length(a) / SDL_max(a->cfg.speed, 0.001f) : 0.0f;
    a->path_len = a->path_next = 0;   /* planned again when he sets off: the map may change */
    a->leave_by_clock = true;
    a->leave_at = wrap_day(next->arrive_by - travel, p->day_length);
    a->leave_ref = reference_time(a, a->stop);
}

/* ---- Walking ------------------------------------------------------------------ */

/* Gives up a->stop (or an order): GAVE_UP, then the day goes on. */
static void give_up(People2d *p, int who, const Tilemap *m)
{
    Person2d *a = &p->items[who];
    emit(p, PEOPLE2D_EV_GAVE_UP, who, a->ordered ? -1 : a->stop, PEOPLE2D_NO_BARK);
    a->tries = 0;
    a->path_len = a->path_next = 0;
    if (a->ordered) a->state = PEOPLE2D_HOLDING;
    else begin_wait(p, a, m);
}

/* Plans the walk to a->target. Found: WALKING (and SET_OFF if 'fresh', a
 * new walk rather than a re-plan). Not found: BLOCKED, a try counted, and
 * the stop given up after cfg.give_up tries. True if he walks. */
static bool try_walk(People2d *p, int who, const Tilemap *m, bool fresh)
{
    Person2d *a = &p->items[who];
    const int stop = a->ordered ? -1 : a->stop;
    a->stuck = 0.0f;
    if (plan_path(a, m, a->target)) {
        a->state = PEOPLE2D_WALKING;
        if (fresh) emit(p, PEOPLE2D_EV_SET_OFF, who, stop, PEOPLE2D_NO_BARK);
        return true;
    }
    a->tries++;
    emit(p, PEOPLE2D_EV_BLOCKED, who, stop, PEOPLE2D_NO_BARK);
    if (a->tries >= a->cfg.give_up) {
        give_up(p, who, m);
        return false;
    }
    a->state = PEOPLE2D_BLOCKED;
    a->retry = a->cfg.retry_time;
    return false;
}

/* Starts the walk to stop 's' of the schedule. */
static void go_to_stop(People2d *p, int who, const Tilemap *m, int s)
{
    Person2d *a = &p->items[who];
    const People2dStop *st = &a->stops[s];
    a->stop = s;
    a->ordered = false;
    a->target = st->place;
    a->target_face = st->face;
    a->target_facing = st->facing;
    a->target_bark = st->bark;
    a->tries = 0;
    (void)try_walk(p, who, m, true);
}

/* The stop the clock says he should be at: the one whose arrive-by time
 * came last before 'now' (the first stop if none has a time). */
static int stop_for_time(const Person2d *a, float day, float now)
{
    int best = 0;
    float best_ago = day + 1.0f;
    for (int i = 0; i < a->stop_count; i++) {
        if (a->stops[i].arrive_by < 0.0f) continue;
        const float ago = wrap_day(now - a->stops[i].arrive_by, day);
        if (ago < best_ago) {
            best_ago = ago;
            best = i;
        }
    }
    return best;
}

/* He has reached the walk's end: ARRIVED (with the bark), the facing, and
 * the wait (or the hold, for an order). */
static void arrive(People2d *p, int who, const Tilemap *m)
{
    Person2d *a = &p->items[who];
    a->path_len = a->path_next = 0;
    a->tries = 0;
    if (a->target_face) a->want_heading = a->target_facing;
    emit(p, PEOPLE2D_EV_ARRIVED, who, a->ordered ? -1 : a->stop, a->target_bark);
    if (a->ordered) a->state = PEOPLE2D_HOLDING;
    else begin_wait(p, a, m);
}

/* Moves him up to 'step' units along his path; true when the path is used up. */
static bool walk(Person2d *a, const Tilemap *m, float step)
{
    /* A step reaches at most a few points; the bound keeps the loop finite. */
    for (int guard = 0; guard < PEOPLE2D_PATH_MAX && a->path_next < a->path_len && step > 0.0f; guard++) {
        const Vec2 d = vec2_sub(a->path[a->path_next], a->pos);
        const float dist = vec2_length(d);
        if (dist > 0.001f) a->want_heading = SDL_atan2f(d.y, d.x);
        if (dist <= step) {
            a->pos = tilemap_move(m, a->pos, a->cfg.half, d);   /* onto the point, unless a wall says no */
            step -= dist;
            a->path_next++;
        } else {
            a->pos = tilemap_move(m, a->pos, a->cfg.half, vec2_scale(d, step / dist));
            step = 0.0f;
        }
    }
    return a->path_next >= a->path_len;
}

/* One WALKING tick: the walk, then arrival; or a re-plan when the path is
 * used up short of the target (a wall put up across it) or he made no
 * headway for cfg.stuck_time. Each re-plan counts as a try. */
static void tick_walking(People2d *p, int who, const Tilemap *m, float dt)
{
    Person2d *a = &p->items[who];
    const float step = a->cfg.speed * dt;
    const Vec2 before = a->pos;
    const bool done = walk(a, m, step);
    if (vec2_length(vec2_sub(a->target, a->pos)) <= a->cfg.arrive) {
        arrive(p, who, m);
        return;
    }
    const bool headway = vec2_length(vec2_sub(a->pos, before)) >= step * 0.25f;
    a->stuck = headway ? 0.0f : a->stuck + dt;
    if (done || a->stuck >= a->cfg.stuck_time) {
        a->tries++;
        if (a->tries >= a->cfg.give_up) {
            give_up(p, who, m);
            return;
        }
        (void)try_walk(p, who, m, false);
    }
}

/* One WAITING tick: sets off for the next stop when its time has come. */
static void tick_waiting(People2d *p, int who, const Tilemap *m, float now, float dt)
{
    Person2d *a = &p->items[who];
    if (a->stop < 0 || a->stop_count < 2) return;
    bool go = false;
    if (a->leave_by_clock) {
        go = wait_for(p->day_length, a->leave_ref, a->leave_at, now) <= 0.0f;
    } else {
        a->wait_left -= dt;
        go = a->wait_left <= 0.0f;
    }
    if (go) go_to_stop(p, who, m, (a->stop + 1) % a->stop_count);
}

/* ---- The pool ------------------------------------------------------------------ */

People2dConfig people2d_config_default(float cell)
{
    People2dConfig c;
    c.half = cell / 6.0f;
    c.speed = cell * 2.0f;
    c.turn_rate = 7.0f;
    c.arrive = cell * 0.08f;
    c.stuck_time = 0.75f;
    c.retry_time = 1.5f;
    c.give_up = 3;
    return c;
}

void people2d_init(People2d *p, float day_length)
{
    SDL_zerop(p);   /* every slot inactive, no events; padding bytes zero too */
    p->day_length = SDL_max(day_length, 1.0f);
}

int people2d_add(People2d *p, Vec2 pos, float heading, const People2dConfig *cfg)
{
    for (int i = 0; i < PEOPLE2D_MAX; i++) {
        Person2d *a = &p->items[i];
        if (a->active) continue;
        SDL_zerop(a);   /* field by field below, over zeroes: no stale bytes from a former person */
        a->active = true;
        a->state = PEOPLE2D_WAITING;
        a->cfg = *cfg;   /* all floats and an int: a plain copy, no padding */
        a->pos = a->prev_pos = pos;
        a->heading = a->prev_heading = a->want_heading = heading;
        a->stop = -1;
        a->target = pos;
        a->target_bark = PEOPLE2D_NO_BARK;
        return i;
    }
    return -1;   /* full: the caller decides what that means */
}

bool people2d_set_schedule(People2d *p, int who, const Tilemap *m, const People2dStop *stops, int count, float now)
{
    Person2d *a = person_mut(p, who);
    if (a == NULL || stops == NULL || count <= 0) return false;
    a->stop_count = SDL_min(count, (int)PEOPLE2D_STOPS_MAX);
    for (int i = 0; i < a->stop_count; i++) {
        /* Field by field: People2dStop has padding after its bool. */
        People2dStop *s = &a->stops[i];
        s->place = stops[i].place;
        s->arrive_by = stops[i].arrive_by;
        s->stay = stops[i].stay;
        s->facing = stops[i].facing;
        s->bark = stops[i].bark;
        s->face = stops[i].face;
    }
    go_to_stop(p, who, m, stop_for_time(a, p->day_length, now));
    return true;
}

bool people2d_go_now(People2d *p, int who, const Tilemap *m, Vec2 place, bool face, float facing, int bark)
{
    Person2d *a = person_mut(p, who);
    if (a == NULL) return false;
    a->ordered = true;
    a->target = place;
    a->target_face = face;
    a->target_facing = facing;
    a->target_bark = bark;
    a->tries = 0;
    a->stuck = 0.0f;
    if (plan_path(a, m, place)) {
        a->state = PEOPLE2D_WALKING;
        emit(p, PEOPLE2D_EV_SET_OFF, who, -1, PEOPLE2D_NO_BARK);
        return true;
    }
    a->state = PEOPLE2D_HOLDING;
    emit(p, PEOPLE2D_EV_BLOCKED, who, -1, PEOPLE2D_NO_BARK);
    return false;
}

void people2d_resume(People2d *p, int who, const Tilemap *m, float now)
{
    Person2d *a = person_mut(p, who);
    if (a == NULL) return;
    a->ordered = false;
    if (a->stop_count <= 0) {
        a->state = PEOPLE2D_WAITING;
        a->path_len = a->path_next = 0;
        return;
    }
    go_to_stop(p, who, m, stop_for_time(a, p->day_length, now));
}

void people2d_place(People2d *p, int who, const Tilemap *m, Vec2 pos, float now)
{
    Person2d *a = person_mut(p, who);
    if (a == NULL) return;
    a->pos = a->prev_pos = pos;   /* both: no slide from the old place */
    a->path_len = a->path_next = 0;
    if (a->ordered) a->state = PEOPLE2D_HOLDING;
    else people2d_resume(p, who, m, now);
}

/* The tick before's events go (the game had them to read); the ones added
 * since (people2d_go_now and the like, called between ticks) move to the
 * front of the list and stay. memmove, not memcpy: the two ranges may
 * overlap. The same scheme as hazards3d.c and walker3d.c. */
static void drop_read_events(People2d *p)
{
    const int read = SDL_clamp(p->ticked_events, 0, p->event_count);
    const int kept = p->event_count - read;
    if (read > 0 && kept > 0) SDL_memmove(p->events, p->events + read, (size_t)kept * sizeof p->events[0]);
    p->event_count = kept;
}

void people2d_tick(People2d *p, const Tilemap *m, float now, float dt)
{
    drop_read_events(p);
    now = wrap_day(now, p->day_length);
    for (int i = 0; i < PEOPLE2D_MAX; i++) {
        Person2d *a = &p->items[i];
        if (!a->active) continue;
        a->prev_pos = a->pos;
        a->prev_heading = a->heading;
        switch (a->state) {
        case PEOPLE2D_WAITING: tick_waiting(p, i, m, now, dt); break;
        case PEOPLE2D_WALKING: tick_walking(p, i, m, dt); break;
        case PEOPLE2D_BLOCKED:
            a->retry -= dt;
            if (a->retry <= 0.0f) (void)try_walk(p, i, m, true);
            break;
        case PEOPLE2D_HOLDING:
        default: break;
        }
        /* The turn: towards want_heading by at most turn_rate x dt, the
         * short way round, kept within -pi..pi. */
        const float step = a->cfg.turn_rate * dt;
        a->heading = angle_diff(a->heading + clampf(angle_diff(a->want_heading, a->heading), -step, step), 0.0f);
    }
    p->ticked_events = p->event_count;   /* all of these are dropped by the next tick */
}

/* ---- Questions ----------------------------------------------------------------- */

bool people2d_arrived(const People2d *p, int who)
{
    const Person2d *a = person_at(p, who);
    return a == NULL || a->state != PEOPLE2D_WALKING;
}

Vec2 people2d_pos_at(const People2d *p, int who, float alpha)
{
    const Person2d *a = person_at(p, who);
    if (a == NULL) return vec2(0.0f, 0.0f);
    return vec2_lerp(a->prev_pos, a->pos, alpha);
}

float people2d_heading_at(const People2d *p, int who, float alpha)
{
    const Person2d *a = person_at(p, who);
    if (a == NULL) return 0.0f;
    return a->prev_heading + angle_diff(a->heading, a->prev_heading) * alpha;
}

bool people2d_blocks(const People2d *p, Vec2 pos, float half)
{
    for (int i = 0; i < PEOPLE2D_MAX; i++) {
        const Person2d *a = &p->items[i];
        if (!a->active) continue;
        const float size = a->cfg.half * 2.0f;
        if (aabb_overlap(pos, vec2(half * 2.0f, half * 2.0f), a->pos, vec2(size, size))) return true;
    }
    return false;
}

/* ---- The bot's way --------------------------------------------------------------- */

People2dSteer people2d_steer_default(float half, float cell)
{
    People2dSteer s;
    s.half = half;
    s.arrive = cell * 0.25f;
    s.ease = cell;
    s.ease_min = 0.35f;
    s.lookahead = 6;
    return s;
}

/* The farthest point along the field's way from 'from' that the body
 * reaches in a straight line, at most 'lookahead' cells on ('goal' itself
 * once the way gets there). The first cell is taken even if a corner is in
 * the way: the walls slide the body round it. */
static Vec2 next_point(const People2dSteer *how, const Tilemap *m, Vec2 from, Vec2 goal)
{
    int col = 0, row = 0;
    if (!s_field.valid || !tilemap_cell_at(m, from, &col, &row)) return goal;
    static const int DIRS[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
    Vec2 best = goal;
    bool any = false;
    for (int i = 0; i < SDL_max(how->lookahead, 1); i++) {
        const int here = s_field.steps[row][col];
        if (here == 0 || here == FLOW_UNREACHABLE) break;
        bool moved = false;
        for (int d = 0; d < 4 && !moved; d++) {
            const int c = col + DIRS[d][0], r = row + DIRS[d][1];
            if (c < 0 || r < 0 || c >= m->cols || r >= m->rows || s_field.steps[r][c] != here - 1) continue;
            col = c;
            row = r;
            moved = true;
        }
        if (!moved) break;
        const Vec2 p = s_field.steps[row][col] == 0 ? goal : tilemap_cell_center(m, col, row);
        if (!any || !tilemap_box_path_blocked(m, from, p, how->half)) best = p;
        any = true;
    }
    return best;
}

Vec2 people2d_steer_to(const People2dSteer *how, const Tilemap *m, Vec2 from, Vec2 goal)
{
    const float dist = vec2_length(vec2_sub(goal, from));
    if (dist <= how->arrive) return vec2(0.0f, 0.0f);
    Vec2 aim = goal;
    if (tilemap_box_path_blocked(m, from, goal, how->half)) {
        flow_build(&s_field, m, goal);
        int col = 0, row = 0;
        /* The body's own cell unreachable from the goal: push straight at it. */
        if (s_field.valid && tilemap_cell_at(m, from, &col, &row) && s_field.steps[row][col] != FLOW_UNREACHABLE) {
            aim = next_point(how, m, from, goal);
        }
    }
    const Vec2 to = vec2_sub(aim, from);
    const float len = vec2_length(to);
    if (len < 0.001f) return vec2(0.0f, 0.0f);
    float share = 1.0f;
    if (how->ease > 0.0f) share = clampf((dist - how->arrive) / how->ease, clampf(how->ease_min, 0.0f, 1.0f), 1.0f);
    return vec2_scale(to, share / len);
}
