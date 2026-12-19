/* =============================================================================
 * tests/test_names.c: a game's own short type names never clash with the engine's
 *
 * C has one space of type names for a whole translation unit: if a game's
 * header says 'typedef struct Body ...' and an engine header it includes
 * says the same, the file does not compile. So the engine names its types
 * after their module (GroundBody in physics/ground.h, MixerVoice in
 * audio/mixer.h), and leaves the short words to games.
 *
 * This file plays a game: it defines the short names a game is likely to
 * use (Body, BodyMove, Sound, Voice) and a 'body_step' of its own, THEN
 * includes the engine headers that once used those names. That it compiles
 * is most of the test; main then uses both sides once, to show they are
 * different things.
 *
 * Unlike the other engine tests it does NOT include test_common.h: that
 * header brings in the game's World (game/world.h), and a game is free to
 * name something Body there. Its own CHECK counter stands in.
 * ============================================================================= */
#include <stdio.h>
#include <SDL3/SDL.h>

/* --- The "game's" names, before any engine header ---------------------------- */

/* A body of the game's own (a planet, a creature: whatever it means there). */
typedef struct Body {
    float mass;
    int   id;
} Body;

/* How the game's bodies move: a different struct from the engine's. */
typedef struct BodyMove {
    float speed;
} BodyMove;

/* A game might keep its own notion of a sound or a voice (a speaker's voice
 * in a story game). */
typedef struct Sound {
    const char *name;
} Sound;

typedef struct Voice {
    int pitch;
} Voice;

/* The game's own step function. 'static': only this file sees it, so it
 * never meets a function of the same name in a game linked into the test. */
static void body_step(Body *b, const BodyMove *m)
{
    b->mass += m->speed;
}

/* --- Then the engine's headers that used to own those names ------------------ */
#include "physics/ground.h"
#include "physics/blocks.h"
#include "physics/landgen.h"
#include "audio/audio.h"
#include "audio/wav.h"

static int failures = 0;
#define NAMES_CHECK(cond)                                                   \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                     \
        }                                                                   \
    } while (0)

int main(void)
{
    /* The game's Body and step... */
    Body planet = { .mass = 1.0f, .id = 3 };
    const BodyMove grow = { .speed = 2.0f };
    body_step(&planet, &grow);
    NAMES_CHECK(planet.mass == 3.0f && planet.id == 3);

    /* ...and the engine's GroundBody and ground_body_step, side by side: a
     * body dropped above flat ground lands on it. */
    static Ground ground;   /* static: a Ground is a few kilobytes, kept off the stack */
    ground_flat(&ground, 1920.0f, 900.0f);
    GroundBodyMove move = ground_body_move_default();
    move.feet = 20.0f;
    GroundBody walker = { .pos = { 500.0f, 600.0f } };
    for (int t = 0; t < 120; t++) ground_body_step(&walker, &ground, &move, 1.0f / 60.0f);
    NAMES_CHECK(walker.on_ground && SDL_fabsf(walker.pos.y - (900.0f - 20.0f)) < 0.5f);

    /* The mixer's types are the engine's too, whatever the game calls its own. */
    const Sound click = { .name = "click" };
    const Voice low = { .pitch = -2 };
    MixerVoice slot;
    SDL_memset(&slot, 0, sizeof slot);
    NAMES_CHECK(click.name[0] == 'c' && low.pitch == -2 && !slot.active && slot.samples == NULL);

    if (failures == 0) printf("All tests passed.\n");
    else               printf("%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
