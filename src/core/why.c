/* =============================================================================
 * core/why.c: the ring of recent decisions (see why.h)
 * ============================================================================= */

#include "core/why.h"

#include <stdio.h>   /* snprintf: %g for the numbers */
#include <SDL3/SDL.h>

/* The log the rules note into, and the clock. The only state here: an
 * observer's, never read by a World. */
static WhyLog *g_log;
static Uint64  g_tick;

void why_reset(WhyLog *log)
{
    SDL_zerop(log);
}

void why_attach(WhyLog *log)
{
    g_log = log;
}

WhyLog *why_attached(void)
{
    return g_log;
}

void why_clock(Uint64 tick)
{
    g_tick = tick;
}

Uint64 why_now(void)
{
    return g_tick;
}

size_t why_count(const WhyLog *log)
{
    return (size_t)SDL_min(log->total, (Uint64)WHY_MAX);
}

const WhyNote *why_at(const WhyLog *log, Uint64 age)
{
    if (age >= why_count(log)) return NULL;
    return &log->notes[(log->total - 1 - age) % WHY_MAX];
}

/* The newest note of the same one deciding the same way, or NULL. Only the
 * newest note of that rule and 'who' is looked at: a decision made again
 * after a different one is a new note. */
static WhyNote *repeated(WhyLog *log, const WhyRule *rule, int who, int choice, int reason)
{
    const Uint64 look = SDL_min((Uint64)WHY_REPEAT_LOOK, (Uint64)why_count(log));
    for (Uint64 age = 0; age < look; age++) {
        WhyNote *n = &log->notes[(log->total - 1 - age) % WHY_MAX];
        if (n->rule != rule || n->who != who) continue;
        return (n->choice == choice && n->reason == reason) ? n : NULL;
    }
    return NULL;
}

void why_note(const WhyRule *rule, int who, int choice, int reason, float a, float b, float c)
{
    WhyLog *log = g_log;
    if (log == NULL) return;   /* nobody is asking: nothing is kept */
    WhyNote *again = repeated(log, rule, who, choice, reason);
    if (again != NULL) {
        again->last = g_tick;
        again->repeats++;
        return;
    }
    WhyNote *n = &log->notes[log->total % WHY_MAX];
    SDL_zerop(n);   /* field by field after a zeroing: its padding is 0, so a note copied whole compares as bytes */
    n->tick = n->last = g_tick;
    n->rule = rule;
    n->who = who;
    n->choice = choice;
    n->reason = reason;
    n->n[0] = a;
    n->n[1] = b;
    n->n[2] = c;
    log->total++;
}

const WhyNote *why_find(const WhyLog *log, const WhyRule *rule, int who, Uint64 tick)
{
    for (Uint64 age = 0; age < why_count(log); age++) {
        const WhyNote *n = why_at(log, age);
        if ((rule == NULL || n->rule == rule) && (who < 0 || n->who == who) && n->tick <= tick) return n;
    }
    return NULL;
}

const WhyNote *why_find_named(const WhyLog *log, const char *rule, int who, Uint64 tick)
{
    const bool any = rule == NULL || SDL_strcmp(rule, "any") == 0;
    for (Uint64 age = 0; age < why_count(log); age++) {
        const WhyNote *n = why_at(log, age);
        const bool named = any || (n->rule != NULL && SDL_strcmp(n->rule->name, rule) == 0);
        if (named && (who < 0 || n->who == who) && n->tick <= tick) return n;
    }
    return NULL;
}

/* A name from a table, or the number as text in 'buf'. */
static const char *named(const char *const *names, int count, int i, char *buf, size_t size)
{
    if (names != NULL && i >= 0 && i < count && names[i] != NULL) return names[i];
    snprintf(buf, size, "%d", i);
    return buf;
}

const char *why_choice_name(const WhyRule *rule, int choice, char *buf, size_t size)
{
    return named(rule != NULL ? rule->choices : NULL, rule != NULL ? rule->choice_count : 0, choice, buf, size);
}

const char *why_reason_name(const WhyRule *rule, int reason, char *buf, size_t size)
{
    if (rule != NULL && rule->reasons != NULL && reason >= 0 && reason < rule->reason_count) return rule->reasons[reason].name;
    snprintf(buf, size, "%d", reason);
    return buf;
}

void why_text(const WhyNote *n, char *text, size_t size)
{
    char choice_buf[16], reason_buf[16], when[64], numbers[160] = "";
    const WhyRule *rule = n->rule;
    const WhyReason *r = (rule != NULL && n->reason >= 0 && n->reason < rule->reason_count) ? &rule->reasons[n->reason] : NULL;
    for (int i = 0; r != NULL && i < WHY_NUMBERS; i++) {
        if (r->numbers[i] == NULL) continue;
        char one[48];
        snprintf(one, sizeof one, "%s%s %.4g", numbers[0] != '\0' ? ", " : "", r->numbers[i], (double)n->n[i]);
        SDL_strlcat(numbers, one, sizeof numbers);
    }
    if (n->repeats > 0) snprintf(when, sizeof when, "tick %llu..%llu (x%d)", (unsigned long long)n->tick, (unsigned long long)n->last, n->repeats + 1);
    else snprintf(when, sizeof when, "tick %llu", (unsigned long long)n->tick);
    snprintf(text, size, "%s %s %d %s: %s because %s%s%s%s", when, rule != NULL && rule->who != NULL ? rule->who : "who", n->who,
             rule != NULL ? rule->name : "?", why_choice_name(rule, n->choice, choice_buf, sizeof choice_buf), why_reason_name(rule, n->reason, reason_buf, sizeof reason_buf),
             numbers[0] != '\0' ? " (" : "", numbers, numbers[0] != '\0' ? ")" : "");
}
