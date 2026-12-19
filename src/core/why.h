/* =============================================================================
 * core/why.h: "why did that happen?": a ring of the recent decisions the
 * rules made, each with its reason
 *
 * A rule that decides something (a walker that starts a chase, a path that
 * cannot be found) NOTES it here: the tick, who decided (a walker's slot),
 * what it chose (an enum), WHY (another enum), and up to three numbers that
 * show it (the distance it saw the target at, and its sight range). The
 * names of the choices and reasons come with the rule (a WhyRule, static
 * data beside the code that decides), so a note reads as a sentence:
 *
 *     tick 1187 walker 7 mind: WALKER3_CHASE because SAW_TARGET (distance 12.4, sight_range 24)
 *
 * and a test or a tool asks "why did walker 7 do that at tick 1200?" with
 * why_find: the newest decision of that rule by that one at or before the
 * tick.
 *
 * THE RING (WhyLog): a fixed array of WHY_MAX notes; when it is full the
 * oldest is written over ('total' counts every note ever made, so a reader
 * knows how many went). A decision the same one makes again, the same choice
 * for the same reason, adds no note: the newest of its notes (within the last
 * WHY_REPEAT_LOOK) has its 'last' tick and 'repeats' raised instead, so a
 * walker that asks for a path every half second and keeps getting the same
 * answer fills one note, not the ring.
 *
 * ON PURPOSE, OUTSIDE THE WORLD: the log a rule writes to is the one
 * ATTACHED (why_attach), a pointer the process holds, not a field of any
 * World. A World never reads a note, so a run with a log attached behaves
 * exactly as one without, and its fingerprint is the same (a test checks):
 * the notes observe, they decide nothing. With no log attached (the default)
 * a note is one test of a pointer and nothing else, so the calls stay in
 * every build. The CLOCK is set by whoever runs the World: core/players.h's
 * players_tick sets it to the run's tick (why_clock) before each world_update,
 * so the App, the demo, a headless run and a test all stamp the same ticks.
 *
 * Not thread-safe, on purpose: the rules that note (the walkers, the walking
 * map's questions) run on the World's own thread, as the World's tick does.
 *
 * Ownership: a WhyLog is plain data the caller owns (a static: it is about
 * 60 KB); why_attach BORROWS it until it is detached. A WhyRule is static
 * const data, and a note keeps a pointer to its rule (never to anything that
 * is freed).
 *
 * Example (from tests/test_describe.c; the note from systems/walker3d.c):
 *     why_reset(&log);
 *     why_attach(&log);
 *     for (Uint64 tick = 1; tick <= 120; tick++) {
 *         why_clock(tick);
 *         walkers3_tick(&ws, &w, target, true, 1.0f / 60.0f);
 *     }
 *     const WhyNote *mind = why_find(&log, &walker3_mind_rule, i, 120);
 *     // where the walker decides:
 *     why_note(&walker3_mind_rule, i, (int)s, (int)why, a, b, c);   // observed only: nothing here reads it
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL_stdinc.h>

enum {
    WHY_MAX = 1024,         /* notes a WhyLog keeps */
    WHY_NUMBERS = 3,        /* numbers a note carries */
    WHY_REPEAT_LOOK = 32,   /* how far back a repeated decision is looked for */
};

/* One reason a rule gives, with the names of the numbers that show it
 * (NULL: the number is not used). */
typedef struct WhyReason {
    const char *name;                  /* "SAW_TARGET" */
    const char *numbers[WHY_NUMBERS];  /* "distance", "sight_range" */
} WhyReason;

/* A rule that notes its decisions: its name, what "who" counts (a walker's
 * slot: "walker"), and the names of its choices and reasons. Static data. */
typedef struct WhyRule {
    const char             *name;          /* "mind", "path" */
    const char             *who;           /* "walker" */
    const char *const      *choices;       /* choice i is named choices[i] */
    int                     choice_count;
    const WhyReason        *reasons;       /* reason i is reasons[i] */
    int                     reason_count;
} WhyRule;

/* One decision. */
typedef struct WhyNote {
    Uint64         tick;      /* the tick it was made (the run's clock: why_clock) */
    Uint64         last;      /* the last tick the same decision was made again (== tick: once) */
    int            repeats;   /* how many times it was made again */
    const WhyRule *rule;      /* static: never freed */
    int            who;       /* the one that decided (the rule says what it counts) */
    int            choice;    /* what it chose: one of the rule's choices */
    int            reason;    /* why: one of the rule's reasons */
    float          n[WHY_NUMBERS];   /* the numbers, as the reason names them */
} WhyNote;

/* The ring of the newest decisions. */
typedef struct WhyLog {
    WhyNote notes[WHY_MAX];
    Uint64  total;   /* notes ever made; the newest is notes[(total - 1) % WHY_MAX] */
} WhyLog;

/* Empties 'log'. */
void why_reset(WhyLog *log);

/* Makes 'log' the one the rules note into (BORROWED until another is
 * attached); NULL: none, every note is dropped (the default). */
void why_attach(WhyLog *log);

/* The log attached now, or NULL. */
WhyLog *why_attached(void);

/* Sets the clock the notes are stamped with: the run's tick (players_tick
 * does it before every world_update). */
void why_clock(Uint64 tick);

/* The clock now. */
Uint64 why_now(void);

/* Notes a decision in the attached log (nothing when none is): 'rule'
 * decided for 'who' on 'choice' because of 'reason', shown by the numbers
 * a, b and c (pass 0 for one the reason does not name). A decision the same
 * as that one's newest note (same rule, who, choice and reason) raises that
 * note's 'last' and 'repeats' instead (see the file's comment). */
void why_note(const WhyRule *rule, int who, int choice, int reason, float a, float b, float c);

/* The note at 'age' (0: the newest, 1: the one before ...), or NULL past the
 * oldest kept. */
const WhyNote *why_at(const WhyLog *log, Uint64 age);

/* How many notes 'log' holds now (at most WHY_MAX). */
size_t why_count(const WhyLog *log);

/* "Why did 'who' do that at 'tick'?": the newest note of 'rule' (NULL: any
 * rule) for 'who' (below 0: anyone) made at or before 'tick', or NULL when the
 * log holds none (it may have been written over: see 'total'). */
const WhyNote *why_find(const WhyLog *log, const WhyRule *rule, int who, Uint64 tick);

/* The same, the rule given by its name ("mind", "path"; NULL or "any": any
 * rule), for a tool that has only a word from its command line. */
const WhyNote *why_find_named(const WhyLog *log, const char *rule, int who, Uint64 tick);

/* A rule's name for 'choice' or 'reason' (its number as text when it has
 * none). 'buf' ('size' bytes) is used for that number; the answer is 'buf'
 * or a static string. */
const char *why_choice_name(const WhyRule *rule, int choice, char *buf, size_t size);
const char *why_reason_name(const WhyRule *rule, int reason, char *buf, size_t size);

/* One note as a line of text, without a newline (see the file's comment):
 * "tick T WHO N RULE: CHOICE because REASON (name a, name b)", the tick
 * "T..L (xN)" for a decision made N times. */
void why_text(const WhyNote *n, char *text, size_t size);
